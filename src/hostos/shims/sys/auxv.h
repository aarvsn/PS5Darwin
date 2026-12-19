// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin hostos: <sys/auxv.h>. The native header first; on non-arm64 hosts
// the arm64 HWCAP names the kernel uses are defined alongside it (they arrive
// via glibc's <elf.h> only on arm64). See shims/asm/hwcap.h.
#pragma once
#include_next <sys/auxv.h>
#if !defined(__aarch64__) || !defined(__linux__)
#include <asm/hwcap.h>
#endif
