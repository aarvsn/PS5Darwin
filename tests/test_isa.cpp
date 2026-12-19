// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin tests: the interpreter's instruction semantics. Encodings are the
// assembler-verified constants the decode tables come from (tools/*.py);
// semantics are asserted against hand-computed values.
#include <cstring>

#include "isa/isa.h"
#include "isa/isa_internal.h"

#include "kernel/signals.h"
#include "kernel/vm.h"

#include "test_framework.h"

using namespace ps5darwin::isa;
using idroid::ThreadHost;

namespace {
// A scratch guest page the fixture maps once per process.
constexpr uint64_t kPage = 0x100004000;

struct Fixture {
  ThreadHost* th = nullptr;
  ucontext_t* uc = nullptr;
  bool mapped = false;

  void map_scratch() {
    static bool done = false;                       // per process, not per fixture
    if (done) return;
    if (!idroid::vm::in_guest(kPage)) idroid::vm::reserve_all();
    uint64_t addr = kPage;
    int prot = 3;                                   // RW
    uint32_t flags = 0;                             // not ANYWHERE: at *addr
    if (idroid::vm::map_anon(&addr, 0x4000, 0, flags, prot) == 0) {
      memset((void*)kPage, 0, 0x4000);              // only on first map (never wipes test data)
      done = mapped = true;
    }
  }

  void setup() {
    map_scratch();
    if (!th) th = test_setup();
    uc = &th->fast_uc;
    memset(uc, 0, sizeof *uc);
    uc->uc_mcontext.sp = kPage + 0x800;
  }

  // Run ONE instruction word placed at kPage; returns x0 after.
  uint64_t one(uint32_t insn, uint64_t x0 = 0, uint64_t x1 = 0, uint64_t x2 = 0,
               uint64_t x3 = 0, uint64_t* x0_out = nullptr, uint64_t* x1_out = nullptr,
               uint64_t* sp_out = nullptr, uint32_t* flags_out = nullptr) {
    setup();
    uc->uc_mcontext.regs[0] = x0;
    uc->uc_mcontext.regs[1] = x1;
    uc->uc_mcontext.regs[2] = x2;
    uc->uc_mcontext.regs[3] = x3;
    uc->uc_mcontext.pc = kPage;
    memcpy((void*)kPage, &insn, 4);
    test_loop(kPage + 4);
    if (x0_out) *x0_out = uc->uc_mcontext.regs[0];
    if (x1_out) *x1_out = uc->uc_mcontext.regs[1];
    if (sp_out) *sp_out = uc->uc_mcontext.sp;
    if (flags_out) *flags_out = get_flags(*state());
    return uc->uc_mcontext.regs[0];
  }
};
}  // namespace

PS5DROID_TEST(isa_flags_addsub) {
  Fixture f;
  uint64_t out = 0;
  uint32_t fl = 0;
  // adds x0, x2, x3 (0x9b030040): 0+3, flags clear
  f.one(0xab030040, 0, 0, 0, 3, &out, nullptr, nullptr, &fl);   // x2=0, x3=3
  CHECK_MSG(out == 3 && (fl & 0x7) == 0, "0+3: result and z/n/c/v");
  // subs x0, x2, x3 (0xeb030040): 0-3 -> -4, n set, c clear (borrow), z clear
  f.one(0xeb030040, 0, 0, 0, 3, &out, nullptr, nullptr, &fl);   // x2=0, x3=3
  CHECK_MSG(out == (~0ull - 2) && fl == 0x8, "0-3: -4 with N set (fl==0b1000)");
  // subs x0, x2, x3 with 3-3: z set
  f.one(0xeb030040, 3, 3, 3, 3, &out, nullptr, nullptr, &fl);   // x2=3, x3=3
  CHECK_MSG(out == 0 && (fl & 0x4) != 0, "3-3: zero, z set");
}

PS5DROID_TEST(isa_movz_and_logmask) {
  Fixture f;
  uint64_t out = 0;
  f.one(0xd2a24680, 0, 0, 0, 0, &out);            // movz x0, #0x1234, lsl #16
  CHECK_MSG(out == 0x12340000, "movz lsl 16");
  f.one(0x92400c00, 0x12345678, 0, 0, 0, &out);   // and x0, x0, #0xf
  CHECK_MSG(out == 0x8, "and #0xf");

}

PS5DROID_TEST(isa_csel) {
  Fixture f;
  // cmp then csel in ONE sequence (the fixture resets pstate per one()).
  f.setup();
  f.uc->uc_mcontext.regs[0] = 0;
  f.uc->uc_mcontext.regs[1] = 0x1111;
  f.uc->uc_mcontext.regs[2] = 0x2222;
  f.uc->uc_mcontext.pc = kPage;
  uint32_t seq[2] = {0xf100001f, 0x9a820020};   // cmp x0,#0 ; csel x0,x1,x2,eq
  memcpy((void*)kPage, seq, 8);
  test_loop(kPage + 8);
  CHECK_MSG(f.uc->uc_mcontext.regs[0] == 0x1111, "csel picks rn when eq (z set)");
  CHECK_MSG((get_flags(*state()) & 0x4) != 0, "cmp 0,#0 set z");
}

PS5DROID_TEST(isa_sp_x31) {
  Fixture f;
  uint64_t out = 0, sp = 0;
  f.one(0x910003e0, 0, 0, 0, 0, &out, nullptr, &sp);             // mov x0, sp
  CHECK_MSG(out == kPage + 0x800, "mov x0, sp (x31 = SP)");
}

PS5DROID_TEST(isa_ldxr_stxr_str_ldr) {
  Fixture f;
  *(uint32_t*)(kPage + 0x100) = 0xbe278f98;   // data away from the insn slot
  uint64_t loaded = f.one(0x885f7c20, 0, kPage + 0x100, 0);      // ldxr w0, [x1]
  CHECK_MSG(loaded == 0xbe278f98, "ldxr w0, [x1]");
  state()->excl = kPage + 0x100;
  uint64_t status = 0;
  f.one(0x88027c23, 0, kPage + 0x100, 0, 0x1234, &status);      // stxr w2,w3,[x1]: x3 holds the value
  CHECK_MSG(status == 0, "stxr succeeds on the monitored address");
  CHECK_MSG(*(uint32_t*)(kPage + 0x100) == 0x1234, "stxr stored the value");
  // str w0, [x1] (0xb9000020) / ldr w2, [x1] (0xb9400042)
  f.one(0xb9000020, 0xcafebabe, kPage + 0x80, 0);
  uint64_t out = f.one(0xb9400020, 0, kPage + 0x80, 0);   // ldr w0, [x1]
  CHECK_MSG(out == 0xcafebabe, "str/ldr w roundtrip");
}

PS5DROID_TEST(isa_ldp_pair) {
  Fixture f;
  *(uint64_t*)(kPage + 0x40) = 0x1111;
  *(uint64_t*)(kPage + 0x48) = 0x2222;
  uint64_t a = 0, b = 0;
  f.setup();
  f.uc->uc_mcontext.regs[2] = kPage + 0x40;
  f.uc->uc_mcontext.pc = kPage;
  uint32_t insn = 0xa9400440;                                    // ldp x0, x1, [x2]
  memcpy((void*)kPage, &insn, 4);
  test_loop(kPage + 4);
  a = f.uc->uc_mcontext.regs[0];
  b = f.uc->uc_mcontext.regs[1];
  CHECK_MSG(a == 0x1111 && b == 0x2222, "ldp x0, x1, [x2]");
}

PS5DROID_TEST(isa_branch) {
  Fixture f;
  f.setup();
  f.uc->uc_mcontext.pc = kPage;
  uint32_t insn = 0x14000001;                                    // b .+4
  memcpy((void*)kPage, &insn, 4);
  test_loop(kPage + 4);
  CHECK_MSG(f.uc->uc_mcontext.pc == kPage + 4, "b .+4 lands on pc+4");
}

PS5DROID_TEST(isa_adr) {
  Fixture f;
  uint64_t out = 0;
  uint64_t x1 = 0;
  f.one(0x100015e1, 0, 0, 0, 0, nullptr, &x1);   // adr x1, .+700 (rd = x1)
  CHECK_MSG(x1 == kPage + 700, "adr x1, .+700");
}
