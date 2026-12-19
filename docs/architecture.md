# Architecture

## The composition

PS5Darwin is three projects in one process:

1. **The Darwin kernel** (`src/kernel/` — iDroid's ikernel, ~unchanged):
   answers every guest syscall from real data structures — ports, IPC,
   proc table, kevents, IOKit, the Mach-O loader, the vm layer that reserves
   the guest window [4 GiB, 96 GiB) and maps guest pages at guest addresses.
2. **The host substrate** (`src/platform/`, `src/compat/` — PS5Droid,
   unchanged): memory/threads/fs/display/pad on Orbis, the Linux ABI layer,
   and the honesty policy both parents share.
3. **The guest execution layer** (`src/isa/` — new): an AArch64 interpreter
   that runs arm64/arm64e guest code on the x86_64 host and bridges every
   `svc #0x80` into the kernel's unchanged trap path.

The seam between (1) and the host is `src/hostos` (docs/porting.md). The
seam between (1) and (3) is the *register file*: the interpreter's CPU state
IS `ThreadHost::fast_uc`/`fast_q` — the same blocks iDroid's entry.S
trampoline uses on arm64 — so the kernel's suspend, sigreturn and
thread_get_state paths see live guest state under the interpreter exactly as
they do natively.

## The trap bridge

```
guest executes `svc #0x80` (or any unknown instruction → SIGIL path)
  → interpreter sets fast_uc.pc = site + 4      (entry.S's return-site
    convention; trap.cpp's restart bookkeeping rewinds from it)
  → idroid_fast_svc_dispatch(th, &th->fast_uc)  (kernel/signals.cpp, the
    trampoline handler — unchanged)
  → trap::dispatch → trap::call: x16 selects the call (negative = Mach trap,
    0x80000000 = platform call, positive = BSD; errors set PSTATE.C and put
    errno in x0 — the interpreter then advances or branches from the
    rewritten context
```

Guest faults (unmapped guest accesses, unknown encodings) route through the
same kernel delivery path (`idroid_signal_dispatch`) with the live register
file as the context — isa_compat gets first crack at emulating exotics, the
guest handler next, a crash report otherwise.

## Memory model

Unchanged from iDroid: guest VA == host VA. The kernel's vm layer reserves
the whole window PROT_NONE, and guest mappings (image segments, mmap,
stacks) punch through at the guest addresses they want; the interpreter's
loads/stores and the kernel's copyin/copyout therefore touch the same bytes.
On the PS5 (FreeBSD mmap) the same calls exist (PS5Droid's verified number
table); console validation of the reservation is a first-run probe.

## The demo guest (tools/gen_demo_guest.py)

A static arm64 Mach-O assembled with keystone: LC_SEGMENT_64 __TEXT at the
window base + LC_UNIXTHREAD entry; the program exercises write (banner),
getpid, mach_absolute_time (the Mach trap fast path -3), mmap + plain and
exclusive store/load verify, and the exit trap. The build is two-pass (code
size stable, then real label offsets).

## Testing discipline

- Decode tables are *generated* from assembler-verified encodings
  (tools/gen_mem_table.py, gen_fp_table.py) — a pairwise-disjointness check
  runs at generation time; unknown encodings SIGIL rather than mis-execute.
- ISA unit tests assert hand-computed semantics (flags, SP-as-x31, the
  exclusive monitor, pair widths).
- The end-to-end test runs the demo in a forked child and asserts the guest
  banner reaches the host stdout through the kernel's bsd layer.
- KNOWN-ISSUES.md carries the honest open list; the roadmap stages the rest.
