#include "m2/cpu/ppc602.h"

#include "m2/bus/memory_map.h"
#include "m2/common/log.h"

#include <iomanip>
#include <sstream>
#include <utility>

namespace m2 {
Ppc602::Ppc602(CpuId id, AddressBus &bus) : id_(id), bus_(bus) { Reset(); }
void Ppc602::Reset(bool preserve_instruction_cache) {
    state_ = {};
    temporary_gpr_ = {};
    itlb_ = {};
    dtlb_ = {};
    if (!preserve_instruction_cache)
        instruction_cache_ = {};
    reservation_valid_ = false;
    tb_cycle_accum_ = 0;
    fault_ = false;
    state_.pc = mem::kPpcResetVector;
    state_.msr = 0x40;
    // DEC is undefined at reset; choose a deterministic positive value so
    // enabling EE does not immediately deliver an artificial boot-time IRQ.
    state_.dec = 0x7fffffffU;
    state_.hid0 = 0x00000001U; // PPC602 hard-reset default: HID_WIMG_GUARD
    state_.halted = id_ == CpuId::Slave;
}
void Ppc602::AdvanceTimersForStep() noexcept {
    if (tb_divider_ <= 1U) {
        Tick(1);
        return;
    }
    ++tb_cycle_accum_;
    if (tb_cycle_accum_ >= tb_divider_) {
        tb_cycle_accum_ -= tb_divider_;
        Tick(1);
    }
}
void Ppc602::Tick(CycleCount ticks) noexcept {
    state_.tb += ticks;
    // A pending decrementer exception remains latched while EE is clear.
    if (ticks > state_.dec)
        state_.decrementer_pending = true;
    state_.dec -= static_cast<u32>(ticks);
}
void Ppc602::WriteMsr(u32 value) {
    if (((state_.msr ^ value) & 0x20000U) != 0)
        for (unsigned i = 0; i < 4; ++i) std::swap(state_.gpr[i], temporary_gpr_[i]);
    state_.msr = value;
}
void Ppc602::RaiseException(u32 vector, u32 cause, bool next_instruction) {
    state_.srr0 = state_.pc + (next_instruction ? 4U : 0U);
    state_.srr1 = (state_.msr & 0x87C0FFFFU) | cause;
    const u32 prefix = (state_.msr & 0x40U) != 0 ? 0xFFF00000U : state_.ibr & 0xFFFF0000U;
    u32 msr = state_.msr & ~0x00C6EF36U;
    msr = (msr & ~1U) | ((msr >> 16U) & 1U);
    // Software TLB reload handlers use the temporary bank of r0-r3.
    if (vector == 0x1000U || vector == 0x1100U || vector == 0x1200U) msr |= 0x20000U;
    WriteMsr(msr);
    state_.pc = prefix | vector;
    reservation_valid_ = false;
    fault_ = true;
}
void Ppc602::SetCrField(unsigned field, u32 value) {
    const unsigned shift = 28U - field * 4U;
    state_.cr = (state_.cr & ~(15U << shift)) | ((value & 15U) << shift);
}
void Ppc602::Record(u32 value) {
    SetCrField(0, (value == 0 ? 2U : (value & 0x80000000U) != 0 ? 8U : 4U) | (state_.xer >> 31U));
}
bool Ppc602::Translate(u32 ea, bool instruction, bool store, u32 &pa, bool *cache_inhibited) {
    pa = ea;
    if (cache_inhibited)
        *cache_inhibited = (state_.hid0 & 4U) != 0;
    if ((state_.msr & (instruction ? 0x20U : 0x10U)) == 0)
        return true;
    const auto &bat = instruction ? state_.ibat : state_.dbat;
    const bool user = (state_.msr & 0x00804000U) != 0;
    for (unsigned i = 0; i < 8; i += 2) {
        const u32 upper = bat[i], lower = bat[i + 1];
        const u32 mask = ((upper & 0x1FFCU) << 15U) | 0x1FFFFU;
        if ((upper & (user ? 1U : 2U)) == 0 || (ea & ~mask) != (upper & 0xFFFE0000U & ~mask))
            continue;
        const u32 pp = lower & 3U;
        if (pp != 0 && (!store || pp == 2)) {
            pa = (lower & 0xFFFE0000U & ~mask) | (ea & mask);
            if (cache_inhibited)
                *cache_inhibited = (lower & 0x20U) != 0;
            return true;
        }
        if (!instruction) {
            state_.dar = ea;
            state_.dsisr = 0x08000000U | (store ? 0x02000000U : 0U);
        }
        RaiseException(instruction ? 0x400U : 0x300U, instruction ? 0x08000000U : 0U);
        return false;
    }
    if ((state_.hid0 & 0x80U) != 0) {
        const auto &tlb = instruction ? itlb_ : dtlb_;
        for (const auto &entry : tlb) {
            if (!entry.valid || !entry.protection_only || entry.address != (ea & 0xFFFE0000U) ||
                entry.vsid != (state_.sr[0] & 0xFFFFFFU))
                continue;
            const bool bit = (entry.permissions & (0x80000000U >> ((ea >> 12U) & 31U))) != 0;
            const u32 key =
                state_.sr[0] & ((state_.msr & 0x00804000U) != 0 ? 0x20000000U : 0x40000000U);
            if (key == 0 || (instruction ? !bit : !store || bit))
                return true;
            if (!instruction) {
                state_.dar = ea;
                state_.dsisr = 0x08000000U | (store ? 0x02000000U : 0U);
            }
            RaiseException(instruction ? 0x400U : 0x300U, instruction ? 0x08000000U : 0U);
            return false;
        }
    }
    if ((state_.hid0 & 0x80U) == 0) {
        const u32 segment = state_.sr[ea >> 28U];
        const bool key = (segment & (user ? 0x20000000U : 0x40000000U)) != 0;
        const auto &tlb = instruction ? itlb_ : dtlb_;
        for (const auto &entry : tlb) {
            if (!entry.valid || entry.protection_only || entry.address != (ea & 0xFFFFF000U) ||
                entry.vsid != (segment & 0xFFFFFFU))
                continue;
            const u32 pp = entry.permissions & 3U;
            const bool read_ok = !key || pp != 0;
            const bool write_ok = key ? pp == 2 : pp != 3;
            if (read_ok && (!store || write_ok) && (!instruction || (segment & 0x10000000U) == 0)) {
                pa = (entry.permissions & 0xFFFFF000U) | (ea & 0xFFFU);
                if (cache_inhibited)
                    *cache_inhibited = (entry.permissions & 0x20U) != 0;
                return true;
            }
            if (!instruction) {
                state_.dar = ea;
                state_.dsisr = 0x08000000U | (store ? 0x02000000U : 0U);
            }
            RaiseException(instruction ? 0x400U : 0x300U, instruction ? 0x08000000U : 0U);
            return false;
        }
    }
    // The 602 uses software TLB reloads; never silently bypass a translation miss.
    state_.mmu[instruction ? 4U : 0U] = ea;
    state_.mmu[instruction ? 5U : 1U] = 0x80000000U | (state_.sr[0] & 0xFFFFFFU);
    RaiseException(instruction ? 0x1000U : store ? 0x1200U : 0x1100U);
    return false;
}
u64 Ppc602::Load(u32 ea, unsigned width) {
    if (fault_)
        return 0;
    if ((ea & (width - 1U)) != 0) {
        if (width <= 4) {
            u64 value = 0;
            for (unsigned i = 0; i < width && !fault_; ++i) value = (value << 8U) | Load(ea + i, 1);
            return value;
        }
        state_.dar = ea;
        RaiseException(0x600);
        return 0;
    }
    u32 pa = 0;
    if (!Translate(ea, false, false, pa))
        return 0;
    switch (width) {
    case 1:
        return bus_.Read8(pa, id_);
    case 2:
        return bus_.Read16(pa, id_);
    case 4:
        return bus_.Read32(pa, id_);
    default:
        return bus_.Read64(pa, id_);
    }
}
void Ppc602::Store(u32 ea, u64 value, unsigned width) {
    if (fault_)
        return;
    if ((ea & (width - 1U)) != 0) {
        if (width <= 4) {
            for (unsigned i = 0; i < width && !fault_; ++i) Store(ea + i, value >> ((width - 1U - i) * 8U), 1);
            return;
        }
        state_.dar = ea;
        RaiseException(0x600);
        return;
    }
    u32 pa = 0;
    if (!Translate(ea, false, true, pa))
        return;
    reservation_valid_ = false;
    switch (width) {
    case 1:
        bus_.Write8(pa, static_cast<u8>(value), id_);
        break;
    case 2:
        bus_.Write16(pa, static_cast<u16>(value), id_);
        break;
    case 4:
        bus_.Write32(pa, static_cast<u32>(value), id_);
        break;
    default:
        bus_.Write64(pa, value, id_);
        break;
    }
}
u32 Ppc602::FetchInstruction(u32 pa, bool cache_inhibited) {
    if (cache_inhibited || (state_.hid0 & kInstructionCacheEnable) == 0)
        return bus_.Read32(pa, id_);

    const u32 base = pa & ~31U;
    const unsigned word = (pa >> 2U) & 7U;
    auto &set = instruction_cache_[InstructionSetIndex(pa)];
    for (unsigned way = 0; way < set.ways.size(); ++way) {
        const auto &block = set.ways[way];
        if (block.valid && block.base == base) {
            set.least_recently_used = way ^ 1U;
            return block.words[word];
        }
    }
    if ((state_.hid0 & kInstructionCacheLock) != 0)
        return bus_.Read32(pa, id_);

    // The 602's instruction cache is independent of data stores. Code changes
    // are visible here only after invalidation, eviction, or an uncached fetch.
    const unsigned way = set.least_recently_used;
    auto &block = set.ways[way];
    block.base = base;
    block.valid = true;
    for (unsigned i = 0; i < block.words.size(); ++i)
        block.words[i] = bus_.Read32(base + i * 4U, id_);
    set.least_recently_used = way ^ 1U;
    return block.words[word];
}

CycleCount Ppc602::Step() {
    if (state_.halted)
        return 1;
    fault_ = false;
    if ((state_.msr & 0x8000U) != 0) {
        if (state_.external_irq_pending) {
            RaiseException(0x500);
            AdvanceTimersForStep();
            return 1;
        }
        if (state_.decrementer_pending) {
            state_.decrementer_pending = false;
            RaiseException(0x900);
            AdvanceTimersForStep();
            return 1;
        }
    }
    if ((state_.pc & 3U) != 0) {
        RaiseException(0x600);
        AdvanceTimersForStep();
        return 1;
    }
    u32 pa = 0;
    bool cache_inhibited = false;
    if (!Translate(state_.pc, true, false, pa, &cache_inhibited)) {
        AdvanceTimersForStep();
        return 1;
    }
    const u32 op = FetchInstruction(pa, cache_inhibited);
    const u32 pc = state_.pc;
    if (!ExecuteInteger(op) && !ExecuteMemory(op) && !ExecuteFloat(op) && !ExecuteSystem(op)) {
        std::ostringstream message;
        message << "Unimplemented opcode at PC 0x" << std::hex << std::setw(8) << std::setfill('0')
                << pc << ": 0x" << std::setw(8) << op;
        LogMessage(LogLevel::Error, "PPC602", message.str());
        RaiseException(0x700, 0x80000);
    }
    if (!fault_) {
        state_.pc += 4;
        if ((state_.msr & 0x400U) != 0 ||
            ((state_.msr & 0x200U) != 0 &&
             ((op >> 26U) == 16 || (op >> 26U) == 18 ||
              ((op >> 26U) == 19 && (((op >> 1U) & 1023U) == 16 || ((op >> 1U) & 1023U) == 528)))))
            RaiseException(0xD00);
    }
    AdvanceTimersForStep();
    return 1;
}
CycleCount Ppc602::RunCycles(CycleCount budget_cycles) {
    CycleCount executed = 0;
    while (executed < budget_cycles && !state_.halted)
        executed += Step();
    return executed;
}
} // namespace m2
