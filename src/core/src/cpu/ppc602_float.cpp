#include "m2/cpu/ppc602.h"

#include <bit>
#include <cmath>
#include <limits>
namespace m2 {
namespace {
float RoundInteger(float v, u32 mode) {
    switch (mode) {
    case 1:
        return std::trunc(v);
    case 2:
        return std::ceil(v);
    case 3:
        return std::floor(v);
    default: {
        const float lo = std::floor(v), fraction = v - lo;
        return fraction < 0.5F            ? lo
               : fraction > 0.5F          ? lo + 1.0F
               : std::fmod(lo, 2.0F) == 0 ? lo
                                          : lo + 1.0F;
    }
    }
}
} // namespace
bool Ppc602::ExecuteFloat(u32 op) {
    const unsigned p = op >> 26U, d = (op >> 21U) & 31U, a = (op >> 16U) & 31U,
                   b = (op >> 11U) & 31U, c = (op >> 6U) & 31U, xo = (op >> 1U) & 1023U;
    if (p != 59 && p != 63)
        return false;
    if ((state_.msr & 0x2000U) == 0) {
        RaiseException(0x800);
        return true;
    }
    const float av = state_.fpr[a], bv = state_.fpr[b], cv = state_.fpr[c];
    auto record = [&] {
        if ((op & 1U) != 0)
            SetCrField(1, state_.fpscr >> 28U);
    };
    auto flag = [&](u32 f) {
        if ((state_.fpscr & f) != f)
            state_.fpscr |= 0x80000000U;
        state_.fpscr |= f;
    };
    auto summary = [&] {
        constexpr u32 invalid = 0x01F80700U;
        if ((state_.fpscr & invalid) != 0)
            state_.fpscr |= 0x20000000U;
        else
            state_.fpscr &= ~0x20000000U;
        if (((state_.fpscr >> 22U) & state_.fpscr & 0xF8U) != 0)
            state_.fpscr |= 0x40000000U;
        else
            state_.fpscr &= ~0x40000000U;
    };
    float result = 0;
    bool raw = false, classify = true, arithmetic = false;
    bool zero_divide = false;
    if (p == 63) {
        switch (xo) {
        case 0:
        case 32: {
            const bool unordered = std::isnan(av) || std::isnan(bv);
            const u32 cc = unordered ? 1U : av < bv ? 8U : av > bv ? 4U : 2U;
            SetCrField(d >> 2U, cc);
            state_.fpscr = (state_.fpscr & ~0xF000U) | (cc << 12U);
            const auto snan = [](float v) {
                const u32 bits = std::bit_cast<u32>(v);
                return (bits & 0x7F800000U) == 0x7F800000U && (bits & 0x7FFFFFU) != 0 &&
                       (bits & 0x400000U) == 0;
            };
            if (snan(av) || snan(bv))
                flag(0x01000000U);
            if (unordered && xo == 32)
                flag(0x00080000U);
            summary();
            return true;
        }
        case 583:
            result = std::bit_cast<float>(state_.fpscr);
            raw = true;
            classify = false;
            break;
        case 711: {
            const u32 source = std::bit_cast<u32>(bv);
            for (unsigned i = 0; i < 8; ++i)
                if ((op & (0x01000000U >> i)) != 0) {
                    const unsigned shift = 28U - i * 4U;
                    state_.fpscr = (state_.fpscr & ~(15U << shift)) | (source & (15U << shift));
                }
            summary();
            record();
            return true;
        }
        case 134: {
            const unsigned shift = 28U - (d >> 2U) * 4U;
            state_.fpscr = (state_.fpscr & ~(15U << shift)) | (((op >> 12U) & 15U) << shift);
            summary();
            record();
            return true;
        }
        case 38:
            state_.fpscr |= 0x80000000U >> d;
            summary();
            record();
            return true;
        case 70:
            state_.fpscr &= ~(0x80000000U >> d);
            summary();
            record();
            return true;
        case 64: {
            const unsigned shift = 28U - (a >> 2U) * 4U;
            SetCrField(d >> 2U, state_.fpscr >> shift);
            // mcrfs clears exception status bits in the source field, not enables or rounding.
            state_.fpscr &= ~((15U << shift) & 0x9FF80700U);
            summary();
            return true;
        }
        case 72:
            result = bv;
            raw = (state_.lt & (0x80000000U >> b)) != 0;
            classify = false;
            break;
        case 40:
            result = std::bit_cast<float>(std::bit_cast<u32>(bv) ^ 0x80000000U);
            classify = false;
            break;
        case 264:
            result = std::bit_cast<float>(std::bit_cast<u32>(bv) & 0x7FFFFFFFU);
            classify = false;
            break;
        case 136:
            result = std::bit_cast<float>(std::bit_cast<u32>(bv) | 0x80000000U);
            classify = false;
            break;
        case 12:
            result = bv;
            break;
        case 14:
        case 15: {
            const float rounded = RoundInteger(bv, xo == 15 ? 1U : state_.fpscr & 3U);
            u32 integer = 0x80000000U;
            if (!std::isfinite(rounded) || static_cast<double>(rounded) > 2147483647.0 ||
                rounded < -2147483648.0F) {
                if (!std::isnan(rounded) && rounded > 0)
                    integer = 0x7FFFFFFFU;
                flag(0x100U);
            } else {
                integer = static_cast<u32>(static_cast<i32>(rounded));
                if (rounded != bv)
                    flag(0x02000000U);
            }
            result = std::bit_cast<float>(integer);
            raw = true;
            classify = false;
            break;
        }
        default:
            arithmetic = true;
            break;
        }
    } else
        arithmetic = true;
    if (arithmetic) {
        const auto snan = [](float v) {
            const u32 bits = std::bit_cast<u32>(v);
            return (bits & 0x7FC00000U) == 0x7F800000U && (bits & 0x003FFFFFU) != 0;
        };
        const unsigned operation = (op >> 1U) & 31U;
        if (operation != 23 &&
            (snan(bv) ||
             ((operation == 18 || operation == 20 || operation == 21 || operation >= 28) &&
              snan(av)) ||
             ((operation == 25 || operation >= 28) && snan(cv))))
            flag(0x01000000U);
        double exact = 0;
        bool check_rounding = true;

        switch ((op >> 1U) & 31U) {
        case 18:
            exact = static_cast<double>(av) / bv;
            result = av / bv;
            zero_divide = bv == 0 && av != 0 && std::isfinite(av);
            if (av == 0 && bv == 0)
                flag(0x00200000U);
            if (std::isinf(av) && std::isinf(bv))
                flag(0x00400000U);
            break;
        case 20:
            exact = static_cast<double>(av) - bv;
            result = av - bv;
            if (std::isinf(av) && av == bv)
                flag(0x00800000U);
            break;
        case 21:
            exact = static_cast<double>(av) + bv;
            result = av + bv;
            if (std::isinf(av) && av == -bv)
                flag(0x00800000U);
            break;
        case 23:
            check_rounding = false;
            result = av >= 0.0F ? cv : bv;
            break;
        case 24:
            exact = 1.0 / static_cast<double>(bv);
            result = 1.0F / bv;
            zero_divide = bv == 0;
            break;
        case 25:
            exact = static_cast<double>(av) * cv;
            result = av * cv;
            if ((av == 0 && std::isinf(cv)) || (cv == 0 && std::isinf(av)))
                flag(0x00100000U);
            break;
        case 26:
            check_rounding = false;
            result = 1.0F / std::sqrt(bv);
            if (bv < 0)
                flag(0x200U);
            zero_divide = bv == 0;
            break;
        case 28:
            exact = std::fma(static_cast<double>(av), static_cast<double>(cv),
                             -static_cast<double>(bv));
            result = std::fmaf(av, cv, -bv);
            break;
        case 29:
            exact =
                std::fma(static_cast<double>(av), static_cast<double>(cv), static_cast<double>(bv));
            result = std::fmaf(av, cv, bv);
            break;
        case 30:
            exact = -std::fma(static_cast<double>(av), static_cast<double>(cv),
                              -static_cast<double>(bv));
            result = -std::fmaf(av, cv, -bv);
            break;
        case 31:
            exact = -std::fma(static_cast<double>(av), static_cast<double>(cv),
                              static_cast<double>(bv));
            result = -std::fmaf(av, cv, bv);
            break;
        default:
            return false;
        }
        if (operation >= 28) {
            if ((av == 0 && std::isinf(cv)) || (cv == 0 && std::isinf(av)))
                flag(0x00100000U);
            if ((std::isinf(av) || std::isinf(cv)) && std::isinf(bv) &&
                (std::signbit(av * cv) != (std::signbit(bv) != ((operation & 1U) == 0))))
                flag(0x00800000U);
        }
        if (check_rounding && std::isfinite(exact)) {
            const u32 rn = state_.fpscr & 3U;
            const double initial = static_cast<double>(result);
            if (rn != 0 && initial != exact) {
                const bool down = (rn == 1 && exact > 0) || rn == 3;
                const bool up = (rn == 1 && exact < 0) || rn == 2;
                if (down && initial > exact)
                    result = std::nextafter(result, -std::numeric_limits<float>::infinity());
                if (up && initial < exact)
                    result = std::nextafter(result, std::numeric_limits<float>::infinity());
            }
            state_.fpscr &= ~0x00060000U;
            if (static_cast<double>(result) != exact) {
                flag(0x02000000U);
                state_.fpscr |= 0x00020000U;
                if (std::abs(static_cast<double>(result)) > std::abs(exact))
                    state_.fpscr |= 0x00040000U;
                if (std::abs(exact) < std::numeric_limits<float>::min())
                    flag(0x08000000U);
            }
            if (std::abs(exact) > std::numeric_limits<float>::max())
                flag(0x12000000U);
        }
    }
    if (zero_divide) {
        constexpr u32 kFpscrZeroDivideEnable = 0x10U;
        constexpr u32 kMsrFpExceptionModes = 0x900U;
        flag(0x04000000U);
        if ((state_.fpscr & kFpscrZeroDivideEnable) != 0) {
            // ZE suppresses the result. The 602 delivers a precise program
            // exception with the address of the dividing instruction.
            summary();
            if ((state_.msr & kMsrFpExceptionModes) != 0)
                RaiseException(0x700U, 0x00100000U);
            else
                record();
            return true;
        }
    }
    state_.fpr[d] = result;
    state_.sp = (state_.sp & ~(0x80000000U >> d)) | (!raw ? 0x80000000U >> d : 0U);
    state_.lt = (state_.lt & ~(0x80000000U >> d)) | (raw ? 0x80000000U >> d : 0U);
    if (classify) {
        const u32 cc = std::isnan(result)   ? 0x11U
                       : std::isinf(result) ? (std::signbit(result) ? 9U : 5U)
                       : result == 0        ? (std::signbit(result) ? 0x12U : 2U)
                       : std::fpclassify(result) == FP_SUBNORMAL
                           ? (std::signbit(result) ? 0x18U : 0x14U)
                       : std::signbit(result) ? 8U
                                              : 4U;
        state_.fpscr = (state_.fpscr & ~0x1F000U) | (cc << 12U);
    }
    summary();
    record();
    return true;
}
} // namespace m2
