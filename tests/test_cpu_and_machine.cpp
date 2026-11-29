#include <cstdlib>
#include <iostream>
#include <vector>

#include "m2/bus/memory_map.h"
#include "m2/machine/machine.h"

#define CHECK(cond)                                                                         \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "CHECK failed at " << __FILE__ << ":" << __LINE__ << ": " #cond    \
                      << "\n";                                                              \
            return EXIT_FAILURE;                                                            \
        }                                                                                   \
    } while (0)

int main() {
    m2::Machine machine;

    // Synthetic Boot ROM at reset vector 0xFFF00100:
    //   0x100: ori r3, r0, 0x1234  (0x60031234)
    //   0x104: nop                 (0x60000000)
    //   0x108: b -8                (0x4BFFFFF8 -> loops back to 0x100)
    std::vector<m2::u8> rom(0x1000U, 0);
    m2::WriteBe32(rom.data() + 0x100U, 0x60031234U);
    m2::WriteBe32(rom.data() + 0x104U, 0x60000000U);
    m2::WriteBe32(rom.data() + 0x108U, 0x4BFFFFF8U);
    machine.LoadBootRom(rom);

    CHECK(machine.MasterCpu().State().pc == m2::mem::kPpcResetVector);
    CHECK(!machine.MasterCpu().State().halted);
    CHECK(!machine.SlaveCpu().State().halted);

    machine.MasterCpu().Step();
    CHECK(machine.MasterCpu().State().gpr[3] == 0x1234U);
    CHECK(machine.MasterCpu().State().pc == m2::mem::kPpcResetVector + 4U);

    machine.MasterCpu().Step();
    CHECK(machine.MasterCpu().State().pc == m2::mem::kPpcResetVector + 8U);

    machine.MasterCpu().Step();
    CHECK(machine.MasterCpu().State().pc == m2::mem::kPpcResetVector);

    machine.RunFrame();
    CHECK(machine.FrameCount() == 1U);
    CHECK(machine.CurrentFramebuffer().width == m2::Vdu::kDefaultWidth);
    CHECK(machine.CurrentFramebuffer().height == m2::Vdu::kDefaultHeight);
    CHECK(machine.CurrentFramebuffer().rgba8888 != nullptr);

    return EXIT_SUCCESS;
}
