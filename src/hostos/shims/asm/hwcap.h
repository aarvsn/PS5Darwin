// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin hostos: the arm64 HWCAP/HWCAP2 names the Darwin kernel uses
// (kernel/isa_compat.cpp feature probes, kernel/commpage.cpp timebase setup,
// kernel/bsd_sysctl.cpp hw.optional.arm.* answers).
//
// On arm64 Linux glibc's <elf.h> defines them (pulled by <sys/auxv.h>); there
// the native definitions win via include_next of this shim's counterpart in
// <asm/hwcap.h>. On every other host (x86_64 glibc, the PS5's Orbis) this file
// defines them at bits 32..63 of the auxv words — out of reach of any real
// AT_HWCAP/AT_HWCAP2 a non-arm64 kernel reports (x86 uses the low 32 bits;
// Orbis reports none for these) — so isa_compat::init() classifies the host as
// lacking every one of them and engages its software emulations. That is the
// correct posture under the interpreter, where unknown instructions are bridged
// to the kernel (SIGILL) and answered there.
#pragma once

#if defined(__aarch64__) && defined(__linux__)
#include_next <asm/hwcap.h>
#else

#include <stdint.h>

// Bits 32..63 (unused on non-arm64 auxv words).
#define HWCAP_FP (1ull << 32)
#define HWCAP_ASIMD (1ull << 33)
#define HWCAP_AES (1ull << 34)
#define HWCAP_PMULL (1ull << 35)
#define HWCAP_SHA1 (1ull << 36)
#define HWCAP_SHA2 (1ull << 37)
#define HWCAP_CRC32 (1ull << 38)
#define HWCAP_ATOMICS (1ull << 39)
#define HWCAP_FPHP (1ull << 40)
#define HWCAP_ASIMDHP (1ull << 41)
#define HWCAP_CPUID (1ull << 42)
#define HWCAP_ASIMDRDM (1ull << 43)
#define HWCAP_JSCVT (1ull << 44)
#define HWCAP_FCMA (1ull << 45)
#define HWCAP_LRCPC (1ull << 46)
#define HWCAP_DCPOP (1ull << 47)
#define HWCAP_ASIMDDP (1ull << 48)
#define HWCAP_SHA3 (1ull << 49)
#define HWCAP_SM3 (1ull << 50)
#define HWCAP_SM4 (1ull << 51)
#define HWCAP_ASIMDFHM (1ull << 52)
#define HWCAP_DIT (1ull << 53)
#define HWCAP_USCAT (1ull << 54)
#define HWCAP_ILRCPC (1ull << 55)
#define HWCAP_FLAGM (1ull << 56)
#define HWCAP_SSBS (1ull << 57)
#define HWCAP_SB (1ull << 58)
#define HWCAP_PACA (1ull << 59)
#define HWCAP_PACG (1ull << 60)
#define HWCAP_SHA512 (1ull << 61)
#define HWCAP_MTE (1ull << 62)

#define HWCAP2_DCPODP (1ull << 32)
#define HWCAP2_FLAGM2 (1ull << 33)
#define HWCAP2_FRINT (1ull << 34)
#define HWCAP2_SVE_I8MM (1ull << 35)
#define HWCAP2_I8MM (1ull << 36)
#define HWCAP2_BTI (1ull << 37)
#define HWCAP2_BF16 (1ull << 38)

#endif
