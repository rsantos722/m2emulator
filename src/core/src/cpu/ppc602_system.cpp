#include "m2/cpu/ppc602.h"

#include <bit>
namespace m2 {
u32 Ppc602::ReadSpr(unsigned spr) {
    if (spr >= 272 && spr <= 275)
        return state_.sprg[spr - 272];
    if (spr >= 528 && spr <= 535)
        return state_.ibat[spr - 528];
    if (spr >= 536 && spr <= 543)
        return state_.dbat[spr - 536];
    if (spr >= 976 && spr <= 982)
        return state_.mmu[spr - 976];
    switch (spr) {
    case 1:
        return state_.xer;
    case 8:
        return state_.lr;
    case 9:
        return state_.ctr;
    case 18:
        return state_.dsisr;
    case 19:
        return state_.dar;
    case 22:
        return state_.dec;
    case 25:
        return state_.sdr1;
    case 26:
        return state_.srr0;
    case 27:
        return state_.srr1;
    case 268:
    case 284:
        return static_cast<u32>(state_.tb);
    case 269:
    case 285:
        return static_cast<u32>(state_.tb >> 32U);
    case 282:
        return state_.ear;
    case 287:
        return state_.pvr;
    case 984:
        return state_.tcr;
    case 986:
        return state_.ibr;
    case 987:
        return state_.esasrr;
    case 990:
        return state_.sebr;
    case 991:
        return state_.ser;
    case 1008:
        return state_.hid0;
    case 1010:
        return state_.iabr;
    case 1013:
        return state_.dabr;
    case 1021:
        return state_.sp;
    case 1022:
        return state_.lt;
    default:
        RaiseException(0x700, 0x80000);
        return 0;
    }
}
bool Ppc602::WriteSpr(unsigned spr, u32 v) {
    // Of the SPRs, Translate() reads only the BATs and HID0's protection-only
    // and real-mode WIMG bits. SDR1 and the TLB reload registers reach it
    // through tlbli/tlbld, which invalidate themselves. Exception handlers
    // write SPRG constantly, so leave the cache alone for everything else.
    if ((spr >= 528 && spr <= 543) || (spr == 1008 && ((state_.hid0 ^ v) & 0x8FU) != 0))
        InvalidateTranslationCache();
    if (spr >= 272 && spr <= 275) {
        state_.sprg[spr - 272] = v;
        return true;
    }
    if (spr >= 528 && spr <= 535) {
        state_.ibat[spr - 528] = v;
        return true;
    }
    if (spr >= 536 && spr <= 543) {
        state_.dbat[spr - 536] = v;
        return true;
    }
    if (spr >= 976 && spr <= 982) {
        state_.mmu[spr - 976] = v;
        return true;
    }
    switch (spr) {
    case 1:
        state_.xer = v;
        break;
    case 8:
        state_.lr = v;
        break;
    case 9:
        state_.ctr = v;
        break;
    case 18:
        state_.dsisr = v;
        break;
    case 19:
        state_.dar = v;
        break;
    case 22:
        if ((v & ~state_.dec & 0x80000000U) != 0)
            state_.decrementer_pending = true;
        state_.dec = v;
        break;
    case 25:
        state_.sdr1 = v;
        break;
    case 26:
        state_.srr0 = v;
        break;
    case 27:
        state_.srr1 = v;
        break;
    case 284:
        state_.tb = (state_.tb & 0xFFFFFFFF00000000ULL) | v;
        break;
    case 285:
        state_.tb = (static_cast<u64>(v) << 32U) | static_cast<u32>(state_.tb);
        break;
    case 282:
        state_.ear = v;
        break;
    case 984:
        state_.tcr = v;
        break;
    case 986:
        state_.ibr = v;
        break;
    case 987:
        state_.esasrr = v;
        break;
    case 990:
        state_.sebr = v;
        break;
    case 991:
        state_.ser = v;
        break;
    case 1008:
        // ICFI/DCFI are strobing flash-invalidate controls. Portfolio OS (and
        // the 602 manual) pulse them with two back-to-back mtspr operations;
        // the cache is invalidated when the pulse ends.
        if ((state_.hid0 & ~v & kInstructionCacheFlashInvalidate) != 0)
            instruction_cache_ = {};
        if ((state_.hid0 & ~v & kDataCacheFlashInvalidate) != 0)
            InvalidateDataCache();
        state_.hid0 = v;
        break;
    case 1010:
        state_.iabr = v;
        break;
    case 1013:
        state_.dabr = v;
        break;
    case 1021:
        state_.sp = v;
        break;
    case 1022:
        state_.lt = v;
        break;
    default:
        return false;
    }
    return true;
}
bool Ppc602::ExecuteSystem(u32 op) {
    const unsigned p = op >> 26U, d = (op >> 21U) & 31U, a = (op >> 16U) & 31U,
                   b = (op >> 11U) & 31U, xo = (op >> 1U) & 1023U;
    auto privileged = [&] {
        if ((state_.msr & 0x4000U) == 0)
            return false;
        RaiseException(0x700, 0x40000);
        return true;
    };
    auto branch = [&](u32 target) { state_.pc = target - 4U; };
    auto condition = [&](bool use_ctr) {
        if (use_ctr && (d & 4U) == 0)
            --state_.ctr;
        const bool ctr_ok = !use_ctr || (d & 4U) != 0 || ((state_.ctr != 0) != ((d & 2U) != 0));
        const bool cr_ok = (d & 16U) != 0 || (((state_.cr >> (31U - a)) & 1U) == ((d >> 3U) & 1U));
        return ctr_ok && cr_ok;
    };
    if (p == 18) {
        const u32 disp = static_cast<u32>(std::bit_cast<i32>((op & 0x03FFFFFCU) << 6U) >> 6U);
        const u32 target = (op & 2U) != 0 ? disp : state_.pc + disp;
        if ((op & 1U) != 0)
            state_.lr = state_.pc + 4;
        branch(target);
        return true;
    }
    if (p == 16) {
        const u32 target = ((op & 2U) != 0 ? 0U : state_.pc) +
                           static_cast<u32>(static_cast<i32>(static_cast<i16>(op & 0xFFFCU)));
        const bool take = condition(true);
        if ((op & 1U) != 0)
            state_.lr = state_.pc + 4;
        if (take)
            branch(target);
        return true;
    }
    if (p == 17) {
        RaiseException(0xC00, 0, true);
        return true;
    }
    if (p == 3 || (p == 31 && xo == 4)) {
        const u32 lhs = state_.gpr[a],
                  rhs = p == 3 ? static_cast<u32>(static_cast<i32>(static_cast<i16>(op)))
                               : state_.gpr[b];
        const i32 sl = std::bit_cast<i32>(lhs), sr = std::bit_cast<i32>(rhs);
        if (((d & 16U) != 0 && sl < sr) || ((d & 8U) != 0 && sl > sr) ||
            ((d & 4U) != 0 && lhs == rhs) || ((d & 2U) != 0 && lhs < rhs) ||
            ((d & 1U) != 0 && lhs > rhs))
            RaiseException(0x700, 0x20000);
        return true;
    }
    if (p == 19) {
        if (xo == 16 || xo == 528) {
            if (xo == 528 && (d & 4U) == 0) {
                RaiseException(0x700, 0x80000);
                return true;
            }
            const u32 target = (xo == 16 ? state_.lr : state_.ctr) & ~3U;
            const bool take = condition(xo == 16);
            if ((op & 1U) != 0)
                state_.lr = state_.pc + 4;
            if (take)
                branch(target);
            return true;
        }
        if (xo == 50) {
            if (!privileged()) {
                WriteMsr(state_.srr1 & 0x87C0FFFFU);
                state_.pc = state_.srr0 & ~3U;
                fault_ = true;
            }
            return true;
        }
        if (xo == 150)
            return true;
        if (xo == 0) {
            SetCrField(d >> 2U, (state_.cr >> (28U - (a >> 2U) * 4U)) & 15U);
            return true;
        }
        const bool x = (state_.cr & (0x80000000U >> a)) != 0,
                   y = (state_.cr & (0x80000000U >> b)) != 0;
        bool v = false;
        switch (xo) {
        case 257:
            v = x && y;
            break;
        case 129:
            v = x && !y;
            break;
        case 289:
            v = x == y;
            break;
        case 225:
            v = !(x && y);
            break;
        case 33:
            v = !(x || y);
            break;
        case 449:
            v = x || y;
            break;
        case 417:
            v = x || !y;
            break;
        case 193:
            v = x != y;
            break;
        default:
            return false;
        }
        state_.cr = (state_.cr & ~(0x80000000U >> d)) | (v ? 0x80000000U >> d : 0U);
        return true;
    }
    if (p != 31)
        return false;
    const unsigned spr = ((op >> 16U) & 31U) | ((op >> 6U) & 992U);
    // Cache management instructions use EA = (RA|0) + RB and are user-level,
    // except dcbi which is a supervisor instruction on the 602.
    const u32 cache_ea = (a == 0 ? 0U : state_.gpr[a]) + state_.gpr[b];
    switch (xo) {
    case 19:
        state_.gpr[d] = state_.cr;
        return true;
    case 144:
        for (unsigned i = 0; i < 8; ++i)
            if ((op & (0x80000U >> i)) != 0)
                SetCrField(i, state_.gpr[d] >> (28U - i * 4U));
        return true;
    case 339:
        if (spr >= 16 && privileged())
            return true;
        {
            const u32 v = ReadSpr(spr);
            if (!fault_)
                state_.gpr[d] = v;
        }
        return true;
    case 467:
        if (spr >= 16 && privileged())
            return true;
        if (!WriteSpr(spr, state_.gpr[d]))
            RaiseException(0x700, 0x80000);
        return true;
    case 371:
        if (spr == 268 || spr == 269)
            state_.gpr[d] = ReadSpr(spr);
        else
            RaiseException(0x700, 0x80000);
        return true;
    case 83:
        if (!privileged())
            state_.gpr[d] = state_.msr;
        return true;
    case 146:
        if (!privileged())
            WriteMsr(state_.gpr[d]);
        return true;
    case 596: // esa: enter supervisor access, retaining state for dsa.
        state_.esasrr = ((state_.msr & 0x8000U) ? 1U : 0U) |
                         ((state_.msr & 0x400000U) ? 2U : 0U) |
                         ((state_.msr & 0x800000U) ? 4U : 0U) |
                         ((state_.msr & 0x4000U) ? 8U : 0U);
        state_.msr = (state_.msr & ~0x0080c000U) | 0x00400000U;
        InvalidateTranslationCache();
        return true;
    case 628: // dsa: restore access and interrupt state saved by esa.
        state_.msr = (state_.msr & ~0x00c0c000U) |
                     ((state_.esasrr & 1U) ? 0x8000U : 0U) |
                     ((state_.esasrr & 2U) ? 0x400000U : 0U) |
                     ((state_.esasrr & 4U) ? 0x800000U : 0U) |
                     ((state_.esasrr & 8U) ? 0x4000U : 0U);
        InvalidateTranslationCache();
        return true;
    case 595:
        if (!privileged())
            state_.gpr[d] = state_.sr[a & 15U];
        return true;
    case 659:
        if (!privileged())
            state_.gpr[d] = state_.sr[state_.gpr[b] >> 28U];
        return true;
    case 210:
        if (!privileged())
            state_.sr[a & 15U] = state_.gpr[d];
        InvalidateTranslationCache();
        return true;
    case 242:
        if (!privileged())
            state_.sr[state_.gpr[b] >> 28U] = state_.gpr[d];
        InvalidateTranslationCache();
        return true;
    case 978:
    case 1010: {
        if (privileged())
            return true;
        auto &tlb = xo == 1010 ? itlb_ : dtlb_;
        const u32 addr = state_.gpr[b];
        const bool po = (state_.hid0 & 0x80U) != 0;
        tlb[TlbSlotIndex(addr, po)] = {addr & (po ? 0xFFFE0000U : 0xFFFFF000U),
                                       state_.sr[po ? 0U : addr >> 28U] & 0xFFFFFFU, state_.mmu[6],
                                       true, po};
        InvalidateTranslationCache();
        return true;
    }
    case 306:
    case 370:
        if (privileged())
            return true;
        itlb_ = {};
        dtlb_ = {};
        InvalidateTranslationCache();
        return true;
    case 982: {
        // On the 602 icbi invalidates both ways by effective index, without
        // an address translation or an invalidate on the other processor.
        const u32 address = (a == 0 ? 0U : state_.gpr[a]) + state_.gpr[b];
        instruction_cache_[InstructionSetIndex(address)] = {};
        return true;
    }
    case 54:
        ExecuteDcbst(cache_ea);
        return true;
    case 86:
        ExecuteDcbf(cache_ea);
        return true;
    case 246:
    case 278:
        ExecuteDcbt(cache_ea);
        return true;
    case 470:
        if (privileged())
            return true;
        ExecuteDcbi(cache_ea);
        return true;
    case 566: // tlbsync (no-op on the single-core 602 / PowerBus broadcast)
    case 598: // sync
    case 854: // eieio (the 602 does not reorder non-cacheable memory operations)
        return true;
    default:
        return false;
    }
}
} // namespace m2
