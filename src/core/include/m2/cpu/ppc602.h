#pragma once

#include "m2/bus/address_bus.h"
#include "m2/common/types.h"
#include "m2/cpu/execution_profile.h"

#include <array>

namespace m2 {

enum class CpuExecutionMode : u8 {
    Interpreter = 0,
    Blocks, // Portable, cached basic blocks with single-step fallback
    Jit, // Future x86_64 / ARM64 dynamic recompiler backend
};

/// Architectural register state of a Motorola/IBM PowerPC 602 processor.
/// Note: The PPC602 implements a single-precision-only hardware FPU (32 x float)
/// and a Protection-Only MMU mode used by Portfolio OS.
struct Ppc602State {
    std::array<u32, 32> gpr{};
    std::array<f32, 32> fpr{};

    u32 pc = 0;
    u32 cr = 0;
    u32 lr = 0;
    u32 ctr = 0;
    u32 xer = 0;
    u32 fpscr = 0;
    u32 msr = 0;

    // Supervisor & exception registers
    u32 srr0 = 0;
    u32 srr1 = 0;
    u32 dar = 0;
    u32 dsisr = 0;
    std::array<u32, 4> sprg{};
    std::array<u32, 16> sr{};
    std::array<u32, 8> ibat{};
    std::array<u32, 8> dbat{};

    u32 pvr = 0x00050201U; // PowerPC 602 Processor Version Register
    u32 hid0 = 0;
    u32 dec = 0;
    u64 tb = 0;

    u32 sdr1 = 0, ear = 0, iabr = 0, dabr = 0;
    u32 tcr = 0, ibr = 0, esasrr = 0, sebr = 0, ser = 0;
    u32 sp = 0, lt = 0;
    // Software-reloaded MMU registers (DMISS through RPA).
    std::array<u32, 7> mmu{};
    bool decrementer_pending = false;
    bool halted = false;
    bool external_irq_pending = false;
};

/// Interpreter for the PowerPC 602 core, including the 4 KiB two-way
/// set-associative instruction and data caches. The data cache implements the
/// 602's MEI PowerBus protocol so multiprocessor guest software remains
/// coherent without relying on the emulator's host memory ordering.
class Ppc602 : public CacheSnooper {
  public:
    explicit Ppc602(CpuId id, AddressBus &bus);
    ~Ppc602() override;

    Ppc602(const Ppc602 &) = delete;
    Ppc602 &operator=(const Ppc602 &) = delete;

    void Reset(bool preserve_instruction_cache = false);
    /// Diagnostic reference path: false decodes every instruction through the
    /// original unit-probing dispatcher instead of cached decoded handlers.
    void SetPredecodeEnabled(bool enabled) noexcept { predecode_enabled_ = enabled; }
    void SetExecutionMode(CpuExecutionMode mode) noexcept { mode_ = mode; }
    [[nodiscard]] CpuExecutionMode ExecutionMode() const noexcept { return mode_; }

    /// Advance one CPU cycle, executing an instruction unless halted or dozing.
    CycleCount Step();

    /// Execute up to `budget_cycles` and return actual cycles executed.
    CycleCount RunCycles(CycleCount budget_cycles);

    /// Advance architectural timers by timer ticks (also active during doze).
    void Tick(CycleCount ticks = 1) noexcept;
    void SetTimeBaseDivider(u32 divider) noexcept {
        tb_divider_ = (divider == 0) ? 1U : divider;
        tb_countdown_ = tb_divider_;
    }
    void RaiseException(u32 vector, u32 cause = 0, bool next_instruction = false);

    void SetExternalInterrupt(bool asserted) noexcept { state_.external_irq_pending = asserted; }

    /// True when Step() would do nothing but advance the timers: held in
    /// reset, or dozing with no enabled external/decrementer wake-up pending.
    /// Mirrors the checks at the top of Step().
    [[nodiscard]] bool IsIdle() const noexcept {
        if (state_.halted) return true;
        if ((state_.msr & 0x00040000U) == 0 || (state_.hid0 & 0x00800000U) == 0) return false;
        return (state_.msr & 0x8000U) == 0 ||
               (!state_.external_irq_pending && !state_.decrementer_pending);
    }
    /// Idle steps that can be skipped before the decrementer underflows. The
    /// step that underflows is included: its wake-up is seen by the next Step().
    [[nodiscard]] CycleCount IdleCyclesBeforeTimerEvent() const noexcept {
        if (state_.halted) return ~CycleCount{0};
        return tb_countdown_ + static_cast<CycleCount>(state_.dec) * tb_divider_;
    }
    /// Equivalent to `cycles` calls to Step() while IsIdle() holds.
    void SkipIdleCycles(CycleCount cycles) noexcept {
        if (state_.halted) return;  // Reset-held: Step() advances nothing.
        if (cycles < tb_countdown_) {
            tb_countdown_ -= static_cast<u32>(cycles);
            return;
        }
        const CycleCount rest = cycles - tb_countdown_;
        tb_countdown_ = tb_divider_ - static_cast<u32>(rest % tb_divider_);
        Tick(1U + rest / tb_divider_);
    }

    [[nodiscard]] CpuId Id() const noexcept { return id_; }
    [[nodiscard]] const Ppc602State &State() const noexcept { return state_; }
    /// Direct state access (debugger, tests). The caller may rewrite MSR, HID0
    /// or MMU registers, so cached translations are dropped.
    [[nodiscard]] Ppc602State &MutableState() noexcept {
        InvalidateTranslationCache();
        return state_;
    }

    /// PowerBus MEI snoop: push modified data back, then invalidate.
    void SnoopInvalidate(PhysAddr address, u32 size) override;
    /// PowerBus DMA write snoop: push modified data back and invalidate any
    /// overlapping block, independent of the block's coherence attribute.
    void SnoopDmaWrite(PhysAddr address, u32 size) override;
    /// PowerBus DMA read snoop: push modified data back to memory.
    void SnoopDmaRead(PhysAddr address, u32 size) override;
    [[nodiscard]] bool DmaSnoopNeeded(PhysAddr address, u32 size, bool write) const override;

  private:
    friend struct Ppc602Handlers;
    /// Executes one decoded instruction; false means unimplemented.
    using OpHandler = bool (*)(Ppc602 &, u32 op);
    /// Maps an instruction word to its handler. Pure function of the word.
    [[nodiscard]] static OpHandler Decode(u32 op) noexcept;
    /// Reference dispatcher: probes the units by primary opcode.
    bool DispatchReference(u32 op);
    bool predecode_enabled_ = true;
    /// Unit that claims each primary-31 extended opcode, learned on first use
    /// by probing in the reference order: 0 unknown, 1 integer, 2 memory,
    /// 3 system, 4 none. Units decide their claim from the extended opcode
    /// alone and reject without side effects.
    std::array<u8, 1024> extended_unit_{};
    /// Decode() results keyed by instruction word. Decode is a pure function
    /// of the word, so this needs no invalidation; it saves re-decoding words
    /// whenever instruction cache refills clear the per-block handlers.
    struct DecodeMemoEntry {
        u32 op = 0;
        OpHandler handler = nullptr;
    };
    std::array<DecodeMemoEntry, 4096> decode_memo_{};
    [[nodiscard]] OpHandler DecodeMemoized(u32 op) noexcept {
        DecodeMemoEntry &entry = decode_memo_[(op * 0x9E3779B1U) >> 20U];
        if (entry.handler == nullptr || entry.op != op) entry = {op, Decode(op)};
        return entry.handler;
    }

    // Accept both const and mutable cache sets so the probe and snoop visit
    // the same lines without updating the cache's replacement state.
    template <typename Sets, typename Visit>
    static bool VisitSnoopLines(Sets& sets, PhysAddr address, u32 size, Visit visit);
    void SnoopDataCache(PhysAddr address, u32 size, bool invalidate);
    struct InstructionBlock {
        std::array<u32, 8> words{};
        u32 base = 0;
        bool valid = false;
        /// Decoded handlers for words, filled lazily. Words change only when
        /// the block is filled (which clears these) or reset with the block.
        std::array<OpHandler, 8> handlers{};
        // Exclusive end for each possible entry point. An empty span uses
        // Step(). Refilled lines must discard both handlers and boundaries.
        std::array<u8, 8> ends{};
        bool planned = false;
    };
    struct InstructionSet {
        std::array<InstructionBlock, 2> ways{};
        unsigned least_recently_used = 0;
    };
    static constexpr u32 kInstructionCacheEnable = 0x8000U;
    static constexpr u32 kInstructionCacheLock = 0x2000U;
    static constexpr u32 kInstructionCacheFlashInvalidate = 0x0800U;
    static constexpr unsigned InstructionSetIndex(u32 address) { return (address >> 5U) & 63U; }
    std::array<InstructionSet, 64> instruction_cache_{};
    /// Last block hit by fetch; sequential fetches skip the set search.
    InstructionSet *cached_instruction_set_ = nullptr;
    InstructionBlock *cached_instruction_block_ = nullptr;
    unsigned cached_instruction_way_ = 0;
    /// Effective mapping of the last decoded block. Translation changes bump
    /// the generation; cache invalidation still gates this on block.valid.
    u32 cached_fetch_ea_base_ = 0;
    u32 cached_fetch_pa_base_ = 0;
    u64 cached_fetch_generation_ = 0;
    [[nodiscard]] bool HasDecodedMapping() const noexcept {
        const auto* line = cached_instruction_block_;
        return predecode_enabled_ && (state_.hid0 & kInstructionCacheEnable) != 0 &&
               line != nullptr && line->valid && cached_fetch_generation_ == translation_generation_ &&
               cached_fetch_ea_base_ == (state_.pc & ~31U) && cached_fetch_pa_base_ == line->base;
    }
    void PlanBlocks(InstructionBlock& line) noexcept;
    void ExecuteDecoded(u32 op, OpHandler handler, bool decoded_hit);
    CycleCount TryBlock(CycleCount budget, CycleCount& deferred, const bool& device_access);
    u32 FetchInstruction(u32 pa, bool cache_inhibited);
    [[nodiscard]] u32 FetchInstructionFast(u32 pa, bool cache_inhibited) {
        if (!cache_inhibited && (state_.hid0 & kInstructionCacheEnable) != 0 &&
            cached_instruction_block_ != nullptr && cached_instruction_block_->valid &&
            cached_instruction_block_->base == (pa & ~31U)) {
            cached_instruction_set_->least_recently_used = cached_instruction_way_ ^ 1U;
            return cached_instruction_block_->words[(pa >> 2U) & 7U];
        }
        return FetchInstruction(pa, cache_inhibited);
    }
    /// FetchInstructionFast plus the word's decoded handler, cached in the
    /// instruction cache block when the fetch went through the cache.
    [[nodiscard]] u32 FetchDecoded(u32 pa, bool cache_inhibited, OpHandler &handler) {
        InstructionBlock *block = cached_instruction_block_;
        if (!cache_inhibited && (state_.hid0 & kInstructionCacheEnable) != 0 &&
            block != nullptr && block->valid && block->base == (pa & ~31U)) {
            cached_instruction_set_->least_recently_used = cached_instruction_way_ ^ 1U;
            const unsigned index = (pa >> 2U) & 7U;
            const OpHandler slot = block->handlers[index];
            const u32 op = block->words[index];
            if (slot == nullptr) return DecodeIntoBlock(*block, index, handler);
            handler = slot;
            return op;
        }
        return FetchDecodedSlow(pa, cache_inhibited, handler);
    }
    /// Miss path of FetchDecoded: fetch through the cache model or the bus.
    u32 FetchDecodedSlow(u32 pa, bool cache_inhibited, OpHandler &handler);
    u32 DecodeIntoBlock(InstructionBlock &block, unsigned index, OpHandler &handler) noexcept;

    /// Page/block attributes decoded from BAT, PTE, or HID0[WIMG].
    struct MemoryAttributes {
        bool cacheable = true;
        bool write_through = false;
        bool coherent = false;
        bool guarded = false;
    };

    /// One 32-byte data cache block. Bytes are stored in big-endian memory
    /// order, exactly as they appear in SDRAM, so byte/word extraction honours
    /// PowerPC numbering without host-endian helpers.
    struct DataCacheLine {
        std::array<u8, 32> bytes{};
        u32 tag = 0;
        bool valid = false;
        bool dirty = false;
    };
    struct DataCacheSet {
        std::array<DataCacheLine, 2> ways{};
        unsigned least_recently_used = 0;
    };
    static constexpr u32 kDataCacheEnable = 0x4000U;
    static constexpr u32 kDataCacheLock = 0x1000U;
    static constexpr u32 kDataCacheFlashInvalidate = 0x0400U;
    static constexpr unsigned kCacheLineBytes = 32;
    static constexpr unsigned kDataCacheSets = 64;
    static constexpr unsigned DataCacheSetIndex(u32 address) {
        return (address >> 5U) & (kDataCacheSets - 1U);
    }
    std::array<DataCacheSet, kDataCacheSets> data_cache_{};

    static MemoryAttributes DecodeAttributes(u32 wimg) noexcept {
        MemoryAttributes attributes;
        attributes.write_through = (wimg & 0x8U) != 0;
        attributes.cacheable = (wimg & 0x4U) == 0;
        attributes.coherent = (wimg & 0x2U) != 0;
        attributes.guarded = (wimg & 0x1U) != 0;
        return attributes;
    }
    [[nodiscard]] DataCacheLine *FindDataCacheLine(u32 pa) noexcept {
        auto &set = data_cache_[DataCacheSetIndex(pa)];
        const u32 tag = pa & ~(kCacheLineBytes - 1U);
        for (unsigned way = 0; way < set.ways.size(); ++way) {
            auto &line = set.ways[way];
            if (!line.valid || line.tag != tag) {
                continue;
            }
            set.least_recently_used = way ^ 1U;
            return &line;
        }
        return nullptr;
    }
    DataCacheLine &AllocateDataCacheLine(u32 pa);
    DataCacheLine &FillDataCacheLine(u32 pa, const MemoryAttributes &attributes, bool broadcast);
    void WriteBackDataCacheLine(DataCacheLine &line);
    void InvalidateDataCache();
    [[nodiscard]] static u64 ReadDataCacheLine(const DataCacheLine &line, unsigned offset,
                                               unsigned width) noexcept {
        switch (width) {
        case 1:
            return line.bytes[offset];
        case 2:
            return ReadBe16(line.bytes.data() + offset);
        case 4:
            return ReadBe32(line.bytes.data() + offset);
        default:
            return ReadBe64(line.bytes.data() + offset);
        }
    }
    static void WriteDataCacheLine(DataCacheLine &line, unsigned offset, u64 value,
                                   unsigned width) noexcept {
        switch (width) {
        case 1:
            line.bytes[offset] = static_cast<u8>(value);
            break;
        case 2:
            WriteBe16(line.bytes.data() + offset, static_cast<u16>(value));
            break;
        case 4:
            WriteBe32(line.bytes.data() + offset, static_cast<u32>(value));
            break;
        default:
            WriteBe64(line.bytes.data() + offset, value);
            break;
        }
    }
    void ExecuteDcbf(u32 ea);
    void ExecuteDcbst(u32 ea);
    void ExecuteDcbi(u32 ea);
    void ExecuteDcbz(u32 ea);
    void ExecuteDcbt(u32 ea);
    void ExecuteCacheBlockOperation(u32 ea, bool write_back, bool invalidate);

    struct TlbEntry {
        u32 address = 0, vsid = 0, permissions = 0;
        bool valid = false;
        bool protection_only = false;
    };
    /// tlbld/tlbli insert each entry at the slot named by the low five bits of
    /// its 4 KiB page number (normal mode) or 128 KiB region number
    /// (protection-only mode), so a translation probes exactly that slot.
    static constexpr unsigned TlbSlotIndex(u32 ea, bool protection_only) noexcept {
        return (ea >> (protection_only ? 17U : 12U)) & 31U;
    }
    std::array<TlbEntry, 32> itlb_{}, dtlb_{};

    /// Recently resolved instruction translations. Any MMU-visible state change
    /// bumps the generation, which invalidates every entry at once.
    struct InstructionTranslationEntry {
        u32 ea_page = 0;
        u32 pa_page = 0;
        MemoryAttributes attributes{};
        u64 generation = 0;
        bool valid = false;
    };
    static constexpr unsigned kInstructionTranslations = 64;
    std::array<InstructionTranslationEntry, kInstructionTranslations>
        instruction_translations_{};
    /// Successful data translations, kept apart for loads and stores because
    /// page protection can allow one and fault the other.
    std::array<InstructionTranslationEntry, kInstructionTranslations> load_translations_{};
    std::array<InstructionTranslationEntry, kInstructionTranslations> store_translations_{};
    [[nodiscard]] InstructionTranslationEntry &TranslationSlot(u32 ea, bool instruction,
                                                              bool store) noexcept {
        auto &table = instruction ? instruction_translations_
                      : store     ? store_translations_
                                  : load_translations_;
        return table[(ea >> 12U) & (kInstructionTranslations - 1U)];
    }
    u64 translation_generation_ = 1;
    void InvalidateTranslationCache() noexcept { ++translation_generation_; }
    [[nodiscard]] bool TranslateInstructionFast(u32 ea, u32 &pa, MemoryAttributes &attributes) {
        auto &cached =
            instruction_translations_[(ea >> 12U) & (kInstructionTranslations - 1U)];
        if (cached.valid && cached.generation == translation_generation_ &&
            cached.ea_page == (ea & 0xFFFFF000U)) {
            pa = cached.pa_page | (ea & 0xFFFU);
            attributes = cached.attributes;
            return true;
        }
        return Translate(ea, true, false, pa, &attributes);
    }
    /// Data-side equivalent: the cached hit inline, Translate() otherwise.
    [[nodiscard]] bool TranslateDataFast(u32 ea, bool store, u32 &pa,
                                         MemoryAttributes &attributes) {
        const auto &cached = TranslationSlot(ea, false, store);
        if (cached.valid && cached.generation == translation_generation_ &&
            cached.ea_page == (ea & 0xFFFFF000U)) {
            pa = cached.pa_page | (ea & 0xFFFU);
            attributes = cached.attributes;
            return true;
        }
        return Translate(ea, false, store, pa, &attributes);
    }

    std::array<u32, 4> temporary_gpr_{};
    void WriteMsr(u32 value);
    bool reservation_valid_ = false;
    u32 reservation_address_ = 0;
    u64 reservation_generation_ = 0;
    u32 tb_divider_ = 1;
    u32 tb_countdown_ = 1;
    bool fault_ = false;
    void AdvanceTimersForStep() noexcept;
    bool Translate(u32 ea, bool instruction, bool store, u32 &pa,
                   MemoryAttributes *attributes = nullptr, bool raise_faults = true, bool cache_zero = false);
    bool CheckDataBreakpoint(u32 ea, bool store);
    [[nodiscard]] u64 ReadBus(u32 pa, unsigned width);
    void WriteBus(u32 pa, u64 value, unsigned width);
    u64 Load(u32 ea, unsigned width);
    void Store(u32 ea, u64 value, unsigned width);
    void SetCrField(unsigned field, u32 value);
    void Record(u32 value);
    bool ExecuteInteger(u32 op);
    bool ExecuteMemory(u32 op);
    bool ExecuteFloat(u32 op);
    bool ExecuteSystem(u32 op);
    u32 ReadSpr(unsigned spr);
    bool WriteSpr(unsigned spr, u32 value);
    friend class Machine;
    ExecutionProfile* profile_ = nullptr;
    CpuId id_;
    AddressBus &bus_;
    CpuExecutionMode mode_ = CpuExecutionMode::Interpreter;
    Ppc602State state_{};
};

} // namespace m2
