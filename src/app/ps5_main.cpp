// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin app: the PS5 payload entry point, following PS5Droid's proven
// ps5_main.cpp flow (splash off; video-out + pad init with a PS5 notification
// on failure; launcher loop with edge-detected pad navigation; vsync-locked
// present) with PS5Darwin's screens: Status, Probes, Linux ABI, Run Demo,
// About. This TU is compiled only by the PS5 cross-build (CMake PROSPERO
// guard; the host build excludes it). It has NOT been executed on a console —
// see docs/KNOWN-ISSUES.md.
//
// The demo path is the same one the host build runs and asserts on: kernel
// init, static Mach-O mapping, interpreter, trap bridge into the Darwin
// kernel's syscall layer. The guest's fd 1 is the payload's stdout (visible
// on the ELF-loader console); the screen shows the run summary.
#include <cstring>
#include <memory>

#include "compat/linux_abi.h"
#include "compat/memory_compat.h"
#include "compat/syscall_dispatch.h"
#include "darwin/runtime.h"
#include "platform/display.h"
#include "platform/platform.h"

// PS5Droid's firmware declarations (unchanged): extern "C" at global scope.
#include "platform/ps5/sce_decls.h"

using ps5droid::platform::DisplayBackend;
using ps5droid::platform::Framebuffer;
using ps5droid::platform::InputBackend;
using ps5droid::platform::PadState;
using ps5droid::platform::Rgba;

namespace {

// A 3x5 font (PS5Droid's bitmap UI framework is not linked here; a compact
// renderer keeps the payload self-contained — see docs/roadmap.md).
struct Font {
  static constexpr const char* kChars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .:-/()<>";
  static constexpr uint8_t kCols[43][3] = {
      {7, 5, 5}, {6, 5, 5}, {7, 4, 7}, {5, 5, 7}, {7, 6, 7}, {7, 6, 4},
      {7, 6, 5}, {5, 5, 7}, {7, 2, 7}, {7, 1, 7}, {5, 7, 5}, {4, 4, 7},
      {7, 5, 7}, {7, 5, 7}, {6, 5, 6}, {7, 6, 4}, {7, 6, 7}, {7, 6, 5},
      {2, 2, 2}, {4, 4, 4}, {5, 5, 7}, {5, 5, 6}, {6, 5, 6}, {0, 7, 0},
      {0, 2, 0}, {1, 2, 4}, {0, 0, 0}, {7, 4, 0}, {4, 4, 4}, {4, 0, 0},
      {0, 2, 0}, {1, 1, 1}, {0, 1, 0}, {5, 5, 4}, {5, 5, 5}, {5, 2, 5},
      {5, 2, 2}, {2, 5, 2}, {1, 2, 4}, {5, 5, 7}, {0, 0, 0}, {5, 5, 7},
      {5, 5, 7},
  };
  static void text(Framebuffer* fb, int x, int y, const char* s, Rgba c) {
    int cx = x;
    for (; *s; ++s) {
      if (*s == '\n') { y += 12; cx = x; continue; }
      if (*s == ' ') { cx += 6; continue; }
      const char* g = nullptr;
      int idx = 0;
      for (const char* p = kChars; *p; ++p, ++idx)
        if (*p == *s || *p - 32 == *s) { g = p; break; }   // lower case folds up
      if (*s >= 'a' && *s <= 'z') { idx = *s - 'a'; g = kChars + idx; }
      if (!g) { cx += 6; continue; }
      const uint8_t* col = kCols[idx];
      for (int c0 = 0; c0 < 3; ++c0)
        for (int r = 0; r < 3; ++r)
          if (col[c0] & (4 >> r)) fb->set_pixel(cx + c0, y + r, c);
      cx += 6;
    }
  }
};

enum class Screen { kMenu, kStatus, kProbes, kMatrix, kDemo, kAbout };
const char* const kMenu[] = {"STATUS", "PROBES", "LINUX ABI", "RUN DEMO", "ABOUT", "EXIT"};
constexpr int kMenuN = 6;

struct DemoSummary {
  char lines[8][72];
  int n = 0;
  void add(const char* s) { if (n < 8) snprintf(lines[n++], 72, "%s", s); }
};

void run_demo(DemoSummary* out) {
  out->add("BOOT KERNEL + GUEST");
  const char* why = ps5darwin::darwin::init("/data/ps5darwin/root", nullptr, 0);
  if (why) {
    out->add("INIT FAILED");
    return;
  }
  out->add("GUEST RUNNING. OUTPUT ON STDOUT");
  const char* argv[] = {"prog", nullptr};
  const char* envp[] = {"PATH=/usr/bin:/bin", "HOME=/var/root", nullptr};
  ps5darwin::darwin::run_static("prog", argv, envp);
  out->add("GUEST EXITED");
}

void run_launcher(DisplayBackend* display, InputBackend* input) {
  Framebuffer* fb = display->front_buffer();
  int sel = 0;
  Screen screen = Screen::kMenu;
  bool demo_ran = false;
  DemoSummary demo;
  ps5droid::compat::CompatMemory mem;
  ps5droid::compat::SyscallDispatch dispatch(&mem);
  PadState prev{};

  bool up = true;
  while (up) {
    PadState pad{};
    if (!input->poll(&pad)) continue;
    const bool pressed = pad.cross && !prev.cross;
    const bool back = pad.circle && !prev.circle;
    if (screen == Screen::kMenu) {
      if (pad.up && !prev.up) sel = (sel + kMenuN - 1) % kMenuN;
      if (pad.down && !prev.down) sel = (sel + 1) % kMenuN;
      if (pressed) {
        if (sel == kMenuN - 1) up = false;                       // EXIT
        else if (sel == 3) { screen = Screen::kDemo; demo_ran = false; }
        else screen = static_cast<Screen>(sel);
      }
    } else if (back || (pad.options && !prev.options)) {
      screen = Screen::kMenu;
    }
    prev = pad;

    fb->clear(Rgba{8, 10, 24, 255});
    Font::text(fb, 48, 40, "PS5DARWIN", Rgba{255, 255, 255, 255});
    Font::text(fb, 48, 60, "IOS ON PLAYSTATION 5", Rgba{140, 150, 170, 255});
    switch (screen) {
      case Screen::kMenu:
        for (int i = 0; i < kMenuN; ++i)
          Font::text(fb, 72, 110 + i * 26, kMenu[i],
                     i == sel ? Rgba{80, 220, 120, 255} : Rgba{160, 170, 190, 255});
        Font::text(fb, 48, 1020, "DPAD NAVIGATE CROSS SELECT CIRCLE BACK", Rgba{120, 130, 150, 255});
        break;
      case Screen::kStatus:
        Font::text(fb, 72, 110, "KERNEL IDROID IKERNEL / USER SPACE XNU", Rgba{220, 220, 220, 255});
        Font::text(fb, 72, 136, "SUBSTRATE PS5DROID PLATFORM + LINUX ABI", Rgba{220, 220, 220, 255});
        Font::text(fb, 72, 162, "GUEST EXEC AARCH64 INTERPRETER ON X86 64", Rgba{220, 220, 220, 255});
        Font::text(fb, 72, 188, "HOST BUILD VERIFIED. CONSOLE NOT TESTED", Rgba{230, 160, 80, 255});
        Font::text(fb, 72, 214, "SEE DOCS/KNOWN-ISSUES.MD", Rgba{160, 170, 190, 255});
        break;
      case Screen::kProbes: {
        char l[72];
        snprintf(l, sizeof l, "PAGE SIZE %zu", ps5droid::platform::page_size());
        Font::text(fb, 72, 110, l, Rgba{220, 220, 220, 255});
        snprintf(l, sizeof l, "BACKEND %s", ps5droid::platform::backend_name());
        Font::text(fb, 72, 136, l, Rgba{220, 220, 220, 255});
        Font::text(fb, 72, 162, "GUEST WINDOW 4GB TO 96GB RESERVED", Rgba{220, 220, 220, 255});
        break;
      }
      case Screen::kMatrix: {
        const auto m = dispatch.matrix();
        int emu = 0, part = 0, uns = 0;
        for (const auto& e : m) {
          if (e.support == ps5droid::compat::linux_abi::Support::kEmulated) ++emu;
          else if (e.support == ps5droid::compat::linux_abi::Support::kPartial) ++part;
          else ++uns;
        }
        char l1[72], l2[72];
        snprintf(l1, sizeof l1, "ENTRIES %zu", m.size());
        snprintf(l2, sizeof l2, "EMULATED %d PARTIAL %d UNSUPPORTED %d", emu, part, uns);
        Font::text(fb, 72, 110, l1, Rgba{220, 220, 220, 255});
        Font::text(fb, 72, 136, l2, Rgba{220, 220, 220, 255});
        break;
      }
      case Screen::kDemo:
        if (!demo_ran) { run_demo(&demo); demo_ran = true; }
        for (int i = 0; i < demo.n; ++i)
          Font::text(fb, 72, 110 + i * 26, demo.lines[i], Rgba{80, 220, 120, 255});
        break;
      case Screen::kAbout:
        Font::text(fb, 72, 110, "PS5DARWIN 0.1.0", Rgba{220, 220, 220, 255});
        Font::text(fb, 72, 136, "KERNEL IDROID GPL3 PLATFORM PS5DROID MIT", Rgba{220, 220, 220, 255});
        Font::text(fb, 72, 162, "THIS BUILD NOT TESTED ON CONSOLE", Rgba{230, 160, 80, 255});
        break;
    }
    display->present();
    ps5droid::platform::sleep_ns(1000000);   // 1 ms; flips are vsync-locked
  }
}

}  // namespace

int main() {
  sceSystemServiceHideSplashScreen();

  std::unique_ptr<DisplayBackend> display(ps5droid::platform::create_ps5_display());
  std::unique_ptr<InputBackend> input(ps5droid::platform::create_ps5_input());

  uint32_t w = 0, h = 0;
  if (!display->init(&w, &h)) {
    ps5droid::ps5::SceNotificationRequest req;
    memset(&req, 0, sizeof req);
    strncpy(req.message, "PS5Darwin: video-out init failed", sizeof req.message - 1);
    sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
    return 1;
  }
  if (!input->init()) {
    ps5droid::ps5::SceNotificationRequest req;
    memset(&req, 0, sizeof req);
    strncpy(req.message, "PS5Darwin: pad init failed", sizeof req.message - 1);
    sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
    display->shutdown();
    return 2;
  }
  run_launcher(display.get(), input.get());
  display->shutdown();
  return 0;
}
