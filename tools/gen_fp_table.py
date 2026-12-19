#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# PS5Darwin tools: regenerates the FP/SIMD decode table in src/isa/isa_fp.cpp
# (kFpTable) from assembler-verified encodings (keystone). Two encodings per
# family with different register operands; the field bit-ranges are zeroed from
# the mask, so (insn & mask) == value identifies the family exactly.
#
# Requires: pip install keystone-engine. Run: python3 tools/gen_fp_table.py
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
RT, RN, RM, RA = (0, 4), (5, 9), (16, 20), (10, 14)
CASES = [
    ('FADD_s', 'fadd s1, s2, s3', [RT, RN, RM]), ('FSUB_d', 'fsub d1, d2, d3', [RT, RN, RM]),
    ('FSUB_s', 'fsub s1, s2, s3', [RT, RN, RM]), ('FADD_d', 'fadd d1, d2, d3', [RT, RN, RM]),
    ('FMUL_s', 'fmul s1, s2, s3', [RT, RN, RM]), ('FMUL_d', 'fmul d1, d2, d3', [RT, RN, RM]),
    ('FDIV_s', 'fdiv s1, s2, s3', [RT, RN, RM]), ('FDIV_d', 'fdiv d1, d2, d3', [RT, RN, RM]),
    ('FNMUL_s', 'fnmul s1, s2, s3', [RT, RN, RM]),
    ('FSQRT_s', 'fsqrt s1, s2', [RT, RN]), ('FSQRT_d', 'fsqrt d1, d2', [RT, RN]),
    ('FNEG_s', 'fneg s1, s2', [RT, RN]), ('FNEG_d', 'fneg d1, d2', [RT, RN]),
    ('FABS_s', 'fabs s1, s2', [RT, RN]), ('FABS_d', 'fabs d1, d2', [RT, RN]),
    ('FCMP_s', 'fcmp s1, s2', [RN, RM]), ('FCMP_d', 'fcmp d1, d2', [RN, RM]),
    ('FCMP0_s', 'fcmp s1, #0.0', [RN]), ('FCMP0_d', 'fcmp d1, #0.0', [RN]),
    ('FCCMP_s', 'fccmp s1, s2, #3, eq', [RN, RM, (12, 15)]),
    ('FCCMP_d', 'fccmp d1, d2, #3, eq', [RN, RM, (12, 15)]),
    ('FMOV_sw', 'fmov s1, w2', [RT, RN]), ('FMOV_ws', 'fmov w1, s2', [RT, RN]),
    ('FMOV_dx', 'fmov d1, x2', [RT, RN]), ('FMOV_xd', 'fmov x1, d2', [RT, RN]),
    ('FMOV_is', 'fmov s1, #1.0', [RT, (5, 15)]), ('FMOV_id', 'fmov d1, #1.0', [RT, (5, 15)]),
    ('FCVT_ds', 'fcvt d1, s2', [RT, RN]), ('FCVT_sd', 'fcvt s1, d2', [RT, RN]),
    ('FCVT_hs', 'fcvt h1, s2', [RT, RN]), ('FCVT_sh', 'fcvt s1, h2', [RT, RN]),
    ('FCVT_hd', 'fcvt h1, d2', [RT, RN]),
    ('SCVTF_sw', 'scvtf s1, w2', [RT, RN]), ('SCVTF_sx', 'scvtf s1, x2', [RT, RN]),
    ('SCVTF_dw', 'scvtf d1, w2', [RT, RN]), ('SCVTF_dx', 'scvtf d1, x2', [RT, RN]),
    ('UCVTF_sw', 'ucvtf s1, w2', [RT, RN]), ('UCVTF_sx', 'ucvtf s1, x2', [RT, RN]),
    ('UCVTF_dw', 'ucvtf d1, w2', [RT, RN]), ('UCVTF_dx', 'ucvtf d1, x2', [RT, RN]),
    ('FCVTZS_ws', 'fcvtzs w1, s2', [RT, RN]), ('FCVTZS_xs', 'fcvtzs x1, s2', [RT, RN]),
    ('FCVTZS_wd', 'fcvtzs w1, d2', [RT, RN]), ('FCVTZS_xd', 'fcvtzs x1, d2', [RT, RN]),
    ('FCVTZU_ws', 'fcvtzu w1, s2', [RT, RN]), ('FCVTZU_xs', 'fcvtzu x1, s2', [RT, RN]),
    ('FCVTZU_wd', 'fcvtzu w1, d2', [RT, RN]), ('FCVTZU_xd', 'fcvtzu x1, d2', [RT, RN]),
    ('FMADD_s', 'fmadd s1, s2, s3, s4', [RT, RN, RM, RA]),
    ('FMSUB_s', 'fmsub s1, s2, s3, s4', [RT, RN, RM, RA]),
    ('FNMADD_s', 'fnmadd s1, s2, s3, s4', [RT, RN, RM, RA]),
    ('FNMSUB_s', 'fnmsub s1, s2, s3, s4', [RT, RN, RM, RA]),
    ('FMADD_d', 'fmadd d1, d2, d3, d4', [RT, RN, RM, RA]),
    ('FMSUB_d', 'fmsub d1, d2, d3, d4', [RT, RN, RM, RA]),
    ('FNMADD_d', 'fnmadd d1, d2, d3, d4', [RT, RN, RM, RA]),
    ('FNMSUB_d', 'fnmsub d1, d2, d3, d4', [RT, RN, RM, RA]),
    ('MOVI_4s', 'movi v1.4s, #0', [RT, (5, 15)]),
    ('MOVI_8h', 'movi v1.8h, #0', [RT, (5, 15)]),
    ('MOVI_16b', 'movi v1.16b, #0', [RT, (5, 15)]),
    ('MOVI_2d', 'movi v1.2d, #0', [RT, (5, 15)]),
    ('DUP_4s_w', 'dup v1.4s, w2', [RT, RN]),
    ('DUP_2d_x', 'dup v1.2d, x2', [RT, RN]),
    ('DUP_8h_w', 'dup v1.8h, w2', [RT, RN]),
    ('DUP_16b_w', 'dup v1.16b, w2', [RT, RN]),
    ('DUP_16b_lane', 'dup v1.16b, v2.b[2]', [RT, RN, (20, 22)]),
    ('DUP_4s_lane', 'dup v1.4s, v2.s[1]', [RT, RN, (20, 22)]),
    ('DUP_2d_lane', 'dup v1.2d, v2.d[1]', [RT, RN, (20, 22)]),
    ('DUP_8h_lane', 'dup v1.8h, v2.h[2]', [RT, RN, (20, 22)]),
    ('MOV_v', 'mov v1.16b, v2.16b', [RT, RN, RM]),
    ('ADD_v_16b', 'add v1.16b, v2.16b, v3.16b', [RT, RN, RM]),
    ('ADD_v_8h', 'add v1.8h, v2.8h, v3.8h', [RT, RN, RM]),
    ('ADD_v_4s', 'add v1.4s, v2.4s, v3.4s', [RT, RN, RM]),
    ('ADD_v_2d', 'add v1.2d, v2.2d, v3.2d', [RT, RN, RM]),
    ('SUB_v_16b', 'sub v1.16b, v2.16b, v3.16b', [RT, RN, RM]),
    ('SUB_v_8h', 'sub v1.8h, v2.8h, v3.8h', [RT, RN, RM]),
    ('SUB_v_4s', 'sub v1.4s, v2.4s, v3.4s', [RT, RN, RM]),
    ('SUB_v_2d', 'sub v1.2d, v2.2d, v3.2d', [RT, RN, RM]),
    ('AND_v', 'and v1.16b, v2.16b, v3.16b', [RT, RN, RM]),
    ('ORR_v', 'orr v1.16b, v2.16b, v3.16b', [RT, RN, RM]),
    ('EOR_v', 'eor v1.16b, v2.16b, v3.16b', [RT, RN, RM]),
    ('BIC_v', 'bic v1.16b, v2.16b, v3.16b', [RT, RN, RM]),
    ('FMUL_v_4s', 'fmul v1.4s, v2.4s, v3.4s', [RT, RN, RM]),
    ('FMUL_v_2d', 'fmul v1.2d, v2.2d, v3.2d', [RT, RN, RM]),
    ('FADD_v_4s', 'fadd v1.4s, v2.4s, v3.4s', [RT, RN, RM]),
    ('FADD_v_2d', 'fadd v1.2d, v2.2d, v3.2d', [RT, RN, RM]),
    ('FSUB_v_4s', 'fsub v1.4s, v2.4s, v3.4s', [RT, RN, RM]),
    ('FSUB_v_2d', 'fsub v1.2d, v2.2d, v3.2d', [RT, RN, RM]),
    ('LD1_16b', 'ld1 {v1.16b}, [x2]', [RT, RN]),
    ('ST1_16b', 'st1 {v1.16b}, [x2]', [RT, RN]),
    ('LD2_16b', 'ld2 {v1.16b, v2.16b}, [x3]', [RT, RN]),
    ('LD1_8h_post', 'ld1 {v1.8h}, [x2], #16', [RT, RN]),
    ('LD4_4s', 'ld4 {v1.4s, v2.4s, v3.4s, v4.4s}, [x5]', [RT, RN]),
]
def main():
    out = []
    for name, asm, fields in CASES:
        try:
            v = w(asm)
            mask = 0xffffffff
            for lo, hi in fields:
                mask = z(mask, lo, hi)
            out.append((name, mask, v & mask))
        except Exception as e:
            print(f'{name}: ERR {e}', file=sys.stderr)
    print('// Generated by tools/gen_fp_table.py (keystone-verified). Do not edit by hand.')
    print('static const struct { const char* name; uint32_t mask; uint32_t value; } kFpTable[] = {')
    for name, mask, value in out:
        print(f'    {{"{name}", 0x{mask:08x}u, 0x{value:08x}u}},')
    print('};')
if __name__ == '__main__':
    main()
