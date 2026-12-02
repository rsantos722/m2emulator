#include "m2/cpu/ppc602.h"

#include <bit>
namespace m2 {
bool Ppc602::ExecuteMemory(u32 op) {
    const unsigned p = op >> 26U, d = (op >> 21U) & 31U, a = (op >> 16U) & 31U,
                   b = (op >> 11U) & 31U, xo = (op >> 1U) & 1023U;
    const u32 base = a == 0 ? 0U : state_.gpr[a];
    const u32 ea =
        base + (p == 31 ? state_.gpr[b] : static_cast<u32>(static_cast<i32>(static_cast<i16>(op))));
    bool store = false, update = false, sign = false, reverse = false, fp = false, wide = false;
    unsigned width = 0;
    if (p >= 32 && p <= 55) {
        if (p == 46 || p == 47) {
            if ((ea & 3U) != 0) {
                state_.dar = ea;
                RaiseException(0x600);
                return true;
            }
            u32 addr = ea;
            for (unsigned r = d; r < 32 && !fault_; ++r, addr += 4) {
                if (p == 47)
                    Store(addr, state_.gpr[r], 4);
                else {
                    const u32 v = static_cast<u32>(Load(addr, 4));
                    if (!fault_)
                        state_.gpr[r] = v;
                }
            }
            return true;
        }
        update = (p & 1U) != 0;
        switch (p & ~1U) {
        case 32:
            width = 4;
            break;
        case 34:
            width = 1;
            break;
        case 36:
            width = 4;
            store = true;
            break;
        case 38:
            width = 1;
            store = true;
            break;
        case 40:
            width = 2;
            break;
        case 42:
            width = 2;
            sign = true;
            break;
        case 44:
            width = 2;
            store = true;
            break;
        case 48:
            width = 4;
            fp = true;
            break;
        case 50:
            width = 8;
            fp = true;
            wide = true;
            break;
        case 52:
            width = 4;
            fp = true;
            store = true;
            break;
        case 54:
            width = 8;
            fp = true;
            wide = true;
            store = true;
            break;
        default:
            return false;
        }
    } else if (p == 31) {
        if (xo == 597 || xo == 533 || xo == 725 || xo == 661) {
            store = xo == 725 || xo == 661;
            const unsigned count =
                (xo == 597 || xo == 725) ? (b == 0 ? 32U : b) : state_.xer & 127U;
            u32 addr = base + ((xo == 533 || xo == 661) ? state_.gpr[b] : 0U);
            for (unsigned i = 0; i < count && !fault_; ++i, ++addr) {
                const unsigned r = (d + i / 4U) & 31U, shift = 24U - (i % 4U) * 8U;
                if (store)
                    Store(addr, state_.gpr[r] >> shift, 1);
                else {
                    const u32 v = static_cast<u32>(Load(addr, 1));
                    if (!fault_) {
                        if ((i % 4U) == 0)
                            state_.gpr[r] = 0;
                        state_.gpr[r] |= v << shift;
                    }
                }
            }
            return true;
        }
        if (xo == 20) {
            if ((ea & 3U) != 0) { state_.dar = ea; RaiseException(0x600); return true; }
            const u32 value = static_cast<u32>(Load(ea, 4));
            u32 pa = 0;
            if (!fault_ && Translate(ea, false, false, pa)) {
                state_.gpr[d] = value;
                reservation_address_ = pa;
                reservation_valid_ = true;
                reservation_generation_ = bus_.WriteGeneration();
            }
            return true;
        }
        if (xo == 150) {
            u32 pa = 0;
            if ((ea & 3U) != 0) {
                state_.dar = ea;
                RaiseException(0x600);
                return true;
            }
            if (!Translate(ea, false, true, pa))
                return true;
            const bool success = reservation_valid_ && reservation_address_ == pa &&
                                 reservation_generation_ == bus_.WriteGeneration();
            reservation_valid_ = false;
            if (success)
                Store(ea, state_.gpr[d], 4);
            if (!fault_)
                SetCrField(0, (success ? 2U : 0U) | (state_.xer >> 31U));
            return true;
        }
        if (xo == 1014) {
            ExecuteDcbz(ea);
            return true;
        }
        switch (xo) {
        case 23:
        case 55:
            width = 4;
            update = xo == 55;
            break;
        case 87:
        case 119:
            width = 1;
            update = xo == 119;
            break;
        case 279:
        case 311:
            width = 2;
            update = xo == 311;
            break;
        case 343:
        case 375:
            width = 2;
            sign = true;
            update = xo == 375;
            break;
        case 151:
        case 183:
            width = 4;
            store = true;
            update = xo == 183;
            break;
        case 215:
        case 247:
            width = 1;
            store = true;
            update = xo == 247;
            break;
        case 407:
        case 439:
            width = 2;
            store = true;
            update = xo == 439;
            break;
        case 534:
            width = 4;
            reverse = true;
            break;
        case 790:
            width = 2;
            reverse = true;
            break;
        case 662:
            width = 4;
            reverse = true;
            store = true;
            break;
        case 918:
            width = 2;
            reverse = true;
            store = true;
            break;
        case 535:
        case 567:
            width = 4;
            fp = true;
            update = xo == 567;
            break;
        case 599:
        case 631:
            width = 8;
            fp = true;
            wide = true;
            update = xo == 631;
            break;
        case 983: // stfiwx stores the raw integer word in the single-precision FPR.
        case 663:
        case 695:
            width = 4;
            fp = true;
            store = true;
            update = xo == 695;
            break;
        case 727:
        case 759:
            width = 8;
            fp = true;
            wide = true;
            store = true;
            update = xo == 759;
            break;
        default:
            return false;
        }
    } else
        return false;
    if (fp && (state_.msr & 0x2000U) == 0) {
        RaiseException(0x800);
        return true;
    }
    if (update && (a == 0 || (!store && !fp && a == d))) {
        RaiseException(0x700, 0x80000);
        return true;
    }
    if (fp && (ea & 3U) != 0) {
        state_.dar = ea;
        RaiseException(0x600);
        return true;
    }
    if (store) {
        u64 value = state_.gpr[d];
        if (fp) {
            if (wide)
                value = (state_.lt & (0x80000000U >> d)) != 0
                            ? std::bit_cast<u32>(state_.fpr[d])
                            : std::bit_cast<u64>(static_cast<double>(state_.fpr[d]));
            else
                value = std::bit_cast<u32>(state_.fpr[d]);
        }
        if (reverse)
            value = width == 2 ? ByteSwap16(static_cast<u16>(value))
                               : ByteSwap32(static_cast<u32>(value));
        Store(ea, value, width);
    } else {
        u64 value = Load(ea, width);
        if (!fault_) {
            if (reverse)
                value = width == 2 ? ByteSwap16(static_cast<u16>(value))
                                   : ByteSwap32(static_cast<u32>(value));
            if (fp) {
                const bool integer = wide && (value >> 32U) == 0;
                state_.fpr[d] = integer ? std::bit_cast<float>(static_cast<u32>(value))
                                : wide  ? static_cast<float>(std::bit_cast<double>(value))
                                        : std::bit_cast<float>(static_cast<u32>(value));
                state_.lt = (state_.lt & ~(0x80000000U >> d)) | (integer ? 0x80000000U >> d : 0U);
                state_.sp = (state_.sp & ~(0x80000000U >> d)) | (!integer ? 0x80000000U >> d : 0U);
            } else
                state_.gpr[d] = sign ? static_cast<u32>(static_cast<i32>(static_cast<i16>(value)))
                                     : static_cast<u32>(value);
        }
    }
    if (update && !fault_)
        state_.gpr[a] = ea;
    return true;
}
} // namespace m2
