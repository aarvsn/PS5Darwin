// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin hostos: idroid_signal_entry — the host signal entry point installed
// by the kernel's install_signal_handlers(). On arm64 (iDroid's home) the
// kernel's world and the host's share one ucontext shape; here they do not,
// so this TU reaches the NATIVE host ucontext through a hand-mirrored layout
// (no ucontext header at all — the shim would give the arm64 shape) and
// converts:
//
//   (a) a fault inside a hostos::ContainedFault range (the kernel's own
//       contained guest-word accesses, entry.cpp) -> longjmp; the accessor
//       returns -1;
//   (b) a fault while the interpreter is executing guest code -> the live guest
//       register file (ThreadHost::fast_uc, arm64 shape, owned by isa/) becomes
//       the trap context: pc = the faulting guest instruction (retry
//       semantics), fault_address = si_addr, then idroid_signal_dispatch();
//       the interpreter resumes from whatever pc the kernel left there;
//   (c) any other host-world signal -> a synthesized arm64-shaped context with
//       pc = RIP (vm::in_guest correctly reports host world), dispatch, write
//       RIP back. The kernel's own host-world handling (suspend park, crash
//       logging) then behaves exactly as on arm64.
#include <cstddef>
#include <signal.h>
#include <stdint.h>
#include <string.h>

#include "hostos_fault.hpp"
#include "isa_bridge.h"

extern "C" void idroid_signal_dispatch(int sig, siginfo_t* si, void* uc);

// The arm64-shaped context the kernel programs against, hand-mirrored here so
// this TU never includes the shim (the two ucontext worlds must not meet in
// one TU). Layout contract: kernel/signals.h static_asserts + the shims.
namespace {
struct ArmUctx {
  uint64_t uc_flags;
  void* uc_link;
  stack_t uc_stack;
  sigset_t uc_sigmask;
  struct {
    uint64_t fault_address;   // +0
    uint64_t regs[31];        // +8: x0..x30
    uint64_t sp;              // +256
    uint64_t pc;              // +264
    uint64_t pstate;          // +272
    uint8_t __reserved[4096] __attribute__((aligned(16)));
  } mcontext;
};
static_assert(offsetof(ArmUctx, mcontext) == 176, "kernel/signals.h:83");
static_assert(offsetof(ArmUctx, mcontext.regs) == 176 + 8, "kernel/signals.h:84");
static_assert(offsetof(ArmUctx, mcontext.sp) == 176 + 256, "kernel/signals.h:85");
static_assert(offsetof(ArmUctx, mcontext.pc) == 176 + 264, "kernel/signals.h:86");
static_assert(offsetof(ArmUctx, mcontext.pstate) == 176 + 272, "kernel/signals.h:87");

// The NATIVE host ucontext, hand-mirrored (glibc x86_64 / FreeBSD Orbis x86_64).
// glibc x86_64 ucontext_t: uc_flags(0) uc_link(8) uc_stack(16..39)
// uc_mcontext(40: gregs[23] with REG_RIP=16, REG_RSP=19; then fpregs...)
// uc_sigmask(336+). FreeBSD x86_64: uc_mcontext at 32? (layout differs; mc_rip
// named fields) — the FreeBSD branch below matches by name at build time.
struct HostUctxX86 {
  uint64_t uc_flags;        // +0
  void* uc_link;            // +8
  stack_t uc_stack;         // +16 (24 bytes)
  struct {
    uint64_t gregs[23];     // +40; REG_RIP=16, REG_RSP=19 (glibc numbering)
    void* fpregs;           // +40+184
    uint64_t __reserved1[8];
  } uc_mcontext;            // +40
  // uc_sigmask follows at +336; only its address is needed here.
};
constexpr size_t kHostUcontextSigmask = 336;
constexpr unsigned kRegRip = 16, kRegRsp = 19;

inline void arm_set_fault_address(void* live_uc, uint64_t addr) {
  *reinterpret_cast<uint64_t*>(static_cast<char*>(live_uc) + 176) = addr;
}
inline uint64_t host_rip(void* ctx) {
  auto* nx = static_cast<HostUctxX86*>(ctx);
  return nx->uc_mcontext.gregs[kRegRip];
}
inline uint64_t host_rsp(void* ctx) {
  auto* nx = static_cast<HostUctxX86*>(ctx);
  return nx->uc_mcontext.gregs[kRegRsp];
}
inline void host_set_rip(void* ctx, uint64_t rip) {
  auto* nx = static_cast<HostUctxX86*>(ctx);
  nx->uc_mcontext.gregs[kRegRip] = rip;
}
}  // namespace

extern "C" void idroid_signal_entry(int sig, siginfo_t* si, void* ctx) {
  // (a) contained host accesses first: their longjmp returns -1 to the accessor.
  if (sig == SIGSEGV || sig == SIGBUS) {
    ps5darwin::hostos::ContainedFault* cf = ps5darwin::hostos::contained_fault();
    if (cf->armed && cf->covers(reinterpret_cast<uint64_t>(si->si_addr))) {
      cf->armed = false;  // disarm BEFORE the jump; arm() returns false at the resume
      siglongjmp(cf->buf, 1);
    }
  }

  // (b) a fault while the interpreter runs guest code: the live fast_uc is the
  // context; pc must point at the faulting instruction (retry), like the SEGV
  // the hardware would deliver on arm64. The interpreter keeps fast_uc.pc at
  // the faulting instruction during an access, so rewinding here is a no-op in
  // the common case.
  if (ps5darwin_isa_in_guest()) {
    void* live = ps5darwin_isa_live_uc();
    if (live) {
      arm_set_fault_address(live, reinterpret_cast<uint64_t>(si->si_addr));
      idroid_signal_dispatch(sig, si, live);
      // The interpreter continues from the (possibly rewritten) register file.
      return;
    }
  }

  // (c) host world: synthesize an arm64 context around RIP and dispatch. On
  // return, apply the only host-world mutation the kernel makes: uc->pc (the
  // fault-range recover redirect, dormant under the contained-fault design) —
  // write it to RIP.
  ArmUctx arm;
  memset(&arm, 0, sizeof arm);
  arm.mcontext.pc = host_rip(ctx);
  arm.mcontext.sp = host_rsp(ctx);
  arm.mcontext.regs[30] = 0;  // lr: host frames are logged, not walked, in host world
  arm.mcontext.fault_address = reinterpret_cast<uint64_t>(si ? si->si_addr : nullptr);
  memcpy(&arm.uc_sigmask, static_cast<char*>(ctx) + kHostUcontextSigmask, sizeof(sigset_t));
  idroid_signal_dispatch(sig, si, &arm);
  host_set_rip(ctx, arm.mcontext.pc);
}
