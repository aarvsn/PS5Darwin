// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin hostos: <sys/ucontext.h>. The Darwin kernel (kernel/isa_compat.h)
// includes it on arm64 Linux; on every other host this shim provides the same
// arm64-shaped ucontext as hostos/shims/ucontext.h (identical types by design).
// hostos/signal_entry_host.cpp reaches the NATIVE host ucontext without any
// header (a hand-mirrored layout, documented there) — nothing in this build
// needs the host's own ucontext types.
#pragma once

#if defined(__aarch64__) && defined(__linux__)
#include_next <sys/ucontext.h>
#else
#include <ucontext.h>   // the shim (arm64 shape on non-arm64 hosts)
#endif
