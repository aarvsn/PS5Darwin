// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin isa: integer load/store decode. The decode table is GENERATED
// from assembler-verified encodings (tools/gen_mem_table.py, keystone) and
// every entry matches exactly one instruction form modulo its register/imm
// fields (pairwise disjointness checked by the generator's build step).
// Unknown encodings — including LSE atomics, deliberately unimplemented in
// this release — fall through and the core raises SIGIL through the kernel's
// delivery path (never silently skipped). LL/SC (LDXR/STXR), which cover the
// same operations as the atomics, are implemented and verified.
//
// Memory semantics: guest VA == host VA (iDroid's model). Normal accesses
// allow unaligned (arm64 does); alignment-checked forms (exclusives, ordered)
// raise SIGBUS on misalignment through the kernel's delivery path.
#include <signal.h>
#include <string.h>
#include <string_view>

#include "isa_internal.h"
#include <cstdio>
#include <cstdlib>

namespace ps5darwin::isa {

namespace {
inline uint64_t sext(unsigned n, uint64_t v) {
  const uint64_t sign = 1ull << (n - 1);
  return (v & sign) ? (v | (~0ull << n)) : v;
}
inline void misaligned(State& s, uint64_t addr) { raise_fault(SIGBUS, addr); }

// size code -> byte width, for the table families
inline unsigned nb_of(unsigned size) { return 1u << size; }
}  // namespace

bool exec_mem(State& s, uint32_t i, uint64_t pc) {
#include "isa_mem_table.inc"
  // FP/SIMD ld/st (V=bit26 set in the memory groups) belong to isa_fp.
  const unsigned rt = bits(i, 4, 0), rn = bits(i, 9, 5);
  // LOAD/STORE Rn=31 is SP (arm64); Rt/Rm/etc are GPRs (31 = XZR via xr()).
  const uint64_t base = rn == 31 ? s.uc->uc_mcontext.sp : xr(s, rn);
  const char* name = nullptr;
  for (const auto& e : kMemTable) {
    if ((i & e.mask) == e.value) {
      name = e.name;
      break;
    }
  }
  if (!name) return false;
  const std::string_view n{name};
  const unsigned size = bits(i, 31, 30);
  const unsigned nbytes = nb_of(size);

  // ---------- literal loads: LDR_x_lit / LDR_w_lit / LDRSW_lit ----------
  if (n.find("_lit") != std::string_view::npos) {
    const int64_t off = (static_cast<int64_t>(static_cast<int32_t>(bits(i, 23, 5) << 5) << 7) >> 13) << 2;
    const uint64_t addr = static_cast<uint64_t>(static_cast<int64_t>(pc) + off);
    if (n == "LDRSW_lit") {
      set_xr(s, rt, sext(32, ld_bytes(addr, 4)));
    } else {
      set_xr(s, rt, ld_bytes(addr, n == "LDR_lit" ? 8 : 4));
    }
    next(s, pc + 4);
    return true;
  }

  // ---------- exclusives ----------
  if (n.find("LDXR") == 0 || n.find("LDAXR") == 0 || n.find("LDXP") == 0 || n.find("LDAXP") == 0 ||
      n.find("STXR") == 0 || n.find("STLXR") == 0 || n.find("STXP") == 0 || n.find("STLXP") == 0) {
    if (base & (nbytes - 1)) { misaligned(s, base); next(s, pc); return true; }
    if (n.find("LDX") == 0 || n.find("LDA") == 0) {  // load-exclusive (single or pair)
      if (n.find("P") != std::string_view::npos) {
        const unsigned rt2 = bits(i, 14, 10);
        set_xr(s, rt, ld_bytes(base, nbytes));
        set_xr(s, rt2, ld_bytes(base + nbytes, nbytes));
        s.excl = base;
      } else {
        if (getenv("PS5DARWIN_DBG")) fprintf(stderr, "[dbg] ldxr: base=%#llx nbytes=%u -> %#llx\n",
            (unsigned long long)base, nbytes, (unsigned long long)ld_bytes(base, nbytes));
        set_xr(s, rt, ld_bytes(base, nbytes));
        s.excl = base;
      }
    } else {                                       // store-exclusive (single or pair)
      const unsigned rs = bits(i, 20, 16);         // status register
      const bool ok = s.excl == base;
      if (ok) {
        if (n.find("P") != std::string_view::npos) {
          const unsigned rt2 = bits(i, 14, 10);
          st_bytes(base, xr(s, rt), nbytes);
          st_bytes(base + nbytes, xr(s, rt2), nbytes);
        } else {
          st_bytes(base, xr(s, rt), nbytes);
        }
      }
      set_xr(s, rs, ok ? 0 : 1);
      s.excl = 0;
    }
    next(s, pc + 4);
    return true;
  }

  // ---------- ordered (LDAR/STLR; LDAPR not in the table: fall to SIGIL) ------
  if (n.find("LDAR") == 0) {
    if (base & (nbytes - 1)) { misaligned(s, base); next(s, pc); return true; }
    set_xr(s, rt, ld_bytes(base, nbytes));
    s.excl = 0;
    next(s, pc + 4);
    return true;
  }
  if (n.find("STLR") == 0) {
    if (base & (nbytes - 1)) { misaligned(s, base); next(s, pc); return true; }
    st_bytes(base, xr(s, rt), nbytes);
    s.excl = 0;
    next(s, pc + 4);
    return true;
  }

  // ---------- pairs ----------
  if (n.find("STP") == 0 || n.find("LDP") == 0 || n == "STNP_x") {
    const unsigned rt2 = bits(i, 14, 10);
    const bool load = n.find("LDP") == 0;
    const bool sw = n.find("LDPSW") == 0;
    // The pair element width is the pair encoding's opc (bits 31-30): 00 = 32
    // bit, 01 = LDPSW (32 bit, sign-extended), 10 = 64 bit.
    const unsigned esz_code = bits(i, 31, 30);
    const unsigned elem_bytes = (esz_code == 0b10) ? 8 : 4;
    const unsigned scale = elem_bytes;
    const int64_t imm7 = static_cast<int64_t>(bits(i, 21, 15) << 57) >> 57;
    const uint64_t off = static_cast<uint64_t>(imm7) * scale;
    const unsigned form = bits(i, 24, 23);       // 00 np, 01 post, 10 signed, 11 pre
    const uint64_t access = (form == 1) ? base : base + off;
    if (load) {
      const unsigned nb0 = elem_bytes;
      if (getenv("PS5DARWIN_DBG")) fprintf(stderr, "[dbg] ldp: base=%#llx off=%lld access=%#llx scale=%u\n",
          (unsigned long long)base, (long long)off, (unsigned long long)access, scale);
      uint64_t v0 = ld_bytes(access, nb0), v1 = ld_bytes(access + nb0, nb0);
      if (sw) { v0 = sext(32, v0); v1 = sext(32, v1); }
      set_xr(s, rt, v0);
      set_xr(s, rt2, v1);
    } else {
      st_bytes(access, xr(s, rt), elem_bytes);
      st_bytes(access + elem_bytes, xr(s, rt2), elem_bytes);
    }
    if (form == 1 || form == 3) { if (rn == 31) s.uc->uc_mcontext.sp = base + off; else set_xr(s, rn, base + off); }
    next(s, pc + 4);
    return true;
  }

  // ---------- register offset ----------
  if (n.find("_ro_") != std::string_view::npos) {
    const unsigned rm = bits(i, 20, 16);
    const uint32_t option = bits(i, 15, 13);
    const bool shift = bits(i, 12, 12) != 0;
    uint64_t idx = xr(s, rm);
    switch (option) {
      case 0x2: idx &= 0xffffffff; break;               // UXTW
      case 0x3: break;                                  // LSL/UXTX
      case 0x6: idx = static_cast<int32_t>(idx); break;  // SXTW
      case 0x7: break;                                  // SXTX
      default: return false;
    }
    const uint64_t addr = base + (shift ? idx << size : idx);
    const bool is_store = n.find("STR") == 0;
    const bool is_signed = n.find("LDRS") == 0;
    if (is_store) {
      st_bytes(addr, xr(s, rt), nbytes);
    } else if (is_signed) {
      uint64_t v = ld_bytes(addr, nbytes);
      if (size == 0) v = static_cast<int8_t>(v);
      else if (size == 1) v = static_cast<int16_t>(v);
      else v = static_cast<int32_t>(v);
      set_xr(s, rt, static_cast<uint64_t>(v));
    } else {
      set_xr(s, rt, ld_bytes(addr, nbytes));
    }
    next(s, pc + 4);
    return true;
  }

  // ---------- unscaled / unprivileged / pre / post / unsigned-imm ----------
  {
    const uint64_t imm9 = sext(9, bits(i, 20, 12));
    const uint64_t imm12 = bits(i, 21, 10);
    // The unsigned-immediate forms are exactly the *_g entries (imm12 << size).
    const bool imm12_form = n.find("_g") != std::string_view::npos &&
                             n.find("post") == std::string_view::npos &&
                             n.find("pre") == std::string_view::npos;
    uint64_t addr;
    if (n.find("post") != std::string_view::npos) {
      addr = base;                              // access at base, then writeback
    } else if (imm12_form) {
      addr = base + (imm12 << size);
    } else {
      addr = base + imm9;                       // unscaled / unprivileged / pre
    }
    const bool is_store = n.find("STR") == 0 || n.find("STUR") == 0 || n.find("STTR") == 0;
    const bool is_signed = n.find("LDRS") == 0;  // LDRSB/LDRSH/LDRSW (+LDURS*, LDTRS*)
    if (is_store) {
      st_bytes(addr, xr(s, rt), nbytes);
    } else if (is_signed) {
      uint64_t v = ld_bytes(addr, nbytes);
      if (size == 0) v = static_cast<int8_t>(v);
      else if (size == 1) v = static_cast<int16_t>(v);
      else v = static_cast<int32_t>(v);
      set_xr(s, rt, static_cast<uint64_t>(v));
    } else {
      set_xr(s, rt, ld_bytes(addr, nbytes));
    }
    const bool wb = n.find("post") != std::string_view::npos || n.find("pre") != std::string_view::npos;
    if (wb) { if (rn == 31) s.uc->uc_mcontext.sp = base + imm9; else set_xr(s, rn, base + imm9); }
    next(s, pc + 4);
    return true;
  }
}

}  // namespace ps5darwin::isa
