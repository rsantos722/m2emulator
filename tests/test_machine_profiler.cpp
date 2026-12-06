#include <cstdlib>
#include <iostream>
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

    return EXIT_SUCCESS;
}
