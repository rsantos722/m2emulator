#pragma once

#include "m2/bus/address_bus.h"
#include "m2/common/types.h"

#include <array>

namespace m2 {

enum class CpuExecutionMode : u8 {
    Interpreter = 0,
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

class Ppc602 {
  public:
    explicit Ppc602(CpuId id, AddressBus &bus);

    void Reset(bool preserve_instruction_cache = false);
    void SetExecutionMode(CpuExecutionMode mode) noexcept { mode_ = mode; }
    [[nodiscard]] CpuExecutionMode ExecutionMode() const noexcept { return mode_; }

    /// Execute a single instruction and return consumed CPU cycles.
    CycleCount Step();

    /// Execute up to `budget_cycles` and return actual cycles executed.
    CycleCount RunCycles(CycleCount budget_cycles);

    /// Advance architectural timers by CPU ticks (one tick per interpreted instruction).
    void Tick(CycleCount ticks = 1) noexcept;
    void SetTimeBaseDivider(u32 divider) noexcept { tb_divider_ = (divider == 0) ? 1U : divider; }
    void RaiseException(u32 vector, u32 cause = 0, bool next_instruction = false);

    void SetExternalInterrupt(bool asserted) noexcept { state_.external_irq_pending = asserted; }

    [[nodiscard]] CpuId Id() const noexcept { return id_; }
    [[nodiscard]] const Ppc602State &State() const noexcept { return state_; }
    [[nodiscard]] Ppc602State &MutableState() noexcept { return state_; }

  private:
    struct InstructionBlock {
        std::array<u32, 8> words{};
        u32 base = 0;
        bool valid = false;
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
    u32 FetchInstruction(u32 pa, bool cache_inhibited);

    struct TlbEntry {
        u32 address = 0, vsid = 0, permissions = 0;
        bool valid = false;
        bool protection_only = false;
    };
    std::array<TlbEntry, 32> itlb_{}, dtlb_{};
    std::array<u32, 4> temporary_gpr_{};
    void WriteMsr(u32 value);
    bool reservation_valid_ = false;
    u32 reservation_address_ = 0;
    u64 reservation_generation_ = 0;
    u32 tb_divider_ = 1;
    u32 tb_cycle_accum_ = 0;
    bool fault_ = false;
    void AdvanceTimersForStep() noexcept;
    bool Translate(u32 ea, bool instruction, bool store, u32 &pa, bool *cache_inhibited = nullptr);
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
    CpuId id_;
    AddressBus &bus_;
    CpuExecutionMode mode_ = CpuExecutionMode::Interpreter;
    Ppc602State state_{};
};

} // namespace m2
