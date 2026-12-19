// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin hostos: the arm64-shaped ucontext the Darwin kernel (from iDroid) programs
// against, reproduced for host-ISA builds (x86_64 hosts, and the PS5's x86_64 Orbis).
//
// The kernel (kernel/signals.h) statically asserts this layout, matching Linux arm64:
//   offsetof(ucontext_t, uc_mcontext) == 176
//   offsetof(mcontext_t, regs) == 8   (x0..x30)
//   offsetof(mcontext_t, sp) == 256
//   offsetof(mcontext_t, pc) == 264
//   offsetof(mcontext_t, pstate) == 272
// mcontext_t is Linux arm64 `struct sigcontext` (fault_address, regs[31], sp, pc,
// pstate, __reserved[4096]); the __reserved area carries the FPSIMD record the kernel's
// find_fpsimd() walks. On native arm64 Linux hosts the system <ucontext.h> already has
// this shape; this shim is compiled first on the include path so every build gets the
// same ABI, independent of the host ISA.
#pragma once

#include <signal.h>   // stack_t, sigset_t (glibc/FreeBSD: 128-byte sigset)

#ifdef __aarch64__
// Native arm64: the system header already matches. Use it for the real definitions.
#include_next <ucontext.h>
#else

#include <stdint.h>

typedef struct {
  uint64_t fault_address;               // +0
  uint64_t regs[31];                    // +8: x0..x30
  uint64_t sp;                          // +256
  uint64_t pc;                          // +264
  uint64_t pstate;                      // +272: NZCV in bits 28..31
  uint8_t __reserved[4096] __attribute__((__aligned__(16)));
} mcontext_t;

typedef struct ucontext_t {
  uint64_t uc_flags;                    // +0
  struct ucontext_t* uc_link;           // +8
  stack_t uc_stack;                     // +16 (24 bytes on LP64)
  sigset_t uc_sigmask;                  // +40 (128 bytes)
  mcontext_t uc_mcontext;               // +176 (alignas(16) lands here naturally)
} ucontext_t;

#endif  // __aarch64__
