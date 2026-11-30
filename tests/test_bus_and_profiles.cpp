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
    // Consumer FZ-35S profile (8 MiB, Dual CPU)
    {
        m2::Machine machine(m2::MachineConfig{m2::HardwareProfile::ConsumerFZ35S});
        CHECK(machine.Bus().Sdram().size() == m2::mem::kSdram8MiB);
        CHECK(machine.Board().Name() == "Board::ConsumerFZ35S");

        // Big-endian SDRAM read/write
        machine.Bus().Write32(m2::mem::kSdramBase + 0x100U, 0xCAFEBABEU);
        CHECK(machine.Bus().Read32(m2::mem::kSdramBase + 0x100U) == 0xCAFEBABEU);
        CHECK(machine.Bus().Read8(m2::mem::kSdramBase + 0x100U) == 0xCAU);
        CHECK(machine.Bus().Read8(m2::mem::kSdramBase + 0x103U) == 0xBEU);

        // WHOAMI differentiates Master vs Slave CPU
        CHECK(machine.Bus().Read32(m2::mem::kWhoAmIBase, m2::CpuId::Master) ==
              m2::mem::kWhoAmIMaster);
        CHECK(machine.Bus().Read32(m2::mem::kWhoAmIBase, m2::CpuId::Slave) ==
              m2::mem::kWhoAmISlave);

        // BDA PowerBus interrupt enable/status set & clear (+0x400)
        machine.Bus().Write32(m2::mem::kBdaPctlBase + 0x40U, 0x01000000U);  // Enable VINT0
        machine.Bulldog().RaiseInterrupt(0x01000000U);
        CHECK(machine.Bulldog().HasPendingInterrupt());
        machine.Bus().Write32(m2::mem::kBdaPctlBase + 0x450U, 0x01000000U);  // Clear status
        CHECK(!machine.Bulldog().HasPendingInterrupt());

        // CDE device ID, hard-reset BBLOCK_EN, serial debug output, and interrupt clear
        CHECK(machine.Bus().Read32(m2::mem::kCdeBase + 0x00U) == 0x00010000U);
        CHECK((machine.Bus().Read32(m2::mem::kCdeBase + 0x208U) & 1U) == 1U);
        std::string serial_out;
        machine.SetConsoleCallback([&](std::string_view text) { serial_out.append(text); });
        machine.Bus().Write32(m2::mem::kCdeBase + 0x14U, 'M');
        machine.Bus().Write32(m2::mem::kCdeBase + 0x14U, '2');
        CHECK(serial_out == "M2");

        // Bridgit DEBUGGER_SENDCHARS console bridge
        std::vector<m2::u8> dbinfo(0x40U, 0);
        m2::WriteBe32(dbinfo.data() + 0x00U, 0xE36CA3C8U);  // DEBUGGER_INFO_MAGIC
        m2::WriteBe32(dbinfo.data() + 0x20U, 0x407FFF80U);  // dbg_PrintfPtr
        m2::WriteBe32(dbinfo.data() + 0x24U, 0x40U);        // dbg_PrintfSize
        machine.LoadDebugInfo(dbinfo);
        machine.Bus().Write8(0x407FFF80U, 'O');
        machine.Bus().Write8(0x407FFF81U, 'K');
        CHECK(machine.Bus().Read32(m2::mem::kBridgitBase + 0x34U) == 0U);
        machine.Bus().Write32(m2::mem::kBridgitBase + 0x34U, (2U << 16U) | 0x8000U);
        CHECK(serial_out == "M2OK");

        // VDU scanline progression once brought out of reset
        CHECK(machine.Bus().Read32(m2::mem::kBdaVduBase + 0x34U) == 3U);
        machine.Bus().Write32(m2::mem::kBdaVduBase + 0x34U, 0U);
        machine.Bulldog().VideoUnit().AdvanceCycles(4237U * 20U);
        CHECK(((machine.Bus().Read32(m2::mem::kBdaVduBase) >> 3U) & 0x7FFU) == 20U);

        // CDE interrupt set/clear (+0x400)
        machine.Bus().Write32(m2::mem::kCdeBase + 0x1CU, 0x00000004U);
        machine.Bus().Write32(m2::mem::kCdeBase + 0x18U, 0x00000004U);
        CHECK(machine.SystemCde().HasPendingInterrupt());
        machine.Bus().Write32(m2::mem::kCdeBase + 0x418U, 0x00000004U);
        CHECK(!machine.SystemCde().HasPendingInterrupt());

        // Soft reset clears CDE_BBLOCK_EN without wiping SDRAM
        machine.Bus().Write32(m2::mem::kSdramBase + 0x200U, 0x12345678U);
        machine.SoftReset();
        CHECK((machine.Bus().Read32(m2::mem::kCdeBase + 0x208U) & 1U) == 0U);
        CHECK(machine.Bus().Read32(m2::mem::kSdramBase + 0x200U) == 0x12345678U);

        // Boot ROM mirror at both 0x20000000 and 0xFFF00000
        std::vector<m2::u8> rom(0x1000U, 0);
        m2::WriteBe32(rom.data() + 0x100U, 0x60000000U);
        machine.LoadBootRom(rom);
        CHECK(machine.Bus().Read32(m2::mem::kBootRomBase + 0x100U) == 0x60000000U);
        CHECK(machine.Bus().Read32(m2::mem::kPpcResetVector) == 0x60000000U);
    }

    // Konami M2 Arcade profile (8 MiB, JAMMA active-low default)
    {
        m2::Machine arcade(m2::MachineConfig{m2::HardwareProfile::KonamiArcade});
        CHECK(arcade.Bus().Sdram().size() == m2::mem::kSdram8MiB);
        CHECK(arcade.Board().Name() == "Board::KonamiM2Arcade");
        CHECK(arcade.Bus().Read32(0x37A00020U) == 0xFFFFFFFFU);
    }

    // Panasonic M2/M2X Kiosk profile (16 MiB)
    {
        m2::Machine kiosk(m2::MachineConfig{m2::HardwareProfile::KioskM2X});
        CHECK(kiosk.Bus().Sdram().size() == m2::mem::kSdram16MiB);
        CHECK(kiosk.Board().Name() == "Board::KioskM2X");
        kiosk.Bus().Write32(m2::mem::kBioBusExpansionBase, 0x13572468U);
        CHECK(kiosk.Bus().Read32(m2::mem::kBioBusExpansionBase) == 0x13572468U);
    }

    // The SDK flash ROM's debugger page is fixed by its build, independently
    // of installed SDRAM. Honor the mailbox addresses in its v3 dbinfo image.
    {
        m2::Machine machine(m2::MachineConfig{m2::HardwareProfile::DevKit16MB});
        std::vector<m2::u8> info(72);
        m2::WriteBe32(info.data(), 0xe36ca3c8);
        m2::WriteBe32(info.data() + 4, 3);
        m2::WriteBe32(info.data() + 0x10, 0x407fffc0);
        m2::WriteBe32(info.data() + 0x18, 0x407fffe0);
        m2::WriteBe32(info.data() + 0x20, 0x407fff80);
        m2::WriteBe32(info.data() + 0x24, 64);
        machine.LoadDebugInfo(info);
        CHECK(machine.Bus().Read32(0x407fff00) == 0xe36ca3c8);
        std::string console;
        machine.SetConsoleCallback([&](std::string_view text) { console += text; });
        machine.Bus().Write8(0x407fff80, 'X');
        machine.DebugBridge().Write32(0x34, 0x18000);
        CHECK(console == "X");
        machine.Reset();
        CHECK(machine.Bus().Read32(0x407fff00) == 0xe36ca3c8);
        machine.DebugBridge().Write32(0x34, 0x18000);
        CHECK(console == "XX");
        // A matching 16 MiB ROM's image still uses its own debugger page.
        m2::WriteBe32(info.data() + 0x10, 0x40ffffc0);
        m2::WriteBe32(info.data() + 0x18, 0x40ffffe0);
        machine.LoadDebugInfo(info);
        CHECK(machine.Bus().Read32(0x40ffff00) == 0xe36ca3c8);
    }
    return EXIT_SUCCESS;
}
