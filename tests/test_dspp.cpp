#include <cstdlib>
#include <iostream>
#include "m2/machine/machine.h"
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; return EXIT_FAILURE; } } while (0)
int main() {
    using namespace m2;
    Machine machine;
    auto& dsp = machine.Bulldog().AudioDsp();
    auto& bus = machine.Bus();
    auto data = [&](u32 a, u16 v) { dsp.Write32(0x1000U + a * 4U, v); };
    i16 l{}, r{};
    dsp.Write32(0, 0xffff); CHECK(dsp.Read32(0) == 0xffff);
    data(735, 0x8123); CHECK(dsp.Read32(0x1b7c) == 0x8123);
    // Move two immediate values to DAC latches and commit exactly one pair.
    constexpr u16 code[]{0x9ae0, 0xc123, 0x9ae1, 0xdedd, 0x9bd7, 0xc001, 0x8380};
    for (u32 i = 0; i < 7; ++i) dsp.Write32(i * 4U, code[i]);
    dsp.Write32(0x6070, 1); dsp.StepSampleFrame(l, r); CHECK(l == 0 && r == 0);
    dsp.StepSampleFrame(l, r); CHECK(l == 0x123 && r == -0x123);
    dsp.StepSampleFrame(l, r); CHECK(l == 0 && r == 0);
    // Add with explicit destination, then branch around an unwanted move.
    dsp.Reset();
    constexpr u16 arithmetic[]{0x6520, 0xc123, 0xc456, 0x8010, 0x8408, 0x9810, 0xc000, 0x8000, 0x8380};
    for (u32 i = 0; i < 9; ++i) dsp.Write32(i * 4U, arithmetic[i]);
    dsp.Write32(0x6070, 1); dsp.StepSampleFrame(l, r);
    CHECK(dsp.Read32(0x1040) == 0x579);
    // Beep's envelope adds rate into phase using a packed R2/R1 operand.
    // The high-slot bit writes phase back without overwriting the rate.
    dsp.Reset();
    constexpr u16 packed_regs[]{0x4627, 0xb481, 0x4627, 0xac82, 0x8380};
    for (u32 i = 0; i < 5; ++i) dsp.Write32(i * 4U, packed_regs[i]);
    data(4, 100); data(1, 10); data(2, 20);
    dsp.Write32(0x6070, 1); dsp.StepSampleFrame(l, r);
    CHECK(dsp.Read32(0x1010) == 110 && dsp.Read32(0x1004) == 10);
    CHECK(dsp.Read32(0x1008) == 130);
    // Current descriptor + next promotion, PCM16 big-endian and completion.
    dsp.Reset(); bus.Write16(0x40001000, 0x1234); bus.Write16(0x40002000, 0xfedc);
    dsp.Write32(0x5000, 0x40001000); dsp.Write32(0x5004, 1); dsp.Write32(0x5200, 0x80000000);
    dsp.Write32(0x5008, 0x40002000); dsp.Write32(0x500c, 1); dsp.Write32(0x5208, 0x80010001);
    dsp.Write32(0x4018, 1); dsp.Write32(0x4008, 1); dsp.Write32(0x6000, 1);
    CHECK(dsp.Read32(0x1c10) == 0x1234); CHECK(dsp.Read32(0x1c10) == 0xfedc);
    CHECK(dsp.Read32(0x4010) == 1); CHECK(dsp.Read32(0x5000) == 0x40002002);
    CHECK((machine.Bulldog().Read32(0x10050) & 0x02000000U) != 0);
    dsp.Write32(0x4014, 1); CHECK((machine.Bulldog().Read32(0x10050) & 0x02000000U) == 0);
    // PCM8, SQXD exact/delta expansion and looping descriptor.
    dsp.Reset(); bus.Write8(0x40001000, 0x40); bus.Write8(0x40001001, 0x43);
    dsp.Write32(0x5000, 0x40001000); dsp.Write32(0x5004, 2); dsp.Write32(0x5200, 0x80000000);
    dsp.Write32(0x5008, 0x40001000); dsp.Write32(0x500c, 2); dsp.Write32(0x5208, 0x80030003);
    dsp.Write32(0x6010, 1); dsp.Write32(0x6018, 1); dsp.Write32(0x6000, 1);
    CHECK(dsp.Read32(0x1c10) == 8192); CHECK(dsp.Read32(0x1c10) == 10370);
    CHECK(dsp.Read32(0x1c10) == 8192); CHECK(dsp.Read32(0x6000) == 1);
    dsp.Write32(0x6004, 1); dsp.Write32(0x6030, 1); CHECK(dsp.Read32(0x1c14) == 0);
    dsp.Reset(); bus.Write8(0x40001000, 0x80);
    dsp.Write32(0x5000, 0x40001000); dsp.Write32(0x5004, 1); dsp.Write32(0x5200, 0x80000000);
    dsp.Write32(0x6010, 1); dsp.Write32(0x6000, 1); CHECK(dsp.Read32(0x1c10) == 0x8000);
    // A starved oscillator must report the number of samples consumed, not
    // the phase-derived request. This drives guest sampler position counters.
    dsp.Reset(); data(0x303, 0); data(0x302, 0xffff);
    CHECK(dsp.Read32(0x1c08) == 0);
    data(0x304, 0x1234); data(0x303, 0); data(0x302, 0xffff);
    CHECK(dsp.Read32(0x1c08) == 1 && dsp.Read32(0x1c14) == 0);
    CHECK(dsp.Read32(0x1c00) == 0x1234);
    // CBD2 is decoded by DSP microcode: PCM8 expansion, square, cube, then
    // a saturating delta add. These original instructions exercise that path
    // rather than introducing a second decompressor in FDMA.
    for (const u8 coded : {u8{0x40}, u8{0xc0}}) {
        dsp.Reset();
        bus.Write8(0x40001000, coded);
        dsp.Write32(0x5000, 0x40001000); dsp.Write32(0x5004, 1);
        dsp.Write32(0x5200, 0x80000000); dsp.Write32(0x6010, 1); dsp.Write32(0x6000, 1);
        constexpr u16 cubic[]{0x9820, 0x8304, 0x2400, 0x8020,
            0x4c00, 0x8020, 0x8021, 0x4c00, 0x8020, 0x8022,
            0x6527, 0x8022, 0x8023, 0x8024, 0x8380};
        for (u32 i = 0; i < 15; ++i) dsp.Write32(i * 4U, cubic[i]);
        data(0x23, coded == 0x40 ? 30000 : static_cast<u16>(-30000));
        dsp.Write32(0x6070, 1); dsp.StepSampleFrame(l, r);
        CHECK(dsp.Read32(0x1084) == 8192); // x squared
        CHECK(dsp.Read32(0x1088) == (coded == 0x40 ? 4096U : 0xf000U));
        CHECK(dsp.Read32(0x1090) == (coded == 0x40 ? 0x7fffU : 0x8000U));
    }
    // Output DMA writes guest SDRAM without changing endianness.
    dsp.Reset(); dsp.Write32(0x5000, 0x40003000); dsp.Write32(0x5004, 1); dsp.Write32(0x5200, 0x80000000);
    dsp.Write32(0x6008, 1); dsp.Write32(0x6000, 1); data(0x304, 0x8123);
    CHECK(bus.Read16(0x40003000) == 0x8123);
    // CPU-fed FIFOs preserve peeks, full handling and order across wraparound.
    dsp.Reset();
    for (u16 round = 0; round < 6; ++round) {
        for (u16 i = 0; i < 9; ++i) data(0x304, static_cast<u16>(round * 16U + i));
        CHECK(dsp.Read32(0x1c14) == 8);
        CHECK(dsp.Read32(0x1c00) == round * 16U);
        CHECK(dsp.Read32(0x1c04) == round * 16U + 1U);
        for (u16 i = 0; i < 3; ++i) CHECK(dsp.Read32(0x1c10) == round * 16U + i);
        for (u16 i = 8; i < 11; ++i) data(0x304, static_cast<u16>(round * 16U + i));
        CHECK(dsp.Read32(0x1c00) == round * 16U + 3U);
        CHECK(dsp.Read32(0x1c04) == round * 16U + 4U);
        for (u16 i = 3; i < 11; ++i) CHECK(dsp.Read32(0x1c10) == round * 16U + i);
        CHECK(dsp.Read32(0x1c14) == 0);
        CHECK(dsp.Read32(0x1c00) == round * 16U + 10U);
    }
    data(0x304, 0x5678); dsp.Write32(0x6030, 1);
    CHECK(dsp.Read32(0x1c14) == 0 && dsp.Read32(0x1c00) == 0);
    // The DAC queue is also eight entries, with the first pair emitted next.
    for (u16 round = 0; round < 6; ++round) {
        for (u16 i = 0; i < 9; ++i) {
            data(0x2e0, static_cast<u16>(round * 16U + i));
            data(0x2e1, static_cast<u16>(0U - round * 16U - i));
            data(0x3d7, 1);
        }
        CHECK(dsp.Read32(0x1f7c) == 8);
        for (u16 i = 0; i < 8; ++i) {
            dsp.StepSampleFrame(l, r);
            CHECK(l == round * 16 + i && r == -static_cast<i16>(round * 16 + i));
        }
        CHECK(dsp.Read32(0x1f7c) == 0);
    }
    data(0x3d7, 1); dsp.Write32(0x6074, 4);
    dsp.StepSampleFrame(l, r); CHECK(l == 0 && r == 0);
    // Register bases, JSR/RTS, saturation, conditional branch and sleep patching.
    dsp.Reset();
    constexpr u16 control[]{0x9440, 0x9000, 0xee00, 0x8807, 0x8380, 0x8000, 0x8000,
        0x6527, 0x8040, 0x8040, 0x8041, 0xa40e, 0x9812, 0xc999, 0x8200};
    for (u32 i = 0; i < 15; ++i) dsp.Write32(i * 4U, control[i]);
    data(0x40, 0x7000); dsp.Write32(0x6070, 1); dsp.StepSampleFrame(l, r);
    CHECK(dsp.Read32(0x1100) == 0x7000); CHECK(dsp.Read32(0x1104) == 0x7fff);
    CHECK(dsp.Read32(0x1048) == 0);
    // Sleeping re-fetches its own word, allowing the folio to patch head code.
    dsp.Write32(16, 0x9801); dsp.Write32(20, 0xc111); dsp.Write32(24, 0x8380);
    dsp.StepSampleFrame(l, r); CHECK(dsp.Read32(0x1004) == 0x111);
    // Down-counter underflow, masking, acknowledgement and CPU external IRQ.
    dsp.Reset(); dsp.Write32(0x6040, 1); dsp.Write32(0x4008, 0x100);
    dsp.StepSampleFrame(l, r); CHECK(dsp.Read32(0x4000) == 0);
    dsp.StepSampleFrame(l, r); CHECK(dsp.Read32(0x4000) == 0x100);
    machine.Bulldog().Write32(0x10040, 0x02000000);
    machine.MasterCpu().MutableState().msr |= 0x8000;
    machine.MasterCpu().MutableState().pc = 0x40000000;
    machine.RunCycles(1); CHECK(machine.MasterCpu().State().pc == 0xfff00500U);
    dsp.Write32(0x4004, 0x100); CHECK(!machine.Bulldog().HasPendingInterrupt());
    // Exact rational scheduling independent of call partitioning.
    dsp.Reset(); dsp.AdvanceCycles(66666667, 66666667); CHECK(dsp.Read32(0x6044) == 44100);
    CHECK(dsp.DrainStereoSamples().size() == 88200);
    CHECK(dsp.DrainStereoSamples().empty());
    // A reusable destination replaces old contents, preserves sample order
    // through irregular drains, and leaves the rational sample clock intact.
    dsp.Reset();
    u16 generated = 0, consumed = 0;
    dsp.SetOutputMixer([&](i16& left, i16& right) {
        left = static_cast<i16>(generated++);
        right = static_cast<i16>(-left);
    });
    std::vector<i16> reusable{123, 456};
    for (const u32 cycles : {0U, 1511U, 1U, 3024U, 0U, 1512U, 4536U}) {
        dsp.AdvanceCycles(cycles, 66666667);
        dsp.DrainStereoSamples(reusable);
        CHECK(reusable.size() == 2U * (generated - consumed));
        for (std::size_t i = 0; i < reusable.size(); i += 2) {
            CHECK(reusable[i] == consumed && reusable[i + 1] == -static_cast<i16>(consumed));
            ++consumed;
        }
        CHECK(dsp.Read32(0x6044) == consumed);
    }
    dsp.Reset(); dsp.DrainStereoSamples(reusable); CHECK(reusable.empty());
    dsp.SetOutputMixer({});
    dsp.Reset(); for (u32 i = 0; i < 1000; ++i) dsp.AdvanceCycles(66666, 66666667);
    dsp.AdvanceCycles(667, 66666667); CHECK(dsp.Read32(0x6044) == 44100);
    // Sample edges are ceil(N * cpu_clock / sample_rate), even across
    // irregular advances, and draining output does not reset clock phase.
    dsp.Reset();
    constexpr u64 clock = 66666667U;
    u64 elapsed = 0;
    for (u64 sample = 1; sample <= 10000; ++sample) {
        const u64 edge = (sample * clock + Dspp::kSampleRateHz - 1U) / Dspp::kSampleRateHz;
        dsp.AdvanceCycles(edge - elapsed - 1U, static_cast<u32>(clock));
        CHECK(dsp.Read32(0x6044) == sample - 1U);
        dsp.AdvanceCpuCycle(static_cast<u32>(clock));
        CHECK(dsp.Read32(0x6044) == sample);
        elapsed = edge;
        if (sample % 71U == 0) (void)dsp.DrainStereoSamples();
    }
    dsp.Reset();
    for (u32 second = 0; second < 60; ++second) {
        dsp.AdvanceCycles(clock, static_cast<u32>(clock));
        CHECK(dsp.Read32(0x6044) == (second + 1U) * Dspp::kSampleRateHz);
        CHECK(dsp.DrainStereoSamples().size() == 88200);
    }
    // Frame counter wrap and timer acknowledgement retain fractional phase.
    dsp.Reset();
    dsp.Write32(0x6044, 0xffffffffU);
    dsp.Write32(0x6040, 0);
    dsp.Write32(0x4008, 0x100);
    dsp.AdvanceCycles(1511, static_cast<u32>(clock));
    CHECK(dsp.Read32(0x6044) == 0xffffffffU && dsp.Read32(0x4000) == 0);
    dsp.AdvanceCpuCycle(static_cast<u32>(clock));
    CHECK(dsp.Read32(0x6044) == 0 && dsp.Read32(0x4000) == 0x100);
    dsp.Write32(0x4004, 0x100);
    CHECK(dsp.Read32(0x4000) == 0);
    // Integration: a CPU knob write immediately after the first sample edge
    // must not be applied to the sample already emitted earlier in the slice.
    machine.Reset();
    auto& cpu = machine.MasterCpu().MutableState();
    cpu.pc = 0x40001000;
    cpu.msr = 0;
    bus.Write32(cpu.pc, 0x48000000U); // b .
    constexpr u16 read_knob[]{0x9820, 0x8010, 0x8380};
    for (u32 i = 0; i < 3; ++i) dsp.Write32(i * 4U, read_knob[i]);
    data(0x10, 0x1234);
    dsp.Write32(0x6070, 1);
    dsp.Write32(0x6040, 0);
    dsp.Write32(0x4008, 0x100);
    machine.RunCycles(1511);
    CHECK(dsp.Read32(0x6044) == 0 && dsp.Read32(0x4000) == 0);
    machine.RunCycles(1);
    CHECK(dsp.Read32(0x6044) == 1 && dsp.Read32(0x1080) == 0x1234);
    CHECK(dsp.Read32(0x4000) == 0x100);
    CHECK((machine.Bulldog().Read32(0x10050) & 0x02000000U) != 0);
    cpu.pc = 0x40001004;
    cpu.gpr[3] = 0x5678;
    cpu.gpr[4] = 0x00061040;
    bus.Write32(cpu.pc, 0x90640000U); // stw r3,0(r4): DSP DMEM knob
    bus.Write32(cpu.pc + 4U, 0x48000000U);
    machine.RunCycles(1);
    CHECK(dsp.Read32(0x1040) == 0x5678 && dsp.Read32(0x1080) == 0x1234);
    // Patch the sleeping head to read the knob and a CPU-fed FIFO next frame.
    dsp.Write32(8, 0x9820); dsp.Write32(12, 0x8010);
    dsp.Write32(16, 0x9821); dsp.Write32(20, 0x8304); dsp.Write32(24, 0x8380);
    data(0x304, 0x4321);
    machine.RunCycles(1510);
    CHECK(dsp.Read32(0x6044) == 1 && dsp.Read32(0x1080) == 0x1234);
    machine.RunCycles(1);
    CHECK(dsp.Read32(0x6044) == 2 && dsp.Read32(0x1080) == 0x5678);
    CHECK(dsp.Read32(0x1084) == 0x4321);
    machine.Reset();
    cpu.pc = 0x40001000;
    cpu.msr = 0;
    bus.Write32(cpu.pc, 0x48000000U);
    for (u32 i = 0; i < 3; ++i) dsp.Write32(i * 4U, read_knob[i]);
    data(0x10, 1); dsp.Write32(0x6070, 1);
    machine.RunCycles(1511);
    cpu.pc = 0x40001004;
    cpu.gpr[3] = 2; cpu.gpr[4] = 0x00061040;
    bus.Write32(cpu.pc, 0x90640000U);
    machine.RunCycles(1);
    CHECK(dsp.Read32(0x6044) == 1 && dsp.Read32(0x1080) == 2);
    // A loop polling the output FIFO depth repeats identically for the rest
    // of the sample frame and may be skipped, but the tick bound must still
    // stop it at the same instruction with the same clock. Five-tick pass:
    // ALU reading 0x3df and an immediate, an untaken branch, a taken one.
    dsp.Reset();
    constexpr u16 spin[]{0x4640, 0x83df, 0xc007, 0xfc00, 0xe000};
    for (u32 i = 0; i < 5; ++i) dsp.Write32(i * 4U, spin[i]);
    data(0x3f7, 0x2000); dsp.Write32(0x6070, 1);
    dsp.StepSampleFrame(l, r);  // 302 passes (1510 ticks) plus the 3-tick ALU op.
    CHECK(dsp.Read32(0x1fdc) == 0x2000U - 1513U && dsp.Read32(0x7000) == 0xfc00);
    dsp.StepSampleFrame(l, r);  // Two branch ticks, then 302 passes to exactly 1512.
    CHECK(dsp.Read32(0x1fdc) == 0x2000U - 1513U - 1512U && dsp.Read32(0x7000) == 0x4640);
    std::cout << "DSPP tests passed\n";
    return EXIT_SUCCESS;
}
