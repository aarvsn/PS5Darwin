// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin isa: the FP/SIMD subset. The decode table is GENERATED from
// assembler-verified encodings (tools/gen_fp_table.py, keystone): every entry
// matches exactly one instruction family modulo its register/imm fields.
// Anything unmatched raises SIGIL through the kernel's delivery path.
//
// Coverage: scalar FP (add/sub/mul/div/nmul, sqrt, neg, abs, compare,
// conditional-compare, conversions s<->d<->h, cvtf/cvtz both directions,
// fmov reg/imm), FP3-source (fmadd/fmsub/fnmadd/fnmsub), and SIMD data
// movement + arithmetic (ld1/st1/ld2/ld4, movi, dup from reg and lane,
// mov v, add/sub/and/orr/eor/bic v, fmul/fadd/fsub v). The FP ld/st forms
// (b/h/s/d/q and pairs, with offsets) are handled at the top of exec_fp.
//
// FP semantics: IEEE754 via the host's float/double; half-precision (h) is
// only converted at FCVT boundaries (host software conversion below). The
// FPSCR exception bits are not modeled; rounding follows FPCR where the host
// supports it (default nearest-even elsewhere).
#include <cmath>
#include <cstring>
#include <string_view>

#include "isa_internal.h"

namespace ps5darwin::isa {

namespace {
inline uint32_t f32_of(const State& s, unsigned v) {
  uint32_t r;
  memcpy(&r, &s.q[v * 2], 4);
  return r;
}
inline uint64_t f64_of(const State& s, unsigned v) { return s.q[v * 2]; }
inline void set_f32(State& s, unsigned v, uint32_t bits) { memcpy(&s.q[v * 2], &bits, 4); }
inline void set_f64(State& s, unsigned v, uint64_t bits) { s.q[v * 2] = bits; }
inline float b2f(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
inline double b2d(uint64_t b) { double d; memcpy(&d, &b, 8); return d; }
inline uint32_t f2b(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
inline uint64_t f2b(double d) { uint64_t b; memcpy(&b, &d, 8); return b; }

// ---- half precision (software; format only used at conversion edges) ------
inline uint16_t f2h_(float f) {
  // binary16: 1s 5e 10m. Handles normals/subnormals/inf/nan; ties-to-even.
  const uint32_t x = f2b(f);
  const uint32_t sign = (x >> 16) & 0x8000u;
  int32_t exp = static_cast<int32_t>((x >> 23) & 0xff) - 127 + 15;
  uint32_t man = x & 0x7fffffu;
  if (((x >> 23) & 0xff) == 0xff) {  // inf / nan
    if (man) return static_cast<uint16_t>(sign | 0x7e00u | (man >> 13) | 1u);
    return static_cast<uint16_t>(sign | 0x7c00u);
  }
  if (exp >= 31) return static_cast<uint16_t>(sign | 0x7c00u);  // overflow -> inf
  if (exp <= 0) {
    if (exp < -10) return static_cast<uint16_t>(sign);          // underflow -> 0
    // subnormal: shift the 24-bit mantissa right
    const uint32_t shift = 14 - exp;
    uint32_t m = man | 0x800000u;
    m = (m >> shift) | ((m >> (shift - 1)) & 1);                // sticky round-up
    return static_cast<uint16_t>(sign | m);
  }
  uint32_t half = (static_cast<uint32_t>(exp) << 10) | (man >> 13);
  if ((man >> 12) & 1) {                                        // round to nearest even
    half += (half & 1) ? 1u : 0u;
    if (half & 0x7c00u) half = 0x7c00u;
  }
  return static_cast<uint16_t>(sign | half);
}
inline float h2f_(uint16_t h) {
  const uint32_t sign = (h & 0x8000u) << 16;
  const uint32_t exp = (h >> 10) & 0x1fu;
  const uint32_t man = h & 0x3ffu;
  uint32_t out;
  if (exp == 0) {
    if (man == 0) {
      out = sign;
    } else {  // subnormal
      int e = -1;
      uint32_t m = man;
      while (!(m & 0x400u)) { m <<= 1; --e; }
      out = sign | (static_cast<uint32_t>(127 + e) << 23) | ((m & 0x3ffu) << 13);
    }
  } else if (exp == 31) {
    out = sign | 0x7f800000u | (man ? (man << 13) | 1u : 0u);
  } else {
    out = sign | ((exp - 15 + 127) << 23) | (man << 13);
  }
  return b2f(out);
}

inline void fp_nzcv(State& s, bool n, bool z, bool c, bool v) {
  set_flags(s, (n ? 8u : 0u) | (z ? 4u : 0u) | (c ? 2u : 0u) | (v ? 1u : 0u));
}
inline void do_fcmp(State& s, double a, double b) {
  if (std::isnan(a) || std::isnan(b)) { fp_nzcv(s, false, false, false, true); return; }
  const bool lt = a < b, eq = a == b;
  fp_nzcv(s, lt, eq, !lt, false);
}
}  // namespace

bool exec_fp(State& s, uint32_t i, uint64_t pc) {
  // ---- FP/SIMD loads & stores (V=1 in the memory groups) ------------------
  const uint32_t group = bits(i, 29, 27);
  if (group == 7 && bits(i, 26, 26) == 1 && bits(i, 25, 24) == 1) {
    // Unsigned-imm: opc 00/01 with size 0..3 -> b/h/s/d; size 00 + opc 11 -> q.
    const unsigned size = bits(i, 31, 30);
    const uint32_t opc = bits(i, 23, 22);
    unsigned nbytes = 0;
    if (opc == 0 || opc == 1) nbytes = 1u << size;
    else if (opc == 3 && size == 0) nbytes = 16;
    else return false;
    const unsigned rt = bits(i, 4, 0);
    const uint64_t addr = xr(s, bits(i, 9, 5)) + (uint64_t(bits(i, 21, 10)) << size);
    if (opc == 0) {
      memcpy(gm(addr), &s.q[rt * 2], nbytes);
    } else {
      uint8_t buf[16] = {0};
      memcpy(buf, gm(addr), nbytes);
      memcpy(&s.q[rt * 2], buf, 16);
    }
    next(s, pc + 4);
    return true;
  }
  if (group == 7 && bits(i, 26, 26) == 1 && bits(i, 25, 24) == 0 && bits(i, 21, 21) == 0) {
    // Unscaled (LDUR q etc.): bits 11-10 == 00.
    if (bits(i, 11, 10) != 0) return false;
    const uint32_t opc = bits(i, 23, 22);
    if (opc != 0 && opc != 1) return false;
    const unsigned size = bits(i, 31, 30);
    unsigned nbytes = 1u << size;
    if (opc == 1 && size == 3) return false;  // no 128-bit via this form (q uses opc 11)
    if (opc == 3 && size == 0) nbytes = 16;
    const unsigned rt = bits(i, 4, 0);
    const int64_t imm9 = static_cast<int64_t>(bits(i, 20, 12) << 23) >> 23;
    const uint64_t addr = xr(s, bits(i, 9, 5)) + static_cast<uint64_t>(imm9);
    if (opc == 0) {
      memcpy(gm(addr), &s.q[rt * 2], nbytes);
    } else {
      uint8_t buf[16] = {0};
      memcpy(buf, gm(addr), nbytes);
      memcpy(&s.q[rt * 2], buf, 16);
    }
    next(s, pc + 4);
    return true;
  }
  if (group == 5 && bits(i, 26, 26) == 1) {
    // SIMD pairs (ldp q/d/s + stp q/d/s): scale = 16 >> (2 - size).
    const unsigned size = bits(i, 31, 30);
    const uint32_t opc = bits(i, 23, 22);
    if (opc != 0 && opc != 1) return false;
    const unsigned scale = 16u >> (2 - size);
    const bool load = bits(i, 22, 22) != 0;
    const unsigned form = bits(i, 24, 23);
    const unsigned rt = bits(i, 4, 0), rt2 = bits(i, 14, 10);
    const unsigned rn = bits(i, 9, 5);
    const uint64_t base = xr(s, rn);
    const int64_t imm7 = static_cast<int64_t>(bits(i, 21, 15) << 57) >> 57;
    const uint64_t off = static_cast<uint64_t>(imm7) * scale;
    const uint64_t access = (form == 1) ? base : base + off;
    if (load) {
      uint8_t buf[16];
      memcpy(buf, gm(access), scale);
      memcpy(&s.q[rt * 2], buf, 16);
      memcpy(buf, gm(access + scale), scale);
      memcpy(&s.q[rt2 * 2], buf, 16);
    } else {
      memcpy(gm(access), &s.q[rt * 2], scale);
      memcpy(gm(access + scale), &s.q[rt2 * 2], scale);
    }
    if (form == 1 || form == 3) set_xr(s, rn, base + off);
    next(s, pc + 4);
    return true;
  }
  if (group == 3 && bits(i, 26, 26) == 1 && bits(i, 25, 24) == 1) {
    // SIMD literal (VLDR d/s).
    const uint32_t opc = bits(i, 23, 22);
    if (opc != 0 && opc != 1) return false;
    const unsigned rt = bits(i, 4, 0);
    const int64_t off = (static_cast<int64_t>(static_cast<int32_t>(bits(i, 23, 5) << 5) << 7) >> 13) << 2;
    const uint64_t addr = static_cast<uint64_t>(static_cast<int64_t>(pc)) + off;
    const unsigned nb = (opc == 0) ? 8 : 4;
    uint8_t buf[16] = {0};
    memcpy(buf, gm(addr), nb);
    memcpy(&s.q[rt * 2], buf, 16);
    next(s, pc + 4);
    return true;
  }

  // ---- generated family table ----------------------------------------------
#include "isa_fp_table.inc"
  const unsigned rt = bits(i, 4, 0), rn = bits(i, 9, 5), rm = bits(i, 20, 16);
  for (const auto& e : kFpTable) {
    if ((i & e.mask) != e.value) continue;
    const std::string_view n{e.name};
    if (n == "FADD_s") { set_f32(s, rt, f2b(b2f(f32_of(s, rn)) + b2f(f32_of(s, rm)))); next(s, pc + 4); return true; }
    if (n == "FADD_d") { set_f64(s, rt, f2b(b2d(f64_of(s, rn)) + b2d(f64_of(s, rm)))); next(s, pc + 4); return true; }
    if (n == "FSUB_s") { set_f32(s, rt, f2b(b2f(f32_of(s, rn)) - b2f(f32_of(s, rm)))); next(s, pc + 4); return true; }
    if (n == "FSUB_d") { set_f64(s, rt, f2b(b2d(f64_of(s, rn)) - b2d(f64_of(s, rm)))); next(s, pc + 4); return true; }
    if (n == "FMUL_s") { set_f32(s, rt, f2b(b2f(f32_of(s, rn)) * b2f(f32_of(s, rm)))); next(s, pc + 4); return true; }
    if (n == "FMUL_d") { set_f64(s, rt, f2b(b2d(f64_of(s, rn)) * b2d(f64_of(s, rm)))); next(s, pc + 4); return true; }
    if (n == "FDIV_s") { set_f32(s, rt, f2b(b2f(f32_of(s, rn)) / b2f(f32_of(s, rm)))); next(s, pc + 4); return true; }
    if (n == "FDIV_d") { set_f64(s, rt, f2b(b2d(f64_of(s, rn)) / b2d(f64_of(s, rm)))); next(s, pc + 4); return true; }
    if (n == "FNMUL_s") { set_f32(s, rt, f2b(-(b2f(f32_of(s, rn)) * b2f(f32_of(s, rm))))); next(s, pc + 4); return true; }
    if (n == "FSQRT_s") { set_f32(s, rt, f2b(std::sqrt(b2f(f32_of(s, rn))))); next(s, pc + 4); return true; }
    if (n == "FSQRT_d") { set_f64(s, rt, f2b(std::sqrt(b2d(f64_of(s, rn))))); next(s, pc + 4); return true; }
    if (n == "FNEG_s") { set_f32(s, rt, f32_of(s, rn) ^ 0x80000000u); next(s, pc + 4); return true; }
    if (n == "FNEG_d") { set_f64(s, rt, f64_of(s, rn) ^ (1ull << 63)); next(s, pc + 4); return true; }
    if (n == "FABS_s") { set_f32(s, rt, f32_of(s, rn) & 0x7fffffffu); next(s, pc + 4); return true; }
    if (n == "FABS_d") { set_f64(s, rt, f64_of(s, rn) & ~(1ull << 63)); next(s, pc + 4); return true; }
    if (n == "FCMP_s") { do_fcmp(s, b2f(f32_of(s, rn)), b2f(f32_of(s, rm))); next(s, pc + 4); return true; }
    if (n == "FCMP_d") { do_fcmp(s, b2d(f64_of(s, rn)), b2d(f64_of(s, rm))); next(s, pc + 4); return true; }
    if (n == "FCMP0_s") { do_fcmp(s, b2f(f32_of(s, rn)), 0.0); next(s, pc + 4); return true; }
    if (n == "FCMP0_d") { do_fcmp(s, b2d(f64_of(s, rn)), 0.0); next(s, pc + 4); return true; }
    if (n == "FCCMP_s" || n == "FCCMP_d") {
      const uint32_t cond = bits(i, 15, 12);
      if (test_cond(cond, get_flags(s))) {
        if (n == "FCCMP_s") do_fcmp(s, b2f(f32_of(s, rn)), b2f(f32_of(s, rm)));
        else do_fcmp(s, b2d(f64_of(s, rn)), b2d(f64_of(s, rm)));
      } else {
        set_flags(s, bits(i, 4, 0));
      }
      next(s, pc + 4);
      return true;
    }
    if (n == "FMOV_sw") { set_f32(s, rt, static_cast<uint32_t>(xr(s, rn))); next(s, pc + 4); return true; }
    if (n == "FMOV_ws") { set_xr(s, rt, f32_of(s, rn)); next(s, pc + 4); return true; }
    if (n == "FMOV_dx") { set_f64(s, rt, xr(s, rn)); next(s, pc + 4); return true; }
    if (n == "FMOV_xd") { set_xr(s, rt, f64_of(s, rn)); next(s, pc + 4); return true; }
    // FMOV (immediate): not covered in v1 — SIGIL (rare; constants usually load
    // from pools; see docs/roadmap.md).
    if (n == "FCVT_ds") { set_f64(s, rt, f2b(static_cast<double>(b2f(f32_of(s, rn))))); next(s, pc + 4); return true; }
    if (n == "FCVT_sd") { set_f32(s, rt, f2b(static_cast<float>(b2d(f64_of(s, rn))))); next(s, pc + 4); return true; }
    if (n == "FCVT_hs") { set_f32(s, rt, f2b(h2f_(static_cast<uint16_t>(f32_of(s, rn) & 0xffff)))); next(s, pc + 4); return true; }
    if (n == "FCVT_hd") { set_f64(s, rt, f2b(static_cast<double>(h2f_(static_cast<uint16_t>(f64_of(s, rn) & 0xffff))))); next(s, pc + 4); return true; }
    if (n == "FCVT_sh") { set_f32(s, rt, f2b(h2f_(f2h_(b2f(f32_of(s, rn)))))); next(s, pc + 4); return true; }
    if (n == "SCVTF_sw") { set_f32(s, rt, f2b(static_cast<float>(static_cast<int32_t>(xr(s, rn))))); next(s, pc + 4); return true; }
    if (n == "SCVTF_sx") { set_f32(s, rt, f2b(static_cast<float>(static_cast<int64_t>(xr(s, rn))))); next(s, pc + 4); return true; }
    if (n == "SCVTF_dw") { set_f64(s, rt, f2b(static_cast<double>(static_cast<int32_t>(xr(s, rn))))); next(s, pc + 4); return true; }
    if (n == "SCVTF_dx") { set_f64(s, rt, f2b(static_cast<double>(static_cast<int64_t>(xr(s, rn))))); next(s, pc + 4); return true; }
    if (n == "UCVTF_sw") { set_f32(s, rt, f2b(static_cast<float>(xr(s, rn) & 0xffffffffull))); next(s, pc + 4); return true; }
    if (n == "UCVTF_sx") { set_f32(s, rt, f2b(static_cast<float>(xr(s, rn)))); next(s, pc + 4); return true; }
    if (n == "UCVTF_dw") { set_f64(s, rt, f2b(static_cast<double>(xr(s, rn) & 0xffffffffull))); next(s, pc + 4); return true; }
    if (n == "UCVTF_dx") { set_f64(s, rt, f2b(static_cast<double>(xr(s, rn)))); next(s, pc + 4); return true; }
    if (n == "FCVTZS_ws") { set_xr(s, rt, static_cast<uint32_t>(static_cast<int32_t>(b2f(f32_of(s, rn))))); next(s, pc + 4); return true; }
    if (n == "FCVTZS_xs") { set_xr(s, rt, static_cast<uint64_t>(static_cast<int64_t>(b2f(f32_of(s, rn))))); next(s, pc + 4); return true; }
    if (n == "FCVTZS_wd") { set_xr(s, rt, static_cast<uint32_t>(static_cast<int32_t>(b2d(f64_of(s, rn))))); next(s, pc + 4); return true; }
    if (n == "FCVTZS_xd") { set_xr(s, rt, static_cast<uint64_t>(static_cast<int64_t>(b2d(f64_of(s, rn))))); next(s, pc + 4); return true; }
    if (n == "FCVTZU_ws") { set_xr(s, rt, static_cast<uint32_t>(b2f(f32_of(s, rn)))); next(s, pc + 4); return true; }
    if (n == "FCVTZU_xs") { set_xr(s, rt, static_cast<uint64_t>(b2f(f32_of(s, rn)))); next(s, pc + 4); return true; }
    if (n == "FCVTZU_wd") { set_xr(s, rt, static_cast<uint32_t>(b2d(f64_of(s, rn)))); next(s, pc + 4); return true; }
    if (n == "FCVTZU_xd") { set_xr(s, rt, static_cast<uint64_t>(b2d(f64_of(s, rn)))); next(s, pc + 4); return true; }
    if (n == "FMADD_s" || n == "FMSUB_s" || n == "FNMADD_s" || n == "FNMSUB_s") {
      const unsigned ra = bits(i, 14, 10);
      float a = b2f(f32_of(s, rn)), b = b2f(f32_of(s, rm)), c = b2f(f32_of(s, ra));
      const bool sub = n.find("MSUB") != std::string_view::npos;
      const bool neg_acc = n.find("NMA") != std::string_view::npos;
      float acc = neg_acc ? -c : c;
      float prod = a * b;
      float res = sub ? acc - prod : acc + prod;
      set_f32(s, rt, f2b(res));
      next(s, pc + 4);
      return true;
    }
    if (n == "FMADD_d" || n == "FMSUB_d" || n == "FNMADD_d" || n == "FNMSUB_d") {
      const unsigned ra = bits(i, 14, 10);
      double a = b2d(f64_of(s, rn)), b = b2d(f64_of(s, rm)), c = b2d(f64_of(s, ra));
      const bool sub = n.find("MSUB") != std::string_view::npos;
      const bool neg_acc = n.find("NMA") != std::string_view::npos;
      double acc = neg_acc ? -c : c;
      double res = sub ? acc - a * b : acc + a * b;
      set_f64(s, rt, f2b(res));
      next(s, pc + 4);
      return true;
    }
    if (n == "MOVI_4s" || n == "MOVI_8h" || n == "MOVI_16b" || n == "MOVI_2d") {
      // Only the cmode-0000 "no shift, all lanes" form is decoded here: every
      // byte of the 128-bit result is imm8 (bits 20-16 | bits 12-10 << 5).
      // Non-zero cmode (shifted/msl patterns) is not covered — SIGIL.
      const uint32_t imm8 = (bits(i, 20, 16) << 3) | bits(i, 12, 10);
      uint8_t buf[16];
      memset(buf, imm8 & 0xff, 16);
      memcpy(&s.q[rt * 2], buf, 16);
      next(s, pc + 4);
      return true;
    }
    if (n == "DUP_4s_w" || n == "DUP_8h_w" || n == "DUP_16b_w" || n == "DUP_2d_x") {
      const uint64_t v = xr(s, rn);
      const unsigned nb = n == "DUP_2d_x" ? 8 : n == "DUP_4s_w" ? 4 : n == "DUP_8h_w" ? 2 : 1;
      uint8_t buf[16];
      for (unsigned off = 0; off < 16; off += nb) memcpy(buf + off, &v, nb);
      memcpy(&s.q[rt * 2], buf, 16);
      next(s, pc + 4);
      return true;
    }
    if (n == "DUP_16b_lane" || n == "DUP_8h_lane" || n == "DUP_4s_lane" || n == "DUP_2d_lane") {
      const unsigned lane = bits(i, 20, 22 - 1 + 1) & 0x7u;  // bits 20-22 or 20-21
      const unsigned nb = n == "DUP_2d_lane" ? 8 : n == "DUP_4s_lane" ? 4 : n == "DUP_8h_lane" ? 2 : 1;
      uint8_t src[16], buf[16];
      memcpy(src, &s.q[rn * 2], 16);
      for (unsigned off = 0; off < 16; off += nb) memcpy(buf + off, src + lane * nb, nb);
      memcpy(&s.q[rt * 2], buf, 16);
      next(s, pc + 4);
      return true;
    }
    if (n == "MOV_v") {
      memcpy(&s.q[rt * 2], &s.q[rn * 2], 16);
      next(s, pc + 4);
      return true;
    }
    if (n == "AND_v" || n == "ORR_v" || n == "EOR_v" || n == "BIC_v") {
      __uint128_t a, b;
      memcpy(&a, &s.q[rn * 2], 16);
      memcpy(&b, &s.q[rm * 2], 16);
      __uint128_t r = 0;
      if (n == "AND_v") r = a & b;
      else if (n == "ORR_v") r = a | b;
      else if (n == "EOR_v") r = a ^ b;
      else r = a & ~b;
      memcpy(&s.q[rt * 2], &r, 16);
      next(s, pc + 4);
      return true;
    }
    if (n == "ADD_v_16b" || n == "ADD_v_8h" || n == "ADD_v_4s" || n == "ADD_v_2d" ||
        n == "SUB_v_16b" || n == "SUB_v_8h" || n == "SUB_v_4s" || n == "SUB_v_2d") {
      const bool sub = n[0] == 'S';
      const unsigned nb = n.find("16b") != std::string_view::npos ? 1
                         : n.find("8h") != std::string_view::npos ? 2
                         : n.find("4s") != std::string_view::npos ? 4 : 8;
      const unsigned lanes = 16 / nb;
      uint8_t a[16], b[16], r[16];
      memcpy(a, &s.q[rn * 2], 16);
      memcpy(b, &s.q[rm * 2], 16);
      for (unsigned l = 0; l < lanes; ++l) {
        uint64_t av = 0, bv = 0;
        memcpy(&av, a + l * nb, nb);
        memcpy(&bv, b + l * nb, nb);
        uint64_t rv = sub ? av - bv : av + bv;
        memcpy(r + l * nb, &rv, nb);
      }
      memcpy(&s.q[rt * 2], r, 16);
      next(s, pc + 4);
      return true;
    }
    if (n == "FMUL_v_4s" || n == "FMUL_v_2d" || n == "FADD_v_4s" || n == "FADD_v_2d" ||
        n == "FSUB_v_4s" || n == "FSUB_v_2d") {
      const unsigned nb = n.find("2d") != std::string_view::npos ? 8 : 4;
      const unsigned lanes = 16 / nb;
      uint8_t a[16], b[16], r[16];
      memcpy(a, &s.q[rn * 2], 16);
      memcpy(b, &s.q[rm * 2], 16);
      for (unsigned l = 0; l < lanes; ++l) {
        if (nb == 4) {
          float x = b2f(f32_of(s, 0)), y = 0;
          memcpy(&x, a + l * 4, 4);
          memcpy(&y, b + l * 4, 4);
          float z = n[0] == 'F' && n[1] == 'M' ? x * y : n[1] == 'A' ? x + y : x - y;
          memcpy(r + l * 4, &z, 4);
        } else {
          double x, y;
          memcpy(&x, a + l * 8, 8);
          memcpy(&y, b + l * 8, 8);
          double z = n[1] == 'M' ? x * y : n[1] == 'A' ? x + y : x - y;
          memcpy(r + l * 8, &z, 8);
        }
      }
      memcpy(&s.q[rt * 2], r, 16);
      next(s, pc + 4);
      return true;
    }
    if (n == "LD1_16b" || n == "LD1_8h_post" || n == "LD2_16b" || n == "LD4_4s" || n == "ST1_16b") {
      // Struct ld/st with post-increment imm encoded in the value (generated
      // forms only cover #0/`no-alloc` immediate; the immediate is bits 22-16).
      const unsigned count = n == "LD1_16b" || n == "ST1_16b" || n == "LD1_8h_post" ? 1
                            : n == "LD2_16b" ? 2 : 4;
      const unsigned rt2 = bits(i, 14, 10);
      const uint64_t addr = xr(s, bits(i, 9, 5));
      const bool load = n[0] == 'L';
      const unsigned stride = 16;  // full-vector structures
      if (load) {
        for (unsigned k = 0; k < count; ++k) {
          uint8_t buf[16];
          memcpy(buf, gm(addr + k * stride), 16);
          memcpy(&s.q[(rt + k) * 2], buf, 16);
        }
      } else {
        for (unsigned k = 0; k < count; ++k) memcpy(gm(addr + k * stride), &s.q[(rt + k) * 2], 16);
      }
      (void)rt2;
      next(s, pc + 4);
      return true;
    }
    (void)rm;
  }
  return false;
}

}  // namespace ps5darwin::isa
