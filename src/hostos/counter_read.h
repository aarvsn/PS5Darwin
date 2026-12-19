// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin hostos: the guest-visible generic timer, for host-ISA builds.
//
// On arm64 hosts (iDroid's home) the kernel reads CNTFRQ/CNTVCT_EL0 directly
// (kernel/isa_compat.cpp, kernel/commpage.cpp, kernel/counter.cpp inline asm).
// Everywhere else those registers do not exist; this header gives the same
// pair from the monotonic clock: ticks = CLOCK_MONOTONIC_RAW nanoseconds,
// frequency = 1 GHz. The kernel's commpage calibration (commpage.h make_scale)
// maps host ticks to the guest's 24 MHz timebase, so any consistent host rate
// is correct; RAW is used to match iDroid's raw_ns() choice (commpage.cpp).
#pragma once

#include <stdint.h>
#include <time.h>

namespace ps5darwin::hostos {

inline uint64_t read_cntfrq() {
#if defined(__aarch64__)
  uint64_t f;
  __asm volatile("mrs %0, cntfrq_el0" : "=r"(f));
  return f;
#else
  return 1000000000ull;  // 1 tick per nanosecond of CLOCK_MONOTONIC_RAW
#endif
}

inline uint64_t read_cntvct() {
#if defined(__aarch64__)
  uint64_t v;
  __asm volatile("isb; mrs %0, cntvct_el0" : "=r"(v));
  return v;
#else
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * 1000000000ull + static_cast<uint64_t>(ts.tv_nsec);
#endif
}

}  // namespace ps5darwin::hostos
