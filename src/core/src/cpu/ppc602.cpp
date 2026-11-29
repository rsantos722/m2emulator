#include "m2/cpu/ppc602.h"

#include "m2/bus/memory_map.h"

namespace m2 {

namespace {

constexpr u32 kMsrIpBit = 1U << 6U;  // Exception prefix: 0xFFF00000 at reset

}  // namespace

Ppc602::Ppc602(CpuId id, AddressBus& bus) : id_(id), bus_(bus) {
    Reset();
}

void Ppc602::Reset() {
    state_ = Ppc602State{};
    state_.pc = mem::kPpcResetVector;
    state_.msr = kMsrIpBit;
    // Slave CPU starts halted until brought up by Master CPU / BDA reset logic.
    state_.halted = (id_ == CpuId::Slave);
}

CycleCount Ppc602::Step() {
    if (state_.halted) {
        return 1;
    }

    const u32 opcode = bus_.Read32(state_.pc, id_);
    const u32 primary = (opcode >> 26U) & 0x3FU;

    // Scaffolding interpreter stub: decode `ori` (incl. `nop` = 0x60000000) and unconditional
    // relative branch (`b` = primary 18) so early harness tests can exercise instruction fetch.
    if (primary == 24U) {
        // ori rA, rS, UIMM
        const u32 rs = (opcode >> 21U) & 0x1FU;
        const u32 ra = (opcode >> 16U) & 0x1FU;
        const u32 uimm = opcode & 0xFFFFU;
        state_.gpr[ra] = state_.gpr[rs] | uimm;
        state_.pc += 4U;
    } else if (primary == 18U) {
        // b / bl / ba / bla
        i32 li = static_cast<i32>(opcode & 0x03FFFFFCU);
        if ((li & 0x02000000) != 0) {
            li |= static_cast<i32>(0xFC000000U);
        }
        const bool aa = (opcode & 0x2U) != 0;
        const bool lk = (opcode & 0x1U) != 0;
        if (lk) {
            state_.lr = state_.pc + 4U;
        }
        state_.pc = aa ? static_cast<u32>(li) : static_cast<u32>(static_cast<i32>(state_.pc) + li);
    } else {
        // Unimplemented instruction in scaffold: halt cleanly rather than spinning forever.
        state_.halted = true;
    }

    return 1;
}

CycleCount Ppc602::RunCycles(CycleCount budget_cycles) {
    CycleCount executed = 0;
    while (executed < budget_cycles && !state_.halted) {
        executed += Step();
    }
    return executed;
}

}  // namespace m2
