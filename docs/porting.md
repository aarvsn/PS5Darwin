# The port seam: hostos

Everything non-portable about running iDroid's kernel on an x86_64 host (or
the PS5) is concentrated in `src/hostos`. The kernel sources stay as close to
upstream as possible; when they could not be touched from outside, small
overlay patches carry provenance comments.

## Include-path shims (`src/hostos/shims/`, first on every include path)

| Shim | What it does |
|---|---|
| `ucontext.h` | The arm64-shaped ucontext (mcontext with regs[31]/sp/pc/pstate at the offsets kernel/signals.h statically asserts). On arm64 Linux it include_nexts the native header. |
| `sys/ucontext.h` | Routes to the shim (kernel/isa_compat.h includes it); hostos/signal_entry_host.cpp reaches the native host ucontext through a hand-mirrored layout instead. |
| `sys/syscall.h` | On Linux: native (identical numbers). On Orbis: defines the Linux x86_64 numbers the kernel was written against, over the SDK's FreeBSD constants — hostos::syscall() (the PS5 build) interprets THESE numbers. |
| `asm/sigcontext.h` | arm64 `struct _aarch64_ctx`, `fpsimd_context`, `FPSIMD_MAGIC` for the kernel's reserved-area walks. Deliberately does NOT define `struct sigcontext` (glibc already has an x86 one). |
| `asm/hwcap.h` | The arm64 HWCAP/HWCAP2 names, at auxv bits no non-arm64 kernel reports — so isa_compat classifies the host as lacking them all and engages its software emulations (the correct posture under the interpreter, where unknown instructions are bridged to the kernel and answered there). |
| `sys/auxv.h` | Native header + pulls in the hwcap shim on non-arm64 hosts. |

## Entry points (src/hostos/entry.cpp, replacing kernel/entry.S)

- `idroid_enter_guest_regs/state` → the interpreter (`isa::enter_*`).
- `idroid_signal_entry` (signal_entry_host.cpp): converts host signals —
  (a) contained kernel faults (longjmp; the accessor returns -1), (b)
  interpreter guest faults (the live fast_uc becomes the trap context, pc =
  the faulting instruction), (c) host-world faults (synthesized arm64
  context around RIP).
- `idroid_guest_store32/cas32`: fault-contained word ops on C++ atomics.
- The fast-svc trampoline address is exported so the interpreter can answer
  a branch to it (parity with entry.S's protocol).

## Kernel overlay patches (5 sites, each marked in place)

Clock reads (`mrs cntvct/cntfrq_el0`) in isa_compat/commpage/counter/shm →
`hostos/counter_read.h` (monotonic clock at 1 GHz); the `yield` hint →
`pause` on x86_64 (avc.cpp, shm.cpp); `__fp16` → `_Float16` (hostlink.cpp).
The arm64 raw-svc block in avc.cpp was already `#ifdef`-guarded upstream.

## Replaced (not modified) kernel files

- `kernel/main.cpp` (the ikernel CLI): replaced by `src/darwin/runtime.cpp`
  (the init sequence, minus the Android-app links) — it also owns
  `idroid::g_exe_path`.
- `kernel/entry.S`: replaced by hostos/entry.cpp on host-ISA builds; the
  original is kept at src/hostos/entry_arm64.S.reference.

## Linux ABI layer (PS5Droid, unchanged)

On the Linux host build the kernel calls native Linux directly. On the PS5
build, `hostos::syscall()` interprets the Linux x86_64 numbers the kernel
uses and forwards to the platform (FreeBSD natives where they exist,
PS5Droid's compat layer for the Linux-only semantics — in a no-fork process
model the "shared vs private" futex split collapses, which the layer already
handles). This seam is the remaining work for the console target; the host
build (native Linux) is the validated reference.
