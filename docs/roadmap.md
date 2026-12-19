# Roadmap — staged, honestly

## Stage 1 (this release): the proof on host

The merged stack builds and runs on an x86_64 Linux host: kernel init,
static Mach-O mapping, interpreter, real trap dispatch, guest I/O. 9/9
tests. Remaining stage-1 items: docs/KNOWN-ISSUES.md #1 (the at_path fault)
and #2 (the demo builder's address math).

## Stage 2: interpreter quality

- LSE atomics with an assembler-verified table (LL/SC already covers the
  same operations and is what the demo uses).
- N=0 logical immediates, FMOV-imm, CSINV/CSNEG, structured SIMD.
- A register-pressure-tuned decode: the tables are linear walks today.

## Stage 3: the process model

Today: one guest program at a time (ikernel's own single-program mode); the
exit trap ends the process. For a real iOS userspace (launchd + daemons +
SpringBoard) the no-fork host needs the in-process task model: per-task
guest address spaces over the shared kernel arena, threaded task switch,
exit-to-launcher. The kernel's state was built to be shared (its tables live
in one shared arena); the guest-side memory model (guest VA == host VA)
is the piece to redesign per task.

## Stage 4: firmware

iDroid's pipeline, on our host: the IPSW fetcher, fwprep (its Go tool — not
bundled here; see the upstream repo), the dyld shared cache at slide 0.
With a fwprep root, `--run-image` (the kernel's own exec: shared cache +
dyld + the program) replaces `--run-static`. The interpreter's coverage
list then has to meet the firmware's real instruction mix — measured, not
assumed (iDroid's fw/isa_census.py approach).

## Stage 5: speed — JIT

An interpreter is ~50-100x off native; iOS boots in minutes, not seconds.
The layer to replace is exactly `isa/`'s exec: a dynarec translating arm64
basic blocks to x86_64 (the trap bridge stays — the block ends at `svc`),
with the interpreter as the fallback for cold/exotic paths. The register
file convention (fast_uc) already isolates the kernel from how guest code
executes.

## Stage 6: console

First run of `ps5darwin.elf` (needs the ps5-payload-sdk): video-out/pad
(the payload's screens are wired), the guest-window reservation probe on
Orbis mmap, hostos::syscall() onto the platform + compat layer, then the
panel link (kernel/hostlink.cpp's protocol over PS5Droid's display) and
the audio path (a libSceAudioOut backend for PS5Droid's AudioDevice —
design exists upstream, no implementation). GPU: metal2vulkan (iDroid's
translator) on PS5_Vulkan's RADV — the Vulkan API boundary is the ISA cut
point: translated guest calls into the native x86_64 driver.
