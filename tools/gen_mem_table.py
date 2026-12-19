#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# PS5Darwin tools: regenerates the integer load/store decode table in
# src/isa/isa_mem_table.inc (kMemTable). Assembler-verified encodings
# (keystone); register/imm field bit-ranges are zeroed from each mask so that
# (insn & mask) == value identifies the form exactly. FP/SIMD ld/st forms are
# NOT here (isa_fp.cpp).
from keystone import Ks, KS_ARCH_ARM64, KS_MODE_LITTLE_ENDIAN
import sys
ks = Ks(KS_ARCH_ARM64, KS_MODE_LITTLE_ENDIAN)
def w(s):
    enc, _ = ks.asm(s)
    return enc[0] | enc[1] << 8 | enc[2] << 16 | enc[3] << 24
def z(mask, lo, hi):
    for b in range(lo, hi + 1):
        mask &= ~(1 << b)
    return mask
RT, RN, RM = (0, 4), (5, 9), (16, 20)
IMM9, IMM12, IMM7, IMM19 = (12, 20), (10, 21), (15, 21), (5, 23)
RT2 = (10, 14)
RS = (16, 20)
CASES = []
def add(name, asm, fields):
    CASES.append((name, asm, fields))
# --- unsigned-immediate (GPR) ---
add('LDR_g',   'ldr x0, [x1, #16]', [RT, RN, IMM12])
add('LDR_w_g', 'ldr w0, [x1, #16]', [RT, RN, IMM12])
add('STR_w_g', 'str w0, [x1, #16]', [RT, RN, IMM12])
add('STR_g',   'str x0, [x1, #16]', [RT, RN, IMM12])
add('LDRB_g',  'ldrb w0, [x1, #1]', [RT, RN, IMM12])
add('STRB_g',  'strb w0, [x1, #1]', [RT, RN, IMM12])
add('LDRSH_g', 'ldrsh x0, [x1, #2]', [RT, RN, IMM12])
add('STRH_g',  'strh w0, [x1, #2]', [RT, RN, IMM12])
add('LDRSW_g', 'ldrsw x0, [x1, #4]', [RT, RN, IMM12])
add('LDRSB_g', 'ldrsb x0, [x1, #1]', [RT, RN, IMM12])
add('LDRH_g',  'ldrh w0, [x1, #2]', [RT, RN, IMM12])
# --- unscaled / unprivileged / pre / post ---
add('LDUR_g',  'ldur x0, [x1, #-8]', [RT, RN, IMM9])
add('STUR_g',  'stur x0, [x1, #-8]', [RT, RN, IMM9])
add('LDURB_g', 'ldurb w0, [x1, #-1]', [RT, RN, IMM9])
add('LDURSW_g','ldursw x0, [x1, #-4]', [RT, RN, IMM9])
add('LDURSH_g','ldursh x0, [x1, #-2]', [RT, RN, IMM9])
add('LDURSB_g','ldursb w0, [x1, #-1]', [RT, RN, IMM9])
add('LDURH_g', 'ldurh w0, [x1, #-2]', [RT, RN, IMM9])
add('STURH_g', 'sturh w0, [x1, #-2]', [RT, RN, IMM9])
add('STURB_g', 'sturb w0, [x1, #-1]', [RT, RN, IMM9])
add('LDTR_g',  'ldtr x0, [x1]', [RT, RN, IMM9])
add('STTR_g',  'sttr x0, [x1]', [RT, RN, IMM9])
add('LDTRB_g', 'ldtrb w0, [x1]', [RT, RN, IMM9])
add('STTRB_g', 'sttrb w0, [x1]', [RT, RN, IMM9])
add('LDTRSW_g','ldtrsw x0, [x1]', [RT, RN, IMM9])
add('LDTRSH_g','ldtrsh w0, [x1]', [RT, RN, IMM9])
add('LDTRH_g', 'ldtrh w0, [x1]', [RT, RN, IMM9])
add('STTRH_g', 'sttrh w0, [x1]', [RT, RN, IMM9])
add('LDR_post', 'ldr x0, [x1], #-8', [RT, RN, IMM9])
add('STR_post', 'str x0, [x1], #8', [RT, RN, IMM9])
add('LDR_pre',  'ldr x0, [x1, #-8]!', [RT, RN, IMM9])
add('STR_pre',  'str x0, [x1, #-8]!', [RT, RN, IMM9])
# --- register offset ---
add('LDR_ro_lsl',  'ldr x0, [x1, x2, lsl #3]', [RT, RN, RM])
add('LDR_ro_sxtx',  'ldr x0, [x1, x2, sxtx #3]', [RT, RN, RM])
add('LDR_ro_uxtw',  'ldr w0, [x1, w2, uxtw #2]', [RT, RN, RM])
add('LDR_ro_sxtw',  'ldr w0, [x1, w2, sxtw #2]', [RT, RN, RM])
add('STR_ro_lsl',   'str x0, [x1, x2, lsl #3]', [RT, RN, RM])
add('STR_ro_sxtw',  'str w0, [x1, w2, sxtw]', [RT, RN, RM])
add('LDRSB_ro', 'ldrsb x0, [x1, x2]', [RT, RN, RM])
add('LDRSW_ro', 'ldrsw x0, [x1, x2]', [RT, RN, RM])
add('LDRB_ro',  'ldrb w4, [x1, x5]', [RT, RN, RM])
add('LDRH_ro',  'ldrh w4, [x1, x5]', [RT, RN, RM])
add('STRB_ro',  'strb w4, [x1, x5]', [RT, RN, RM])
add('STRH_ro',  'strh w4, [x1, x5]', [RT, RN, RM])
# --- pairs ---
add('STP_x',  'stp x29, x30, [sp, #0x20]', [RT, RT2, IMM7, RN])
add('LDP_x',  'ldp x29, x30, [sp, #0x20]', [RT, RT2, IMM7, RN])
add('STP_x_pre', 'stp x29, x30, [sp, #-0x20]!', [RT, RT2, IMM7, RN])
add('LDP_x_pre', 'ldp x29, x30, [sp, #-0x20]!', [RT, RT2, IMM7, RN])
add('LDP_x_post', 'ldp x29, x30, [sp], #0x20', [RT, RT2, IMM7, RN])
add('STP_x_post', 'stp x29, x30, [sp], #0x20', [RT, RT2, IMM7, RN])
add('STNP_x', 'stnp x29, x30, [sp, #-0x20]', [RT, RT2, IMM7, RN])
add('STP_w',  'stp w0, w1, [x2, #4]', [RT, RT2, IMM7, RN])
add('LDP_w',  'ldp w0, w1, [x2, #4]', [RT, RT2, IMM7, RN])
add('LDPSW',  'ldpsw x0, x1, [x2, #8]', [RT, RT2, IMM7, RN])
add('LDPSW_pre',  'ldpsw x0, x1, [x2, #8]!', [RT, RT2, IMM7, RN])
add('LDPSW_post', 'ldpsw x0, x1, [x2], #8', [RT, RT2, IMM7, RN])
# --- exclusives & ordered ---
add('LDXR',  'ldxr x0, [x1]', [RT, RN])
add('LDXR_w', 'ldxr w0, [x1]', [RT, RN])
add('LDAXR', 'ldaxr x0, [x1]', [RT, RN])
add('LDAXR_w','ldaxr w0, [x1]', [RT, RN])
add('STXR',  'stxr w2, x3, [x1]', [RT, RN, RS])
add('STXR_w', 'stxr w2, w3, [x1]', [RT, RN, RS])
add('STLXR', 'stlxr w2, x3, [x1]', [RT, RN, RS])
add('LDXP',  'ldxp x0, x1, [x2]', [RT, RN, RT2])
add('LDAXP', 'ldaxp x0, x1, [x2]', [RT, RN, RT2])
add('STXP',  'stxp w3, x4, x5, [x6]', [RT, RN, RT2, RS])
add('STLXP', 'stlxp w3, x4, x5, [x6]', [RT, RN, RT2, RS])
add('LDAR',  'ldar x0, [x1]', [RT, RN])
add('LDAR_w', 'ldar w0, [x1]', [RT, RN])
add('LDARB', 'ldarb w0, [x1]', [RT, RN])
add('LDARH', 'ldarh w0, [x1]', [RT, RN])
add('STLR',  'stlr x0, [x1]', [RT, RN])
add('STLRB', 'stlrb w0, [x1]', [RT, RN])
add('STLRH', 'stlrh w0, [x1]', [RT, RN])
# --- literal loads (GPR) ---
add('LDR_lit',   'ldr x0, .', [RT, IMM19])
add('LDR_lit_w', 'ldr w0, .', [RT, IMM19])
add('LDRSW_lit', 'ldrsw x0, .', [RT, IMM19])
def main():
    rows = []
    for name, asm, fields in CASES:
        try:
            v = w(asm)
            mask = 0xffffffff
            for lo, hi in fields:
                mask = z(mask, lo, hi)
            rows.append((name, mask, v & mask))
        except Exception as e:
            print(f'{name}: ERR {e}', file=sys.stderr)
    # pairwise disjointness check
    amb = 0
    for name, mask, value in rows:
        hits = [n2 for n2, m2, v2 in rows if (value & m2) == v2]
        if len(hits) > 1:
            amb += 1
            print(f'AMBIGUOUS {name}: {hits}', file=sys.stderr)
    print('// Generated by tools/gen_mem_table.py (keystone-verified). Do not edit by hand.')
    print('static const struct { const char* name; uint32_t mask; uint32_t value; } kMemTable[] = {')
    for name, mask, value in rows:
        print(f'    {{"{name}", 0x{mask:08x}u, 0x{value:08x}u}},')
    print('};')
    print(f'// {len(rows)} entries, {amb} ambiguous', file=sys.stderr)
if __name__ == '__main__':
    main()
