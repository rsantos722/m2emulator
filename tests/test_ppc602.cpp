#include "m2/bus/memory_map.h"
#include "m2/common/log.h"
#include "m2/cpu/ppc602.h"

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
    f.Exec(X(1014, 0, 3, 6));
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
    return EXIT_SUCCESS;
}
