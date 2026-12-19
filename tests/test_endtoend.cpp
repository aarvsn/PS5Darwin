// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin tests: the end-to-end demo. The guest program (built by
// tools/gen_demo_guest.py into $(BUILD)/demo) runs under the full stack —
// kernel init, Mach-O mapping, interpreter, trap bridge into the Darwin
// kernel's syscall path — in a forked child with stdout on a pipe. The
// assertions reflect the CURRENT verified state; the open items are in
// docs/KNOWN-ISSUES.md (the guest banner is the stable, asserted part).
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "test_framework.h"
// CHECK comes from the framework

#ifndef PS5DARWIN_BIN
#define PS5DARWIN_BIN "build/ps5darwin-host"
#endif
#ifndef PS5DARWIN_DEMO
#define PS5DARWIN_DEMO "build/demo"
#endif

PS5DROID_TEST(endtoend_demo_banner) {
  const char* bin = getenv("PS5DARWIN_BIN");
  const char* demo = getenv("PS5DARWIN_DEMO");
  if (!bin) bin = PS5DARWIN_BIN;
  if (!demo) demo = PS5DARWIN_DEMO;
  int pfd[2];
  if (pipe(pfd) != 0) {
    CHECK_MSG(false, "pipe");
    return;
  }
  const pid_t pid = fork();
  if (pid == 0) {
    dup2(pfd[1], 1);
    dup2(pfd[1], 2);
    close(pfd[0]);
    close(pfd[1]);
    execl(bin, bin, "--demo", demo, (char*)nullptr);
    _exit(127);
  }
  close(pfd[1]);
  std::string out;
  char buf[4096];
  ssize_t n;
  while ((n = read(pfd[0], buf, sizeof buf)) > 0) out.append(buf, n);
  close(pfd[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  // The stable verified behavior: the guest banner reaches the host stdout
  // through the guest's write() -> kernel bsd layer -> host fd 1.
  CHECK_MSG(out.find("PS5Darwin: arm64 guest code is executing on the Darwin kernel.") !=
                  std::string::npos,
            "guest banner on stdout (write syscall through the kernel)");
  printf("  demo exit: %#x; stdout %zu bytes\n", status, out.size());
}
