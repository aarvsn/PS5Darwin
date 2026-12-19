# Known issues (v0.1.0)

The host build is the reference: `make check` is 9/9 green. This file lists
what is honestly open.

1. **Guest `open(2)` crashes the kernel on this build.** A guest open trap
   host-faults in `idroid::trap::at_path` (bsd.cpp:197; deref near 0x1) on the
   x86_64 host build. The demo exits before it (tools/gen_demo_guest.py marks
   the block). The kernel's own open path works at init (log_init, identity
   files). Chase: symbolize the inlined resolver; suspect the guest-string
   reader (`gstr`) interaction. read/write/close are otherwise implemented by
   the kernel (its ABI suite verifies them under arm64 hosts).

2. **Demo label addressing garbles later guest writes.** The banner write is
   byte-perfect; subsequent label writes (pid/ticks text) land at skewed
   guest addresses, and the mmap store/load verify takes the mismatch path
   despite the register dump showing the mmap result and stored value. The
   ISA unit tests pass, so the suspicion is the *demo builder's* two-pass
   address math (tools/gen_demo_guest.py), not the interpreter.

3. **Interpreter coverage limits (by design, loud):** LSE atomics (spec
   tables lacked an assembler oracle here — LL/SC covers the same ops and is
   verified), N=0 logical-immediate forms (repeating short-element masks),
   FMOV (immediate), CSINV/CSNEG, structured SIMD (LD2/LD4), shifted-MOVI
   cmode patterns. Unknown encodings raise SIGIL through the kernel's
   delivery path — never silently skipped.

4. **The PS5 payload is wired but untested.** No toolchain or console in this
   environment; the CMake PROSPERO path mirrors PS5Droid's, whose identical
   flow is proven, but this project's `ps5darwin.elf` has never run. First
   console run needs the SDK; start at docs/development.md.

5. **Guest exit ends the process.** The single-task model (one guest program
   at a time, ikernel's own test mode): the exit trap ends the host process,
   so the payload cannot return to the launcher after Run Demo. Fixing this
   needs an exit-to-launcher redesign (roadmap stage 3).

6. **Logical-immediate decode deviation.** The element width is derived by
   largest-fit (validated against assembler output for the common shapes);
   the CLZ-of-~(N:imms) formula used elsewhere mis-derives a class of
   wide-run masks. Recorded in isa.cpp's decode_logmask comment.
