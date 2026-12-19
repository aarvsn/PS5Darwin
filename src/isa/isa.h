// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin isa: the AArch64 guest execution layer.
//
// iDroid runs iOS code natively on arm64 Android hosts (entry.S enters guest code and
// seccomp/SIGSYS or a userspace trampoline brings every `svc #0x80` back to the kernel).
// The PS5 (and any x86_64 host) cannot do that: iOS firmware and apps are arm64 (arm64e),
// the PS5's CPU is x86_64. This layer executes guest arm64 code instruction by
// instruction, on the host CPU, and synthesizes the trap context the Darwin kernel
// (idroid::trap::dispatch, unchanged from iDroid) answers:
//
//   guest `svc #0x80`  ->  registers saved in the thread's ThreadHost::fast_uc (the same
//                          block entry.S's trampoline uses)  ->  idroid_fast_svc_dispatch()
//                          -> trap::dispatch() -> results written back -> execution resumes.
//
// The guest register file lives in ThreadHost::fast_uc / fast_q, so the kernel's suspend,
// thread_get_state and signal-delivery paths see live guest state exactly as they do on
// native arm64. Guest memory keeps the iDroid model: guest VA == host VA inside the
// reserved [0x100000000, 0x1800000000) window, so interpreter memory accesses and the
// kernel's copyin/copyout reach the same bytes.
//
// Instruction coverage in this release: data-processing (immediate/register/conditional),
// multiplication/division, bitfield ops, all integer load/store addressing modes, pairs,
// exclusives (LL/SC), LSE atomics, acquire/release ops, branches and system (MRS/MSR for
// the thread and counter registers), barriers (as ordering no-ops in a sequential task),
// pointer-auth executed as identity (the same "keys off" model iDroid runs arm64e with),
// and a working scalar/vector FP & SIMD subset (moves, arithmetic, compares, conversions,
// vector load/store). Anything else raises SIGILL to the guest through the kernel's own
// delivery path (isa_compat first, then the guest handler) — never silently skipped.
#pragma once

#include <cstddef>
#include <cstdint>

namespace idroid { struct ThreadHost; }

namespace ps5darwin::isa {

// Set by the interpreter while guest code runs; read by hostos' signal entry to
// convert host faults into guest faults. One per host thread.
struct FaultSite {
  idroid::ThreadHost* th = nullptr;      // the thread whose fast_uc is the live register file
  bool in_guest_code = false;    // the interpreter is executing guest instructions
  uint64_t mem_lo = 0, mem_hi = 0;  // guest range of the memory op in flight (0: none)
};
FaultSite* fault_site();  // this thread's site

// The register file lives in ThreadHost::fast_uc/fast_q (kernel/signals.h) — the
// same blocks entry.S uses on arm64; the kernel's suspend, sigreturn and
// thread_get_state paths therefore see live guest state under the interpreter.

// Enters guest code (the idroid_enter_guest_* replacements for host-ISA builds).
// regs: x0..x7, sp, pc, x18 (kernel/threads.h GuestRegs order).
[[noreturn]] void enter_regs(const uint64_t* regs);
// state: arm_thread_state64 words (x0..x28, fp, lr, sp, pc, cpsr) —
// kernel/threads.h GuestState order.
[[noreturn]] void enter_state(const uint64_t* state);

// Internals shared with hostos/entry.cpp.
void run(idroid::ThreadHost* th);                  // the interpreter loop (stop_pc 0: never returns)

// Test hooks (tests/test_isa.cpp): prepare a thread's state, then run the
// loop until a chosen pc. The register file is ThreadHost::fast_uc throughout.
idroid::ThreadHost* test_setup();
void test_loop(uint64_t stop_pc);
void raise_guest_fault(int host_sig, uint64_t fault_address, uint64_t code_word);  // SIGILL/SIGSEGV bridge
uint64_t exclusive_monitor_clear_for_store(uint64_t addr);  // STXR bookkeeping hook

}  // namespace ps5darwin::isa
