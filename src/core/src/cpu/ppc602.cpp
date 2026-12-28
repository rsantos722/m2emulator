#include "m2/cpu/ppc602.h"

#include "m2/bus/memory_map.h"
#include "m2/common/log.h"

#include <bit>
#include <iomanip>
#include <sstream>
#include <utility>

namespace m2 {
Ppc602::Ppc602(CpuId id, AddressBus &bus) : id_(id), bus_(bus) {
    bus_.AttachCacheSnooper(id_, this);
    Reset();
}
Ppc602::~Ppc602() { bus_.DetachCacheSnooper(id_); }
void Ppc602::Reset(bool preserve_instruction_cache) {
    if (profile_) profile_->EndWindow();
    if (!preserve_instruction_cache) {
        // A hard reset invalidates both caches. A soft reset (SRESET) leaves
        // them intact on real 602 silicon; guest boot code strobes the cache
        // flash-invalidate bits when it wants them cleared.
        data_cache_ = {};
    }
    state_ = {};
    temporary_gpr_ = {};
    itlb_ = {};
    dtlb_ = {};
    cached_instruction_set_ = nullptr;
    cached_instruction_block_ = nullptr;
    cached_instruction_way_ = 0;
    InvalidateTranslationCache();
    if (!preserve_instruction_cache)
        instruction_cache_ = {};
    reservation_valid_ = false;
    tb_countdown_ = tb_divider_;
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
    if (--tb_countdown_ == 0) {
        tb_countdown_ = tb_divider_;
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
    // Only IR, DR and the privilege/key bits feed translation. Critical
    // sections toggle EE constantly; invalidating the instruction cache on
    // those writes would defeat the translation cache.
    if (((state_.msr ^ value) & 0x00804030U) != 0) InvalidateTranslationCache();
    state_.msr = value;
}
void Ppc602::RaiseException(u32 vector, u32 cause, bool next_instruction) {
    if (profile_) profile_->EndWindow();
    state_.srr0 = state_.pc + (next_instruction ? 4U : 0U);
    state_.srr1 = (state_.msr & ((vector == 0xD00U || vector == 0x1300U)
                                  ? 0xFFFFU : 0x87C0FFFFU)) | cause;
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
bool Ppc602::Translate(u32 ea, bool instruction, bool store, u32 &pa,
                       MemoryAttributes *attributes, bool raise_faults, bool cache_zero) {
    // Only successful translations are cached, and every input to them (MSR
    // translation/privilege bits, BATs, segment registers, TLB entries, HID0)
    // bumps the generation when written, so a hit reproduces the walk below.
    // raise_faults and cache_zero only affect the failure paths.
    if (!(instruction && store)) {
        const auto &cached = TranslationSlot(ea, instruction, store);
        if (cached.valid && cached.generation == translation_generation_ &&
            cached.ea_page == (ea & 0xFFFFF000U)) {
            pa = cached.pa_page | (ea & 0xFFFU);
            if (attributes) *attributes = cached.attributes;
            return true;
        }
    }
    // Real addressing mode (MSR[IR/DR] = 0) and the 602 protection-only mode
    // take their WIMG attributes from HID0[WIMG].
    const MemoryAttributes defaults = DecodeAttributes(state_.hid0 & 0xFU);
    if (attributes)
        *attributes = defaults;
    pa = ea;
    const auto remember = [&](const MemoryAttributes &resolved) {
        if (instruction && store) return;
        auto &cached = TranslationSlot(ea, instruction, store);
        cached.ea_page = ea & 0xFFFFF000U;
        cached.pa_page = pa & 0xFFFFF000U;
        cached.attributes = resolved;
        cached.generation = translation_generation_;
        cached.valid = true;
    };
    if ((state_.msr & (instruction ? 0x20U : 0x10U)) == 0) {
        remember(defaults);
        return true;
    }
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
            const MemoryAttributes resolved = DecodeAttributes((lower >> 3U) & 0xFU);
            if (attributes)
                *attributes = resolved;
            remember(resolved);
            return true;
        }
        if (raise_faults) {
            if (!instruction) {
                state_.dar = ea;
                state_.dsisr = 0x08000000U | (store ? 0x02000000U : 0U);
            }
            RaiseException(instruction ? 0x400U : 0x300U, instruction ? 0x08000000U : 0U);
        }
        return false;
    }
    if ((state_.hid0 & 0x80U) != 0) {
        // Protection-only mode: the software TLB entry carries the page-write
        // bits; WIMG comes from HID0[WIMG].
        const auto &tlb = instruction ? itlb_ : dtlb_;
        const auto &entry = tlb[TlbSlotIndex(ea, true)];
        if (entry.valid && entry.protection_only && entry.address == (ea & 0xFFFE0000U) &&
            entry.vsid == (state_.sr[0] & 0xFFFFFFU)) {
            const bool bit = (entry.permissions & (0x80000000U >> ((ea >> 12U) & 31U))) != 0;
            const u32 key =
                state_.sr[0] & ((state_.msr & 0x00804000U) != 0 ? 0x20000000U : 0x40000000U);
            if (key == 0 || (instruction ? !bit : !store || bit)) {
                remember(defaults);
                return true;
            }
            if (raise_faults) {
                if (cache_zero && ((state_.hid0 & kDataCacheEnable) == 0 ||
                                   defaults.write_through || !defaults.cacheable)) {
                    state_.dar = ea;
                    RaiseException(0x600);
                    return false;
                }
                if (!instruction) {
                    state_.dar = ea;
                    state_.dsisr = 0x08000000U | (store ? 0x02000000U : 0U);
                }
                RaiseException(instruction ? 0x400U : 0x300U, instruction ? 0x08000000U : 0U);
            }
            return false;
        }
    }
    if ((state_.hid0 & 0x80U) == 0) {
        const u32 segment = state_.sr[ea >> 28U];
        const bool key = (segment & (user ? 0x20000000U : 0x40000000U)) != 0;
        const auto &tlb = instruction ? itlb_ : dtlb_;
        const auto &entry = tlb[TlbSlotIndex(ea, false)];
        if (entry.valid && !entry.protection_only && entry.address == (ea & 0xFFFFF000U) &&
            entry.vsid == (segment & 0xFFFFFFU)) {
            const u32 pp = entry.permissions & 3U;
            const MemoryAttributes resolved = DecodeAttributes((entry.permissions >> 3U) & 0xFU);
            if (attributes)
                *attributes = resolved;
            const bool read_ok = !key || pp != 0;
            const bool write_ok = key ? pp == 2 : pp != 3;
            if (read_ok && (!store || write_ok) && (!instruction || (segment & 0x10000000U) == 0)) {
                pa = (entry.permissions & 0xFFFFF000U) | (ea & 0xFFFU);
                remember(resolved);
                return true;
            }
            if (raise_faults) {
                if (cache_zero && ((state_.hid0 & kDataCacheEnable) == 0 ||
                                   (entry.permissions & 0x60U) != 0)) {
                    state_.dar = ea;
                    RaiseException(0x600);
                    return false;
                }
                if (!instruction) {
                    state_.dar = ea;
                    state_.dsisr = 0x08000000U | (store ? 0x02000000U : 0U);
                }
                RaiseException(instruction ? 0x400U : 0x300U, instruction ? 0x08000000U : 0U);
            }
            return false;
        }
    }
    // The 602 uses software TLB reloads; never silently bypass a translation miss.
    if (!raise_faults)
        return false;
    state_.mmu[instruction ? 4U : 0U] = ea;
    state_.mmu[instruction ? 5U : 1U] = 0x80000000U | (state_.sr[0] & 0xFFFFFFU);
    RaiseException(instruction ? 0x1000U : store ? 0x1200U : 0x1100U);
    return false;
}
u64 Ppc602::ReadBus(u32 pa, unsigned width) {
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
void Ppc602::WriteBus(u32 pa, u64 value, unsigned width) {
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
u64 Ppc602::Load(u32 ea, unsigned width) {
    if (fault_)
        return 0;
    if (width == 8 && (ea & 7U) == 4U) {
        const u64 high = Load(ea, 4);
        return (high << 32U) | Load(ea + 4U, 4);
    }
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
    MemoryAttributes attributes;
    if (!TranslateDataFast(ea, false, pa, attributes))
        return 0;
    if ((state_.dabr & 0x3U) != 0 && CheckDataBreakpoint(ea, false))
        return 0;
    if (profile_) profile_->Access(id_, pa, false, false);
    if (!attributes.cacheable || (state_.hid0 & kDataCacheEnable) == 0) {
        if (attributes.coherent)
            bus_.SnoopCoherentRead(pa, width, id_);
        return ReadBus(pa, width);
    }
    DataCacheLine *line = FindDataCacheLine(pa);
    if (line == nullptr) {
        if ((state_.hid0 & kDataCacheLock) != 0) {
            if (attributes.coherent)
                bus_.SnoopCoherentRead(pa, width, id_);
            return ReadBus(pa, width);
        }
        line = &FillDataCacheLine(pa, attributes, true);
    }
    return ReadDataCacheLine(*line, static_cast<unsigned>(pa & (kCacheLineBytes - 1U)), width);
}
void Ppc602::Store(u32 ea, u64 value, unsigned width) {
    if (fault_)
        return;
    if (width == 8 && (ea & 7U) == 4U) {
        Store(ea, value >> 32U, 4);
        Store(ea + 4U, value, 4);
        return;
    }
    if ((ea & (width - 1U)) != 0) {
        if (width <= 4) {
            for (unsigned i = 0; i < width && !fault_; ++i)
                Store(ea + i, value >> ((width - 1U - i) * 8U), 1);
            return;
        }
        state_.dar = ea;
        RaiseException(0x600);
        return;
    }
    u32 pa = 0;
    MemoryAttributes attributes;
    if (!TranslateDataFast(ea, true, pa, attributes))
        return;
    if ((state_.dabr & 0x3U) != 0 && CheckDataBreakpoint(ea, true))
        return;
    if (profile_) profile_->Access(id_, pa, true, false);
    reservation_valid_ = false;
    const u32 line_address = pa & ~(kCacheLineBytes - 1U);
    if (attributes.coherent)
        bus_.SnoopCoherentInvalidate(line_address, kCacheLineBytes, id_, true);
    if (!attributes.cacheable || (state_.hid0 & kDataCacheEnable) == 0 ||
        attributes.write_through) {
        WriteBus(pa, value, width);
        // Write-through misses do not allocate. An aliased write-back line
        // must retain its dirty state (602 manual section 3.7.5).
        if (attributes.cacheable && (state_.hid0 & kDataCacheEnable) != 0) {
            if (DataCacheLine *line = FindDataCacheLine(pa)) {
                WriteDataCacheLine(*line, static_cast<unsigned>(pa & (kCacheLineBytes - 1U)),
                                   value, width);
            }
        }
        return;
    }
    DataCacheLine *line = FindDataCacheLine(pa);
    if (line == nullptr) {
        if ((state_.hid0 & kDataCacheLock) != 0) {
            WriteBus(pa, value, width);
            return;
        }
        line = &FillDataCacheLine(pa, attributes, false);
    }
    WriteDataCacheLine(*line, static_cast<unsigned>(pa & (kCacheLineBytes - 1U)), value, width);
    line->dirty = true;
}
u32 Ppc602::FetchInstruction(u32 pa, bool cache_inhibited) {
    if (cache_inhibited || (state_.hid0 & kInstructionCacheEnable) == 0)
        return bus_.Read32(pa, id_);

    const u32 base = pa & ~31U;
    const unsigned word = (pa >> 2U) & 7U;
    if (cached_instruction_block_ != nullptr && cached_instruction_block_->valid &&
        cached_instruction_block_->base == base) {
        cached_instruction_set_->least_recently_used = cached_instruction_way_ ^ 1U;
        return cached_instruction_block_->words[word];
    }
    auto &set = instruction_cache_[InstructionSetIndex(pa)];
    for (unsigned way = 0; way < set.ways.size(); ++way) {
        auto &block = set.ways[way];
        if (block.valid && block.base == base) {
            set.least_recently_used = way ^ 1U;
            cached_instruction_set_ = &set;
            cached_instruction_block_ = &block;
            cached_instruction_way_ = way;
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
    // SDRAM reads have no bus side effects, so copy a block that lies wholly
    // in SDRAM directly; anything else takes the per-word bus path.
    if (const u8 *ram = bus_.SdramPointer(base, kCacheLineBytes)) {
        for (unsigned i = 0; i < block.words.size(); ++i) block.words[i] = ReadBe32(ram + i * 4U);
    } else {
        for (unsigned i = 0; i < block.words.size(); ++i)
            block.words[i] = bus_.Read32(base + i * 4U, id_);
    }
    block.handlers = {};
    block.planned = false;
    set.least_recently_used = way ^ 1U;
    cached_instruction_set_ = &set;
    cached_instruction_block_ = &block;
    cached_instruction_way_ = way;
    return block.words[word];
}

u32 Ppc602::FetchDecodedSlow(u32 pa, bool cache_inhibited, OpHandler &handler) {
    const u32 op = FetchInstruction(pa, cache_inhibited);
    InstructionBlock *block = cached_instruction_block_;
    if (!cache_inhibited && (state_.hid0 & kInstructionCacheEnable) != 0 && block != nullptr &&
        block->valid && block->base == (pa & ~31U)) {
        const unsigned index = (pa >> 2U) & 7U;
        handler = block->handlers[index];
        if (handler == nullptr) return DecodeIntoBlock(*block, index, handler);
        return op;
    }
    handler = DecodeMemoized(op);
    return op;
}
u32 Ppc602::DecodeIntoBlock(InstructionBlock &block, unsigned index, OpHandler &handler) noexcept {
    const u32 op = block.words[index];
    handler = block.handlers[index] = DecodeMemoized(op);
    return op;
}

bool Ppc602::DispatchReference(u32 op) {
    // Dispatch by primary opcode so an instruction does not probe handlers that
    // cannot decode it. Extended (31) opcodes still try integer, memory, then
    // system, matching the order those units claim them.
    const unsigned primary = op >> 26U;
    bool handled = false;
    if (primary == 31U) {
        const unsigned xo = (op >> 1U) & 1023U;
        const unsigned d = (op >> 21U) & 31U;
        // The OS enters and leaves critical sections constantly; keep mfmsr,
        // mtmsr and sync off the extended-opcode probe path.
        if (xo == 83U || xo == 146U) {
            if ((state_.msr & 0x4000U) != 0) {
                RaiseException(0x700, 0x40000);
            } else if (xo == 83U) {
                state_.gpr[d] = state_.msr;
            } else {
                WriteMsr(state_.gpr[d]);
            }
            handled = true;
        } else if (xo == 598U) {
            handled = true;
        } else {
            handled = ExecuteInteger(op) || ExecuteMemory(op) || ExecuteSystem(op);
        }
    } else if (primary == 18U) {
        const u32 disp = static_cast<u32>(std::bit_cast<i32>((op & 0x03FFFFFCU) << 6U) >> 6U);
        const u32 pc_now = state_.pc;
        const u32 target = (op & 2U) != 0 ? disp : pc_now + disp;
        if ((op & 1U) != 0) state_.lr = pc_now + 4;
        state_.pc = target - 4U;
        handled = true;
    } else if (primary == 19U) {
        // isync is a no-op here; it dominates the guest's lock spin loop.
        if (((op >> 1U) & 1023U) == 150U)
            handled = true;
        else
            handled = ExecuteSystem(op);
    } else if (primary >= 24U && primary <= 29U) {
        // ori/oris/xori/xoris/andi./andis. are common in address construction.
        const unsigned s = (op >> 21U) & 31U;
        const unsigned a = (op >> 16U) & 31U;
        const u32 ui = (primary & 1U) != 0 ? (op & 0xFFFFU) << 16U : op & 0xFFFFU;
        const u32 value = primary < 26U ? state_.gpr[s] | ui
                          : primary < 28U ? state_.gpr[s] ^ ui
                                         : state_.gpr[s] & ui;
        state_.gpr[a] = value;
        if (primary >= 28U) Record(value);
        handled = true;
    } else if (primary == 16U || primary == 17U || primary == 3U) {
        handled = ExecuteSystem(op);
    } else if (primary >= 32U && primary <= 55U) {
        handled = ExecuteMemory(op);
    } else if (primary == 59U || primary == 63U) {
        handled = ExecuteFloat(op);
    } else {
        handled = ExecuteInteger(op);
    }
    return handled;
}
CycleCount Ppc602::Step() {
    if (profile_) profile_->BeginStep(id_);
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
    // MPC602 user manual, section 9.2: MSR[POW] activates the mode
    // selected by HID0. In doze, instruction dispatch stops but TB/DEC
    // and bus snooping remain active. Check interrupts first so an enabled
    // external/decrementer exception wakes the CPU through RaiseException,
    // which clears POW. Do not reuse halted: that is the reset-held state
    // and does not advance timers or recognize interrupts.
    if ((state_.msr & 0x00040000U) != 0 && (state_.hid0 & 0x00800000U) != 0) {
        AdvanceTimersForStep();
        return 1;
    }
    if ((state_.pc & 3U) != 0) {
        RaiseException(0x600);
        AdvanceTimersForStep();
        return 1;
    }
    u32 pa = 0;
    MemoryAttributes attributes;
    // A known effective-to-physical block mapping already includes the MMU
    // permission/attribute checks. Keep cache enable, validity and generation
    // guards live; no fetch/LRU update occurs before the IABR check below.
    InstructionBlock* block = cached_instruction_block_;
    const bool decoded_hit = HasDecodedMapping();
    if (!decoded_hit && !TranslateInstructionFast(state_.pc, pa, attributes)) {
        AdvanceTimersForStep();
        return 1;
    }
    // Instruction Address Breakpoint: the 602 compares IABR[0:29] against the
    // effective address of the next instruction to complete and takes the
    // exception before that instruction executes. IABR[31] is ignored.
    if ((state_.iabr & 0x2U) != 0 && ((state_.pc ^ state_.iabr) & 0xFFFFFFFCU) == 0) {
        RaiseException(0x1300);
        AdvanceTimersForStep();
        return 1;
    }
    OpHandler handler = nullptr;
    u32 op;
    if (decoded_hit) {
        cached_instruction_set_->least_recently_used = cached_instruction_way_ ^ 1U;
        const unsigned index = (state_.pc >> 2U) & 7U;
        op = block->words[index];
        handler = block->handlers[index];
        if (handler == nullptr) DecodeIntoBlock(*block, index, handler);
    } else if (predecode_enabled_) {
        op = FetchDecoded(pa, !attributes.cacheable, handler);
        block = cached_instruction_block_;
        if (attributes.cacheable && (state_.hid0 & kInstructionCacheEnable) != 0 &&
            block != nullptr && block->valid && block->base == (pa & ~31U)) {
            cached_fetch_ea_base_ = state_.pc & ~31U;
            cached_fetch_pa_base_ = pa & ~31U;
            cached_fetch_generation_ = translation_generation_;
        }
    } else {
        op = FetchInstructionFast(pa, !attributes.cacheable);
    }
    ExecuteDecoded(op, handler, decoded_hit);
    return 1;
}

void Ppc602::ExecuteDecoded(u32 op, OpHandler handler, bool decoded_hit) {
    const u32 pc = state_.pc;
    // Trace state is sampled before execution: mtmsr takes effect for the
    // following instruction, matching the 602's completion-time trace rule.
    const u32 trace_msr = state_.msr;
    if (profile_) profile_->Dispatch(id_, op, decoded_hit);
    const unsigned primary = op >> 26U;
    const bool handled = handler != nullptr ? handler(*this, op) : DispatchReference(op);
    if (!handled) {
        std::ostringstream message;
        message << "Unimplemented opcode at PC 0x" << std::hex << std::setw(8) << std::setfill('0')
                << pc << ": 0x" << std::setw(8) << op;
        LogMessage(LogLevel::Error, "PPC602", message.str());
        RaiseException(0x700, 0x80000);
    }
    if (!fault_) {
        state_.pc += 4;
        // Trace bookkeeping is only needed when either trace mode is enabled.
        if ((trace_msr & 0x600U) != 0) {
            const unsigned extended = (op >> 1U) & 1023U;
            const bool is_branch =
                primary == 16U || primary == 18U ||
                (primary == 19U && (extended == 16U || extended == 528U));
            // The 602 deviates from the architecture by never tracing isync.
            const bool is_isync = primary == 19U && extended == 150U;
            if ((trace_msr & 0x400U) != 0 && !is_isync)
                RaiseException(0xD00);
            else if ((trace_msr & 0x200U) != 0 && is_branch)
                RaiseException(0xD00);
        }
    }
    AdvanceTimersForStep();
}

// Zero means that the caller must take the ordinary Step path, including
// cold instruction fetches, precise debugging and interrupt delivery.
CycleCount Ppc602::TryBlock(CycleCount budget, CycleCount& deferred, const bool& device_access) {
    if (!HasDecodedMapping() || (state_.pc & 3U) || (state_.iabr & 2U) ||
        (state_.msr & 0x600U) || IsIdle())
        return 0;
    auto& line = *cached_instruction_block_;
    if (!line.planned) PlanBlocks(line);
    const unsigned start = (state_.pc >> 2U) & 7U;
    const unsigned end = line.ends[start];
    CycleCount done = 0;
    for (unsigned i = start; i < end && done < budget; ++i) {
        // DEC can become pending on any instruction, including mid-block.
        if ((state_.msr & 0x8000U) && (state_.external_irq_pending || state_.decrementer_pending))
            break;
        if (profile_) profile_->BeginStep(id_);
        fault_ = false;
        cached_instruction_set_->least_recently_used = cached_instruction_way_ ^ 1U;
        ExecuteDecoded(line.words[i], line.handlers[i], true);
        ++done;
        // The device hook consumes earlier deferred cycles *inside* a load
        // or store. The machine finishes the accessing cycle separately.
        if (device_access) break;
        ++deferred;
        if (fault_) break;
    }
    if (profile_ && done) profile_->RecordBlock(id_, done);
    return done;
}

CycleCount Ppc602::RunCycles(CycleCount budget_cycles) {
    CycleCount executed = 0;
    CycleCount deferred = 0;
    while (executed < budget_cycles && !state_.halted) {
        const auto done = mode_ == CpuExecutionMode::Blocks
                              ? TryBlock(budget_cycles - executed, deferred, false) : 0;
        executed += done ? done : Step();
    }
    return executed;
}
} // namespace m2
