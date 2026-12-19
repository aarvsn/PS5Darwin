// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin hostos: the opaque bridge between the guest-world TUs (entry.cpp, isa/,
// which see the arm64-shaped ucontext and kernel headers) and the host-world TU
// (signal_entry_host.cpp, which must never see either). No ucontext types cross.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// True while this thread's interpreter is executing guest instructions (set by
// isa/isa.cpp around the run loop; cleared while a trap dispatch owns the thread).
int ps5darwin_isa_in_guest(void);

// The live guest register file of the running interpreter (ThreadHost::fast_uc),
// as an opaque block, or NULL when no interpreter is running on this thread.
void* ps5darwin_isa_live_uc(void);

#ifdef __cplusplus
}
#endif
