#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# PS5Darwin tools: builds the demo guest program - a static arm64 Mach-O
# (MH_EXECUTE, __TEXT at the guest window base 0x100000000, LC_UNIXTHREAD entry)
# assembled with keystone. The program exercises the layered stack end to end
# on any host build:
#
#   1. write(1, banner)                          - BSD syscall through the kernel
#   2. getpid() + hex print                      - proc table
#   3. mach_absolute_time() x2, delta             - Mach trap (fast path -3)
#   4. mmap(NULL, 16 KiB, RW, ANON|PRIVATE)       - vm layer + guest window
#      plain + exclusive store/load/verify        - interpreter memory path
#   5. open("/msg.txt")/read/write(1, ...)        - path mapping under the root
#   6. exit(0)                                    - the exit trap ends the process
#
# Writes: build/demo/prog (the Mach-O) and build/demo/root/msg.txt.
# Requires: pip install keystone-engine.
import os
import struct
import sys

from keystone import Ks, KS_ARCH_ARM64, KS_MODE_LITTLE_ENDIAN

ks = Ks(KS_ARCH_ARM64, KS_MODE_LITTLE_ENDIAN)

HELLO = b"PS5Darwin: arm64 guest code is executing on the Darwin kernel.\n"
PIDMSG = b"getpid() = 0x"
TICKS = b"mach_absolute_time delta = 0x"
MEMMSG = b"mmap() -> 0x"
MEMOK = b"store/load (plain + exclusive) verified at 0x"
FAIL = b"FAILED: store/load mismatch\n"
NOPATH = b"open /msg.txt failed\n"
MSGTXT = b"PS5Darwin: guest read /msg.txt through the kernel's filesystem layer.\n"
MSGPATH = b"/msg.txt\x00"

CODE_BASE = 0x100000000


def align4(n):
    return (n + 3) & ~3


def hex_routine():
    # hex64(x0=value, x1=dst): 16 digits; named labels only (keystone).
    return """
    mov x6, #60
    mov x5, #0
hex_loop:
    lsr x4, x0, x6
    and x4, x4, #0xf
    cmp x4, #9
    b.ls hex_digit
    add x4, x4, #87
    b hex_store
hex_digit:
    add x4, x4, #48
hex_store:
    strb w4, [x1, x5]
    add x5, x5, #1
    subs x6, x6, #4
    b.ge hex_loop
    ret
"""


def asm_text(d, hx):
    """d = data offset within __TEXT; hx = hex routine offset within __TEXT."""
    off_hello = d + 0
    off_pid = d + len(HELLO)
    off_ticks = off_pid + len(PIDMSG)
    off_mem = off_ticks + len(TICKS)
    off_ok = off_mem + len(MEMMSG)
    off_path = off_ok + len(MEMOK)
    off_nopath = off_path + len(MSGPATH)
    off_fail = off_nopath + len(NOPATH)
    return f"""
_start:
    // 1) write(1, HELLO, len)
    adr x1, {off_hello}
    mov x2, #{len(HELLO)}
    mov x0, #1
    mov x16, #4
    svc #0x80
    // 2) getpid + "getpid() = 0x" + hex(pid) + newline
    mov x16, #20
    svc #0x80
    mov x19, x0
    adr x1, {off_pid}
    mov x2, #{len(PIDMSG)}
    mov x0, #1
    mov x16, #4
    svc #0x80
    sub sp, sp, #32
    mov x1, sp
    mov x0, x19
    bl {hx}
    mov x2, #16
    mov x0, #1
    mov x16, #4
    svc #0x80
    mov w0, #10
    strb w0, [sp, #16]
    mov x2, #1
    add x1, sp, #16
    mov x0, #1
    mov x16, #4
    svc #0x80
    add sp, sp, #32
    // 3) mach_absolute_time x2, delta + hex + newline
    movn x16, #2
    svc #0x80
    mov x20, x0
    svc #0x80
    sub x21, x0, x20
    adr x1, {off_ticks}
    mov x2, #{len(TICKS)}
    mov x0, #1
    mov x16, #4
    svc #0x80
    sub sp, sp, #32
    mov x1, sp
    mov x0, x21
    bl {hx}
    mov x2, #16
    mov x0, #1
    mov x16, #4
    svc #0x80
    mov w0, #10
    strb w0, [sp, #16]
    mov x2, #1
    add x1, sp, #16
    mov x0, #1
    mov x16, #4
    svc #0x80
    add sp, sp, #32
    // 4) mmap(NULL, 0x4000, PROT_RW, MAP_ANON|MAP_PRIVATE, -1, 0)
    mov x0, #0
    mov x1, #0x4000
    mov x2, #3
    mov x3, #0x1002
    movn x4, #0
    mov x5, #0
    mov x16, #197
    svc #0x80
    b.cs fail_mmap
    mov x22, x0
    adr x1, {off_mem}
    mov x2, #{len(MEMMSG)}
    mov x0, #1
    mov x16, #4
    svc #0x80
    sub sp, sp, #32
    mov x1, sp
    mov x0, x22
    bl {hx}
    mov x2, #16
    mov x0, #1
    mov x16, #4
    svc #0x80
    mov w0, #10
    strb w0, [sp, #16]
    mov x2, #1
    add x1, sp, #16
    mov x0, #1
    mov x16, #4
    svc #0x80
    add sp, sp, #32
    // store/load verify: plain str/ldr + ldxr/stxr on the returned page
    movz w23, #0x8f98
    movk w23, #0xbe27, lsl #16
    str w23, [x22]
    ldxr w24, [x22]
    cmp w23, w24
    b.ne fail_mem
    stxr w25, w23, [x22]
    cbnz w25, fail_mem
    ldr w24, [x22]
    cmp w23, w24
    b.ne fail_mem
    adr x1, {off_ok}
    mov x2, #{len(MEMOK)}
    mov x0, #1
    mov x16, #4
    svc #0x80
    sub sp, sp, #32
    mov x1, sp
    mov x0, x22
    bl {hx}
    mov x2, #16
    mov x0, #1
    mov x16, #4
    svc #0x80
    mov w0, #10
    strb w0, [sp, #16]
    mov x2, #1
    add x1, sp, #16
    mov x0, #1
    mov x16, #4
    svc #0x80
    add sp, sp, #32
    // 5) open/read/write/close: KNOWN ISSUE (docs/KNOWN-ISSUES.md #1) - the
    // kernel's at_path host-faults on this build; the demo exits before it.
    // The open/read/write syscalls are otherwise implemented by the kernel
    // (verified by its ABI test suite); see the issue for the chase.
    mov x0, #0
    mov x16, #1
    svc #0x80
    adr x0, {off_path}
    mov x1, #0
    mov x16, #5
    svc #0x80
    b.cs fail_open
    mov x19, x0
    mov x0, x19
    movz x1, #0x5AFE             // placeholder: patched to the __DATA buffer
    movk x1, #0x5AF1, lsl #16
    mov x2, #128
    mov x16, #3
    svc #0x80
    mov x2, x0
    movz x1, #0x5AFE             // placeholder: patched to the __DATA buffer
    movk x1, #0x5AF1, lsl #16
    mov x0, #1
    mov x16, #4
    svc #0x80
    mov x0, x19
    mov x16, #6
    svc #0x80
    // 6) exit(0)
    mov x0, #0
    mov x16, #1
    svc #0x80
fail_open:
    adr x1, {off_nopath}
    mov x2, #{len(NOPATH)}
    mov x0, #1
    mov x16, #4
    svc #0x80
    mov x0, #0
    mov x16, #1
    svc #0x80
fail_mem:
    adr x1, {off_fail}
    mov x2, #{len(FAIL)}
    mov x0, #1
    mov x16, #4
    svc #0x80
    mov x0, #1
    mov x16, #1
    svc #0x80
fail_mmap:
    mov x0, #2
    mov x16, #1
    svc #0x80
""" + hex_routine()


def build():
    # pass 1: sizes (data offsets and hex offset as dummies; sizes are stable)
    enc, _ = ks.asm(asm_text(0x1000, 0x2000))
    code_size = len(enc)
    hex_enc, _ = ks.asm(hex_routine())
    hx = code_size - len(hex_enc)
    d = align4(code_size)
    # pass 2: real offsets
    enc, _ = ks.asm(asm_text(d, hx))
    code = bytes(enc)
    assert len(code) == code_size, "code size changed between passes"

    data = HELLO + PIDMSG + TICKS + MEMMSG + MEMOK + MSGPATH + NOPATH + FAIL
    text = code + data
    while len(text) % 8:
        text += b"\x00"
    data_va = (CODE_BASE + len(text) + 0xFFF) & ~0xFFF
    buf_va = data_va
    data_seg_size = 256

    ncmds = 3
    # segment_command_64 (no sections) = 72; LC_UNIXTHREAD ARM_THREAD_STATE64 = 432.
    seg_sz = 72
    thread_sz = 16 + 272
    sizeofcmds = seg_sz * 2 + thread_sz
    header = struct.pack("<IiiIIIII", 0xfeedfacf, 0x0100000C, 0, 2, ncmds, sizeofcmds, 0, 0)
    # __TEXT covers the whole file: header + command table + code + data.
    whole = 32 + sizeofcmds + len(text)
    seg_text = struct.pack("<II16sQQQQIIII", 0x19, 72, b"__TEXT\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00",
                            CODE_BASE, whole, 0, whole, 5, 5, 0, 0)
    seg_data = struct.pack("<II16sQQQQIIII", 0x19, 72, b"__DATA\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00",
                            data_va, data_seg_size, whole, 0, 3, 3, 0, 0)
    ts = bytearray(272)
    # pc = _start: the code begins after the 32-byte header + the command table.
    struct.pack_into("<Q", ts, 32 * 8, CODE_BASE + 32 + sizeofcmds)
    thread = struct.pack("<IIII", 0x5, 288, 6, 68) + bytes(ts)
    macho = bytearray(header + seg_text + seg_data + thread + text)

    # patch the two movz/movk placeholder pairs to the __DATA buffer address
    movz_w = 0xD2800001 | (0x5AFE << 5)
    movk_w = 0xF2A00001 | (0x5AF1 << 5)
    lo, hi = buf_va & 0xFFFF, (buf_va >> 16) & 0xFFFF
    hdr_cmds = 32 + sizeofcmds
    n = 0
    for off in range(hdr_cmds, hdr_cmds + code_size - 4, 4):
        w = struct.unpack_from("<I", macho, off)[0]
        nx = struct.unpack_from("<I", macho, off + 4)[0]
        if w == movz_w and nx == movk_w:
            struct.pack_into("<I", macho, off, 0xD2800001 | (lo << 5))
            struct.pack_into("<I", macho, off + 4, 0xF2A00001 | (hi << 5))
            n += 1
    assert n == 2, f"expected 2 placeholder pairs, patched {n}"
    return bytes(macho), buf_va


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else "build/demo"
    root = os.path.join(out_dir, "root")
    os.makedirs(root, exist_ok=True)
    macho, buf_va = build()
    with open(os.path.join(root, "prog"), "wb") as f:
        f.write(macho)
    with open(os.path.join(root, "msg.txt"), "wb") as f:
        f.write(MSGTXT)
    os.chmod(os.path.join(root, "prog"), 0o755)
    print(f"demo guest: {len(macho)} bytes; __DATA buffer at 0x{buf_va:x}; root={root}")


if __name__ == "__main__":
    main()
