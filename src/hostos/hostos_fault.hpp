// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin hostos: fault containment plumbing shared by entry.cpp (guest world,
// arm64-shaped ucontext) and signal_entry_host.cpp (native host world). Small and
// header-only so neither TU has to see the other's ucontext type.
//
// Usage pattern (see entry.cpp):
//   ContainedFault* cf = contained_fault();
//   if (cf->arm(lo, hi)) {            // returns true from the direct pass
//     ...access guest memory...       // a fault in [lo, hi) lands in cf's jump buf
//     cf->disarm();
//     return result;
//   }
//   return fallback;                  // fault taken inside the range
#pragma once

#include <setjmp.h>
#include <stdint.h>

namespace ps5darwin::hostos {

struct ContainedFault {
  sigjmp_buf buf;
  uint64_t lo = 0, hi = 0;
  bool armed = false;

  // Registers the jump point and range; returns true on the direct pass, false if
  // re-entered by the signal entry after a contained fault (armed already cleared).
  bool arm(uint64_t lo_, uint64_t hi_) {
    if (sigsetjmp(buf, 1) != 0) {
      armed = false;  // the signal entry cleared the range before longjmp
      return false;
    }
    lo = lo_;
    hi = hi_;
    armed = true;
    return true;
  }
  void disarm() { armed = false; }
  // True when a host fault at `addr` belongs to this contained access.
  bool covers(uint64_t addr) const { return armed && addr >= lo && addr < hi; }
};

// This thread's slot (defined in entry.cpp; TLS).
ContainedFault* contained_fault();

}  // namespace ps5darwin::hostos
