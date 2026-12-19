// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin app: the host CLI. Mirrors the PS5Droid host binary's shape
// (banner, probes, matrix) and adds the guest execution entry points:
//
//   ps5darwin-host                        banner + platform report
//   ps5darwin-host --run-static ROOT PROG [args...]   run a static arm64 Mach-O
//   ps5darwin-host --run-image ROOT PROG [args...]    run via dyld (needs fwprep root)
//   ps5darwin-host --demo [DIR]           run the built-in demo (build/demo)
//   ps5darwin-host --matrix               the Linux ABI matrix (PS5Droid compat)
//   ps5darwin-host --probes               platform capability probes
//   ps5darwin-host --version
//
// Exit status: the guest's exit trap ends this process (single-program model,
// as ikernel's CLI) — 0 for a clean demo run.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "compat/linux_abi.h"
#include "compat/memory_compat.h"
#include "compat/syscall_dispatch.h"
#include "platform/platform.h"

#include "darwin/runtime.h"

namespace {
int version() {
  printf("PS5Darwin %s — iOS on PlayStation 5\n", PS5DARWIN_VERSION);
  printf("kernel: iDroid ikernel (user-space XNU) + PS5Droid platform\n");
  printf("guest execution: AArch64 interpreter (x86_64 hosts)\n");
  return 0;
}

int probes() {
  using ps5droid::platform::log;
  printf("page size: %zu\n", ps5droid::platform::page_size());
  printf("backend: %s\n", ps5droid::platform::backend_name());
  printf("futex wait/wake: %s\n",
         ps5droid::platform::Futex().wait(nullptr, 0) == 1 ? "registry ok" : "?");
  return 0;
}

int matrix() {
  ps5droid::compat::CompatMemory mem;
  ps5droid::compat::SyscallDispatch dispatch(&mem);
  const auto entries = dispatch.matrix();
  using S = ps5droid::linux_abi::Support;
  int emulated = 0, partial = 0, unsupported = 0;
  for (const auto& e : entries) {
    if (e.support == S::kEmulated) ++emulated;
    else if (e.support == S::kPartial) ++partial;
    else ++unsupported;
  }
  printf("Linux ABI matrix (PS5Droid compat layer): %zu entries, %d emulated / %d partial / %d unsupported\n",
         entries.size(), emulated, partial, unsupported);
  return 0;
}

int run(int mode, const char* root, const char* prog, int argc, char** argv, int first) {
  const char* gargv[64];
  int n = 0;
  gargv[n++] = prog;
  for (int i = first; i < argc && n < 63; ++i) gargv[n++] = argv[i];
  gargv[n] = nullptr;
  const char* envp[] = {"PATH=/usr/bin:/bin:/usr/sbin:/sbin", "HOME=/var/root", "TMPDIR=/tmp/", nullptr};
  uint32_t log_mask = 0;
  if (const char* lm = getenv("PS5DARWIN_LOG")) {
    for (const char* p = lm; *p; ++p) {
      if (*p == 't') log_mask |= 1u << 0;   // trap: every call with args and result
      else if (*p == 'm') log_mask |= 1u << 1;   // missing
      else if (*p == 'l') log_mask |= 1u << 2;   // load
      else if (*p == 'v') log_mask |= 1u << 3;   // vm
      else if (*p == 'p') log_mask |= 1u << 4;   // path
      else if (*p == 'e') log_mask |= 1u << 5;   // enter
    }
  }
  const char* why = ps5darwin::darwin::init(root, nullptr, log_mask);
  if (why) {
    fprintf(stderr, "ps5darwin: init failed: %s\n", why);
    return 2;
  }
  if (mode == 0) return ps5darwin::darwin::run_static(prog, gargv, envp);
  return ps5darwin::darwin::run_image(prog, gargv, envp);
}
}  // namespace

int main(int argc, char** argv) {
  if (argc > 1 && !strcmp(argv[1], "--version")) return version();
  if (argc > 1 && !strcmp(argv[1], "--probes")) return probes();
  if (argc > 1 && !strcmp(argv[1], "--matrix")) return matrix();
  if (argc > 1 && !strcmp(argv[1], "--demo")) {
    const char* dir = argc > 2 ? argv[2] : "build/demo";
    std::string root = std::string(dir) + "/root";
    std::string prog = "prog";  // guest paths are root-relative (kernel/path.cpp)
    return run(0, root.c_str(), prog.c_str(), argc, argv, 2);
  }
  if (argc > 3 && !strcmp(argv[1], "--run-static"))
    return run(0, argv[2], argv[3], argc, argv, 4);
  if (argc > 3 && !strcmp(argv[1], "--run-image"))
    return run(1, argv[2], argv[3], argc, argv, 4);
  version();
  printf("\nusage: %s [--demo [DIR]] [--run-static ROOT PROG [args...]]\n"
         "          [--run-image ROOT PROG [args...]] [--matrix] [--probes] [--version]\n",
         argv[0]);
  return 2;
}
