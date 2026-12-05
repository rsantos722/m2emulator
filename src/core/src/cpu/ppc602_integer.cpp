#include "m2/cpu/ppc602.h"

#include <bit>
#include <limits>

namespace m2 {
namespace {
i32 Signed(u32 v) { return std::bit_cast<i32>(v); }
// PowerPC bits run 0 (most significant) to 31 (least significant), inclusive;
// the range wraps when mb exceeds me.
u32 Mask(unsigned mb, unsigned me) {
    const u32 high = 0xFFFFFFFFU << (31U - me), low = 0xFFFFFFFFU >> mb;
    return mb <= me ? high & low : high | low;
}
} // namespace
bool Ppc602::ExecuteInteger(u32 op) {
    const unsigned p = op >> 26U, d = (op >> 21U) & 31U, a = (op >> 16U) & 31U,
                   b = (op >> 11U) & 31U;
    const u32 av = state_.gpr[a], bv = state_.gpr[b], sv = state_.gpr[d];
    const u32 imm = static_cast<u32>(static_cast<i32>(static_cast<i16>(op & 0xFFFFU)));
    const u32 ca = (state_.xer >> 29U) & 1U;
    auto carry = [&](bool bit) {
        state_.xer = (state_.xer & ~0x20000000U) | (bit ? 0x20000000U : 0U);
    };
    auto overflow = [&](bool bit) {
        state_.xer = (state_.xer & ~0x40000000U) | (bit ? 0xC0000000U : 0U);
    };
    auto compare = [&](u32 x, u32 y, bool logical) {
        const u32 result = x == y ? 2U : (logical ? x < y : Signed(x) < Signed(y)) ? 8U : 4U;
        SetCrField((op >> 23U) & 7U, result | (state_.xer >> 31U));
    };
    u32 result = 0;
    if (p == 10 || p == 11) {
        compare(av, p == 10 ? op & 0xFFFFU : imm, p == 10);
        return true;
    }
    if (p == 7) {
        state_.gpr[d] = static_cast<u32>(static_cast<i64>(Signed(av)) * Signed(imm));
        return true;
    }
    if (p == 8 || p == 12 || p == 13) {
        const u64 sum = static_cast<u64>(p == 8 ? ~av : av) + imm + (p == 8 ? 1U : 0U);
        state_.gpr[d] = static_cast<u32>(sum);
        carry((sum >> 32U) != 0);
        if (p == 13)
            Record(state_.gpr[d]);
        return true;
    }
    if (p == 14 || p == 15) {
        state_.gpr[d] = (a == 0 ? 0U : av) + (p == 15 ? imm << 16U : imm);
        return true;
    }
    if (p >= 24 && p <= 29) {
        const u32 ui = (p & 1U) != 0 ? (op & 0xFFFFU) << 16U : op & 0xFFFFU;
        result = p < 26 ? sv | ui : p < 28 ? sv ^ ui : sv & ui;
        state_.gpr[a] = result;
        if (p >= 28)
            Record(result);
        return true;
    }
    if (p == 20 || p == 21 || p == 23) {
        const u32 mask = Mask((op >> 6U) & 31U, (op >> 1U) & 31U);
        result = std::rotl(sv, static_cast<int>((p == 23 ? bv : b) & 31U)) & mask;
        if (p == 20)
            result |= av & ~mask;
        state_.gpr[a] = result;
        if ((op & 1U) != 0)
            Record(result);
        return true;
    }
    if (p != 31)
        return false;
    const unsigned xo = (op >> 1U) & 1023U;
    if (xo == 0 || xo == 32) {
        compare(av, bv, xo == 32);
        return true;
    }
    bool destination_a = false, arithmetic = false;
    switch (xo & 511U) {
    case 8:
    case 10:
    case 40:
    case 104:
    case 136:
    case 138:
    case 200:
    case 202:
    case 232:
    case 234:
    case 266: {
        const unsigned x = xo & 511U;
        u32 lhs = av, rhs = bv, cin = 0;
        bool update_ca = true;
        switch (x) {
        case 8:
            lhs = ~av;
            cin = 1;
            break;
        case 40:
            lhs = ~av;
            cin = 1;
            update_ca = false;
            break;
        case 104:
            lhs = ~av;
            rhs = 0;
            cin = 1;
            update_ca = false;
            break;
        case 136:
            lhs = ~av;
            cin = ca;
            break;
        case 138:
            cin = ca;
            break;
        case 200:
            lhs = ~av;
            rhs = 0;
            cin = ca;
            break;
        case 202:
            rhs = 0;
            cin = ca;
            break;
        case 232:
            lhs = ~av;
            rhs = 0xFFFFFFFFU;
            cin = ca;
            break;
        case 234:
            rhs = 0xFFFFFFFFU;
            cin = ca;
            break;
        case 266:
            update_ca = false;
            break;
        default:
            break;
        }
        const u64 sum = static_cast<u64>(lhs) + rhs + cin;
        result = static_cast<u32>(sum);
        if (update_ca)
            carry((sum >> 32U) != 0);
        if ((op & 0x400U) != 0) {
            const i64 signed_sum = static_cast<i64>(Signed(lhs)) + Signed(rhs) + cin;
            overflow(signed_sum > std::numeric_limits<i32>::max() ||
                     signed_sum < std::numeric_limits<i32>::min());
        }
        arithmetic = true;
        break;
    }
    case 235: {
        const i64 product = static_cast<i64>(Signed(av)) * Signed(bv);
        result = static_cast<u32>(product);
        if ((op & 0x400U) != 0)
            overflow(product != static_cast<i64>(Signed(result)));
        arithmetic = true;
        break;
    }
    case 459:
    case 491: {
        const bool sign = (xo & 511U) == 491;
        const bool invalid = bv == 0 || (sign && av == 0x80000000U && bv == 0xFFFFFFFFU);
        result = invalid ? 0U : sign ? static_cast<u32>(Signed(av) / Signed(bv)) : av / bv;
        if ((op & 0x400U) != 0)
            overflow(invalid);
        arithmetic = true;
        break;
    }
    default:
        break;
    }
    if (!arithmetic) {
        destination_a = true;
        switch (xo) {
        case 11:
            result = static_cast<u32>((static_cast<u64>(av) * bv) >> 32U);
            destination_a = false;
            break;
        case 75:
            result = static_cast<u32>(static_cast<u64>(static_cast<i64>(Signed(av)) * Signed(bv)) >>
                                      32U);
            destination_a = false;
            break;
        case 26:
            result = static_cast<u32>(std::countl_zero(sv));
            break;
        case 28:
            result = sv & bv;
            break;
        case 60:
            result = sv & ~bv;
            break;
        case 124:
            result = ~(sv | bv);
            break;
        case 284:
            result = ~(sv ^ bv);
            break;
        case 316:
            result = sv ^ bv;
            break;
        case 412:
            result = sv | ~bv;
            break;
        case 444:
            result = sv | bv;
            break;
        case 476:
            result = ~(sv & bv);
            break;
        case 922:
            result = static_cast<u32>(static_cast<i32>(static_cast<i16>(sv)));
            break;
        case 954:
            result = static_cast<u32>(static_cast<i32>(static_cast<i8>(sv)));
            break;
        case 24:
            result = (bv & 32U) != 0 ? 0U : sv << (bv & 31U);
            break;
        case 536:
            result = (bv & 32U) != 0 ? 0U : sv >> (bv & 31U);
            break;
        case 792:
        case 824: {
            const unsigned shift = xo == 824 ? b : bv & 63U;
            const bool negative = (sv & 0x80000000U) != 0;
            result =
                shift >= 32 ? (negative ? 0xFFFFFFFFU : 0U) : static_cast<u32>(Signed(sv) >> shift);
            carry(negative && shift != 0 && (shift >= 32 || (sv & ((1U << shift) - 1U)) != 0));
            break;
        }
        default:
            return false;
        }
    }
    state_.gpr[destination_a ? a : d] = result;
    if ((op & 1U) != 0)
        Record(result);
    return true;
}
} // namespace m2
