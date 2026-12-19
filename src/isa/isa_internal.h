// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin isa: internals shared by isa.cpp (loop, system, branches, memory),
// isa_dp.cpp (integer data processing) and isa_fp.cpp (FP/SIMD subset).
//
// The guest register file is ThreadHost::fast_uc / fast_q (kernel/signals.h), the
// exact blocks entry.S's trampoline uses on arm64 — the kernel's suspend, sigreturn
// and thread_get_state paths therefore see live guest state under the interpreter.
//
// Decode tables were derived from assembler-verified encodings (keystone, see
// tests/test_isa.cpp) for every instruction this release claims; LSE atomics are
// deliberately NOT implemented (spec-derived tables without an assembler oracle in
// this environment risk silent mis-execution — a loud SIGILL is honest, a wrong
// store is not; see docs/roadmap.md).
#pragma once

#include <stdint.h>
#include <ucontext.h>   // hostos shim: arm64 shape

namespace idroid { struct ThreadHost; }

namespace ps5darwin::isa {

struct State {
  idroid::ThreadHost* th = nullptr;
  ucontext_t* uc = nullptr;    // == &th->fast_uc
  uint64_t* q = nullptr;       // == th->fast_q: 32 x 128-bit, stored as 64 x uint64
  uint32_t* fpsr = nullptr;    // == &th->fast_fpsr
  uint32_t* fpcr = nullptr;    // == &th->fast_fpcr
  uint64_t excl = 0;          // exclusive monitor address (0: none armed)
  uint64_t instructions = 0;
  uint64_t traps = 0;
  uint64_t unimplemented = 0;
  uint64_t stop_pc = 0;      // tests only: run_loop returns at this pc (0: never)
};

State* state();  // this thread's interpreter state (null before run())

// --- flags (pstate bits 31..28 = N Z C V) -----------------------------------
inline uint32_t get_flags(const State& s) { return static_cast<uint32_t>(s.uc->uc_mcontext.pstate >> 28) & 0xf; }
inline void set_flags(State& s, uint32_t nzcv) {
  s.uc->uc_mcontext.pstate = (s.uc->uc_mcontext.pstate & ~(0xfull << 28)) | (uint64_t(nzcv) << 28);
}
bool test_cond(uint32_t cond, uint32_t flags);

// --- GPRs: x0..x30 at uc_mcontext.regs[i]; x31/zr reads 0, writes discarded ---
inline uint64_t xr(const State& s, unsigned i) { return i < 31 ? s.uc->uc_mcontext.regs[i] : 0; }
inline void set_xr(State& s, unsigned i, uint64_t v) { if (i < 31) s.uc->uc_mcontext.regs[i] = v; }
inline void next(State& s, uint64_t pc) { s.uc->uc_mcontext.pc = pc; }

// --- guest memory: guest VA == host VA (iDroid's model) ----------------------
inline uint8_t* gm(uint64_t addr) { return reinterpret_cast<uint8_t*>(addr); }
uint64_t ld_bytes(uint64_t addr, unsigned n);          // little-endian, unaligned ok
void st_bytes(uint64_t addr, uint64_t v, unsigned n);  // stores low n bytes

// --- faults & the trap bridge ------------------------------------------------
// Route through the kernel's delivery path (isa_compat::emulate gets first crack
// at unknown system instructions; the guest handler next; crash otherwise). The
// caller re-reads uc->pc after return.
void raise_fault(unsigned host_sig, uint64_t fault_address);
// guest `svc`: pc must already be the return site (site+4, the entry.S trampoline
// convention trap.cpp's restart bookkeeping relies on).
void trap_bridge();

// --- decode helpers -----------------------------------------------------------
inline uint32_t bits(uint32_t v, unsigned hi, unsigned lo) {
  return (v >> lo) & ((1u << (hi - lo + 1)) - 1u);
}
constexpr unsigned width_of(uint32_t insn) { return bits(insn, 31, 31) ? 64 : 32; }
constexpr uint64_t ones64() { return ~0ull; }
inline uint64_t ones_for(unsigned width) { return width == 64 ? ~0ull : (1ull << width) - 1; }
inline uint64_t clip(unsigned width, uint64_t v) { return v & ones_for(width); }

bool decode_logmask(uint32_t N, uint32_t immr, uint32_t imms, uint64_t* mask);

enum ShiftKind { kLSL, kLSR, kASR, kROR };
uint64_t apply_shift(ShiftKind kind, uint64_t value, unsigned amount, unsigned width, bool* carry_out);

// Sub-decoders (return false when the encoding is not theirs).
bool exec_dp(State& s, uint32_t insn, uint64_t pc);   // isa_dp.cpp: integer DP
bool exec_mem(State& s, uint32_t insn, uint64_t pc);  // isa.cpp: all integer ld/st
bool exec_fp(State& s, uint32_t insn, uint64_t pc);   // isa_fp.cpp: FP/SIMD subset

}  // namespace ps5darwin::isa
