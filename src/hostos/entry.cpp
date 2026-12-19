// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin hostos: the entry-point seam between the Darwin kernel (iDroid, unchanged)
// and the isa interpreter, replacing kernel/entry.S on host-ISA builds.
//
// entry.S (arm64) does three things natively; this file does them for x86_64 hosts and
// the PS5: (1) enter guest code from the register images the kernel's exec/thread paths
// build, (2) receive host signals on the kernel's behalf, (3) fault-contained guest word
// store / compare-exchange used by the psynch handoff and memobj paths. The fast-svc
// userspace trampoline (rewritten `svc` sites) has no equivalent under the interpreter
// — no firmware rewrites are applied, so plain `svc #0x80` reaches the trap bridge
// directly; a branch to the trampoline entry is still recognized and answered.
//
// Register-file protocol (identical to entry.S): the live guest context is
// ThreadHost::fast_uc (ucontext, arm64 shape) + fast_q (q0..q31) + fast_fpsr/fpcr.
// kernel/signals.h statically asserts that layout; hostos/shims/ucontext.h reproduces
// it on every host.
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <ucontext.h>   // hostos shim: arm64 shape

#include "hostos_fault.hpp"
#include "isa/isa.h"

// kernel/signals.h pulls ThreadHost and the extern "C" contracts; it must see the
// same arm64 ucontext as entry.S did. fatal() is kernel/log.h.
#include "kernel/log.h"
#include "kernel/signals.h"

using idroid::fatal;

namespace ps5darwin::hostos {

extern "C" void idroid_fast_svc_entry();  // defined below (the trampoline stub)

namespace {
thread_local ContainedFault t_contained;
}  // namespace

ContainedFault* contained_fault() { return &t_contained; }

void* fast_svc_entry_address() {
  return reinterpret_cast<void*>(&idroid_fast_svc_entry);
}

}  // namespace ps5darwin::hostos

extern "C" {

// (1) Enter guest code. kernel/proc.cpp exec, kernel/threads.cpp thread spawn.
[[noreturn]] void idroid_enter_guest_regs(const uint64_t* regs) {
  ps5darwin::isa::enter_regs(regs);
}
[[noreturn]] void idroid_enter_guest_state(const uint64_t* state) {
  ps5darwin::isa::enter_state(state);
}

// (2) Host signal entry: SA_SIGINFO|SA_ONSTACK, installed by install_signal_handlers().
// The native-host -> arm64-shaped context conversion lives in signal_entry_host.cpp.
void idroid_signal_entry(int sig, siginfo_t* si, void* uc);

// (3) Fault-contained guest word ops (entry.S: idroid_guest_store32 / cas32): a fault
// on the guest word returns -1 / 0-mismatch semantics to the caller instead of dying.
// The arm64 build redirects the faulting pc to idroid_guest_word_recover inside the
// kernel's SEGV path; here the containment is done in the host signal entry via
// hostos::ContainedFault, so the [fault_lo, fault_hi) symbols stay an empty range and
// the kernel's redirect never triggers. `recover` itself is never entered.
#if defined(__x86_64__)

char idroid_guest_word_fault_lo[1];
char idroid_guest_word_fault_hi[1];   // == lo: empty range, by construction
__attribute__((unused)) char idroid_guest_word_recover[1];
static_assert(sizeof(idroid_guest_word_fault_lo) == 1, "symbols only");

// int idroid_guest_store32(void* addr, uint32_t value): 0 on success, -1 on fault.
int idroid_guest_store32(void* addr, uint32_t value) {
  auto* cf = ps5darwin::hostos::contained_fault();
  if (cf->arm(reinterpret_cast<uint64_t>(addr), reinterpret_cast<uint64_t>(addr) + 4)) {
    *static_cast<uint32_t*>(addr) = value;
    cf->disarm();
    return 0;
  }
  return -1;
}

// int idroid_guest_cas32(addr, expected, desired): 1 swapped, 0 mismatch (*expected
// updated to the seen value), -1 fault. Sequentially consistent, like the arm64 ldaxr/
// stlxr pair. A fault reading *expected is contained like the access itself.
int idroid_guest_cas32(uint32_t* addr, uint32_t* expected, uint32_t desired) {
  auto* cf = ps5darwin::hostos::contained_fault();
  // Read the expected word first, contained together with the exchange.
  if (cf->arm(reinterpret_cast<uint64_t>(addr), reinterpret_cast<uint64_t>(addr) + 4)) {
    uint32_t seen = 0;
    // *expected lives in kernel memory; reading it cannot fault in practice, but do it
    // inside the contained window anyway so a hostile guest buffer cannot kill us.
    seen = __atomic_load_n(expected, __ATOMIC_RELAXED);
    uint32_t want = seen;
    const bool ok = __atomic_compare_exchange_n(addr, &want, desired, false,
                                                __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    if (!ok) __atomic_store_n(expected, want, __ATOMIC_RELAXED);  // *expected = seen value
    cf->disarm();
    return ok ? 1 : 0;
  }
  return -1;
}

#elif defined(__aarch64__)
#error "arm64 hosts compile kernel/entry.S directly; this build path is not wired (see docs/porting.md)"
#else
#error "unsupported host ISA for the PS5Darwin guest execution layer"
#endif

// The fast-svc trampoline entry. Never branched to as host code under the interpreter
// (no fwprep rewrites are applied); the isa layer recognizes a branch whose target is
// this address and answers it as the trampoline protocol would. A direct host call is
// a bug: fatal, loudly.
void idroid_fast_svc_entry() {
  fatal("idroid_fast_svc_entry: host call under the interpreter build");
}

}  // extern "C"
