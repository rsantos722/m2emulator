#include "m2/bus/memory_map.h"
#include "m2/common/log.h"
#include "m2/cpu/ppc602.h"
#include "m2/cde/cde.h"
#include "m2/bda/dspp.h"
#include "m2/bda/triangle_engine.h"

#include <bit>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#define CHECK(c)                                                                                   \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            std::cerr << __LINE__ << ": " #c "\n";                                                 \
            return EXIT_FAILURE;                                                                   \
        }                                                                                          \
    } while (false)
namespace {
using namespace m2;
constexpr u32 code = mem::kSdramBase + 0x1000, data = mem::kSdramBase + 0x2000;
u32 D(unsigned p, unsigned d, unsigned a, u32 imm) {
    return (p << 26U) | (d << 21U) | (a << 16U) | (imm & 0xFFFFU);
}
u32 X(unsigned xo, unsigned d, unsigned a, unsigned b, bool rc = false) {
    return D(31, d, a, b << 11U) | (xo << 1U) | (rc ? 1U : 0U);
}
u32 F(unsigned xo, unsigned d, unsigned a, unsigned b, unsigned c = 0, bool rc = false) {
    return D(63, d, a, b << 11U) | (c << 6U) | (xo << 1U) | (rc ? 1U : 0U);
}
u32 SPR(unsigned xo, unsigned d, unsigned spr) { return X(xo, d, spr & 31U, spr >> 5U); }
struct Fixture {
    AddressBus bus;
    Ppc602 cpu{CpuId::Master, bus};
    Fixture() {
        bus.ConfigureRam(mem::kSdram8MiB);
        cpu.MutableState().msr = 0x2000;
    }
    void Exec(u32 op) {
        WriteBe32(bus.SdramPointer(code, 4), op);
        cpu.MutableState().pc = code;
        cpu.Step();
    }
};

// PPC602 HID0 bits and WIMG encodings used by the data cache tests.
constexpr u32 kHidDce = 0x4000U;   // Data cache enable
constexpr u32 kHidDlock = 0x1000U; // Data cache lock
constexpr u32 kHidDcfi = 0x0400U;  // Data cache flash invalidate
constexpr u32 kWimgW = 0x8U;
constexpr u32 kWimgI = 0x4U;
constexpr u32 kWimgM = 0x2U;

struct DataCacheFixture : Fixture {
    DataCacheFixture() {
        bus.SetDualCpu(true);
        auto &state = cpu.MutableState();
        state.msr = 0x2000;
        state.hid0 = kHidDce;
    }
    [[nodiscard]] Ppc602State &s() noexcept { return cpu.MutableState(); }
    void StepAt(u32 address) {
        cpu.MutableState().pc = address;
        cpu.Step();
    }
    [[nodiscard]] u32 Load(u32 ea) {
        cpu.MutableState().gpr[3] = ea;
        Exec(D(32, 4, 3, 0));
        return cpu.MutableState().gpr[4];
    }
    void Store(u32 ea, u32 value) {
        cpu.MutableState().gpr[3] = ea;
        cpu.MutableState().gpr[4] = value;
        Exec(D(36, 4, 3, 0));
    }
    void CacheOp(unsigned xo, u32 ea) {
        cpu.MutableState().gpr[3] = ea;
        Exec(X(xo, 0, 3, 0));
    }
    void Dcbf(u32 ea) { CacheOp(86, ea); }
    void Dcbst(u32 ea) { CacheOp(54, ea); }
    void Dcbi(u32 ea) { CacheOp(470, ea); }
    void Dcbz(u32 ea) { CacheOp(1014, ea); }
    void WriteHid0(u32 value) {
        cpu.MutableState().gpr[5] = value;
        Exec(SPR(467, 5, 1008));
    }
};

struct DualCacheFixture {
    AddressBus bus;
    Ppc602 master{CpuId::Master, bus};
    Ppc602 slave{CpuId::Slave, bus};
    DualCacheFixture() {
        bus.ConfigureRam(mem::kSdram8MiB);
        bus.SetDualCpu(true);
        for (Ppc602 *cpu : {&master, &slave}) {
            auto &state = cpu->MutableState();
            state.msr = 0x2000;
            state.hid0 = kHidDce | kWimgM;
            state.halted = false;
        }
    }
    static u32 Load(Ppc602 &cpu, AddressBus &bus, u32 ea) {
        WriteBe32(bus.SdramPointer(code, 4), D(32, 4, 3, 0));
        cpu.MutableState().gpr[3] = ea;
        cpu.MutableState().pc = code;
        cpu.Step();
        return cpu.MutableState().gpr[4];
    }
    static void Store(Ppc602 &cpu, AddressBus &bus, u32 ea, u32 value) {
        WriteBe32(bus.SdramPointer(code, 4), D(36, 4, 3, 0));
        cpu.MutableState().gpr[3] = ea;
        cpu.MutableState().gpr[4] = value;
        cpu.MutableState().pc = code;
        cpu.Step();
    }
};
} // namespace
int main() {
    using namespace m2;
    Fixture f;
    auto &s = f.cpu.MutableState();
    s.gpr[3] = 1;
    f.Exec(D(12, 3, 3, 0xFFFF));
    CHECK(s.gpr[3] == 0 && (s.xer & 0x20000000U) != 0);
    s.gpr[3] = 0;
    f.Exec(D(12, 3, 3, 0xFFFF));
    CHECK(s.gpr[3] == 0xFFFFFFFFU && (s.xer & 0x20000000U) == 0);
    s.gpr[3] = 4;
    f.Exec(D(8, 3, 3, 5));
    CHECK(s.gpr[3] == 1 && (s.xer & 0x20000000U) != 0);
    s.gpr[3] = 6;
    f.Exec(D(8, 3, 3, 5));
    CHECK(s.gpr[3] == 0xFFFFFFFFU && (s.xer & 0x20000000U) == 0);
    s.gpr[3] = 0x7FFFFFFF;
    s.gpr[4] = 1;
    f.Exec(X(778, 3, 3, 4, true));
    CHECK(s.gpr[3] == 0x80000000U && (s.xer & 0xC0000000U) == 0xC0000000U && (s.cr >> 28U) == 9);
    s.gpr[3] = 1;
    s.gpr[4] = 2;
    f.Exec(X(778, 3, 3, 4, true));
    CHECK(s.gpr[3] == 3 && (s.xer & 0xC0000000U) == 0x80000000U && (s.cr >> 28U) == 5);
    s.xer = 0;
    s.gpr[3] = 0xFFFFFFFF;
    s.gpr[4] = 1;
    f.Exec(X(10, 3, 3, 4));
    CHECK(s.gpr[3] == 0 && (s.xer & 0x20000000U) != 0);
    f.Exec(X(138, 3, 3, 4));
    CHECK(s.gpr[3] == 2);
    s.gpr[3] = 3;
    s.gpr[4] = 2;
    f.Exec(X(8, 3, 3, 4));
    CHECK(s.gpr[3] == 0xFFFFFFFFU && (s.xer & 0x20000000U) == 0);
    s.gpr[3] = 1;
    s.gpr[4] = 5;
    s.xer = 0x20000000;
    f.Exec(X(136, 3, 3, 4));
    CHECK(s.gpr[3] == 4);
    s.gpr[3] = 0xFFFFFFFF;
    s.xer = 0;
    f.Exec(X(234, 3, 3, 0));
    CHECK(s.gpr[3] == 0xFFFFFFFE);
    s.gpr[3] = 3;
    f.Exec(X(104, 3, 3, 0, true));
    CHECK(s.gpr[3] == 0xFFFFFFFD);
    s.gpr[3] = 0xFFFFFFFE;
    s.gpr[4] = 3;
    f.Exec(X(235, 3, 3, 4));
    CHECK(s.gpr[3] == 0xFFFFFFFA);
    s.gpr[3] = 0xFFFFFFFE;
    f.Exec(X(75, 5, 3, 4));
    CHECK(s.gpr[5] == 0xFFFFFFFF);
    f.Exec(X(11, 5, 3, 4));
    CHECK(s.gpr[5] == 2);
    s.gpr[3] = 0x80000000;
    s.gpr[4] = 0xFFFFFFFF;
    f.Exec(X(1003, 3, 3, 4));
    CHECK((s.xer & 0x40000000U) != 0);
    s.gpr[3] = 0x80000001;
    for (unsigned shift = 0; shift < 64; ++shift) {
        s.gpr[4] = shift;
        s.xer = 0;
        f.Exec(X(792, 3, 5, 4));
        const u32 expected =
            shift >= 32 ? 0xFFFFFFFFU : static_cast<u32>(std::bit_cast<i32>(s.gpr[3]) >> shift);
        CHECK(s.gpr[5] == expected);
        CHECK(((s.xer >> 29U) & 1U) == (shift != 0 ? 1U : 0U));
    }
    s.gpr[3] = 0x80000000;
    s.gpr[4] = 31;
    f.Exec(X(792, 3, 5, 4));
    CHECK(s.gpr[5] == 0xFFFFFFFF && (s.xer & 0x20000000U) == 0);
    f.Exec(X(824, 3, 5, 1));
    CHECK(s.gpr[5] == 0xC0000000 && (s.xer & 0x20000000U) == 0);
    s.gpr[3] = 0x12345678;
    f.Exec(D(21, 3, 5, 0) | (28U << 6U) | (3U << 1U));
    CHECK(s.gpr[5] == 0x10000008);
    s.gpr[5] = 0xFFFFFFFF;
    f.Exec(D(20, 3, 5, 0) | (28U << 6U) | (3U << 1U));
    CHECK(s.gpr[5] == 0x1FFFFFF8);
    s.gpr[3] = 0x80;
    f.Exec(X(954, 3, 5, 0));
    CHECK(s.gpr[5] == 0xFFFFFF80);
    s.gpr[3] = 1;
    f.Exec(X(26, 3, 5, 0));
    CHECK(s.gpr[5] == 31);
    s.gpr[3] = data;
    s.gpr[4] = 0x89ABCDEF;
    f.Exec(D(36, 4, 3, 0));
    f.Exec(D(32, 5, 3, 0));
    CHECK(s.gpr[5] == 0x89ABCDEF);
    f.Exec(D(34, 5, 3, 0));
    CHECK(s.gpr[5] == 0x89);
    f.Exec(D(42, 5, 3, 0));
    CHECK(s.gpr[5] == 0xFFFF89AB);
    s.gpr[6] = 4;
    f.Exec(X(183, 4, 3, 6));
    CHECK(s.gpr[3] == data + 4 && f.bus.Read32(data + 4) == 0x89ABCDEF);
    s.gpr[3] = data;
    s.gpr[6] = 0;
    f.Exec(X(534, 5, 3, 6));
    CHECK(s.gpr[5] == 0xEFCDAB89);
    f.Exec(X(918, 4, 3, 6));
    CHECK(f.bus.Read16(data) == 0xEFCD);
    s.gpr[30] = 0x1234;
    s.gpr[31] = 0xABCD;
    f.Exec(D(47, 30, 3, 0));
    s.gpr[30] = s.gpr[31] = 0;
    f.Exec(D(46, 30, 3, 0));
    CHECK(s.gpr[30] == 0x1234 && s.gpr[31] == 0xABCD);
    s.gpr[30] = 0x11223344;
    s.gpr[31] = 0x55667788;
    f.Exec(X(725, 30, 3, 7));
    s.gpr[30] = s.gpr[31] = 0;
    f.Exec(X(597, 30, 3, 7));
    CHECK(s.gpr[30] == 0x11223344 && s.gpr[31] == 0x55667700);
    s.gpr[6] = 0;
    f.Exec(X(20, 5, 3, 6));
    s.gpr[4] = 0x76543210;
    f.Exec(X(150, 4, 3, 6, true));
    CHECK((s.cr & 0x20000000U) != 0 && f.bus.Read32(data) == 0x76543210);
    f.Exec(X(150, 4, 3, 6, true));
    CHECK((s.cr & 0x20000000U) == 0);
    f.Exec(X(20, 5, 3, 6));
    f.bus.Write8(data + 16, 0);
    f.Exec(X(150, 4, 3, 6, true));
    CHECK((s.cr & 0x20000000U) == 0);
    for (u32 i = 0; i < 64; i += 4)
        f.bus.Write32(data + i, 0xFFFFFFFF);
    s.gpr[6] = 15;
    // dcbz needs an enabled data cache on a cacheable write-back page: it
    // establishes the block without fetching it and marks it modified.
    s.hid0 = 0x4000;
    f.Exec(X(1014, 0, 3, 6));
    f.Exec(X(86, 0, 3, 6)); // dcbf 0,r3
    s.hid0 = 1;
    for (u32 i = 0; i < 32; ++i)
        CHECK(f.bus.Read8(data + i) == 0);
    CHECK(f.bus.Read32(data + 32) == 0xFFFFFFFF);
    s.cr = 0x80000000;
    f.Exec(D(19, 2, 0, 1U << 11U) | (449U << 1U));
    CHECK((s.cr & 0x20000000U) != 0);
    f.Exec(X(19, 5, 0, 0));
    CHECK(s.gpr[5] == s.cr);
    s.gpr[5] = 0x12345678;
    f.Exec(X(144, 5, 0, 0) | (0xFFU << 12U));
    CHECK(s.cr == 0x12345678);
    s.gpr[5] = 0xDEADBEEF;
    f.Exec(X(210, 5, 14, 0));
    CHECK(s.sr[14] == 0xDEADBEEF);
    f.Exec(X(595, 6, 14, 0));
    CHECK(s.gpr[6] == 0xDEADBEEF);
    f.Exec(SPR(467, 5, 272));
    f.Exec(SPR(339, 6, 272));
    CHECK(s.gpr[6] == 0xDEADBEEF);
    f.Exec(SPR(467, 5, 986));
    CHECK(s.ibr == 0xDEADBEEF);
    s.ibr = 0;
    s.tb = 0x12345678FFFFFFFFULL;
    f.Exec(SPR(371, 5, 269));
    CHECK(s.gpr[5] == 0x12345678 && s.tb == 0x1234567900000000ULL);
    s.lr = code + 64;
    f.Exec(D(19, 20, 0, 0) | (16U << 1U) | 1U);
    CHECK(s.pc == code + 64 && s.lr == code + 4);
    s.ctr = 2;
    f.Exec(D(16, 16, 0, 8));
    CHECK(s.ctr == 1 && s.pc == code + 8);
    f.Exec(D(16, 16, 0, 8));
    CHECK(s.ctr == 0 && s.pc == code + 4);
    s.fpr[1] = 1.00000011920928955078125F;
    s.fpr[2] = -1.0F;
    s.fpr[3] = 0.99999988079071044921875F;
    f.Exec(F(29, 1, 1, 2, 3));
    CHECK(s.fpr[1] == std::fmaf(1.00000011920928955078125F, 0.99999988079071044921875F, -1.0F) &&
          s.fpr[1] != 0);
    s.fpr[1] = -0.0F;
    s.fpr[2] = 2;
    s.fpr[3] = 3;
    f.Exec(F(23, 4, 1, 2, 3));
    CHECK(s.fpr[4] == 3);
    s.fpr[1] = std::numeric_limits<float>::quiet_NaN();
    f.Exec(F(23, 4, 1, 2, 3));
    CHECK(s.fpr[4] == 2);
    f.Exec(F(0, 0, 1, 2));
    CHECK((s.cr >> 28U) == 1);
    for (float v : {0.125F, 1.0F, 2.0F, 100.0F}) {
        s.fpr[2] = v;
        f.Exec(F(26, 4, 0, 2));
        CHECK(std::abs(s.fpr[4] * std::sqrt(v) - 1.0F) <= 1.0F / 32.0F);
    }
    s.fpr[2] = -0.0F;
    f.Exec(F(26, 4, 0, 2));
    CHECK(std::isinf(s.fpr[4]) && std::signbit(s.fpr[4]));
    s.fpr[2] = -1;
    f.Exec(F(26, 4, 0, 2));
    CHECK(std::isnan(s.fpr[4]));
    s.fpr[2] = 2.5F;
    f.Exec(F(14, 4, 0, 2));
    CHECK(std::bit_cast<u32>(s.fpr[4]) == 2);
    s.fpr[2] = 3.5F;
    f.Exec(F(14, 4, 0, 2));
    CHECK(std::bit_cast<u32>(s.fpr[4]) == 4);
    s.gpr[3] = data;
    s.fpr[4] = 1.25F;
    f.Exec(D(54, 4, 3, 0));
    s.fpr[4] = 0;
    f.Exec(D(50, 4, 3, 0));
    CHECK(s.fpr[4] == 1.25F);
    s.fpscr = 0x81234567;
    f.Exec(F(583, 4, 0, 0));
    f.Exec(D(54, 4, 3, 0));
    s.fpscr = 0;
    f.Exec(D(50, 4, 3, 0));
    f.Exec(F(711, 0, 0, 4) | (0xFFU << 17U));
    CHECK((s.fpscr & 0x81234567U) == 0x81234567U);
    s.msr = 0x2040;
    s.pc = code;
    f.cpu.RaiseException(0x700, 0x20000);
    CHECK(s.pc == 0xFFF00700 && s.srr0 == code && (s.srr1 & 0x20000U) != 0 &&
          (s.msr & 0x2000U) == 0);
    s.srr1 = 0x2000;
    s.srr0 = code + 32;
    f.Exec(D(19, 0, 0, 0) | (50U << 1U));
    CHECK(s.pc == code + 32 && s.msr == 0x2000);
    f.Exec(17U << 26U);
    CHECK(s.pc == 0xC00 && s.srr0 == code + 4);
    s.msr = 0x8000;
    f.cpu.SetExternalInterrupt(true);
    s.pc = code;
    f.cpu.Step();
    CHECK(s.pc == 0x500 && s.srr0 == code);
    f.cpu.SetExternalInterrupt(false);
    s.msr = 0x2000;
    s.decrementer_pending = false;
    s.dec = 0;
    f.cpu.Tick();
    CHECK(s.dec == 0xFFFFFFFF && s.decrementer_pending);
    s.msr = 0x8000;
    f.cpu.Step();
    CHECK(s.pc == 0x900);
    s.msr = 0x2000;
    s.decrementer_pending = false;
    s.ibat[0] = 0x80000002;
    s.ibat[1] = mem::kSdramBase | 2U;
    s.msr |= 0x20;
    WriteBe32(f.bus.SdramPointer(mem::kSdramBase, 4), D(14, 7, 0, 123));
    s.pc = 0x80000000;
    f.cpu.Step();
    CHECK(s.gpr[7] == 123 && s.pc == 0x80000004);
    s.msr = 0x2010;
    s.dbat[0] = 0x90000002;
    s.dbat[1] = mem::kSdramBase | 2U;
    s.gpr[3] = 0x90002000;
    f.Exec(D(32, 7, 3, 0));
    CHECK(s.gpr[7] == f.bus.Read32(data));
    s.dbat[1] = mem::kSdramBase | 1U;
    f.Exec(D(36, 7, 3, 0));
    CHECK(s.pc == 0x300 && s.dar == 0x90002000 && s.dsisr == 0x0A000000);
    s.msr = 0x2000;
    s.hid0 = 0x80;
    s.sr[0] = 0x40000001;
    s.gpr[6] = data;
    s.mmu[6] = 0xFFFFFFFF;
    f.Exec(X(978, 0, 0, 6));
    s.msr = 0x2010;
    s.gpr[3] = data;
    s.gpr[7] = 42;
    f.Exec(D(36, 7, 3, 0));
    CHECK(f.bus.Read32(data) == 42);
    s.msr = 0x2000;
    s.mmu[6] = 0;
    f.Exec(X(978, 0, 0, 6));
    s.msr = 0x2010;
    f.Exec(D(36, 7, 3, 0));
    CHECK(s.pc == 0x300);
    s.msr = 0x2000;
    s.gpr[3] = data + 1;
    f.Exec(D(32, 7, 3, 0));
    CHECK(s.gpr[7] == f.bus.Read32(data + 1));
    s.msr = 0;
    f.Exec(F(21, 4, 1, 2));
    CHECK(s.pc == 0x800);
    bool logged = false;
    SetLogSink([&](LogLevel, std::string_view, std::string_view message) {
        logged = message.find("Unimplemented opcode") != std::string_view::npos;
    });
    f.Exec(0);
    CHECK(logged && s.pc == 0x700);
    SetLogSink({});
    // Exercise every logical XO with destination/source aliasing and Rc.
    s.msr = 0x2000;
    for (unsigned xo : {28U, 60U, 124U, 284U, 316U, 412U, 444U, 476U}) {
        const u32 lhs = 0xA55AA55A, rhs = 0x13579BDF;
        s.gpr[3] = lhs;
        s.gpr[4] = rhs;
        s.xer = 0;
        u32 expected = 0;
        switch (xo) {
        case 28:
            expected = lhs & rhs;
            break;
        case 60:
            expected = lhs & ~rhs;
            break;
        case 124:
            expected = ~(lhs | rhs);
            break;
        case 284:
            expected = ~(lhs ^ rhs);
            break;
        case 316:
            expected = lhs ^ rhs;
            break;
        case 412:
            expected = lhs | ~rhs;
            break;
        case 444:
            expected = lhs | rhs;
            break;
        default:
            expected = ~(lhs & rhs);
            break;
        }
        f.Exec(X(xo, 3, 4, 4, true));
        CHECK(s.gpr[4] == expected);
        CHECK((s.cr >> 28U) == (expected == 0 ? 2U : (expected & 0x80000000U) != 0 ? 8U : 4U));
    }
    for (unsigned xo : {257U, 129U, 289U, 225U, 33U, 449U, 417U, 193U}) {
        for (unsigned bits = 0; bits < 4; ++bits) {
            const bool x = (bits & 2U) != 0, y = (bits & 1U) != 0;
            bool expected = false;
            switch (xo) {
            case 257:
                expected = x && y;
                break;
            case 129:
                expected = x && !y;
                break;
            case 289:
                expected = x == y;
                break;
            case 225:
                expected = !(x && y);
                break;
            case 33:
                expected = !(x || y);
                break;
            case 449:
                expected = x || y;
                break;
            case 417:
                expected = x || !y;
                break;
            default:
                expected = x != y;
                break;
            }
            s.cr = bits << 30U;
            f.Exec(D(19, 0, 0, 1U << 11U) | (xo << 1U));
            CHECK(((s.cr >> 31U) != 0) == expected);
        }
    }
    // All mask endpoints, including wrapping masks, checked independently bit by bit.
    for (unsigned mb = 0; mb < 32; ++mb)
        for (unsigned me = 0; me < 32; ++me) {
            s.gpr[3] = 0x9ABCDEF0;
            s.gpr[5] = 0x12345678;
            u32 expected = 0;
            for (unsigned bit = 0; bit < 32; ++bit) {
                const unsigned distance = (bit + 32U - mb) % 32U;
                const bool selected = distance <= (me + 32U - mb) % 32U;
                const u32 mask = 0x80000000U >> bit;
                expected |= (selected ? std::rotl(s.gpr[3], 7) : s.gpr[5]) & mask;
            }
            f.Exec(D(20, 3, 5, 7U << 11U) | (mb << 6U) | (me << 1U));
            CHECK(s.gpr[5] == expected);
        }
    // Addition/subtraction use 64-bit reference arithmetic for carry, testing aliases.
    for (u32 lhs : {0U, 1U, 0x7FFFFFFFU, 0x80000000U, 0xFFFFFFFFU}) {
        for (u32 rhs : {0U, 1U, 0x7FFFFFFFU, 0x80000000U, 0xFFFFFFFFU}) {
            for (u32 cin : {0U, 1U}) {
                s.gpr[3] = lhs;
                s.gpr[4] = rhs;
                s.xer = cin << 29U;
                const u64 add = static_cast<u64>(lhs) + rhs + cin;
                f.Exec(X(138, 4, 3, 4, true));
                CHECK(s.gpr[4] == static_cast<u32>(add));
                CHECK(((s.xer >> 29U) & 1U) == (add >> 32U));
                s.gpr[3] = lhs;
                s.gpr[4] = rhs;
                s.xer = cin << 29U;
                const u64 sub = static_cast<u64>(~lhs) + rhs + cin;
                f.Exec(X(136, 3, 3, 4, true));
                CHECK(s.gpr[3] == static_cast<u32>(sub));
                CHECK(((s.xer >> 29U) & 1U) == (sub >> 32U));
            }
        }
    }
    // IEEE special values and raw FPSCR transfers must survive single-width storage.
    s.fpr[2] = std::numeric_limits<float>::infinity();
    f.Exec(F(26, 4, 0, 2));
    CHECK(s.fpr[4] == 0 && !std::signbit(s.fpr[4]));
    s.fpr[2] = std::numeric_limits<float>::quiet_NaN();
    f.Exec(F(26, 4, 0, 2));
    CHECK(std::isnan(s.fpr[4]));
    s.fpscr = 0;
    s.fpr[1] = 1;
    s.fpr[2] = 0;
    f.Exec(F(18, 4, 1, 2, 0, true));
    CHECK(std::isinf(s.fpr[4]) && (s.fpscr & 0x84000000U) == 0x84000000U &&
          ((s.cr >> 24U) & 15U) == (s.fpscr >> 28U));
    for (u32 fe : {0U, 0x100U, 0x800U, 0x900U}) {
        s.msr = 0x2000U | fe;
        s.fpscr = 0x10;
        s.fpr[4] = 42;
        f.Exec(F(18, 4, 1, 2));
        CHECK(s.fpr[4] == 42 && (s.fpscr & 0xc4000010U) == 0xc4000010U);
        if (fe != 0) {
            CHECK(s.pc == 0x700 && (s.srr1 & 0x00110000U) == 0x00100000U);
            CHECK(s.srr0 == code);
        }
    }
    s.msr = 0x4000;
    f.Exec(SPR(339, 3, 272));
    CHECK(s.pc == 0x700 && (s.srr1 & 0x40000U) != 0);
    s.msr = 0x2000;
    s.hid0 = 0;
    s.dbat = {};
    s.sr[9] = 1;
    s.gpr[6] = 0x90001000;
    s.mmu[6] = data | 2U;
    f.Exec(X(978, 0, 0, 6));
    s.gpr[3] = 0x90001000;
    s.msr = 0x2010;
    f.Exec(D(32, 7, 3, 0));
    CHECK(s.gpr[7] == f.bus.Read32(data));
    s.msr = 0x2000;
    for (unsigned spr : {1U,   8U,   9U,   18U,   19U,   25U,   26U,   27U,  272U, 273U,
                         274U, 275U, 282U, 528U,  529U,  535U,  536U,  543U, 984U, 986U,
                         987U, 990U, 991U, 1008U, 1010U, 1013U, 1021U, 1022U}) {
        s.gpr[5] = 0x12345678;
        f.Exec(SPR(467, 5, spr));
        f.Exec(SPR(339, 6, spr));
        CHECK(s.gpr[6] == 0x12345678);
    }
    s.hid0 = 0;
    s.ibr = 0;
    s.msr = 0x2000;
    s.fpscr = 2;
    s.fpr[1] = 1;
    s.fpr[2] = 0x1p-25F;
    f.Exec(F(21, 4, 1, 2));
    CHECK(s.fpr[4] == std::nextafter(1.0F, 2.0F) && (s.fpscr & 0x02000000U) != 0);
    s.fpscr = 1;
    f.Exec(F(21, 4, 1, 2));
    CHECK(s.fpr[4] == 1.0F);
    s.fpscr = 3;
    s.fpr[1] = -1;
    s.fpr[2] = -0x1p-25F;
    f.Exec(F(21, 4, 1, 2));
    CHECK(s.fpr[4] == std::nextafter(-1.0F, -2.0F));
    s.msr = 0x2400;
    f.Exec(0x60000000);
    CHECK(s.pc == 0xD00 && s.srr0 == code + 4);
    s.msr = 0x2200;
    f.Exec((18U << 26U) | 8U);
    CHECK(s.pc == 0xD00 && s.srr0 == code + 8);
    // TLB reload vectors run with banked r0-r3; rfi and mtmsr restore
    // interrupted arguments, even when a newly loaded module misses the ITLB.
    for (const u32 vector : {0x1000U, 0x1100U, 0x1200U}) {
        Fixture reload;
        auto& regs = reload.cpu.MutableState();
        regs.msr = 0;
        for (unsigned i = 0; i < 4; ++i) regs.gpr[i] = 0xabc00000U + i;
        regs.pc = code;
        reload.cpu.RaiseException(vector);
        CHECK((regs.msr & 0x20000U) != 0);
        for (unsigned i = 0; i < 4; ++i) {
            CHECK(regs.gpr[i] == 0);
            reload.Exec(D(14, i, 0, 100U + i));
        }
        reload.Exec((19U << 26U) | (50U << 1U)); // rfi
        CHECK(regs.pc == code && (regs.msr & 0x20000U) == 0);
        for (unsigned i = 0; i < 4; ++i) CHECK(regs.gpr[i] == 0xabc00000U + i);
        regs.gpr[5] = 0x20000U;
        reload.Exec(X(146, 5, 0, 0)); // mtmsr: explicit bank selection
        for (unsigned i = 0; i < 4; ++i) CHECK(regs.gpr[i] == 100U + i);
        regs.gpr[5] = 0;
        reload.Exec(X(146, 5, 0, 0));
        for (unsigned i = 0; i < 4; ++i) CHECK(regs.gpr[i] == 0xabc00000U + i);
    }

    // A kernel can relocate an instruction in the very loop that executes it.
    // The original opcode remains in the instruction cache until invalidation.
    Fixture cached;
    auto& regs = cached.cpu.MutableState();
    constexpr u32 control = code + 0x100U;
    constexpr u32 same_set = code + 0x800U;
    const auto step_at = [&](u32 address) {
        regs.pc = address;
        cached.cpu.Step();
    };
    cached.bus.Write32(control, SPR(467, 5, 1008)); // mtspr HID0,r5
    cached.bus.Write32(control + 4, SPR(467, 6, 1008));
    cached.bus.Write32(control + 8, X(982, 0, 0, 4)); // icbi 0,r4
    cached.bus.Write32(control + 12, D(44, 7, 4, 2)); // sth r7,2(r4)
    cached.bus.Write32(code, D(14, 3, 0, 1));
    cached.bus.Write32(same_set, D(14, 3, 0, 2));
    regs.gpr[5] = 0x8000;
    step_at(control);
    step_at(code);
    CHECK(regs.gpr[3] == 1);
    step_at(same_set);
    CHECK(regs.gpr[3] == 2);
    regs.gpr[4] = code;
    regs.gpr[7] = 3;
    step_at(control + 12);
    CHECK(cached.bus.Read32(code) == D(14, 3, 0, 3));
    cached.bus.Write32(same_set, D(14, 3, 0, 4));
    step_at(code);
    CHECK(regs.gpr[3] == 1);
    step_at(same_set);
    CHECK(regs.gpr[3] == 2);
    // User-mode icbi uses only address bits 21–26, even with no mapping for
    // its operand. Both ways are invalidated on this CPU.
    regs.msr = 0x4000;
    regs.gpr[4] = 0x90000000U | (code & 0x7ffU);
    step_at(control + 8);
    CHECK(regs.pc == control + 12);
    step_at(code);
    CHECK(regs.gpr[3] == 3);
    step_at(same_set);
    CHECK(regs.gpr[3] == 4);
    regs.msr = 0;
    cached.bus.Write32(code, D(14, 3, 0, 5));
    regs.gpr[5] = 0x8800;
    regs.gpr[6] = 0x8000;
    step_at(control);
    step_at(code);
    CHECK(regs.gpr[3] == 3);
    step_at(control + 4);
    step_at(code);
    CHECK(regs.gpr[3] == 5);

    cached.cpu.Reset(true);
    regs.gpr[5] = 0xa000; // Lock preserves hits and bypasses on misses.
    step_at(control);
    cached.bus.Write32(code, D(14, 3, 0, 6));
    step_at(code);
    CHECK(regs.gpr[3] == 5);
    cached.bus.Write32(data, D(14, 3, 0, 7));
    step_at(data);
    CHECK(regs.gpr[3] == 7);
    cached.bus.Write32(data, D(14, 3, 0, 8));
    step_at(data);
    CHECK(regs.gpr[3] == 8);
    cached.cpu.Reset();
    regs.gpr[5] = 0x8000;
    step_at(control);
    step_at(code);
    CHECK(regs.gpr[3] == 6);

    // A cache-inhibited BAT mapping bypasses even a resident physical line.
    constexpr u32 effective = 0x90000000;
    regs.ibat[0] = effective | 2U;
    regs.ibat[1] = mem::kSdramBase | 0x22U;
    regs.msr = 0x20;
    cached.bus.Write32(code, D(14, 3, 0, 9));
    step_at(effective + 0x1000);
    CHECK(regs.gpr[3] == 9);
    // ------------------------------------------------------------------
    // Milestone 19: PPC602 data cache, DMA snooping, debug/trace SPRs
    // ------------------------------------------------------------------
    // Data cache hit/miss, dirty cast-out writeback, and full-index thrash.
    {
        DataCacheFixture cache;
        const u32 line = mem::kSdramBase + 0x8000;
        cache.bus.Write32(line, 0x11111111);
        CHECK(cache.Load(line) == 0x11111111);
        cache.bus.Write32(line, 0x22222222); // bypasses the CPU cache
        CHECK(cache.Load(line) == 0x11111111);
        cache.Store(line, 0x33333333);
        CHECK(cache.bus.Read32(line) == 0x22222222); // still modified in cache
        for (u32 i = 0; i < 128; ++i) CHECK(cache.Load(line + 0x1000 + i * 32) == 0);
        CHECK(cache.bus.Read32(line) == 0x33333333); // LRU cast-out wrote it back
    }
    // dcbf writes back and invalidates; dcbst writes back and keeps the block.
    {
        DataCacheFixture cache;
        const u32 line = mem::kSdramBase + 0x8000;
        cache.bus.Write32(line, 0xAAAAAAAA);
        cache.bus.Write32(line + 4, 0x11111111);
        CHECK(cache.Load(line) == 0xAAAAAAAA);
        cache.Store(line + 4, 0xBBBBBBBB);
        cache.Dcbf(line + 7);
        CHECK(cache.bus.Read32(line) == 0xAAAAAAAA);
        CHECK(cache.bus.Read32(line + 4) == 0xBBBBBBBB);
        cache.bus.Write32(line, 0xCCCCCCCC);
        CHECK(cache.Load(line) == 0xCCCCCCCC); // line was invalidated
        cache.Dcbi(line);

        cache.s().msr = 0x2000;
        cache.bus.Write32(line, 0x11111111);
        CHECK(cache.Load(line) == 0x11111111);
        cache.Store(line + 4, 0x22222222);
        cache.Dcbst(line);
        CHECK(cache.bus.Read32(line + 4) == 0x22222222);
        cache.bus.Write32(line + 4, 0x33333333);
        CHECK(cache.Load(line + 4) == 0x22222222); // dcbst left the block valid
        cache.Dcbi(line);
        CHECK(cache.Load(line + 4) == 0x33333333); // dcbi dropped it

        // dcbi discards modified data instead of writing it back.
        cache.Dcbi(line);
        cache.bus.Write32(line, 0xAAAAAAAA);
        CHECK(cache.Load(line) == 0xAAAAAAAA);
        cache.Store(line, 0xBBBBBBBB);
        CHECK(cache.bus.Read32(line) == 0xAAAAAAAA);
        cache.Dcbi(line);
        CHECK(cache.bus.Read32(line) == 0xAAAAAAAA);
        CHECK(cache.Load(line) == 0xAAAAAAAA);
    }
    // dcbz establishes a 32-byte zero block without fetching it from memory.
    {
        DataCacheFixture cache;
        const u32 line = mem::kSdramBase + 0x8000;
        cache.bus.Write32(line, 0xFFFFFFFF);
        cache.bus.Write32(line + 28, 0xFFFFFFFF);
        cache.bus.Write32(line + 32, 0xFFFFFFFF);
        CHECK(cache.Load(line) == 0xFFFFFFFF);
        cache.Dcbz(line + 8);
        CHECK(cache.Load(line) == 0);
        CHECK(cache.Load(line + 28) == 0);
        CHECK(cache.bus.Read32(line) == 0xFFFFFFFF); // not written back yet
        CHECK(cache.Load(line + 32) == 0xFFFFFFFF);  // next block untouched
        cache.Dcbf(line);
        CHECK(cache.bus.Read32(line) == 0);
        CHECK(cache.bus.Read32(line + 28) == 0);
    }
    // HID0[DCE] gates the cache; HID0[DCFI] strobes a destructive invalidate.
    {
        DataCacheFixture cache;
        const u32 line = mem::kSdramBase + 0x8000;
        cache.s().hid0 = 0;
        cache.bus.Write32(line, 0x1000);
        CHECK(cache.Load(line) == 0x1000);
        cache.bus.Write32(line, 0x2000);
        CHECK(cache.Load(line) == 0x2000); // disabled cache is bypassed
        cache.s().hid0 = kHidDce;
        CHECK(cache.Load(line) == 0x2000);
        cache.bus.Write32(line, 0x3000);
        CHECK(cache.Load(line) == 0x2000); // now resident
        cache.Store(line, 0x4000);
        cache.WriteHid0(kHidDce | kHidDcfi); // set pulse
        cache.WriteHid0(kHidDce);            // clear pulse: invalidate, no writeback
        CHECK(cache.bus.Read32(line) == 0x3000);
        CHECK(cache.Load(line) == 0x3000);
    }
    // HID0[DLOCK]: hits are serviced, misses bypass the cache.
    {
        DataCacheFixture cache;
        const u32 line = mem::kSdramBase + 0x8000;
        const u32 other = mem::kSdramBase + 0xA000;
        cache.bus.Write32(line, 0x1111);
        CHECK(cache.Load(line) == 0x1111);
        cache.Store(line + 4, 0x2222);
        cache.s().hid0 = kHidDce | kHidDlock;
        cache.bus.Write32(line + 4, 0x3333);
        CHECK(cache.Load(line + 4) == 0x2222); // hits still use the locked cache
        cache.bus.Write32(other, 0x4444);
        CHECK(cache.Load(other) == 0x4444);
        cache.bus.Write32(other, 0x5555);
        CHECK(cache.Load(other) == 0x5555); // a locked miss is caching-inhibited
        cache.Dcbz(other);                  // ...and dcbz takes an alignment exception
        CHECK(cache.s().pc == 0x600);
    }
    // HID0[WIMG] supplies real-mode attributes: W is write-through, I inhibits.
    {
        DataCacheFixture cache;
        const u32 line = mem::kSdramBase + 0x8000;
        cache.s().hid0 = kHidDce | kWimgW;
        cache.Store(line, 0x1111);
        CHECK(cache.bus.Read32(line) == 0x1111);
        CHECK(cache.Load(line) == 0x1111);
        cache.bus.Write32(line, 0x2222);
        CHECK(cache.Load(line) == 0x1111); // loads are still cached
        cache.Dcbi(line);
        CHECK(cache.Load(line) == 0x2222);
        cache.Store(line + 0x100, 0x3333);
        CHECK(cache.bus.Read32(line + 0x100) == 0x3333);
        cache.bus.Write32(line + 0x100, 0x4444);
        CHECK(cache.Load(line + 0x100) == 0x4444); // write-through miss did not allocate

        cache.s().msr = 0x2000;
        cache.s().hid0 = kHidDce | kWimgI;
        cache.bus.Write32(line, 0xAAAA);
        CHECK(cache.Load(line) == 0xAAAA);
        cache.bus.Write32(line, 0xBBBB);
        CHECK(cache.Load(line) == 0xBBBB); // inhibited: always from memory
        cache.Store(line, 0xCCCC);
        CHECK(cache.bus.Read32(line) == 0xCCCC);
    }
    // BAT WIMG: write-through and caching-inhibited pages on the translated path.
    {
        DataCacheFixture cache;
        const u32 effective = 0x80000000;
        const u32 physical = mem::kSdramBase + 0x2000;
        cache.s().msr = 0x2000 | 0x10; // MSR[DR]
        cache.s().dbat[0] = effective | 2U;
        cache.s().dbat[1] = mem::kSdramBase | (kWimgW << 3U) | 2U;
        cache.bus.Write32(physical, 0x1111);
        cache.Store(effective + 0x2000, 0x2222);
        CHECK(cache.bus.Read32(physical) == 0x2222);
        cache.s().dbat[1] = mem::kSdramBase | (kWimgI << 3U) | 2U;
        cache.bus.Write32(physical, 0x3333);
        CHECK(cache.Load(effective + 0x2000) == 0x3333);
        cache.bus.Write32(physical, 0x4444);
        CHECK(cache.Load(effective + 0x2000) == 0x4444);
    }
    // Master/slave MEI coherency when M = 1, and no snooping when M = 0.
    {
        DualCacheFixture dual;
        const u32 line = mem::kSdramBase + 0x8000;
        dual.bus.Write32(line, 0x11111111);
        CHECK(DualCacheFixture::Load(dual.master, dual.bus, line) == 0x11111111);
        CHECK(DualCacheFixture::Load(dual.slave, dual.bus, line) == 0x11111111);
        DualCacheFixture::Store(dual.slave, dual.bus, line, 0x22222222);
        CHECK(dual.bus.Read32(line) == 0x11111111); // still modified in slave cache
        CHECK(DualCacheFixture::Load(dual.master, dual.bus, line) == 0x22222222);
        CHECK(dual.bus.Read32(line) == 0x22222222); // snoop pushed the dirty block
        DualCacheFixture::Store(dual.master, dual.bus, line + 4, 0x33333333);
        CHECK(DualCacheFixture::Load(dual.slave, dual.bus, line + 4) == 0x33333333);

        const u32 other = mem::kSdramBase + 0xC000;
        dual.master.MutableState().hid0 = kHidDce;
        dual.slave.MutableState().hid0 = kHidDce;
        dual.bus.Write32(other, 0xAAAAAAAA);
        CHECK(DualCacheFixture::Load(dual.master, dual.bus, other) == 0xAAAAAAAA);
        CHECK(DualCacheFixture::Load(dual.slave, dual.bus, other) == 0xAAAAAAAA);
        DualCacheFixture::Store(dual.slave, dual.bus, other, 0xBBBBBBBB);
        CHECK(DualCacheFixture::Load(dual.master, dual.bus, other) == 0xAAAAAAAA);
        CHECK(dual.bus.Read32(other) == 0xAAAAAAAA); // M = 0: no hardware coherency

        // dcbi/dcbf/dcbst act only on the local cache (the 602 does not
        // broadcast cache-management instructions).
        const u32 local = mem::kSdramBase + 0xE000;
        dual.bus.Write32(local, 0x11111111);
        CHECK(DualCacheFixture::Load(dual.master, dual.bus, local) == 0x11111111);
        CHECK(DualCacheFixture::Load(dual.slave, dual.bus, local) == 0x11111111);
        WriteBe32(dual.bus.SdramPointer(code, 4), X(470, 0, 3, 0)); // dcbi 0,r3
        dual.master.MutableState().gpr[3] = local;
        dual.master.MutableState().pc = code;
        dual.master.Step();
        dual.bus.Write32(local, 0x22222222);
        CHECK(DualCacheFixture::Load(dual.master, dual.bus, local) == 0x22222222);
        CHECK(DualCacheFixture::Load(dual.slave, dual.bus, local) == 0x11111111);
    }
    // DMA writes are snooped: stale blocks are dropped, modified data pushed.
    {
        DataCacheFixture cache;
        const u32 line = mem::kSdramBase + 0x8000;
        cache.bus.Write32(line, 0x11111111);
        cache.bus.Write32(line + 4, 0x11111111);
        CHECK(cache.Load(line) == 0x11111111);
        cache.Store(line + 4, 0x22222222);
        cache.bus.DmaWrite(line, 4); // device is about to write the first word
        CHECK(cache.bus.Read32(line + 4) == 0x22222222); // dirty data was pushed
        cache.bus.Write32(line, 0x33333333);
        CHECK(cache.Load(line) == 0x33333333); // stale block was invalidated
        CHECK(cache.Load(line + 4) == 0x22222222);
    }
    // IABR breakpoint is taken before the matching instruction executes.
    {
        DataCacheFixture cache;
        const u32 target = code + 0x100;
        cache.bus.Write32(target, D(14, 3, 0, 0x1234)); // li r3,0x1234
        cache.s().gpr[3] = 0;
        cache.s().iabr = (target & 0xFFFFFFFCU) | 0x2U; // IE
        cache.StepAt(target);
        CHECK(cache.s().pc == 0x1300 && cache.s().srr0 == target);
        CHECK(cache.s().gpr[3] == 0);
        CHECK(cache.s().srr1 == 0x2000);
        // Clearing IE disables the comparison.
        cache.s().msr = 0x2000;
        cache.s().iabr = target & 0xFFFFFFFCU;
        cache.StepAt(target);
        CHECK(cache.s().pc == target + 4 && cache.s().gpr[3] == 0x1234);
        // IABR[31] is ignored by the 602.
        cache.s().msr = 0x2000;
        cache.s().gpr[3] = 0;
        cache.s().iabr = (target & 0xFFFFFFFCU) | 0x3U;
        cache.StepAt(target);
        CHECK(cache.s().pc == 0x1300 && cache.s().srr0 == target);
        // MSR[IP] selects the 0xFFF0_xxxx vector prefix.
        cache.s().msr = 0x2040;
        cache.s().gpr[3] = 0;
        cache.s().iabr = (target & 0xFFFFFFFCU) | 0x2U;
        cache.StepAt(target);
        CHECK(cache.s().pc == 0xFFF01300 && cache.s().srr0 == target);
    }
    // DABR read/write breakpoints raise DSI with DSISR[DABR] and DAR.
    {
        DataCacheFixture cache;
        const u32 target = mem::kSdramBase + 0x2000;
        cache.bus.Write32(target, 0x11111111);
        cache.s().dabr = (target & 0xFFFFFFF8U) | 0x1U; // DR
        cache.s().gpr[3] = target;
        cache.Exec(D(32, 4, 3, 0)); // lwz r4,0(r3)
        CHECK(cache.s().pc == 0x300 && cache.s().dar == target);
        CHECK(cache.s().dsisr == 0x00400000U && cache.s().gpr[4] == 0);

        cache.s().msr = 0x2000;
        cache.s().dabr = (target & 0xFFFFFFF8U) | 0x2U; // DW
        cache.s().gpr[3] = target;
        cache.s().gpr[4] = 0x55555555;
        cache.Exec(D(36, 4, 3, 0)); // stw r4,0(r3)
        CHECK(cache.s().pc == 0x300 && cache.s().dar == target);
        CHECK(cache.s().dsisr == 0x02400000U);
        CHECK(cache.bus.Read32(target) == 0x11111111); // access did not happen

        cache.s().msr = 0x2000;
        cache.s().gpr[3] = target;
        cache.s().gpr[4] = 0;
        cache.Exec(D(32, 4, 3, 0)); // a DW-only breakpoint ignores loads
        CHECK(cache.s().gpr[4] == 0x11111111);
        // Address bits 29-31 are ignored; non-matching addresses do not fire.
        cache.s().msr = 0x2000;
        cache.s().dabr = ((target + 8) & 0xFFFFFFF8U) | 0x3U;
        cache.s().gpr[3] = target;
        cache.s().gpr[4] = 0;
        cache.Exec(D(32, 4, 3, 0));
        CHECK(cache.s().pc == code + 4 && cache.s().gpr[4] == 0x11111111);
    }
    // MSR[SE] single-step trace, with the 602's isync/rfi/sc/trap exclusions.
    {
        DataCacheFixture cache;
        cache.s().msr = 0x2400;
        cache.Exec(0x60000000); // nop
        CHECK(cache.s().pc == 0xD00 && cache.s().srr0 == code + 4);
        CHECK((cache.s().msr & 0x400U) == 0);
        cache.s().msr = 0x2400;
        cache.Exec((19U << 26U) | (150U << 1U)); // isync
        CHECK(cache.s().pc == code + 4 && (cache.s().msr & 0x400U) != 0);
        const u32 target = code + 0x80;
        cache.s().msr = 0x2400;
        cache.s().srr0 = target;
        cache.s().srr1 = 0x2000;
        cache.Exec((19U << 26U) | (50U << 1U)); // rfi
        CHECK(cache.s().pc == target && (cache.s().msr & 0x400U) == 0);
        cache.s().msr = 0x2400;
        cache.Exec(17U << 26U); // sc
        CHECK(cache.s().pc == 0xC00 && cache.s().srr0 == code + 4);
        cache.s().msr = 0x2400;
        cache.Exec(D(31, 31, 0, 0) | (4U << 1U)); // tw (traps)
        CHECK(cache.s().pc == 0x700 && (cache.s().srr1 & 0x20000U) != 0);
    }
    // MSR[BE] branch trace.
    {
        DataCacheFixture cache;
        cache.s().msr = 0x2200;
        cache.Exec((18U << 26U) | 8U); // b +8
        CHECK(cache.s().pc == 0xD00 && cache.s().srr0 == code + 8);
        CHECK((cache.s().msr & 0x200U) == 0);
        cache.s().msr = 0x2200;
        cache.Exec(0x60000000); // non-branch: no trace
        CHECK(cache.s().pc == code + 4);
        const u32 target = code + 0x40;
        cache.s().msr = 0x2200;
        cache.s().lr = target;
        cache.Exec((19U << 26U) | (20U << 21U) | (16U << 1U)); // blr
        CHECK(cache.s().pc == 0xD00 && cache.s().srr0 == target);
    }
    // dcbz exception priorities and dcbi supervisor-only behaviour.
    {
        DataCacheFixture cache;
        const u32 line = mem::kSdramBase + 0x8000;
        cache.bus.Write32(line, 0xFFFFFFFF);
        cache.s().hid0 = 0;
        cache.Dcbz(line);
        CHECK(cache.s().pc == 0x600); // cache disabled
        CHECK(cache.bus.Read32(line) == 0xFFFFFFFF);
        cache.s().msr = 0x2000;
        cache.s().hid0 = kHidDce | kWimgW;
        cache.Dcbz(line);
        CHECK(cache.s().pc == 0x600); // write-through page
        CHECK(cache.bus.Read32(line) == 0xFFFFFFFF);
        cache.s().msr = 0x2000;
        cache.s().hid0 = kHidDce | kWimgI;
        cache.Dcbz(line);
        CHECK(cache.s().pc == 0x600); // caching-inhibited page
        CHECK(cache.bus.Read32(line) == 0xFFFFFFFF);
        cache.s().msr = 0x2000;
        cache.s().hid0 = kHidDce;
        cache.Dcbz(line);
        CHECK(cache.s().pc == code + 4);

        cache.s().msr = 0x2000 | 0x4000; // problem state
        cache.Dcbi(line);
        CHECK(cache.s().pc == 0x700 && (cache.s().srr1 & 0x40000U) != 0);
        cache.s().msr = 0x2000 | 0x4000;
        cache.Dcbf(line);
        CHECK(cache.s().pc == code + 4);
    }
    // dcbt/dcbtst hints are no-ops when the address cannot be translated.
    {
        DataCacheFixture cache;
        cache.s().msr = 0x2000 | 0x10; // MSR[DR] with no BAT/TLB entry
        cache.CacheOp(278, 0xABCD0000); // dcbt
        CHECK(cache.s().pc == code + 4 && cache.s().dar == 0);
        cache.CacheOp(246, 0xABCD0000); // dcbtst
        CHECK(cache.s().pc == code + 4 && cache.s().dar == 0);
        cache.s().msr = 0x2000;
        const u32 line = mem::kSdramBase + 0x8000;
        cache.bus.Write32(line, 0x11223344);
        cache.CacheOp(278, line);      // mapped prefetch is allowed
        CHECK(cache.s().pc == code + 4);
        CHECK(cache.Load(line) == 0x11223344);
    }
    // Cache-control instructions operate even while HID0[DCE] is clear.
    {
        DataCacheFixture cache;
        const u32 line = mem::kSdramBase + 0x8000;
        cache.bus.Write32(line, 0x11111111);
        CHECK(cache.Load(line) == 0x11111111);
        cache.Store(line + 4, 0x22222222);
        cache.s().hid0 = 0;
        cache.bus.Write32(line + 4, 0x33333333);
        cache.Dcbf(line);
        CHECK(cache.bus.Read32(line + 4) == 0x22222222);
    }
    // Cross-line integer, string, multiple and word-aligned doubleword accesses.
    {
        DataCacheFixture cache;
        const u32 line = data + 0x1000;
        for (unsigned width : {1U, 2U, 4U}) {
            for (u32 offset = 25; offset < 34; ++offset) {
                cache.s().gpr[3] = line + offset;
                cache.s().gpr[4] = 0x12345678;
                cache.Exec(D(width == 1 ? 38U : width == 2 ? 44U : 36U, 4, 3, 0));
                cache.Exec(D(width == 1 ? 34U : width == 2 ? 40U : 32U, 5, 3, 0));
                CHECK(cache.s().gpr[5] == (0x12345678U & (0xFFFFFFFFU >> ((4U - width) * 8U))));
            }
        }
        cache.s().gpr[3] = line + 28;
        cache.s().gpr[30] = 0x11223344;
        cache.s().gpr[31] = 0x55667788;
        cache.Exec(D(47, 30, 3, 0)); // stmw
        cache.s().gpr[30] = cache.s().gpr[31] = 0;
        cache.Exec(D(46, 30, 3, 0)); // lmw
        CHECK(cache.s().gpr[30] == 0x11223344 && cache.s().gpr[31] == 0x55667788);
        cache.Exec(X(725, 30, 3, 8)); // stswi
        cache.s().gpr[30] = cache.s().gpr[31] = 0;
        cache.Exec(X(597, 30, 3, 8)); // lswi
        CHECK(cache.s().gpr[30] == 0x11223344 && cache.s().gpr[31] == 0x55667788);
        cache.s().fpr[1] = 1.5F;
        cache.Exec(D(54, 1, 3, 0)); // stfd at offset 28 crosses the cache line
        cache.Exec(D(50, 2, 3, 0)); // lfd
        CHECK(cache.s().pc == code + 4 && cache.s().fpr[2] == 1.5F);
        cache.Dcbf(line);
        cache.Dcbf(line + 32);
        CHECK(cache.bus.Read64(line + 28) == std::bit_cast<u64>(1.5));
        for (unsigned op : {46U, 47U, 48U, 50U, 52U, 54U}) {
            cache.s().msr = 0x2400; // an alignment fault must suppress trace
            cache.s().gpr[3] = line + 1;
            cache.Exec(D(op, 4, 3, 0));
            CHECK(cache.s().pc == 0x600 && cache.s().srr0 == code);
        }
    }
    // Write-through aliases preserve modifications elsewhere in the block.
    {
        DataCacheFixture cache;
        cache.Store(data, 0x11111111);
        cache.s().hid0 |= kWimgW;
        cache.Store(data + 4, 0x22222222);
        cache.Dcbf(data);
        CHECK(cache.bus.Read32(data) == 0x11111111);
        CHECK(cache.bus.Read32(data + 4) == 0x22222222);
    }
    // M controls the requesting transaction, never the remote tag lookup.
    {
        DualCacheFixture dual;
        dual.slave.MutableState().hid0 = kHidDce;
        DualCacheFixture::Store(dual.slave, dual.bus, data, 0x11223344);
        CHECK(dual.bus.DmaSnoopNeeded(data, 4, false));
        CHECK(dual.bus.Read32(data) == 0); // The probe leaves the slave's dirty line alone.
        CHECK(DualCacheFixture::Load(dual.master, dual.bus, data) == 0x11223344);
        DualCacheFixture::Store(dual.slave, dual.bus, data + 4, 0x55667788);
        dual.master.MutableState().hid0 |= kWimgI;
        CHECK(DualCacheFixture::Load(dual.master, dual.bus, data + 4) == 0x55667788);
        // The cache-inhibited snoop cleaned, but did not invalidate, the remote line.
        dual.bus.Write32(data + 4, 0);
        CHECK(DualCacheFixture::Load(dual.slave, dual.bus, data + 4) == 0x55667788);
    }
    // DMA range handling, disabled snooping and reset; large ranges stay bounded.
    {
        DataCacheFixture cache;
        const u32 edge = mem::kSdramBase + mem::kSdram8MiB - 32;
        for (u32 line : {data, data + 32, edge}) cache.Store(line, line);
        const auto generation = cache.bus.WriteGeneration();
        CHECK(!cache.bus.DmaSnoopNeeded(data, 0, true));
        CHECK(!cache.bus.DmaSnoopNeeded(data - 2, 2, true));
        CHECK(cache.bus.DmaSnoopNeeded(data + 31, 2, false));
        cache.bus.DmaWrite(data, 0);
        cache.bus.DmaRead(data, 0);
        CHECK(cache.bus.WriteGeneration() == generation && cache.bus.Read32(data) == 0);
        cache.bus.DmaRead(data + 1, 32);
        CHECK(cache.bus.Read32(data) == data && cache.bus.Read32(data + 32) == data + 32);
        CHECK(!cache.bus.DmaSnoopNeeded(data + 31, 2, false));
        CHECK(cache.bus.DmaSnoopNeeded(data + 31, 2, true)); // Clean but still resident.
        cache.bus.DmaWrite(edge + 31, 2); // partial overlap at end of installed RAM
        CHECK(cache.bus.Read32(edge) == edge);
        cache.Store(data, 0x55);
        cache.bus.DmaWrite(0xFFFFFFF0U, 0xFFFFFFFFU); // no wrap to SDRAM
        CHECK(cache.bus.Read32(data) == data);
        cache.bus.DmaWrite(0, 0xFFFFFFFFU); // covers all RAM, not billions of tag probes
        CHECK(cache.bus.Read32(data) == 0x55);
        cache.Store(data, 0x66);
        cache.s().hid0 = 0;
        CHECK(!cache.bus.DmaSnoopNeeded(data, 4, true));
        cache.bus.DmaWrite(data, 4);
        CHECK(cache.bus.Read32(data) == 0x55);
        cache.s().hid0 = kHidDce;
        CHECK(cache.Load(data) == 0x66);
        cache.cpu.Reset();
        cache.s().msr = 0x2000;
        cache.s().hid0 = kHidDce;
        CHECK(cache.Load(data) == 0x55); // reset discarded dirty tags
    }
    // Fetch faults outrank IABR; debug exceptions save only MSR[16:31].
    {
        DataCacheFixture cache;
        cache.s().iabr = code | 2U;
        cache.s().msr = 0x2020;
        cache.StepAt(code);
        CHECK(cache.s().pc == 0x1000 && cache.s().srr0 == code);
        cache.s().msr = 0x80A00000U;
        cache.s().ibr = 0x12340000;
        cache.StepAt(code);
        CHECK(cache.s().pc == 0x12341300 && cache.s().srr1 == 0);
        cache.s().iabr = 0;
        cache.s().msr = 0x80A00400U;
        cache.Exec(0x60000000);
        CHECK(cache.s().pc == 0x12340D00 && cache.s().srr1 == 0x400);
        for (u32 op : {D(32, 4, 3, 0), 0U}) {
            cache.s().msr = 0x2410;
            cache.s().gpr[3] = 0x90000000;
            cache.Exec(op);
            CHECK(cache.s().pc == (0x12340000U | (op == 0 ? 0x700U : 0x1100U)));
            CHECK(cache.s().srr0 == code);
        }
    }
    // TLB WIMG and dcbz priority: BAT failure/miss, alignment, TLB protection.
    {
        DataCacheFixture cache;
        const u32 ea = 0x90001000;
        cache.s().sr[9] = 1;
        cache.s().gpr[6] = ea;
        cache.s().mmu[6] = data | 3U | (kWimgI << 3U); // read-only, inhibited
        cache.Exec(X(978, 0, 0, 6)); // tlbld
        cache.s().msr = 0x2010;
        cache.Dcbz(ea);
        CHECK(cache.s().pc == 0x600 && cache.s().dar == ea);
        cache.s().msr = 0x2000;
        cache.s().mmu[6] = data | 3U; // cacheable, read-only
        cache.Exec(X(978, 0, 0, 6));
        cache.s().msr = 0x2010;
        cache.Dcbz(ea);
        CHECK(cache.s().pc == 0x300);
        cache.s().msr = 0x2010;
        cache.s().hid0 = 0;
        cache.Dcbz(ea);
        CHECK(cache.s().pc == 0x600);
        cache.s().msr = 0x2010;
        cache.Dcbz(ea + 0x1000);
        CHECK(cache.s().pc == 0x1200); // translation miss outranks disabled cache
        cache.s().msr = 0x2010;
        cache.s().dbat[0] = 0x90000002;
        cache.s().dbat[1] = mem::kSdramBase | 3U;
        cache.Dcbz(ea);
        CHECK(cache.s().pc == 0x300); // BAT protection outranks disabled cache
    }
    // TLB slot invariants: tlbld/tlbli place entries by EA bits, so every slot
    // must translate its own page, including the last word of the page.
    {
        DataCacheFixture cache;
        auto &st = cache.s();
        st.sr[9] = 0x40000000U | 0x123U;
        for (unsigned slot = 0; slot < 32; ++slot) {
            const u32 ea = 0x90000000U + (slot << 12U);
            const u32 pa = mem::kSdramBase + 0x200000U + (slot << 12U);
            st.gpr[6] = ea;
            st.mmu[6] = pa | 2U;
            cache.Exec(X(978, 0, 0, 6));  // tlbld
            cache.Exec(X(1010, 0, 0, 6)); // tlbli
            WriteBe32(cache.bus.SdramPointer(pa, 4), 0x100U + slot);
            WriteBe32(cache.bus.SdramPointer(pa + 0xFFC, 4), 0x200U + slot);
            WriteBe32(cache.bus.SdramPointer(pa + 0x800, 4), D(14, 5, 0, 0x300U + slot));
        }
        st.msr = 0x2010; // MSR[DR]
        for (unsigned slot = 0; slot < 32; ++slot) {
            const u32 ea = 0x90000000U + (slot << 12U);
            CHECK(cache.Load(ea) == 0x100U + slot);
            CHECK(cache.Load(ea + 0xFFC) == 0x200U + slot);
        }
        for (unsigned slot = 0; slot < 32; ++slot) {
            const u32 ea = 0x90000000U + (slot << 12U);
            st.msr = 0x2020; // MSR[IR]
            st.pc = ea + 0x800;
            cache.cpu.Step();
            CHECK(st.gpr[5] == 0x300U + slot && st.pc == ea + 0x804U);
        }
        st.msr = 0x2010;
        (void)cache.Load(0x90020000U); // wraps into slot 0: stale address must miss
        CHECK(st.pc == 0x1100 && st.mmu[0] == 0x90020000U);
        st.msr = 0x2020;
        st.pc = 0x90020000U;
        cache.cpu.Step();
        CHECK(st.pc == 0x1000 && st.mmu[4] == 0x90020000U);
    }
    // A colliding normal entry replaces the previous page, and stale VSIDs miss.
    {
        DataCacheFixture cache;
        auto &st = cache.s();
        st.sr[9] = 0x40000000U | 0x123U;
        st.gpr[6] = 0x90001000U; // page 1
        st.mmu[6] = (mem::kSdramBase + 0x201000U) | 2U;
        cache.Exec(X(978, 0, 0, 6));
        st.gpr[6] = 0x90021000U; // page 0x21 also selects slot 1
        st.mmu[6] = (mem::kSdramBase + 0x211000U) | 2U;
        cache.Exec(X(978, 0, 0, 6));
        WriteBe32(cache.bus.SdramPointer(mem::kSdramBase + 0x201000U, 4), 0xAAAAU);
        WriteBe32(cache.bus.SdramPointer(mem::kSdramBase + 0x211000U, 4), 0xBBBBU);
        st.msr = 0x2010;
        CHECK(cache.Load(0x90021000U) == 0xBBBBU);
        (void)cache.Load(0x90001000U);
        CHECK(st.pc == 0x1100);
        st.msr = 0x2010;
        st.gpr[6] = 0x90022000U;
        st.mmu[6] = (mem::kSdramBase + 0x221000U) | 2U;
        cache.Exec(X(978, 0, 0, 6));
        WriteBe32(cache.bus.SdramPointer(mem::kSdramBase + 0x221000U, 4), 0xCCCCU);
        CHECK(cache.Load(0x90022000U) == 0xCCCCU);
        st.sr[9] = 0x40000000U | 0x456U; // same key, different VSID
        (void)cache.Load(0x90022000U);
        CHECK(st.pc == 0x1100);
        st.msr = 0x2010;
        st.sr[9] = 0x40000000U | 0x123U;
        CHECK(cache.Load(0x90022000U) == 0xCCCCU);
    }
    // A normal entry must not satisfy a protection-only probe, and vice versa,
    // even when the shared slot, 128 KiB address and VSID all agree.
    {
        DataCacheFixture cache;
        auto &st = cache.s();
        const u32 ea = mem::kSdramBase; // 128 KiB aligned and slot 0 in both modes
        st.sr[4] = 0x40000000U | 0x123U; // normal segment for SR4, same VSID
        st.sr[0] = 0x123U;               // protection-only segment
        st.gpr[6] = ea;
        st.mmu[6] = (mem::kSdramBase + 0x230000U) | 2U;
        cache.Exec(X(978, 0, 0, 6)); // normal entry
        WriteBe32(cache.bus.SdramPointer(mem::kSdramBase + 0x230000U, 4), 0xE1U);
        st.hid0 |= 0x80U;
        st.msr = 0x2010;
        (void)cache.Load(ea);
        CHECK(st.pc == 0x1100);
        st.hid0 = kHidDce;
        st.msr = 0x2010;
        CHECK(cache.Load(ea) == 0xE1U);
    }
    {
        DataCacheFixture cache;
        auto &st = cache.s();
        const u32 ea = mem::kSdramBase;
        st.hid0 = kHidDce | 0x80U;
        st.sr[4] = 0x40000000U | 0x123U; // normal segment for SR4, same VSID
        st.sr[0] = 0x123U;
        st.gpr[6] = ea;
        st.mmu[6] = 0x80000003U; // page 0 permitted; pp=3 if read as normal
        cache.Exec(X(978, 0, 0, 6)); // protection-only entry
        WriteBe32(cache.bus.SdramPointer(ea, 4), 0xE2U);
        st.msr = 0x2010;
        CHECK(cache.Load(ea) == 0xE2U);
        st.hid0 = kHidDce;
        (void)cache.Load(ea);
        CHECK(st.pc == 0x1100);
        st.msr = 0x2010;
        st.hid0 = kHidDce | 0x80U;
        CHECK(cache.Load(ea) == 0xE2U);
    }
    // Every protection-only region slot serves identity-mapped loads and
    // fetches; the region after the last slot must miss, not alias.
    {
        DataCacheFixture cache;
        auto &st = cache.s();
        st.hid0 = kHidDce | 0x80U;
        st.sr[0] = 0x123U;
        for (unsigned slot = 0; slot < 32; ++slot) {
            const u32 ea = 0x40200000U + (slot << 17U);
            st.gpr[6] = ea;
            st.mmu[6] = 0xC0000001U; // pages 0, 1 and 31 permitted
            cache.Exec(X(978, 0, 0, 6));  // tlbld
            cache.Exec(X(1010, 0, 0, 6)); // tlbli
            WriteBe32(cache.bus.SdramPointer(ea, 4), 0x300U + slot);
            WriteBe32(cache.bus.SdramPointer(ea + 0x1FFFC, 4), 0x400U + slot);
            WriteBe32(cache.bus.SdramPointer(ea + 0x1000, 4), D(14, 3, 0, 0x500U + slot));
        }
        st.msr = 0x2010;
        for (unsigned slot = 0; slot < 32; ++slot) {
            const u32 ea = 0x40200000U + (slot << 17U);
            CHECK(cache.Load(ea) == 0x300U + slot);
            CHECK(cache.Load(ea + 0x1FFFC) == 0x400U + slot);
            st.msr = 0x2020;
            st.pc = ea + 0x1000;
            cache.cpu.Step();
            CHECK(st.gpr[3] == 0x500U + slot && st.pc == ea + 0x1004U);
            st.msr = 0x2010;
        }
        (void)cache.Load(0x40600000U); // wraps into slot 16 at a new region base
        CHECK(st.pc == 0x1100);
        st.msr = 0x2020;
        st.pc = 0x40600000U;
        cache.cpu.Step();
        CHECK(st.pc == 0x1000 && st.mmu[4] == 0x40600000U);
    }
    // DTLB and ITLB translate the same effective address independently.
    {
        DataCacheFixture cache;
        auto &st = cache.s();
        const u32 ea = 0x90004000U;
        st.sr[9] = 0x40000000U | 0x123U;
        st.gpr[6] = ea;
        st.mmu[6] = (mem::kSdramBase + 0x240000U) | 2U;
        cache.Exec(X(978, 0, 0, 6)); // data -> 0x40240000
        st.gpr[6] = ea;
        st.mmu[6] = (mem::kSdramBase + 0x250000U) | 2U;
        cache.Exec(X(1010, 0, 0, 6)); // instruction -> 0x40250000
        WriteBe32(cache.bus.SdramPointer(mem::kSdramBase + 0x240000U, 4), 0xCAFEU);
        WriteBe32(cache.bus.SdramPointer(mem::kSdramBase + 0x250000U, 4), D(14, 5, 0, 0x66));
        st.msr = 0x2010;
        CHECK(cache.Load(ea) == 0xCAFEU);
        st.msr = 0x2020;
        st.pc = ea;
        cache.cpu.Step();
        CHECK(st.gpr[5] == 0x66 && st.pc == ea + 4U);
    }
    // tlbie, tlbia and both reset flavours discard populated DTLB and ITLB
    // entries, so the same accesses miss afterwards. Soft reset must clear the
    // TLBs even though it preserves the instruction cache.
    enum class Flush { Tlbie, Tlbia, ResetHard, ResetSoft };
    for (const Flush flush : {Flush::Tlbie, Flush::Tlbia, Flush::ResetHard, Flush::ResetSoft}) {
        DataCacheFixture cache;
        auto &st = cache.s();
        const u32 ed = 0x90005000U, ei = 0x90006000U;
        const u32 pd = mem::kSdramBase + 0x260000U, pi = mem::kSdramBase + 0x270000U;
        st.sr[9] = 0x40000000U | 0x123U;
        WriteBe32(cache.bus.SdramPointer(pd, 4), 0x5A5AU);
        WriteBe32(cache.bus.SdramPointer(pi, 4), D(14, 5, 0, 0x66));
        st.gpr[6] = ed;
        st.mmu[6] = pd | 2U;
        cache.Exec(X(978, 0, 0, 6)); // data entry
        st.gpr[6] = ei;
        st.mmu[6] = pi | 2U;
        cache.Exec(X(1010, 0, 0, 6)); // instruction entry
        st.msr = 0x2010;
        CHECK(cache.Load(ed) == 0x5A5AU);
        st.msr = 0x2020;
        st.pc = ei;
        cache.cpu.Step();
        CHECK(st.gpr[5] == 0x66 && st.pc == ei + 4U);
        st.msr = 0x2000;
        switch (flush) {
        case Flush::Tlbie: cache.Exec(X(306, 0, 0, 0)); break;
        case Flush::Tlbia: cache.Exec(X(370, 0, 0, 0)); break;
        case Flush::ResetHard: cache.cpu.Reset(); break;
        case Flush::ResetSoft: cache.cpu.Reset(true); break;
        }
        st.sr[9] = 0x40000000U | 0x123U; // refresh after reset cleared SRs
        st.msr = 0x2010;
        (void)cache.Load(ed);
        CHECK(st.pc == 0x1100 && st.mmu[0] == ed);
        st.msr = 0x2020;
        st.pc = ei;
        cache.cpu.Step();
        CHECK(st.pc == 0x1000 && st.mmu[4] == ei);
    }
    // Per-device snoop enable controls must gate cache visibility.
    for (bool global : {false, true}) {
        DataCacheFixture cache;
        Cde cde;
        cde.Reset();
        cde.AttachBus(&cache.bus);
        cache.Store(data, 0x12345678);
        cde.Write32(0x1004, 0x20000000);
        cde.Write32(0x1008, data);
        cde.Write32(0x100c, 4);
        cde.Write32(0x1000, 0x480U | (global ? 0x100U : 0U));
        cde.AdvanceCycles(1);
        CHECK(cache.bus.Read32(data) == (global ? 0x12345678U : 0U));

        Dspp dsp(cache.bus);
        dsp.Reset();
        cache.Store(data + 32, 0x43210000);
        dsp.Write32(0x6070, global ? 8U : 0U);
        dsp.Write32(0x5000, data + 32);
        dsp.Write32(0x5004, 1);
        dsp.Write32(0x5200, 0x80000000);
        dsp.Write32(0x6000, 1);
        CHECK(dsp.Read32(0x1c10) == (global ? 0x4321U : 0U));

        TriangleEngine te(cache.bus);
        constexpr u32 list = data + 0x2000;
        cache.bus.Write32(list, 0x10006440);
        cache.bus.Write32(list + 4, 0);
        cache.Store(list + 4, 0x1234);
        te.Write32(0x28, global ? 1U : 0U);
        te.Write32(8, list);
        te.Write32(0x18, list + 8);
        te.Write32(0xc, 0x21);
        te.AdvanceCycles(4);
        CHECK(te.Read32(0x6440) == (global ? 0x1234U : 0U));
    }
    // A remote coherent store cancels lwarx, even while its data stays dirty.
    {
        DualCacheFixture dual;
        const auto exec = [&](Ppc602 &cpu, u32 op) {
            WriteBe32(dual.bus.SdramPointer(code, 4), op);
            cpu.MutableState().pc = code;
            cpu.Step();
        };
        dual.master.MutableState().gpr[3] = data;
        exec(dual.master, X(20, 4, 3, 0));
        DualCacheFixture::Store(dual.slave, dual.bus, data, 0x1234);
        exec(dual.master, X(150, 4, 3, 0, true));
        CHECK((dual.master.State().cr & 0x20000000U) == 0);
        exec(dual.master, X(20, 4, 3, 0));
        CHECK(dual.master.State().gpr[4] == 0x1234);
        dual.master.MutableState().gpr[4] = 0x5678;
        exec(dual.master, X(150, 4, 3, 0, true));
        CHECK((dual.master.State().cr & 0x20000000U) != 0);
        CHECK(DualCacheFixture::Load(dual.slave, dual.bus, data) == 0x5678);
    }
    return EXIT_SUCCESS;
}
