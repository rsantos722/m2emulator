#pragma once

#include <array>

#include "m2/bus/address_bus.h"
#include "m2/common/types.h"

namespace m2 {

enum class CpuExecutionMode : u8 {
    Interpreter = 0,
    Jit,  // Future x86_64 / ARM64 dynamic recompiler backend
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

    u32 pvr = 0x00050201U;  // PowerPC 602 Processor Version Register
    u32 hid0 = 0;
    u32 dec = 0;
    u64 tb = 0;

    bool halted = false;
    bool external_irq_pending = false;
};

class Ppc602 {
public:
    explicit Ppc602(CpuId id, AddressBus& bus);

    void Reset();
    void SetExecutionMode(CpuExecutionMode mode) noexcept { mode_ = mode; }
    [[nodiscard]] CpuExecutionMode ExecutionMode() const noexcept { return mode_; }

    /// Execute a single instruction and return consumed CPU cycles.
    CycleCount Step();

    /// Execute up to `budget_cycles` and return actual cycles executed.
    CycleCount RunCycles(CycleCount budget_cycles);

    void SetExternalInterrupt(bool asserted) noexcept { state_.external_irq_pending = asserted; }

    [[nodiscard]] CpuId Id() const noexcept { return id_; }
    [[nodiscard]] const Ppc602State& State() const noexcept { return state_; }
    [[nodiscard]] Ppc602State& MutableState() noexcept { return state_; }

private:
    CpuId id_;
    AddressBus& bus_;
    CpuExecutionMode mode_ = CpuExecutionMode::Interpreter;
    Ppc602State state_{};
};

}  // namespace m2
