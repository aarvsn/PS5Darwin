// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin darwin: the runtime front end (see runtime.cpp).
#pragma once
#include <cstdint>

namespace ps5darwin::darwin {

struct InitStats {
  bool aks_key = false;      // AppleKeyStore master key beside the root
  bool reserved = false;     // guest window reserved ([4 GiB, 96 GiB) PROT_NONE)
};
extern bool g_initialized;
extern InitStats g_stats;

// Boots the kernel for one root directory. Returns null on success or the
// reason. scratch: the shm parent (defaults beside the root).
const char* init(const char* root, const char* scratch, uint32_t log_mask);

// Firmware-free path: a static arm64 MH_EXECUTE under the root, entered at its
// LC_UNIXTHREAD pc. Never returns to the caller while the guest runs; the
// guest's exit trap ends the process (host build) — by design, like ikernel's
// single-program mode.
int run_static(const char* guest_path, const char* const* argv, const char* const* envp);

// Firmware path: the kernel's own exec (shared cache + dyld + executable);
// requires a fwprep-prepared root. Never returns to the caller.
int run_image(const char* guest_path, const char* const* argv, const char* const* envp);

}  // namespace ps5darwin::darwin
