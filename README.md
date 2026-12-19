# PS5Darwin

Run iOS user space on the PlayStation 5 by hosting the Darwin kernel as a payload.

PS5Darwin combines two open-source projects:

- **[iDroid](https://github.com/tiann/iDroid)** provides `ikernel`, a user-space XNU kernel replacement (about 69k lines of portable C++). It implements BSD syscalls, Mach IPC, IOKit, kevent, the pthread workqueue, code signing, and the Mach-O loader. Its ABI test suite produces the same results under ikernel as under real XNU.
- **[PS5Droid](https://github.com/ps5droid/PS5Droid)** is a PS5 payload framework. It supplies a platform layer over Orbis (FreeBSD lineage, x86_64) and a Linux ABI compatibility layer.

Neither project can run iOS code on a PS5 by itself. iDroid targets Linux/arm64: it executes guest code natively and intercepts syscalls with seccomp. The PS5 is x86_64 and offers neither seccomp nor `fork`. PS5Droid can host a Linux-style process model but has no Darwin kernel.

PS5Darwin fills the gap with an AArch64 interpreter (`isa/`). It executes guest arm64/arm64e code instruction by instruction on the PS5's x86_64 cores and routes each guest `svc #0x80` into the unmodified ikernel trap path (`idroid_fast_svc_dispatch` → `trap::dispatch`). The guest register file lives in the same `ThreadHost::fast_uc` block that iDroid's `entry.S` uses, so the kernel's suspend, sigreturn, and thread-state paths operate on live guest state exactly as they do on arm64.

## Status (v0.1.0)

| Area | Status |
|---|---|
| Merged build (iDroid kernel, PS5Droid platform/compat, interpreter) on x86_64 Linux host | Implemented and tested (9/9 tests) |
| End-to-end path: guest arm64 Mach-O → interpreter → `trap::dispatch` → BSD/Mach → host I/O | Implemented and tested on host. The demo guest's `write(1, …)` banner, `getpid()`, `mach_absolute_time`, and `mmap` with store/load all pass through the real kernel path |
| Interpreter instruction coverage | Integer data processing (immediate, register, conditional, 3-source), all integer load/store modes, exclusives (LL/SC), branches, system instructions, pointer authentication (treated as identity), and a tested FP/SIMD subset. Unsupported instructions raise SIGILL through the kernel's signal delivery; none are silently skipped. LSE atomics and N=0 logical immediates are not in v1 (see [docs/roadmap.md](docs/roadmap.md)) |
| iDroid kernel port to non-arm64 hosts | Ported and compiling via the `src/hostos` shim layer. Four clock/asm sites carry small overlay patches, each commented with its provenance |
| PS5 payload (`ps5darwin.elf`) | Implemented but untested on console. No toolchain or console was available, so the host build is the reference. Video output and gamepad use PS5Droid's backends; screens: Status, Probes, Matrix, Demo, About |
| Guest file access (`open`/`read`/`write` via `trap::at_path`) | Known issue: host fault in `trap::at_path` on this build. The demo exits before reaching it. See [docs/KNOWN-ISSUES.md](docs/KNOWN-ISSUES.md) |
| Booting real iOS firmware on console | Not started. Requires a firmware preparation pipeline, a JIT for usable interpreter speed, and a multi-task model. See [docs/roadmap.md](docs/roadmap.md) |

## Building and running (host)

```sh
make            # build host CLI and tests (g++; CMake not required)
make check      # run 9 tests: ISA semantics, end-to-end demo, Linux ABI matrix
make run-demo   # build and run the demo guest
```

```sh
./build/ps5darwin-host --version
./build/ps5darwin-host --demo build/demo
./build/ps5darwin-host --run-static ROOT PROG [args...]   # any static arm64 Mach-O
```

The demo guest (`tools/gen_demo_guest.py`, assembled with Keystone) is a static arm64 Mach-O that prints a `write` banner, calls `getpid`, measures a `mach_absolute_time` delta, verifies an `mmap` region with an exclusive store/load, and exits via trap.

## Building for PS5

Requires a jailbroken console, the [ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk) toolchain, and clang-18.

```sh
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
cmake -B build-ps5 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$PS5_PAYLOAD_SDK/toolchain/prospero.cmake
cmake --build build-ps5 --target ps5droid   # output: build-ps5/ps5darwin.elf
```

This build path has not been exercised in the development environment.

## Architecture

```
iOS user space (arm64 Mach-O)
      │  guest VA == host VA in [4 GiB, 96 GiB), reserved by the kernel's vm layer
      ▼
isa/        AArch64 interpreter (fetch/decode/execute; svc → trap bridge)
      │  register file = ThreadHost::fast_uc / fast_q (entry.S blocks)
      ▼
ikernel     iDroid kernel, largely unchanged: trap::dispatch → bsd/mach/ipc/iokit/kevent/vm
      │  host calls via src/hostos (arm64 ucontext shape, Linux syscall-number
      │  view, clock backend; 4 small kernel overlay patches)
      ▼
PS5Droid    platform + compat layers (Linux ABI: futex registry, guest fd table,
      │     sockets); direct FreeBSD syscalls on Orbis where available
      ▼
PS5 Orbis kernel (FreeBSD lineage, x86_64)
```

Further reading:

- [docs/architecture.md](docs/architecture.md): layering, the trap bridge, the port seam
- [docs/porting.md](docs/porting.md): every hostos shim and overlay patch
- [docs/roadmap.md](docs/roadmap.md): staged plan to a console boot
- [docs/KNOWN-ISSUES.md](docs/KNOWN-ISSUES.md): open issues

## License and credits

PS5Darwin is a combined work licensed under **GPL-3.0-or-later** ([LICENSE](LICENSE)).

- **iDroid** ([tiann/iDroid](https://github.com/tiann/iDroid)), GPL-3.0-or-later. The kernel in `src/kernel/` is the iDroid authors' work.
- **PS5Droid** ([aarvsn/PS5Droid](https://github.com/aarvsn/PS5Droid)), MIT. The platform and compat layers in `src/platform/` and `src/compat/` are unmodified, and those files remain MIT-licensed. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- **New code** in `src/isa`, `src/hostos`, `src/darwin`, `src/app`, `tools`, and `tests` is GPL-3.0-or-later, with SPDX headers in every file.

## Disclaimer

PS5Darwin is an independent research project. It is not affiliated with or endorsed by Apple, Sony, Google, or the upstream projects. It contains no Apple software and no proprietary Sony SDKs. See [TRADEMARKS.md](TRADEMARKS.md).