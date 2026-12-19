# Development

## Host build (the reference)

```sh
make            # ps5darwin-host + ps5darwin-tests
make check      # the suite (9/9)
make run-demo   # the guest demo
```

g++ 14 is what this environment used; clang works too (the shims are
compiler-neutral). CMake mirrors the Makefile for IDE/CI use.

## Tools

- tools/gen_demo_guest.py — the demo guest (keystone; `pip install
  keystone-engine`).
- tools/gen_mem_table.py, tools/gen_fp_table.py — regenerate the decode
  tables; both verify pairwise disjointness and refuse ambiguous output.
- Regenerate after touching any instruction's asm: the tables are the
  single source of truth for the decoders.

## Debugging

- `PS5DARWIN_LOG=tl` — kernel trap/load logging (the kernel's own masks).
- `PS5DARWIN_DBG=1` — interpreter handler diagnostics.
- `--log` bits: t traps, m missing, l load, v vm, p path, e enter (pass a
  4th arg to init / PS5DARWIN_LOG letters).

## PS5 cross-build

Needs the ps5-payload-sdk ( Prospero toolchain, clang-18) — see README.
The payload target is `ps5droid` (CMake) producing `ps5darwin.elf`; deploy
with the SDK's prospero-deploy over the ELF loader (port 9021). Nothing
from this project has run on a console yet: record the environment and the
ELF digest with any result, as PS5Droid's policy requires.
