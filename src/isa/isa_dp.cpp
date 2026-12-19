// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin isa: integer data processing — DP immediate, DP register (shifted/
// extended/conditional/3-source/1-source). Field layouts from assembler-verified
// encodings (keystone; the generating table is tests/test_isa.cpp). The flag
// semantics follow the ARM ARM; the one documented deviation: logical-immediate
// flag C (set 0 — see docs/porting.md; ADC-after-TST chains are vanishingly rare,
// and the interpreter never generates them).
#include <signal.h>
#include <string.h>

#include "isa_internal.h"
#include <cstdio>
#include <cstdlib>

namespace ps5darwin::isa {

namespace {

inline uint64_t sext(unsigned n, uint64_t v) {
  const uint64_t sign = 1ull << (n - 1);
  return (v & sign) ? (v | (~0ull << n)) : v;
}

namespace {
inline uint64_t operand_a(State& s, unsigned rn) {
  // ADD/SUB Rn=31 is SP (arm64); every other Rn is a GPR (31 as XZR via xr()).
  return rn == 31 ? s.uc->uc_mcontext.sp : xr(s, rn);
}
}  // namespace

void addsub_flags(State& s, unsigned width, uint64_t a, uint64_t b, bool sub, unsigned rd) {
  const uint64_t mask = ones_for(width);
  const uint64_t av = a & mask;
  const uint64_t bv = b & mask;
  const uint64_t sum = av + (sub ? ~bv : bv) + (sub ? 1 : 0);
  const uint64_t res = sum & mask;
  const bool n = (res >> (width - 1)) & 1;
  const bool z = res == 0;
  const bool c = sum > mask;
  const int64_t sa = width == 64 ? static_cast<int64_t>(av) : static_cast<int32_t>(av);
  const int64_t sb = width == 64 ? static_cast<int64_t>(bv) : static_cast<int32_t>(bv);
  const int64_t sr = width == 64 ? static_cast<int64_t>(res) : static_cast<int32_t>(res);
  const bool v = ((sa ^ sb) & (sa ^ sr)) < 0;
  set_flags(s, (n ? 8u : 0u) | (z ? 4u : 0u) | (c ? 2u : 0u) | (v ? 1u : 0u));
  set_xr(s, rd, res);
}

}  // namespace

bool exec_dp(State& s, uint32_t i, uint64_t pc) {
  const unsigned width = width_of(i);
  const unsigned rd = bits(i, 4, 0), rn = bits(i, 9, 5), rm = bits(i, 20, 16);
  const uint32_t opc2 = bits(i, 23, 22);

  // ---- ADC/SBC (bits 23-22 == 00 in the 011 top group, bits 26-24 == 010):
  // adc x0,x1,x2 = 0x9A020020: sf 1 1? — sample table: b30_29: adc 00, adcs 01,
  // sbc 10, sbcs 11; bit 29 = S (flags), bit 30 = op (0 add-with-carry, 1 borrow).
  if (bits(i, 29, 27) == 3 && bits(i, 26, 24) == 2 && bits(i, 23, 22) == 0 &&
      bits(i, 21, 21) == 0) {
    const bool sub = bits(i, 30, 30) != 0;
    const bool fl = bits(i, 29, 29) != 0;
    const uint32_t f = get_flags(s);
    const uint64_t cin = (f >> 1) & 1;
    const uint64_t bv = sub ? (~(cin ? 0 : 0) + 0) : 0;  // placeholder; replaced below
    // ADC: a + b + C; SBC: a + ~b + !C.
    const uint64_t a = operand_a(s, rn);
    const uint64_t b = xr(s, rm);
    const uint64_t carry = sub ? (cin ^ 1) : cin;
    if (fl) {
      addsub_flags(s, width, a, sub ? (~b & ones_for(width)) : b, sub, rd);
      // recompute with carry: addsub_flags has no carry-in; do it directly
      const uint64_t mask = ones_for(width);
      const uint64_t av = a & mask;
      const uint64_t bw = (sub ? ~b : b) & mask;
      const uint64_t sum = av + bw + carry;
      const uint64_t res = sum & mask;
      const bool n = (res >> (width - 1)) & 1;
      const bool z = res == 0;
      const bool c = sum > mask;
      const int64_t sa = width == 64 ? static_cast<int64_t>(av) : static_cast<int32_t>(av);
      const int64_t sbw = width == 64 ? static_cast<int64_t>(bw) : static_cast<int32_t>(bw);
      const int64_t sr = width == 64 ? static_cast<int64_t>(res) : static_cast<int32_t>(res);
      const bool v = ((sa ^ sbw) & (sa ^ sr)) < 0;
      set_flags(s, (n ? 8u : 0u) | (z ? 4u : 0u) | (c ? 2u : 0u) | (v ? 1u : 0u));
      set_xr(s, rd, res);
    } else {
      const uint64_t mask = ones_for(width);
      const uint64_t sum = (a & mask) + ((sub ? ~b : b) & mask) + carry;
      if (rd != 31) set_xr(s, rd, sum & mask);
    }
    next(s, pc + 4);
    return true;
  }

  // ---- conditional select: (i & 0x7FE00C00) == 0x1A800000 (sf-free), bits
  // 30-29 the op, bit 10 the op2 (0: CSEL/CSINV, 1: CSINC/CSNEG), bit 11 == 0.
  if ((i & 0x7fe00c00u) == 0x1a800000u && bits(i, 11, 11) == 0) {
    const uint32_t cond = bits(i, 15, 12);
    const uint32_t op = bits(i, 30, 29);
    const bool op2 = bits(i, 10, 10) != 0;
    if (op == 1 || op == 3) return false;            // reserved
    const bool take = test_cond(cond, get_flags(s));
    const uint64_t a = clip(width, xr(s, rn));
    const uint64_t b = clip(width, xr(s, rm));
    uint64_t res;
    if (op == 0) {
      res = op2 ? (take ? a : ((b + 1) & ones_for(width)))    // CSINC (+CSET/CINC aliases)
                : (take ? a : b);                            // CSEL
    } else {
      res = op2 ? (take ? a : ((0u - b) & ones_for(width)))  // CSNEG (+CNEG)
                : (take ? a : (~b));                         // CSINV (+CINV)
    }
    set_xr(s, rd, clip(width, res));
    next(s, pc + 4);
    return true;
  }

  // ---- conditional compare: (i & 0x3FC00000) == 0x3A400000 (verified); bit 30
  // selects CCMP/CCMN, bit 11 register (0) vs imm5 (1), nzcv at bits 4-0, cond
  // bits 15-12. Compares with flags; on a failed condition, the nzcv immediate
  // becomes the flags.
  if ((i & 0x3fc00000u) == 0x3a400000u) {
    const bool is_sub = bits(i, 30, 30) != 0;         // CCMP (1) / CCMN (0)
    const bool is_imm = bits(i, 11, 11) != 0;
    const uint32_t cond = bits(i, 15, 12);
    const uint32_t nzcv = bits(i, 4, 0);
    const bool take = test_cond(cond, get_flags(s));
    if (take) {
      const uint64_t operand = is_imm ? clip(width, bits(i, 20, 16)) : clip(width, xr(s, rm));
      addsub_flags(s, width, xr(s, rn), operand, is_sub, 31 /* flags only */);
      // addsub_flags writes Rd; for CCM the result register is meaningless — undo
      // any write it made (rd field here is nzcv, not a register; the helper got 31).
    } else {
      set_flags(s, nzcv);
    }
    next(s, pc + 4);
    return true;
  }

  // ---- DP immediate ---------------------------------------------------------
  // ADD/SUB immediate: (i & 0x1F000000) == 0x11000000; bit 30 sub, bit 29 flags,
  // bit 22 imm12<<12.
  if ((i & 0x1f800000u) == 0x11000000u) {  // bits 28-23 = 100010
    const bool sub = bits(i, 30, 30) != 0;
    const bool fl = bits(i, 29, 29) != 0;
    const uint64_t imm = bits(i, 21, 10) << (bits(i, 22, 22) ? 12 : 0);
    if (fl) { addsub_flags(s, width, operand_a(s, rn), clip(width, imm), sub, rd);
    if (getenv("PS5DARWIN_DBG")) fprintf(stderr, "[dbg] adds/sub imm: a=%#llx b=%#llx sub=%d -> res=%#llx fl=%#x\n",
        (unsigned long long)operand_a(s, rn), (unsigned long long)clip(width, imm), sub,
        (unsigned long long)s.uc->uc_mcontext.regs[rd == 31 ? 0 : rd], get_flags(s)); }
    else set_xr(s, rd, clip(width, operand_a(s, rn) + (sub ? -clip(width, imm) : clip(width, imm))));
    next(s, pc + 4);
    return true;
  }
  // Logical immediate: (i & 0x1F000000) == 0x12000000; opc bits 23-22
  // (3 = ANDS/TST). Carry deviation documented (header).
  if ((i & 0x1f800000u) == 0x12000000u) {  // bits 28-23 = 100100
    // Coverage: N=1 encodings only (64-bit-element masks) — the common shapes.
    // N=0 (repeating short-element masks) is not covered in v1: SIGIL, never a
    // silent wrong mask (docs/roadmap.md).
    if (bits(i, 22, 22) != 1) return false;
    const uint32_t opc = bits(i, 30, 29);   // 00 AND, 01 ORR, 10 EOR, 11 ANDS/TST
    uint64_t mask = 0;
    if (!decode_logmask(bits(i, 22, 22), bits(i, 21, 16), bits(i, 15, 10), &mask)) return false;
    mask = clip(width, mask);
    const uint64_t a = xr(s, rn);
    uint64_t res = 0;
    switch (opc) {                    // opc = bits 30-29 (keystone-verified)
      case 0: res = a & mask; break;   // AND
      case 1: res = a | mask; break;   // ORR
      case 2: res = a ^ mask; break;   // EOR
      default: res = a & mask; break;  // ANDS / TST
    }
    if (opc2 == 3) {
      const bool n = (clip(width, res) >> (width - 1)) & 1;
      const bool z = clip(width, res) == 0;
      set_flags(s, (n ? 8u : 0u) | (z ? 4u : 0u));
      if (rd != 31) set_xr(s, rd, clip(width, res));
    } else {
      if (getenv("PS5DARWIN_DBG")) fprintf(stderr, "[dbg] logical-imm: mask=%#llx a=%#llx res=%#llx rd=%u\n",
          (unsigned long long)mask, (unsigned long long)a, (unsigned long long)res, rd);
      set_xr(s, rd, clip(width, res));
    }
    next(s, pc + 4);
    return true;
  }
  // Move wide: (i & 0x1F800000) == 0x12800000; opc bits 30-29 (0 MOVN, 2 MOVZ,
  // 3 MOVK; 1 reserved). hw bits 22-21.
  if ((i & 0x1f800000u) == 0x12800000u) {  // bits 28-23 = 100101
    const uint32_t opc = bits(i, 30, 29);
    if (opc == 1) return false;
    const uint64_t imm16 = bits(i, 20, 5);
    const unsigned shift = bits(i, 22, 21) * 16;
    uint64_t res = 0;
    switch (opc) {
      case 0: res = ~(imm16 << shift); break;                       // MOVN
      case 2: res = (imm16 << shift); break;                        // MOVZ
      default: {                                                     // MOVK
        const uint64_t old = rd == 31 ? 0 : clip(width, xr(s, rd));
        res = (old & ~(0xffffull << shift)) | (imm16 << shift);
        break;
      }
    }
    set_xr(s, rd, clip(width, res));
    next(s, pc + 4);
    return true;
  }
  // Bitfield: (i & 0x1F800000) == 0x13000000; opc 0 SBFM, 1 BFM, 2 UBFM.
  // immr bits 21-16, imms bits 15-10. The aliases (SXTx, LSL/LSR/ASR imm,
  // UBFX/SBFX/BFI/BIC imm) flow through the generic rotate-then-mask model.
  if ((i & 0x1f800000u) == 0x13000000u) {
    const uint32_t opc = bits(i, 30, 29);
    if (opc == 3) return false;
    const unsigned immr = bits(i, 21, 16);
    const unsigned imms = bits(i, 15, 10);
    const uint64_t src = clip(width, xr(s, rn));
    const uint64_t ones = ones_for(width);
    // SXTW/SXTB/SXTH (SBFM, immr 0): sign-extend from 8/16/32 bits.
    if (opc == 0 && immr == 0 && (imms == 7 || imms == 15 || imms == 31)) {
      const unsigned nb = (imms == 7 ? 8 : imms == 15 ? 16 : 32);
      if (nb <= width) {
        uint64_t v = src & ((1ull << nb) - 1);
        if (v & (1ull << (nb - 1))) v |= ~0ull << nb;
        set_xr(s, rd, clip(width, v));
        next(s, pc + 4);
        return true;
      }
    }
    if (opc == 2 && immr == 0 && (imms == 7 || imms == 15 || imms == 31)) {
      const unsigned nb = (imms == 7 ? 8 : imms == 15 ? 16 : 32);
      set_xr(s, rd, clip(width, src & ((1ull << nb) - 1)));   // UXTB/UXTH/UXTW
      next(s, pc + 4);
      return true;
    }
    // Generic model: field = ROR(src, immr) then mask (imms+1) bits; SBFM
    // sign-extends from bit imms; BFM merges into the destination.
    const unsigned r = immr % width;
    uint64_t rot = ((src >> r) | (src << (width - r))) & ones;
    const unsigned len = imms + 1;                       // field length (may exceed width: reserved)
    if (len > width) return false;
    const uint64_t fmask = (len >= 64) ? ones : ((1ull << len) - 1);
    uint64_t field = rot & fmask;
    if (opc == 0) {                                      // SBFM: sign from bit imms
      if (field & (1ull << imms)) field |= ~0ull << (imms + 1);
      set_xr(s, rd, clip(width, field));
    } else if (opc == 2) {                               // UBFM: LSL imm = imms=hi, immr=(width-n)
      // LSL #n == UBFM with immr = width-n, imms = width-1 (src >> (width-n)).
      // LSR #n == UBFM immr=n, imms=width-1. UBFX: imms < width-1.
      // All are "ROR then keep bottom (imms+1) bits" — the field above is that.
      set_xr(s, rd, clip(width, field));
    } else {                                             // BFM: BFI/BIC-imm alias
      const uint64_t old = rd == 31 ? 0 : clip(width, xr(s, rd));
      // BFI: place field at bit position imms (field was rotated to bit 0);
      // dstpos = imms: shift left by (imms - len + 1)? ARM: BFI inserts the
      // field so it ENDS at bit imms. Field length len: occupies [imms-len+1, imms].
      if (imms + 1 < len) return false;
      const unsigned lo = imms + 1 - len;
      const uint64_t placed = field << lo;
      const uint64_t pmask = fmask << lo;
      set_xr(s, rd, clip(width, (old & ~pmask) | (placed & pmask)));
    }
    next(s, pc + 4);
    return true;
  }
  // EXTR (+ ROR alias: same form with Rn==Rm): (i & 0x1F800000) == 0x13800000.
  if ((i & 0x1f800000u) == 0x13800000u) {
    const unsigned imms = bits(i, 15, 10);
    const uint64_t a = clip(width, xr(s, rn)), b = clip(width, xr(s, rm));
    uint64_t res = 0;
    if (imms == 0) res = a;
    else if (imms < width) res = (a >> imms) | (b << (width - imms));
    else res = b >> (imms - width);
    set_xr(s, rd, clip(width, res));
    next(s, pc + 4);
    return true;
  }

  // ---- DP register ----------------------------------------------------------
  // Add/subtract register: (i & 0x1F000000) == 0x0B000000; bit 21: 0 shifted
  // (shift type bits 23-22, amount bits 15-10), 1 extended (option bits 15-13,
  // left bits 11-10).
  if ((i & 0x1f000000u) == 0x0b000000u) {
    const bool sub = bits(i, 30, 30) != 0;
    const bool fl = bits(i, 29, 29) != 0;
    uint64_t operand = 0;
    if (bits(i, 21, 21) == 0) {
      const uint32_t kind = bits(i, 23, 22);
      const ShiftKind k = kind == 0 ? kLSL : kind == 1 ? kLSR : kind == 2 ? kASR : kROR;
      operand = apply_shift(k, xr(s, rm), bits(i, 15, 10), width, nullptr);
    } else {
      const uint32_t option = bits(i, 15, 13);
      const unsigned left = bits(i, 11, 10);
      uint64_t v = xr(s, rm);
      switch (option) {
        case 0x0: v &= 0xff; break;
        case 0x1: v &= 0xffff; break;
        case 0x2: v &= 0xffffffff; break;
        case 0x3: break;
        case 0x4: v = static_cast<int8_t>(v); break;
        case 0x5: v = static_cast<int16_t>(v); break;
        case 0x6: v = static_cast<int32_t>(v); break;
        case 0x7: break;
        default: return false;
      }
      operand = v << left;
    }
    if (fl) addsub_flags(s, width, operand_a(s, rn), clip(width, operand), sub, rd);
    else set_xr(s, rd, clip(width, operand_a(s, rn) + (sub ? -clip(width, operand) : clip(width, operand))));
    next(s, pc + 4);
    return true;
  }
  // Logical shifted register: (i & 0x1F000000) == 0x0A000000; N bit 21 (BIC
  // variants), opc bits 30-29 (3 = ANDS/BICS/TST). MOV reg is ORR #0 LSL #0;
  // MVN is ORN with zr.
  if ((i & 0x1f000000u) == 0x0a000000u) {
    const bool nbit = bits(i, 21, 21) != 0;
    const uint32_t opc = bits(i, 30, 29);
    const uint32_t kind = bits(i, 23, 22);
    const ShiftKind k = kind == 0 ? kLSL : kind == 1 ? kLSR : kind == 2 ? kASR : kROR;
    uint64_t operand = apply_shift(k, xr(s, rm), bits(i, 15, 10), width, nullptr);
    if (nbit) operand = ~operand;
    const uint64_t a = xr(s, rn);
    uint64_t res = 0;
    switch (opc) {
      case 0: res = a & operand; break;    // AND / BIC
      case 1: res = a | operand; break;    // ORR / ORN (MOV reg / MVN)
      case 2: res = a ^ operand; break;    // EOR / EON
      default: res = a & operand; break;   // ANDS / BICS (TST)
    }
    if (opc == 3) {
      const bool n = (clip(width, res) >> (width - 1)) & 1;
      const bool z = clip(width, res) == 0;
      set_flags(s, (n ? 8u : 0u) | (z ? 4u : 0u));
      if (rd != 31) set_xr(s, rd, clip(width, res));
    } else {
      set_xr(s, rd, clip(width, res));
    }
    next(s, pc + 4);
    return true;
  }
  // 3-source: (i & 0x1F800000) == 0x1B000000; bit 29: 0 MADD/MSUB (bit 30),
  // 1 SMULH/UMULH (bits 15-12: 0x2 SMULH, 0x6 UMULH). Ra bits 14-10.
  if ((i & 0x1f800000u) == 0x1b000000u) {
    const uint64_t a = xr(s, rn), b = xr(s, rm);
    if (bits(i, 29, 29) == 0) {
      const bool sub = bits(i, 30, 30) != 0;
      const uint64_t ra = xr(s, bits(i, 14, 10));
      uint64_t prod = (width == 32) ? (a * b) : clip(64, a) * clip(64, b);
      prod = clip(width, prod);
      const uint64_t acc = clip(width, ra);
      set_xr(s, rd, clip(width, sub ? acc - prod : acc + prod));
    } else {
      const uint32_t sub_op = bits(i, 15, 12);
      if (width != 64 || (sub_op != 0x2 && sub_op != 0x6)) return false;
      if (sub_op == 0x2)
        set_xr(s, rd, static_cast<uint64_t>((static_cast<__int128>(static_cast<int64_t>(a)) *
                                             static_cast<__int128>(static_cast<int64_t>(b))) >> 64));
      else
        set_xr(s, rd, static_cast<uint64_t>((static_cast<__int128>(a) * static_cast<__int128>(b)) >> 64));
    }
    next(s, pc + 4);
    return true;
  }
  // SDIV/UDIV: verified 0x1AC00800 / 0x1AC00C00 (div-by-zero yields 0).
  if ((i & 0x7fe0fc00u) == 0x1ac00800u || (i & 0x7fe0fc00u) == 0x1ac00c00u) {
    const bool sdiv = (i & 0x7fe0fc00u) == 0x1ac00800u;
    const uint64_t a = clip(width, xr(s, rn)), b = clip(width, xr(s, rm));
    uint64_t res = 0;
    if (b != 0) {
      if (sdiv)
        res = width == 64 ? static_cast<uint64_t>(static_cast<int64_t>(a) / static_cast<int64_t>(b))
                          : static_cast<uint64_t>(static_cast<int32_t>(a) / static_cast<int32_t>(b)) & 0xffffffffull;
      else
        res = a / b;
    }
    set_xr(s, rd, clip(width, res));
    next(s, pc + 4);
    return true;
  }
  // Variable (register) shifts: LSLV/LSRV/ASRV/RORV — verified 0x1AC62000
  // (+sf<<31), op 8..11 at bits 15-10; the shift amount is x[Rm] & 63 (31).
  if ((i & 0x7fe0f000u) == 0x1ac02000u) {  // LSLV/LSRV/ASRV/RORV: sf 1101 0110 00 Rm 0010kk
    const uint32_t opcode = bits(i, 11, 10);
    if (opcode <= 3) {
      const ShiftKind k = opcode == 0 ? kLSL : opcode == 1 ? kLSR : opcode == 2 ? kASR : kROR;
      const unsigned amount = static_cast<unsigned>(xr(s, rm) & (width == 64 ? 63 : 31));
      const uint64_t operand = apply_shift(k, xr(s, rn), amount, width, nullptr);
      set_xr(s, rd, clip(width, operand));   // no flags on the plain forms
      next(s, pc + 4);
      return true;
    }
  }
  // 1-source: (i & 0x1F200000) == 0x11000000 with bits 23-22 == 11 — verified
  // samples: REV 0xDAC00C20, REV32 0xDAC00820, REV16 0xDAC00420, RBIT
  // 0x5AC00020, CLZ 0x5AC01020. opcode bits 15-10: REV(3) REV16(1) REV32(2)
  // RBIT(0) CLZ(4) — with sf bits 31 and 30-29 as in the samples (b30_29=10).
  if ((i & 0x1f200000u) == 0x12000000u && bits(i, 23, 22) == 3) {
    const uint32_t opcode = bits(i, 15, 10);
    const uint64_t v = clip(width, xr(s, rn));
    uint64_t res = 0;
    switch (opcode) {
      case 0: {  // RBIT
        res = 0;
        for (unsigned b = 0; b < width; ++b) res |= ((v >> b) & 1) << (width - 1 - b);
        break;
      }
      case 1:  // REV16: swap 16-bit halves
        res = width == 32 ? (((v & 0xffff) << 16) | ((v >> 16) & 0xffff))
                          : (((v & 0xffff) << 48) | ((v & 0xffff0000ull) << 32) |
                             ((v >> 32) & 0xffff0000ull) | ((v >> 48) & 0xffff));
        break;
      case 2:  // REV32: byte-reverse each 32-bit half (REV for 32-bit operands)
        if (width == 32) {
          res = __builtin_bswap32(static_cast<uint32_t>(v));
        } else {
          res = (static_cast<uint64_t>(__builtin_bswap32(static_cast<uint32_t>(v >> 32))) |
                 (static_cast<uint64_t>(__builtin_bswap32(static_cast<uint32_t>(v))) << 32));
        }
        break;
      case 3:  // REV (64-bit): full byte reverse
        res = width == 64 ? __builtin_bswap64(v) : __builtin_bswap32(static_cast<uint32_t>(v));
        break;
      case 4:  // CLZ
        res = width == 64 ? static_cast<uint64_t>(v == 0 ? 64 : __builtin_clzll(v))
                          : static_cast<uint64_t>(v == 0 ? 32 : __builtin_clz(static_cast<uint32_t>(v)));
        break;
      default:
        return false;
    }
    set_xr(s, rd, clip(width, res));
    next(s, pc + 4);
    return true;
  }

  return false;
}

}  // namespace ps5darwin::isa
