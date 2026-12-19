# Third-party notices

PS5Darwin is a combined work. Each part keeps its upstream license; this file
is the map.

## src/kernel — iDroid's ikernel
Upstream: https://github.com/tiann/iDroid — GPL-3.0-or-later, per-file
SPDX headers. Unmodified except five small "PS5Darwin hostos (port overlay)"
patch sites, each provenance-commented in place:
- kernel/isa_compat.cpp (host counter/frequency via hostos; include)
- kernel/commpage.cpp, kernel/counter.cpp (same clock backend)
- kernel/avc.cpp (yield/pause spin; the arm64 raw-svc block was already guarded)
- kernel/shm.cpp (counter + yield)
- kernel/hostlink.cpp (`__fp16` alias on non-arm64 hosts)
- kernel/loader.cpp and runtime-facing sites carry no patches.
Also excluded from the build (replaced, not modified): kernel/main.cpp (the
runtime front end in src/darwin) and kernel/entry.S (src/hostos/entry.cpp on
host-ISA builds; the arm64 original is kept at
src/hostos/entry_arm64.S.reference).

## src/platform, src/compat — PS5Droid
Upstream: https://github.com/aarvsn/PS5Droid — MIT. Kept unmodified; MIT
remains its license (the combined work is GPL-3 overall, which MIT satisfies).

## src/isa, src/hostos, src/darwin, src/app, tools, tests
PS5Darwin's own code — GPL-3.0-or-later. Decode tables in
src/isa/isa_*_table.inc are generated (tools/gen_*.py) from
assembler-verified encodings (keystone-engine, Apache-2.0, a build-time tool
only — nothing from it ships in binaries).

## Firmware
PS5Darwin contains no Apple firmware and downloads none. As with iDroid, using
Apple's firmware is between the user and Apple's license.
