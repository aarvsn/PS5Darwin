// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin darwin: the runtime front end. Boots the Darwin kernel (iDroid's
// ikernel, unchanged) for one guest program at a time — the "single program
// beside a running guest" mode the ikernel CLI already has (its tests use it)
// — with two entry paths:
//
//   * run_image()  — the kernel's own exec (proc::exec_image): maps the shared
//     cache + dyld + the executable, exactly as on iOS. Requires a firmware
//     root prepared by the fwprep pipeline (iDroid's; not bundled — see
//     docs/roadmap.md).
//   * run_static() — the firmware-free path: loader::map_executable on a plain
//     arm64 MH_EXECUTE (no dyld), loader::build_stack for the KernelArgs stack,
//     then the interpreter enters at the image's LC_UNIXTHREAD entry. This is
//     the path the PS5Darwin demo and tests use.
//
// The init sequence mirrors kernel/main.cpp (iDroid) minus the pieces that
// assume the Android app: panel/audio/battery/torch/wifi links stay unconnected
// (the panel provider is src/panel), and no seccomp filter is installed — under
// the interpreter there is no native guest code to trap.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <errno.h>
#include <fcntl.h>

#include "runtime.h"

#include "../kernel/aks.h"
#include "../kernel/battery.h"
#include "../kernel/cpu_topo.h"
#include "../kernel/darwin.h"
#include "../kernel/device_id.h"
#include "../kernel/fileport.h"
#include "../kernel/hostlink.h"
#include "../kernel/identity.h"
#include "../kernel/iokit.h"
#include "../kernel/iosurface.h"
#include "../kernel/ipc.h"
#include "../kernel/loader.h"
#include "../kernel/log.h"
#include "../kernel/memobj.h"
#include "../kernel/mig.h"
#include "../kernel/path.h"
#include "../kernel/proc.h"
#include "../kernel/sandbox.h"
#include "../kernel/sensors.h"
#include "../kernel/shm.h"
#include "../kernel/signals.h"
#include "../kernel/torch.h"
#include "../kernel/threads.h"
#include "../kernel/trap.h"
#include "../kernel/vm.h"
#include "../kernel/wifi.h"

using namespace idroid;

// Defined in the ikernel CLI (kernel/main.cpp) upstream; the runtime front end
// owns it here (kernel/proc.cpp and kernel/bsd.cpp record the running image in it).
namespace idroid {
char g_exe_path[1024];
}

// hostos/entry.cpp: the interpreter entry (kernel/entry.S equivalent).
extern "C" [[noreturn]] void idroid_enter_guest_regs(const uint64_t*);

namespace ps5darwin::darwin {

bool g_initialized = false;
InitStats g_stats{};

const char* init(const char* root, const char* scratch, uint32_t log_mask) {
  log_init();
  g_log_mask |= log_mask;
  if (!root) return "no root";
  path::set_root(root);
  if (scratch) path::set_shm_parent(scratch);
  if (aks::init_master_key(path::root(), scratch) == 0) g_stats.aks_key = true;
  device_id::init();
  cpu_topo::init();
  shm::init();
  sandbox::init();
  trap::init_status_lock();
  hostlink::init_brightness();
  trap::init_ino_cache();
  trap::init_boot_session_uuid();
  iokit::init_panel_power();
  battery::init();
  sensors::init();
  wifi::init();
  torch::init();
  iokit::init();
  ipc::init(100);           // ordinary pid: the demo is not launchd
  proc::init_first(100);
  fileport::init();
  memobj::init();
  iosurface::init();
  iokit::init_input();
  vm::reserve_all();
  install_signal_handlers();  // no seccomp: nothing traps (the interpreter dispatches)
  g_initialized = true;
  return nullptr;
}

// One guest program at a time: the single-task model. A second call while the
// first is inside the interpreter is a programming error (the interpreter never
// returns while guest code runs).
static int g_running = 0;

static void enter_static(const loader::Image& exe, uint64_t sp, uint64_t mh) {
  (void)mh;
  // Replicate the per-thread bookkeeping of exec_image_impl (kernel/proc.cpp
  // :1313-1330) for the main thread: a thread port, TSD 0, no call in flight.
  ThreadHost* th = current_thread();
  if (!th) th = thread_prepare();
  if (th->thread_port && ipc::kobject_of(th->thread_port) == mig::Kobj::kThread) {
    ipc::kobject_destroy(th->thread_port);
    ipc::port_deallocate(th->thread_port);
  }
  th->tsd = 0;
  th->in_call = nullptr;
  th->call_state = 0;
  th->suspend_count = 0;
  th->stopped = 0;
  guest_signals_on_exec(th);
  threads::GuestRegs r{};
  r.pc = exe.entry;
  r.sp = sp;
  r.x18 = 0;
  idroid_enter_guest_regs(&r.x[0]);  // never returns while the guest program runs
}

int run_static(const char* guest_path, const char* const* argv, const char* const* envp) {
  if (!g_initialized) return -1;
  if (g_running) return -1;
  g_running = 1;
  char resolved[path::kMax];
  if (path::resolve(guest_path, true, resolved) != 0) {
    logf("ps5darwin: cannot resolve guest program %s", guest_path);
    return -1;
  }
  // map_executable resolves the GUEST path under the root itself (the host
  // path from our 3-arg resolve above is only for diagnostics).
  loader::Image exe;
  if (int e = loader::map_executable(guest_path, &exe)) {
    logf("ps5darwin: cannot map %s: errno %d", resolved, e);
    return -1;
  }
  int argc = 0;
  while (argv && argv[argc]) ++argc;
  int nenv = 0;
  while (envp && envp[nenv]) ++nenv;
  uint64_t lo = 0, hi = 0;
  ThreadHost* th = current_thread();
  if (!th) th = thread_prepare();
  const uint64_t sp = loader::build_stack(exe, guest_path, argc, argv, envp, &lo, &hi,
                                          th->thread_port);
  logf("ps5darwin: static exec %s: entry %#llx sp %#llx", resolved,
       (unsigned long long)exe.entry, (unsigned long long)sp);
  enter_static(exe, sp, exe.mh);
  return 0;  // unreachable in practice (the interpreter ends via the exit trap)
}

int run_image(const char* guest_path, const char* const* argv, const char* const* envp) {
  // The kernel's own exec: shared cache + dyld + the executable (needs a
  // fwprep-prepared root with /usr/lib/dyld). proc::exec_image enters via
  // idroid_enter_guest_regs (hostos/entry.cpp: the interpreter).
  if (!g_initialized) return -1;
  if (g_running) return -1;
  g_running = 1;
  proc::exec_image(guest_path, guest_path, argv, envp);
  return 0;
}

}  // namespace ps5darwin::darwin
