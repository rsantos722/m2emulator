#include "m2/bus/memory_map.h"
#include "m2/cpu/ppc602.h"
#include "m2/machine/machine.h"

#include <cstdlib>
#include <iostream>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::cerr << __LINE__ << ": " #condition "\n";                      \
            return EXIT_FAILURE;                                                \
        }                                                                       \
    } while (false)

namespace {
constexpr m2::u32 kCode = m2::mem::kSdramBase + 0x1000U;
constexpr m2::u32 kPow = 0x00040000U, kEe = 0x8000U, kDoze = 0x00800000U;

struct Fixture {
    m2::AddressBus bus;
    m2::Ppc602 cpu{m2::CpuId::Master, bus};
    Fixture() {
        bus.ConfigureRam(m2::mem::kSdram8MiB);
        cpu.MutableState().msr = 0;
        cpu.MutableState().pc = kCode;
        // mtmsr r3; addi r4,r4,1; b -4
        m2::WriteBe32(bus.SdramPointer(kCode, 4), 0x7c600124U);
        m2::WriteBe32(bus.SdramPointer(kCode + 4U, 4), 0x38840001U);
        m2::WriteBe32(bus.SdramPointer(kCode + 8U, 4), 0x4bfffffcU);
        // rfi at the external and decrementer exception vectors.
        m2::WriteBe32(bus.SdramPointer(m2::mem::kSdramBase + 0x500U, 4), 0x4c000064U);
        m2::WriteBe32(bus.SdramPointer(m2::mem::kSdramBase + 0x900U, 4), 0x4c000064U);
        cpu.MutableState().ibr = m2::mem::kSdramBase;
    }
    void Enter(m2::u32 msr = kPow | kEe) {
        cpu.MutableState().hid0 = kDoze;
        cpu.MutableState().gpr[3] = msr;
        cpu.Step();
    }
};
} // namespace

int main() {
    // Both the software request and hardware mode selector are required.
    for (const auto hid : {0U, kDoze}) {
        Fixture f;
        f.cpu.MutableState().hid0 = hid;
        f.cpu.MutableState().gpr[3] = hid == kDoze ? kEe : kPow | kEe;
        f.cpu.Step();
        f.cpu.Step();
        CHECK(f.cpu.State().gpr[4] == 1U);
    }

    {
        Fixture f;
        f.cpu.SetTimeBaseDivider(4);
        f.Enter();
        auto& s = f.cpu.MutableState();
        const auto dec = s.dec;
        CHECK(s.pc == kCode + 4U && !s.halted);
        CHECK(f.cpu.RunCycles(11) == 11U);
        CHECK(s.pc == kCode + 4U && s.gpr[4] == 0U);
        CHECK(s.tb == 3U && s.dec == dec - 3U);

        // No instruction fetch or synchronous exceptions while asleep.
        s.pc = 0x80000002U;
        s.msr |= 0x20U;
        f.cpu.Step();
        CHECK(s.pc == 0x80000002U);

        // An external interrupt wakes without executing the suspended opcode.
        s.pc = kCode + 4U;
        f.cpu.SetExternalInterrupt(true);
        f.cpu.Step();
        CHECK(s.pc == m2::mem::kSdramBase + 0x500U);
        CHECK(s.srr0 == kCode + 4U && s.gpr[4] == 0U);
        CHECK((s.msr & (kPow | kEe)) == 0U);
        CHECK((s.srr1 & kPow) == 0U && (s.srr1 & kEe) != 0U);
        f.cpu.SetExternalInterrupt(false);
        // Restore real addressing before rfi in this synthetic handler.
        s.srr1 &= ~0x20U;
        f.cpu.Step();
        CHECK(s.pc == kCode + 4U && (s.msr & kPow) == 0U);
        f.cpu.Step();
        CHECK(s.gpr[4] == 1U);
    }

    {
        Fixture f;
        f.cpu.SetTimeBaseDivider(2);
        f.Enter();
        auto& s = f.cpu.MutableState();
        s.dec = 1;
        f.cpu.RunCycles(2);
        CHECK(s.dec == 0U && !s.decrementer_pending);
        f.cpu.Step();
        CHECK(s.pc == kCode + 4U && s.dec == 0xffffffffU);
        CHECK(s.decrementer_pending);
        f.cpu.Step();
        CHECK(s.pc == m2::mem::kSdramBase + 0x900U);
        CHECK(s.srr0 == kCode + 4U && !s.decrementer_pending);
        CHECK((s.msr & kPow) == 0U && s.gpr[4] == 0U);
    }

    {
        Fixture f;
        f.Enter(kPow); // Interrupts are masked, but timers still run.
        auto& s = f.cpu.MutableState();
        s.dec = 0;
        f.cpu.SetExternalInterrupt(true);
        f.cpu.RunCycles(8);
        CHECK(s.pc == kCode + 4U && s.decrementer_pending && s.tb == 9U);
        s.msr |= kEe;
        f.cpu.Step();
        CHECK(s.pc == m2::mem::kSdramBase + 0x500U);
        CHECK(s.decrementer_pending); // External exception has priority.
        f.cpu.Reset();
        CHECK((s.msr & kPow) == 0U && s.pc == m2::mem::kPpcResetVector);
    }

    // Machine fast-forwards idle cycles with SkipIdleCycles(); it must leave
    // the timers exactly as the same number of Step() calls would, at every
    // divider phase and across a decrementer underflow.
    for (const m2::u32 divider : {1U, 3U, 4U}) {
        for (const m2::u32 dec : {0U, 1U, 5U, 1000U}) {
            for (const m2::u32 phase : {0U, 1U, 2U}) {
                Fixture stepped, skipped;
                for (auto* f : {&stepped, &skipped}) {
                    f->cpu.SetTimeBaseDivider(divider);
                    f->Enter(kPow); // EE clear: an underflow latches without waking.
                    f->cpu.RunCycles(phase);
                    f->cpu.MutableState().dec = dec;
                    CHECK(f->cpu.IsIdle());
                }
                const m2::CycleCount bound = skipped.cpu.IdleCyclesBeforeTimerEvent();
                for (const m2::CycleCount cycles : {m2::CycleCount{1}, m2::CycleCount{2}, bound}) {
                    stepped.cpu.RunCycles(cycles);
                    skipped.cpu.SkipIdleCycles(cycles);
                    const auto& x = stepped.cpu.State();
                    const auto& y = skipped.cpu.State();
                    CHECK(x.tb == y.tb && x.dec == y.dec);
                    CHECK(x.decrementer_pending == y.decrementer_pending);
                    CHECK(x.pc == y.pc);
                }
            }
        }
    }

    {
        // The bound includes the underflowing step, so that step is skipped
        // and the next Step() takes the decrementer exception.
        Fixture f;
        f.cpu.SetTimeBaseDivider(3);
        f.Enter();
        auto& s = f.cpu.MutableState();
        s.dec = 2;
        const auto bound = f.cpu.IdleCyclesBeforeTimerEvent();
        f.cpu.SkipIdleCycles(bound - 1U);
        CHECK(!s.decrementer_pending && f.cpu.IsIdle());
        f.cpu.SkipIdleCycles(1);
        CHECK(s.decrementer_pending && !f.cpu.IsIdle());
        f.cpu.Step();
        CHECK(s.pc == m2::mem::kSdramBase + 0x900U);

        // Reset-held CPUs are idle and their timers do not run.
        Fixture held;
        held.cpu.MutableState().halted = true;
        const auto tb = held.cpu.State().tb;
        CHECK(held.cpu.IsIdle());
        held.cpu.SkipIdleCycles(100);
        CHECK(held.cpu.State().tb == tb);
    }

    {
        // Dozing CPUs still participate in DMA snoops: dirty cache data is
        // written back before DMA reads it, without waking instruction dispatch.
        Fixture f;
        auto& s = f.cpu.MutableState();
        s.hid0 = 0x4000U;
        s.gpr[3] = kCode + 0x100U;
        s.gpr[4] = 0x12345678U;
        m2::WriteBe32(f.bus.SdramPointer(kCode, 4), 0x90830000U); // stw r4,0(r3)
        f.cpu.Step();
        CHECK(f.bus.Read32(s.gpr[3]) == 0U);
        s.hid0 |= kDoze;
        s.msr = kPow | kEe;
        const auto pc = s.pc;
        f.bus.DmaRead(s.gpr[3], 4);
        CHECK(f.bus.Read32(s.gpr[3]) == s.gpr[4]);
        f.cpu.Step();
        CHECK(s.pc == pc && (s.msr & kPow) != 0U);
    }

    for (const bool detail : {false, true}) {
        // Machine scheduling must continue independently of both CPUs dozing.
        m2::Machine machine;
        if (detail) machine.Profiler().Enable({true});
        for (auto* cpu : {&machine.MasterCpu(), &machine.SlaveCpu()}) {
            auto& s = cpu->MutableState();
            s.halted = false;
            s.msr = kPow | kEe;
            s.hid0 = kDoze;
            s.pc = kCode;
        }
        machine.RunFrame();
        CHECK(machine.MasterScheduler().Now() == machine.CyclesPerFrame());
        CHECK(machine.FrameCount() == 1U);
        CHECK(machine.MasterCpu().State().pc == kCode);
        CHECK(machine.SlaveCpu().State().pc == kCode);
        CHECK(machine.MasterCpu().State().tb > 0U);
        CHECK(machine.SlaveCpu().State().tb == machine.MasterCpu().State().tb);
        CHECK(!machine.DrainStereoSamples().empty());

        // Wake the master through its enabled PowerBus interrupt source and
        // the slave through GPIO3, using Machine's normal interrupt routing.
        machine.Bulldog().Write32(0x10040U, 1U);
        machine.Bulldog().RaiseInterrupt(1U);
        machine.Bulldog().Write32(0x20004U, 0x00c00000U);
        machine.RunCycles(1);
        CHECK(machine.MasterCpu().State().pc == 0x500U);
        CHECK(machine.SlaveCpu().State().pc == 0x500U);
        CHECK(machine.MasterCpu().State().srr0 == kCode);
        CHECK(machine.SlaveCpu().State().srr0 == kCode);
        machine.SoftReset();
        CHECK((machine.MasterCpu().State().msr & kPow) == 0U);
        CHECK((machine.SlaveCpu().State().msr & kPow) == 0U);
    }
    return EXIT_SUCCESS;
}
