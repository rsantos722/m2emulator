#include "m2/cpu/ppc602.h"

#include <bit>

// Decoded instruction handlers. Each handler reproduces the reference
// dispatcher's result for the opcodes Decode() routes to it: hot instructions
// get dedicated straight-line implementations, and the rest call the unit the
// reference dispatcher would reach first. SetPredecodeEnabled(false) restores
// the reference dispatcher for comparison.
namespace m2 {
namespace {
constexpr unsigned FieldD(u32 op) { return (op >> 21U) & 31U; }
constexpr unsigned FieldA(u32 op) { return (op >> 16U) & 31U; }
constexpr unsigned FieldB(u32 op) { return (op >> 11U) & 31U; }
constexpr u32 SignedImmediate(u32 op) {
    return static_cast<u32>(static_cast<i32>(static_cast<i16>(op & 0xFFFFU)));
}
constexpr unsigned ExtendedOpcode(u32 op) { return (op >> 1U) & 1023U; }
// PowerPC bits run 0 (most significant) to 31; the range wraps when mb > me.
constexpr u32 Mask(unsigned mb, unsigned me) {
    const u32 high = 0xFFFFFFFFU << (31U - me), low = 0xFFFFFFFFU >> mb;
    return mb <= me ? high & low : high | low;
}
} // namespace

struct Ppc602Handlers {
    // Whole units, as the reference dispatcher calls them.
    static bool Integer(Ppc602 &cpu, u32 op) { return cpu.ExecuteInteger(op); }
    static bool Memory(Ppc602 &cpu, u32 op) { return cpu.ExecuteMemory(op); }
    static bool Float(Ppc602 &cpu, u32 op) { return cpu.ExecuteFloat(op); }
    static bool System(Ppc602 &cpu, u32 op) { return cpu.ExecuteSystem(op); }
    static bool NoOperation(Ppc602 &, u32) { return true; }

    static bool Extended(Ppc602 &cpu, u32 op) {
        const unsigned xo = ExtendedOpcode(op);
        u8 &unit = cpu.extended_unit_[xo];
        switch (unit) {
        case 1:
            return cpu.ExecuteInteger(op);
        case 2:
            return cpu.ExecuteMemory(op);
        case 3:
            return cpu.ExecuteSystem(op);
        case 4:
            return false;
        default:
            break;
        }
        // First use: probe in reference order. A unit that rejects an
        // extended opcode does so before any side effect.
        unit = cpu.ExecuteInteger(op)  ? 1U
               : cpu.ExecuteMemory(op) ? 2U
               : cpu.ExecuteSystem(op) ? 3U
                                       : 4U;
        return unit != 4U;
    }
    static bool MoveMsr(Ppc602 &cpu, u32 op) {
        auto &state = cpu.state_;
        if ((state.msr & 0x4000U) != 0)
            cpu.RaiseException(0x700, 0x40000);
        else if (ExtendedOpcode(op) == 83U)
            state.gpr[FieldD(op)] = state.msr;
        else
            cpu.WriteMsr(state.gpr[FieldD(op)]);
        return true;
    }

    static void Compare(Ppc602 &cpu, u32 op, u32 x, u32 y, bool logical) {
        const u32 result = x == y ? 2U
                           : (logical ? x < y
                                      : std::bit_cast<i32>(x) < std::bit_cast<i32>(y))
                               ? 8U
                               : 4U;
        cpu.SetCrField((op >> 23U) & 7U, result | (cpu.state_.xer >> 31U));
    }
    static bool CompareLogicalImmediate(Ppc602 &cpu, u32 op) {
        Compare(cpu, op, cpu.state_.gpr[FieldA(op)], op & 0xFFFFU, true);
        return true;
    }
    static bool CompareImmediate(Ppc602 &cpu, u32 op) {
        Compare(cpu, op, cpu.state_.gpr[FieldA(op)], SignedImmediate(op), false);
        return true;
    }
    static bool CompareRegisters(Ppc602 &cpu, u32 op) {
        const auto &gpr = cpu.state_.gpr;
        Compare(cpu, op, gpr[FieldA(op)], gpr[FieldB(op)], ExtendedOpcode(op) == 32U);
        return true;
    }
    template <bool Shifted>
    static bool AddImmediate(Ppc602 &cpu, u32 op) {
        auto &gpr = cpu.state_.gpr;
        const unsigned a = FieldA(op);
        const u32 imm = SignedImmediate(op);
        gpr[FieldD(op)] = (a == 0 ? 0U : gpr[a]) + (Shifted ? imm << 16U : imm);
        return true;
    }
    static bool LogicalImmediate(Ppc602 &cpu, u32 op) {
        // ori/oris/xori/xoris/andi./andis.
        const unsigned primary = op >> 26U;
        auto &gpr = cpu.state_.gpr;
        const u32 ui = (primary & 1U) != 0 ? (op & 0xFFFFU) << 16U : op & 0xFFFFU;
        const u32 s = gpr[FieldD(op)];
        const u32 value = primary < 26U ? s | ui : primary < 28U ? s ^ ui : s & ui;
        gpr[FieldA(op)] = value;
        if (primary >= 28U) cpu.Record(value);
        return true;
    }
    static bool RotateAndMask(Ppc602 &cpu, u32 op) {
        // rlwinm
        auto &gpr = cpu.state_.gpr;
        const u32 mask = Mask((op >> 6U) & 31U, (op >> 1U) & 31U);
        const u32 result = std::rotl(gpr[FieldD(op)], static_cast<int>(FieldB(op))) & mask;
        gpr[FieldA(op)] = result;
        if ((op & 1U) != 0) cpu.Record(result);
        return true;
    }
    static bool Add(Ppc602 &cpu, u32 op) {
        // add/add. (no OE): no carry or overflow update.
        auto &gpr = cpu.state_.gpr;
        const u32 result = gpr[FieldA(op)] + gpr[FieldB(op)];
        gpr[FieldD(op)] = result;
        if ((op & 1U) != 0) cpu.Record(result);
        return true;
    }
    template <unsigned Xo>
    static bool LogicalRegisters(Ppc602 &cpu, u32 op) {
        auto &gpr = cpu.state_.gpr;
        const u32 s = gpr[FieldD(op)], b = gpr[FieldB(op)];
        const u32 result = Xo == 444U ? s | b : s & b;
        gpr[FieldA(op)] = result;
        if ((op & 1U) != 0) cpu.Record(result);
        return true;
    }

    static bool Branch(Ppc602 &cpu, u32 op) {
        auto &state = cpu.state_;
        const u32 disp = static_cast<u32>(std::bit_cast<i32>((op & 0x03FFFFFCU) << 6U) >> 6U);
        const u32 pc_now = state.pc;
        const u32 target = (op & 2U) != 0 ? disp : pc_now + disp;
        if ((op & 1U) != 0) state.lr = pc_now + 4;
        state.pc = target - 4U;
        return true;
    }
    // BO/BI test shared by bc, bclr and bcctr; decrements CTR when used.
    static bool Condition(Ppc602State &state, u32 op, bool use_ctr) {
        const unsigned bo = FieldD(op), bi = FieldA(op);
        if (use_ctr && (bo & 4U) == 0) --state.ctr;
        const bool ctr_ok = !use_ctr || (bo & 4U) != 0 || ((state.ctr != 0) != ((bo & 2U) != 0));
        const bool cr_ok = (bo & 16U) != 0 || (((state.cr >> (31U - bi)) & 1U) == ((bo >> 3U) & 1U));
        return ctr_ok && cr_ok;
    }
    static bool BranchConditional(Ppc602 &cpu, u32 op) {
        auto &state = cpu.state_;
        const u32 target = ((op & 2U) != 0 ? 0U : state.pc) +
                           static_cast<u32>(static_cast<i32>(static_cast<i16>(op & 0xFFFCU)));
        const bool take = Condition(state, op, true);
        if ((op & 1U) != 0) state.lr = state.pc + 4;
        if (take) state.pc = target - 4U;
        return true;
    }
    static bool BranchToLink(Ppc602 &cpu, u32 op) {
        auto &state = cpu.state_;
        const u32 target = state.lr & ~3U;
        const bool take = Condition(state, op, true);
        if ((op & 1U) != 0) state.lr = state.pc + 4;
        if (take) state.pc = target - 4U;
        return true;
    }
    static bool BranchToCount(Ppc602 &cpu, u32 op) {
        auto &state = cpu.state_;
        if ((FieldD(op) & 4U) == 0) {
            cpu.RaiseException(0x700, 0x80000);
            return true;
        }
        const u32 target = state.ctr & ~3U;
        const bool take = Condition(state, op, false);
        if ((op & 1U) != 0) state.lr = state.pc + 4;
        if (take) state.pc = target - 4U;
        return true;
    }

    // D-form integer and single-precision loads/stores, in the reference
    // order: FP-unavailable, invalid update form, FP alignment, then access.
    template <unsigned Width, bool Store, bool Update, bool Fp, bool Sign>
    static bool LoadStore(Ppc602 &cpu, u32 op) {
        auto &state = cpu.state_;
        const unsigned d = FieldD(op), a = FieldA(op);
        const u32 ea = (a == 0 ? 0U : state.gpr[a]) + SignedImmediate(op);
        if (Fp && (state.msr & 0x2000U) == 0) {
            cpu.RaiseException(0x800);
            return true;
        }
        if (Update && (a == 0 || (!Store && !Fp && a == d))) {
            cpu.RaiseException(0x700, 0x80000);
            return true;
        }
        if (Fp && (ea & 3U) != 0) {
            state.dar = ea;
            cpu.RaiseException(0x600);
            return true;
        }
        if constexpr (Store) {
            const u64 value = Fp ? std::bit_cast<u32>(state.fpr[d]) : state.gpr[d];
            cpu.Store(ea, value, Width);
        } else {
            const u64 value = cpu.Load(ea, Width);
            if (!cpu.fault_) {
                if constexpr (Fp) {
                    state.fpr[d] = std::bit_cast<float>(static_cast<u32>(value));
                    state.lt &= ~(0x80000000U >> d);
                    state.sp |= 0x80000000U >> d;
                } else {
                    state.gpr[d] = Sign ? static_cast<u32>(static_cast<i32>(static_cast<i16>(value)))
                                        : static_cast<u32>(value);
                }
            }
        }
        if (Update && !cpu.fault_) state.gpr[a] = ea;
        return true;
    }
};

Ppc602::OpHandler Ppc602::Decode(u32 op) noexcept {
    using H = Ppc602Handlers;
    const unsigned primary = op >> 26U;
    switch (primary) {
    case 3:
    case 17:
        return &H::System;
    case 10:
        return &H::CompareLogicalImmediate;
    case 11:
        return &H::CompareImmediate;
    case 14:
        return &H::AddImmediate<false>;
    case 15:
        return &H::AddImmediate<true>;
    case 16:
        return &H::BranchConditional;
    case 18:
        return &H::Branch;
    case 19:
        switch (ExtendedOpcode(op)) {
        case 16:
            return &H::BranchToLink;
        case 150: // isync
            return &H::NoOperation;
        case 528:
            return &H::BranchToCount;
        default:
            return &H::System;
        }
    case 21:
        return &H::RotateAndMask;
    case 24:
    case 25:
    case 26:
    case 27:
    case 28:
    case 29:
        return &H::LogicalImmediate;
    case 31:
        switch (ExtendedOpcode(op)) {
        case 0:
        case 32:
            return &H::CompareRegisters;
        case 28:
            return &H::LogicalRegisters<28>;
        case 83:
        case 146:
            return &H::MoveMsr;
        case 266:
            return &H::Add;
        case 444:
            return &H::LogicalRegisters<444>;
        case 598: // sync
            return &H::NoOperation;
        default:
            return &H::Extended;
        }
    case 32:
        return &H::LoadStore<4, false, false, false, false>; // lwz
    case 33:
        return &H::LoadStore<4, false, true, false, false>; // lwzu
    case 34:
        return &H::LoadStore<1, false, false, false, false>; // lbz
    case 35:
        return &H::LoadStore<1, false, true, false, false>; // lbzu
    case 36:
        return &H::LoadStore<4, true, false, false, false>; // stw
    case 37:
        return &H::LoadStore<4, true, true, false, false>; // stwu
    case 38:
        return &H::LoadStore<1, true, false, false, false>; // stb
    case 39:
        return &H::LoadStore<1, true, true, false, false>; // stbu
    case 40:
        return &H::LoadStore<2, false, false, false, false>; // lhz
    case 41:
        return &H::LoadStore<2, false, true, false, false>; // lhzu
    case 42:
        return &H::LoadStore<2, false, false, false, true>; // lha
    case 43:
        return &H::LoadStore<2, false, true, false, true>; // lhau
    case 44:
        return &H::LoadStore<2, true, false, false, false>; // sth
    case 45:
        return &H::LoadStore<2, true, true, false, false>; // sthu
    case 48:
        return &H::LoadStore<4, false, false, true, false>; // lfs
    case 49:
        return &H::LoadStore<4, false, true, true, false>; // lfsu
    case 52:
        return &H::LoadStore<4, true, false, true, false>; // stfs
    case 53:
        return &H::LoadStore<4, true, true, true, false>; // stfsu
    case 46:
    case 47:
    case 50:
    case 51:
    case 54:
    case 55:
        return &H::Memory;
    case 59:
    case 63:
        return &H::Float;
    default:
        return &H::Integer;
    }
}
} // namespace m2
