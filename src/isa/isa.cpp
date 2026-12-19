// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin isa: interpreter core — per-thread state, the fault/trap bridges,
// the entry points (kernel/entry.S equivalents), the fetch/execute loop, and the
// system/branch/integer-memory decoders. Integer data processing is isa_dp.cpp,
// the FP/SIMD subset is isa_fp.cpp.
//
// Layering: see isa.h. The kernel (iDroid, unchanged except the four port-overlay
// clock sites) is reached only through idroid_fast_svc_dispatch (the entry.S
// trampoline handler) and idroid_signal_dispatch (fault delivery), both in
// kernel/signals.cpp.
//
// Decode constants: assembler-verified (keystone) — see tests/test_isa.cpp.
#include <signal.h>
#include <cstdio>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <ucontext.h>   // hostos shim: arm64 shape

#include "isa.h"
#include "isa_internal.h"

#include "kernel/log.h"
#include "kernel/signals.h"   // ThreadHost + the layout asserts
#include "kernel/vm.h"

using idroid::ThreadHost;
using namespace idroid;

extern "C" void idroid_fast_svc_dispatch(idroid::ThreadHost* th, ucontext_t* uc);
extern "C" void idroid_signal_dispatch(int sig, siginfo_t* si, void* uc);
extern "C" idroid::ThreadHost* idroid_thread_host_for_enter();

namespace ps5darwin::hostos {
void* fast_svc_entry_address();  // entry.cpp
}

namespace ps5darwin::isa {

// ---------------------------------------------------------------------------
// Per-thread state, fault site, hostos bridge (hostos/isa_bridge.h).
namespace {
thread_local FaultSite t_site;
thread_local State t_state;
}  // namespace

FaultSite* fault_site() { return &t_site; }
State* state() { return &t_state; }

extern "C" int ps5darwin_isa_in_guest(void) { return t_site.in_guest_code ? 1 : 0; }
extern "C" void* ps5darwin_isa_live_uc(void) {
  return (t_site.in_guest_code && t_site.th) ? &t_site.th->fast_uc : nullptr;
}

// ---------------------------------------------------------------------------
// Flags & helpers shared with the other isa TUs.

bool test_cond(uint32_t cond, uint32_t f) {
  const uint32_t n = (f >> 3) & 1, z = (f >> 2) & 1, c = (f >> 1) & 1, v = f & 1;
  switch (cond) {
    case 0: case 1: return z;            // eq / ne
    case 2: case 3: return c;            // cs / cc
    case 4: case 5: return n;            // mi / pl
    case 6: case 7: return v;            // vs / vc
    case 8: case 9: return c && !z;      // hi / ls
    case 10: case 11: return n == v;     // ge / lt
    case 12: case 13: return !z && n == v;  // gt / le
    case 14: return true;                // al
    default: return false;               // nv
  }
}

uint64_t ld_bytes(uint64_t addr, unsigned n) {
  uint64_t v = 0;
  memcpy(&v, gm(addr), n);   // little-endian: low bytes first
  return v;
}
void st_bytes(uint64_t addr, uint64_t v, unsigned n) { memcpy(gm(addr), &v, n); }

bool decode_logmask(uint32_t N, uint32_t immr, uint32_t imms, uint64_t* mask) {
  // Logical-immediate decode. The element width is derived by taking the LARGEST
  // esize in {64..2} whose element is not all-ones (the reserved case), then
  // S = imms & levels, welem = (1<<(S+1))-1 rotated right by (immr & levels)
  // within the element, replicated across the register. Validated against
  // assembler-verified samples (tools/ tables + the test suite); the
  // CLZ-of-~(N:imms) length formula used by qemu mis-derives a class of wide-run
  // masks (e.g. #0xffffffffff), so it is deliberately not used here.
  (void)N;  // the element width is derived from imms alone; N only guards the
            // reserved all-ones encodings, which the esize walk rejects anyway.
  for (int l = 6; l >= 1; --l) {
    const uint64_t esize = 1ull << l;
    const uint64_t levels = esize - 1;
    if ((imms & levels) == levels) continue;      // all-ones in this element: try smaller
    const uint64_t S = imms & levels;
    const uint64_t R = immr & levels;
    uint64_t welem = (1ull << (S + 1)) - 1;
    const uint64_t elem = esize == 64 ? ~0ull : ((1ull << esize) - 1);
    welem = ((welem >> R) | (welem << (esize - R))) & elem;
    uint64_t res = 0;
    for (uint64_t off = 0; off < 64; off += esize) res |= welem << off;
    *mask = res;
    return true;
  }
  return false;                                   // every walk hit the reserved case
}

uint64_t apply_shift(ShiftKind kind, uint64_t value, unsigned amount, unsigned width, bool* carry_out) {
  const uint64_t ones = ones_for(width);
  uint64_t v = value & ones;
  if (amount == 0) { if (carry_out) *carry_out = false; return v; }
  if (amount >= width) {
    if (carry_out) {
      if (kind == kLSL && amount == width) *carry_out = v & 1;
      else if ((kind == kLSR || kind == kASR) && amount == width) *carry_out = (v >> (width - 1)) & 1;
      else *carry_out = false;
    }
    return kind == kASR ? ((v >> (width - 1)) ? ones : 0) : 0;
  }
  uint64_t res = 0;
  bool cout = false;
  switch (kind) {
    case kLSL: res = (v << amount) & ones; cout = (v >> (width - amount)) & 1; break;
    case kLSR: res = v >> amount; cout = (v >> (amount - 1)) & 1; break;
    case kASR: {
      uint64_t se = v;
      if (width == 32 && (se & 0x80000000ull)) se |= 0xffffffff00000000ull;
      res = (se >> amount) & ones;
      cout = (se >> (amount - 1)) & 1;
      break;
    }
    case kROR: {
      const unsigned r = amount % width;
      res = r ? (((v >> r) | (v << (width - r))) & ones) : v;
      cout = (v >> (r ? r - 1 : width - 1)) & 1;
      break;
    }
  }
  if (carry_out) *carry_out = cout;
  return res;
}

// ---------------------------------------------------------------------------
// Fault & trap bridges.

void raise_fault(unsigned host_sig, uint64_t fault_address) {
  siginfo_t si;
  memset(&si, 0, sizeof si);
  si.si_signo = static_cast<int>(host_sig);
  si.si_code = host_sig == SIGILL ? 2 /*ILL_ILLOPN*/ : 1 /*SEGV_MAPERR*/;
  si.si_addr = reinterpret_cast<void*>(static_cast<uintptr_t>(
      fault_address ? fault_address : t_state.uc->uc_mcontext.pc));
  const bool was = t_site.in_guest_code;
  t_site.in_guest_code = false;
  if (t_site.th) t_site.th->fast_uc.uc_mcontext.fault_address = fault_address;
  idroid_signal_dispatch(static_cast<int>(host_sig), &si,
                         t_site.th ? &t_site.th->fast_uc : nullptr);
  t_site.in_guest_code = was;
}

void trap_bridge() {
  if (!t_site.th) return;
  t_site.in_guest_code = false;
  idroid_fast_svc_dispatch(t_site.th, &t_site.th->fast_uc);
  t_site.in_guest_code = true;
}

// ---------------------------------------------------------------------------
// Entry points (called from hostos/entry.cpp; kernel/entry.S equivalents).

[[noreturn]] void enter_regs(const uint64_t* regs) {
  ThreadHost* th = idroid_thread_host_for_enter();
  if (!th) fatal("isa: enter_regs without a ThreadHost (exec path must thread_prepare)");
  ucontext_t* uc = &th->fast_uc;
  memset(uc, 0, sizeof *uc);
  memset(th->fast_q, 0, 512);
  for (int i = 0; i < 8; ++i) uc->uc_mcontext.regs[i] = regs[i];
  uc->uc_mcontext.sp = regs[8];
  uc->uc_mcontext.pc = regs[9];
  uc->uc_mcontext.regs[18] = regs[10];
  uc->uc_mcontext.pstate = 0;
  run(th);
}

[[noreturn]] void enter_state(const uint64_t* state) {
  ThreadHost* th = idroid_thread_host_for_enter();
  if (!th) fatal("isa: enter_state without a ThreadHost");
  ucontext_t* uc = &th->fast_uc;
  memset(uc, 0, sizeof *uc);
  memset(th->fast_q, 0, 512);
  for (int i = 0; i <= 28; ++i) uc->uc_mcontext.regs[i] = state[i];
  uc->uc_mcontext.regs[29] = state[29];
  uc->uc_mcontext.regs[30] = state[30];
  uc->uc_mcontext.sp = state[31];
  uc->uc_mcontext.pc = state[32];
  uc->uc_mcontext.pstate = state[33] & 0xf0000000ull;
  run(th);
}

// ---------------------------------------------------------------------------
// The loop.
static void run_loop();

ThreadHost* test_setup() {
  ThreadHost* th = thread_prepare();
  t_site = FaultSite{th, false, 0, 0};
  t_state = State{};
  t_state.th = th;
  t_state.uc = &th->fast_uc;
  t_state.q = th->fast_q;
  t_state.fpsr = &th->fast_fpsr;
  t_state.fpcr = &th->fast_fpcr;
  return th;
}

void test_loop(uint64_t stop_pc) {
  t_state.stop_pc = stop_pc;
  t_site.in_guest_code = true;
  run_loop();
  t_site.in_guest_code = false;
  t_state.stop_pc = 0;
}

void run(ThreadHost* th) {
  t_site = FaultSite{th, true, 0, 0};
  t_state = State{};
  t_state.th = th;
  t_state.uc = &th->fast_uc;
  t_state.q = th->fast_q;
  t_state.fpsr = &th->fast_fpsr;
  t_state.fpcr = &th->fast_fpcr;
  run_loop();
}

static void run_loop() {
  ucontext_t* uc = t_state.uc;
  const uint64_t fast_entry = reinterpret_cast<uint64_t>(ps5darwin::hostos::fast_svc_entry_address());

  for (;;) {
    const uint64_t pc = uc->uc_mcontext.pc;
    if (t_state.stop_pc && pc == t_state.stop_pc) return;
    // A branch to the (host) fast-svc trampoline entry: answer the trampoline
    // protocol. Its stores put guest x15/x16 into th->tmp_x15/16 and the return
    // site into fast_uc (loader.cpp's generated code); no rewrites are applied in
    // this release, so this is dormant — kept for parity with entry.S.
    if (pc == fast_entry) {
      uc->uc_mcontext.regs[15] = t_state.th->tmp_x15;
      uc->uc_mcontext.regs[16] = t_state.th->tmp_x16;
      ++t_state.traps;
      trap_bridge();
      continue;
    }
    if (!vm::range_in_guest(pc, 4)) {
      raise_fault(SIGSEGV, pc);   // branch outside the guest window
      continue;
    }
    uint32_t insn;
    memcpy(&insn, gm(pc), 4);
    uc->uc_mcontext.pc = pc;  // during execution: the faulting instruction (retry)
    ++t_state.instructions;

    // --- system -----------------------------------------------------------
    // SVC (any immediate; Darwin uses #0x80): verified 0xd4000001 | imm16<<5.
    if ((insn & 0xFFE0001Fu) == 0xD4000001u) {
      uc->uc_mcontext.pc = pc + 4;   // return-site convention (trap.cpp restart)
      ++t_state.traps;
      trap_bridge();
      continue;
    }
    if (insn == 0xD4200000u || (insn & 0xFFE0001Fu) == 0xD4200000u) {
      // BRK: SIGTRAP through the kernel's path.
      raise_fault(SIGTRAP, pc);
      continue;
    }
    if (insn == 0xD4000002u || insn == 0xD4000003u) {  // HVC/SMC at EL0
      raise_fault(SIGILL, pc);
      continue;
    }
    // MRS: verified constants (keystone): tpidr_el0 0xD53BD040, tpidrro_el0
    // 0xD53BD060, fpsr 0xD53B4420, fpcr 0xD53B4400. The counter sysregs
    // (0xD53BE000/E020/E040) stay with the kernel's isa_compat emulator.
    if ((insn & 0xFFF00000u) == 0xD5300000u) {
      const unsigned rt = bits(insn, 4, 0);
      if ((insn & 0xFFFFFFE0u) == 0xD53BD040u) { set_xr(t_state, rt, 0); next(t_state, pc + 4); continue; }
      if ((insn & 0xFFFFFFE0u) == 0xD53BD060u) { set_xr(t_state, rt, t_state.th->tsd); next(t_state, pc + 4); continue; }
      if ((insn & 0xFFFFFFE0u) == 0xD53B4420u) { set_xr(t_state, rt, *t_state.fpsr); next(t_state, pc + 4); continue; }
      if ((insn & 0xFFFFFFE0u) == 0xD53B4400u) { set_xr(t_state, rt, *t_state.fpcr); next(t_state, pc + 4); continue; }
      raise_fault(SIGILL, pc);   // isa_compat::emulate answers what it knows
      continue;
    }
    // MSR: verified: tpidr_el0 write 0xD51BD040, fpsr 0xD51B4420, fpcr 0xD51B4400.
    if ((insn & 0xFFF00000u) == 0xD5100000u) {
      const uint64_t v = xr(t_state, bits(insn, 4, 0));
      if ((insn & 0xFFFFFFE0u) == 0xD51BD040u) { t_state.th->tsd = v; next(t_state, pc + 4); continue; }
      if ((insn & 0xFFFFFFE0u) == 0xD51B4420u) { *t_state.fpsr = static_cast<uint32_t>(v); next(t_state, pc + 4); continue; }
      if ((insn & 0xFFFFFFE0u) == 0xD51B4400u) { *t_state.fpcr = static_cast<uint32_t>(v); next(t_state, pc + 4); continue; }
      raise_fault(SIGILL, pc);
      continue;
    }
    if ((insn & 0xFF000000u) == 0xD5000000u) {
      // The rest of the system-instruction space: barriers (dmb/dsb/isb — a
      // sequential task orders itself), hints (nop/yield/wfe/sev), PAC hint forms
      // (paciasp/pacibsp/autiasp... — identity under the "keys off" model), cache
      // ops, CLRETC — all no-ops here. MRS/MSR/SVC/BRK were handled above.
      next(t_state, pc + 4);
      continue;
    }

    // --- branches ---------------------------------------------------------
    if ((insn & 0x7C000000u) == 0x14000000u) {   // B / BL (bit 31: opc 0=B 1=BL; verified 0x14000000/0x94000000)
      const int64_t off = (static_cast<int64_t>(static_cast<int32_t>(bits(insn, 25, 0) << 6) >> 6)) << 2;
      if (insn & 0x80000000u) uc->uc_mcontext.regs[30] = pc + 4;
      next(t_state, static_cast<uint64_t>(static_cast<int64_t>(pc) + off));
      continue;
    }
    if ((insn & 0xFF000010u) == 0x54000000u) {   // B.cond (bit 4 = 0)
      const uint32_t cond = bits(insn, 15, 12);
      const int64_t off = (static_cast<int64_t>(static_cast<int32_t>(bits(insn, 23, 5) << 5) << 7) >> 13) << 2;
      if (test_cond(cond, get_flags(t_state)))
        next(t_state, static_cast<uint64_t>(static_cast<int64_t>(pc) + off));
      else
        next(t_state, pc + 4);
      continue;
    }
    if ((insn & 0x7F000000u) == 0x34000000u) {   // CBZ/CBNZ (op bit 24)
      const unsigned rt = bits(insn, 4, 0);
      const uint64_t v = xr(t_state, rt);
      const bool zero = (bits(insn, 31, 31) ? v == 0 : (v & 0xffffffffull) == 0);
      const int64_t off = (static_cast<int64_t>(static_cast<int32_t>(bits(insn, 23, 5) << 5) << 7) >> 13) << 2;
      if (zero != (bits(insn, 24, 24) != 0))
        next(t_state, static_cast<uint64_t>(static_cast<int64_t>(pc) + off));
      else
        next(t_state, pc + 4);
      continue;
    }
    if ((insn & 0x7F000000u) == 0x36000000u) {   // TBZ/TBNZ (op bit 24; b5 bit 31, b40 bits 23-19)
      const unsigned bit = (bits(insn, 31, 31) << 5) | bits(insn, 23, 19);
      const bool set = (xr(t_state, bits(insn, 4, 0)) >> bit) & 1;
      const int64_t off = (static_cast<int64_t>(static_cast<int32_t>(bits(insn, 18, 5) << 5) << 10) >> 10) << 2;
      if (set != (bits(insn, 24, 24) != 0))
        next(t_state, static_cast<uint64_t>(static_cast<int64_t>(pc) + off));
      else
        next(t_state, pc + 4);
      continue;
    }
    if ((insn & 0xFFFFFC1Fu) == 0xD61F0000u ||    // BR (verified)
        (insn & 0xFFFFFC1Fu) == 0xD65F0000u ||    // RET (Rn defaults to x30)
        (insn & 0xFFFFFC1Fu) == 0xD65F0FF0u) {    // retab/pacib-return forms: plain ret
      unsigned rn = bits(insn, 9, 5);
      if (rn == 31 && (insn & 0xFFFFFC1Fu) != 0xD61F0000u) rn = 30;
      next(t_state, xr(t_state, rn));
      continue;
    }
    if ((insn & 0xFFFFFC1Fu) == 0xD63F0000u) {    // BLR (verified)
      uc->uc_mcontext.regs[30] = pc + 4;
      next(t_state, xr(t_state, bits(insn, 9, 5)));
      continue;
    }
    if ((insn & 0x9F000000u) == 0x10000000u) {    // ADR / ADRP (verified 0x10000000 family)
      const uint64_t immlo = bits(insn, 30, 29);
      const uint64_t immhi = bits(insn, 23, 5);
      const uint64_t imm = (immhi << 2) | immlo;
      if (bits(insn, 31, 31)) {  // ADRP: signed 33-bit << 12
        const int64_t off = static_cast<int64_t>(static_cast<int32_t>(imm << 12) >> 12) << 12;
        uc->uc_mcontext.regs[bits(insn, 4, 0)] = (pc & ~0xfffull) + static_cast<uint64_t>(off);
      } else {
        const int64_t off = static_cast<int64_t>(static_cast<int32_t>(imm << 12) >> 12);
        uc->uc_mcontext.regs[bits(insn, 4, 0)] = static_cast<uint64_t>(static_cast<int64_t>(pc) + off);
      }
      next(t_state, pc + 4);
      continue;
    }

    // --- the rest: DP, memory, FP/SIMD ------------------------------------
    if (exec_mem(t_state, insn, pc)) continue;
    if (exec_dp(t_state, insn, pc)) continue;
    if (exec_fp(t_state, insn, pc)) continue;

    ++t_state.unimplemented;
    raise_fault(SIGILL, pc);
  }
}

}  // namespace ps5darwin::isa
