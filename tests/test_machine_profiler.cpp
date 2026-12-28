#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <utility>
#include <vector>

#include "m2/bus/memory_map.h"
#include "m2/machine/machine.h"
#include "m2/machine/profiler.h"

#define CHECK(cond)                                                                         \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "CHECK failed at " << __FILE__ << ":" << __LINE__ << ": " #cond    \
                      << "\n";                                                              \
            return EXIT_FAILURE;                                                            \
        }                                                                                   \
    } while (0)

namespace {

std::vector<m2::u8> TestRom() {
    std::vector<m2::u8> rom(0x1000U, 0);
    m2::WriteBe32(rom.data() + 0x100U, 0x60031234U);  // ori r3, r0, 0x1234
    m2::WriteBe32(rom.data() + 0x104U, 0x60000000U);  // nop
    m2::WriteBe32(rom.data() + 0x108U, 0x4BFFFFF8U);  // b -8
    return rom;
}

}  // namespace

int main() {
    m2::Machine machine;

    // Profiling is opt-in and starts idle.
    CHECK(!machine.Profiler().Enabled());
    CHECK(machine.Profiler().Phase() == m2::ProfileZone::Count);

    // Writes are ignored while disabled.
    machine.Profiler().SetPhase(m2::ProfileZone::MasterCpu);
    CHECK(machine.Profiler().Phase() == m2::ProfileZone::Count);

    machine.Profiler().Enable({true});
    CHECK(machine.Profiler().Enabled());
    CHECK(machine.Profiler().Detail());

    machine.Profiler().SetPhase(m2::ProfileZone::GraphicsEngine);
    CHECK(machine.Profiler().Phase() == m2::ProfileZone::GraphicsEngine);
    machine.Profiler().SetPhase(m2::ProfileZone::Count);
    CHECK(machine.Profiler().Phase() == m2::ProfileZone::Count);

    machine.LoadBootRom(TestRom());

    // Frame wall time is recorded and the phase tag returns to idle.
    machine.RunFrame();
    CHECK(machine.Profiler().Frames() == 1U);
    CHECK(machine.Profiler().FrameTotalNanoseconds() > 0.0);
    CHECK(machine.Profiler().Phase() == m2::ProfileZone::Count);

    // Enabling again resets counters.
    machine.Profiler().Enable({false});
    CHECK(!machine.Profiler().Detail());
    machine.RunFrame();
    CHECK(machine.Profiler().Frames() == 1U);
    CHECK(machine.Profiler().Phase() == m2::ProfileZone::Count);

    // Profiling must not perturb emulated state: the same ROM and frame count
    // must leave both machines at the same PC.
    m2::Machine plain;
    plain.LoadBootRom(TestRom());
    for (int i = 0; i < 5; ++i) plain.RunFrame();
    for (int i = 0; i < 3; ++i) machine.RunFrame();
    CHECK(machine.FrameCount() == plain.FrameCount());
    CHECK(machine.MasterCpu().State().pc == plain.MasterCpu().State().pc);
    CHECK(machine.SlaveCpu().State().pc == plain.SlaveCpu().State().pc);

    machine.Profiler().Disable();
    CHECK(!machine.Profiler().Enabled());
    CHECK(machine.Profiler().Phase() == m2::ProfileZone::Count);

    // Detail mode must use the same batching as normal execution, including
    // batches interrupted by master/slave MMIO and device event horizons.
    for (const auto& [mode, busy_slave] : {
             std::pair{m2::CpuExecutionMode::Interpreter, false},
             std::pair{m2::CpuExecutionMode::Interpreter, true},
             std::pair{m2::CpuExecutionMode::Blocks, false},
             std::pair{m2::CpuExecutionMode::Blocks, true}}) {
        m2::Machine plain_batch, detailed_batch({m2::HardwareProfile::FZ35S, mode});
        for (auto* instance : {&plain_batch, &detailed_batch}) {
            constexpr m2::u32 code = m2::mem::kSdramBase + 0x1000U;
            const m2::u32 program[]{
                0x38630001U, // addi r3,r3,1
                0x90650000U, // stw r3,0(r5): SDRAM
                0x80860000U, // lwz r4,0(r6): BDA MMIO, catches up the batch
                0x4bfffff4U, // b -12
            };
            for (unsigned i = 0; i < 4U; ++i)
                m2::WriteBe32(instance->Bus().SdramPointer(code + i * 4U, 4), program[i]);
            for (auto* cpu : {&instance->MasterCpu(), &instance->SlaveCpu()}) {
                auto& state = cpu->MutableState();
                state.pc = code;
                if (mode == m2::CpuExecutionMode::Blocks) state.hid0 |= 0x8000U;
                state.msr = 0;
                state.gpr[5] = code + (cpu == &instance->MasterCpu() ? 0x100U : 0x104U);
                state.gpr[6] = m2::mem::kBdaBase;
                state.halted = cpu == &instance->SlaveCpu() && !busy_slave;
            }
        }
        CHECK(!detailed_batch.CpuProfile());
        detailed_batch.EnableCpuProfile(true);
        detailed_batch.Profiler().Enable({true});
        bool cpu_phase_at_mmio = true;
        unsigned mmio_accesses = 0;
        detailed_batch.Bus().SetMmioTraceCallback(
            [&](m2::CpuId cpu, m2::PhysAddr, m2::u32, m2::u8, bool) {
                ++mmio_accesses;
                const auto expected = cpu == m2::CpuId::Master
                                          ? m2::ProfileZone::MasterCpu
                                          : m2::ProfileZone::SlaveCpu;
                cpu_phase_at_mmio &= detailed_batch.Profiler().Phase() == expected;
            });
        // Cross multiple 64-cycle slices and audio sample edges, then finish
        // at a partial slice. Compare observable state after every chunk.
        for (const auto cycles : {1U, 63U, 65U, 1512U, 4099U}) {
            plain_batch.RunCycles(cycles);
            detailed_batch.RunCycles(cycles);
            const auto same_cpu = [](const m2::Ppc602& a, const m2::Ppc602& b) {
                const auto& x = a.State();
                const auto& y = b.State();
                return x.gpr == y.gpr && x.pc == y.pc && x.msr == y.msr &&
                       x.tb == y.tb && x.dec == y.dec &&
                       x.decrementer_pending == y.decrementer_pending &&
                       x.external_irq_pending == y.external_irq_pending;
            };
            CHECK(same_cpu(plain_batch.MasterCpu(), detailed_batch.MasterCpu()));
            CHECK(same_cpu(plain_batch.SlaveCpu(), detailed_batch.SlaveCpu()));
            const auto* a = plain_batch.Bus().SdramPointer(m2::mem::kSdramBase, 8192);
            const auto* b = detailed_batch.Bus().SdramPointer(m2::mem::kSdramBase, 8192);
            CHECK(std::equal(a, a + 8192, b));
            CHECK(plain_batch.Bus().WriteGeneration() == detailed_batch.Bus().WriteGeneration());
            CHECK(plain_batch.MasterScheduler().Now() == detailed_batch.MasterScheduler().Now());
            CHECK(plain_batch.DrainStereoSamples() == detailed_batch.DrainStereoSamples());
        }
        CHECK(detailed_batch.Profiler().CpuBatches() > 0U);
        CHECK(detailed_batch.Profiler().BatchedCycles() > detailed_batch.Profiler().CpuBatches());
        CHECK(mmio_accesses > 0U && cpu_phase_at_mmio);
        const auto& profile = *detailed_batch.CpuProfile();
        const auto& master = profile.Counts(m2::CpuId::Master);
        const auto& slave = profile.Counts(m2::CpuId::Slave);
        constexpr auto iterations = (1U + 63U + 65U + 1512U + 4099U) / 4U;
        CHECK(master.dispatched == iterations * 4U);
        if (mode == m2::CpuExecutionMode::Blocks && !busy_slave) {
            CHECK(master.block_entries > 0 && master.block_instructions > master.block_entries);
            CHECK(master.block_instructions < master.dispatched); // cold fetch and single steps
        } else {
            CHECK(master.block_entries == 0 && master.block_instructions == 0);
        }
        CHECK(slave.block_entries == 0);
        CHECK(master.integer == iterations && master.branches == iterations);
        CHECK(master.memory == iterations * 2U && master.other == 0U);
        CHECK(master.runs.counts[0] == iterations && master.runs.longest == 1U);
        CHECK(master.loads == iterations && master.stores == iterations);
        CHECK(master.sdram_accesses == iterations);
        CHECK(slave.dispatched == (busy_slave ? master.dispatched : 0U));
        CHECK(profile.PairedDispatches() == slave.dispatched);
        // Stores to different words still alternate on the same 32-byte line.
        CHECK(master.peer_after_store == (busy_slave ? iterations - 1U : 0U));
        CHECK(slave.peer_after_store == (busy_slave ? iterations : 0U));
        detailed_batch.EnableCpuProfile(true);
        CHECK(detailed_batch.CpuProfile()->Counts(m2::CpuId::Master).dispatched == 0);
        detailed_batch.EnableCpuProfile(false);
        CHECK(!detailed_batch.CpuProfile());
        detailed_batch.RunCycles(16);
        detailed_batch.Profiler().Enable({true});
        CHECK(detailed_batch.Profiler().CpuBatches() == 0U);
        CHECK(detailed_batch.Profiler().BatchedCycles() == 0U);
    }

    // The decoded aligned-hit path bypasses Load/Store. It must still count
    // each access exactly once, even when the cache is warm at measurement start.
    {
        m2::Machine cached;
        constexpr auto code = m2::mem::kSdramBase;
        const m2::u32 program[]{
            0x80850000U, // lwz r4,0(r5)
            0x90850000U, // stw r4,0(r5)
            0x38630001U, // addi r3,r3,1
            0x38630001U, // addi r3,r3,1
            0x4bfffff0U, // b -16
        };
        for (unsigned i = 0; i < 5; ++i)
            m2::WriteBe32(cached.Bus().SdramPointer(code + i * 4U, 4), program[i]);
        cached.SlaveCpu().MutableState().halted = true;
        auto& state = cached.MasterCpu().MutableState();
        state.pc = code;
        state.msr = 0;
        state.hid0 = 0xc000U;
        state.gpr[5] = code + 256U;
        cached.RunCycles(5);
        cached.EnableCpuProfile(true);
        cached.RunCycles(9);
        const auto& c = cached.CpuProfile()->Counts(m2::CpuId::Master);
        CHECK(c.dispatched == 9 && c.decoded_fetch_hits == 9);
        CHECK(c.loads == 2 && c.stores == 2 && c.fast_data_hits == 4);
        CHECK(c.runs.instructions == 4 && c.runs.counts[1] == 2);
    }

    // Read/read sharing is excluded. A following store by the other CPU
    // counts once, and an access to the next line has independent history.
    {
        m2::ExecutionProfile profile(64);
        constexpr auto base = m2::mem::kSdramBase;
        constexpr auto master = m2::CpuId::Master, slave = m2::CpuId::Slave;
        profile.Access(master, base, false, true);
        profile.Access(slave, base + 4, false, false);
        profile.Access(master, base + 28, true, false);
        profile.Access(slave, base + 32, true, false);
        profile.Access(slave, base + 64, true, false);
        CHECK(profile.Counts(master).store_after_peer_read == 1);
        CHECK(profile.Counts(slave).store_after_peer_read == 0);
        CHECK(profile.Counts(slave).peer_after_store == 0);
        CHECK(profile.Counts(slave).sdram_accesses == 2);
        for (unsigned i = 0; i < 32; ++i) profile.Dispatch(master, 0x60000000U, true);
        profile.Dispatch(master, 0x7c00002eU, true); // lwzx
        profile.Dispatch(master, 0xec00002aU, true); // fadds
        profile.Dispatch(master, 0x4c00012cU, true); // isync
        const auto& counts = profile.Counts(master);
        CHECK(counts.memory == 1 && counts.floating == 1 && counts.other == 1);
        CHECK(counts.runs.counts[5] == 1 && counts.runs.counts[0] == 1);
    }

    return EXIT_SUCCESS;
}
