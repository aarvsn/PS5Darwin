// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin hostos: <asm/sigcontext.h> for the Darwin kernel (kernel/signals.cpp,
// kernel/isa_compat.cpp include it on arm64 Linux). On arm64 hosts the native
// header is used. Elsewhere this shim provides exactly the pieces the kernel
// uses from it: the reserved-area record types (struct _aarch64_ctx,
// fpsimd_context, FPSIMD_MAGIC) that arm64 mcontext_t.__reserved carries.
// `struct sigcontext` itself is deliberately NOT defined: the kernel does not
// name it, and glibc's <signal.h> already defines an x86 one on these hosts.
#pragma once

#if defined(__aarch64__) && defined(__linux__)
#include_next <asm/sigcontext.h>
#else

#include <stdint.h>

struct _aarch64_ctx {
  uint32_t magic;
  uint32_t size;
};

#define FPSIMD_MAGIC 0x1

struct fpsimd_context {
  struct _aarch64_ctx head;   // +0
  uint32_t fpsr;              // +8
  uint32_t fpcr;              // +12
  uint64_t vregs[64];         // +16: q0..q31 as 64 x uint64 (arm64 __uint128_t[32])
};

#endif
