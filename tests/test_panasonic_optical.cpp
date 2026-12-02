#include <array>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <vector>

#include "m2/machine/machine.h"

#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; return EXIT_FAILURE; } } while (0)

int main() {
    using namespace m2;
    const std::filesystem::path dvd_path = "test-panasonic-dvd.synthetic";
    const std::filesystem::path disk_path = "test-panasonic-ide.synthetic";
    struct RemoveFixture {
        const std::filesystem::path& path;
        ~RemoveFixture() { std::error_code error; std::filesystem::remove(path, error); }
    } dvd_cleanup{dvd_path}, disk_cleanup{disk_path};
    Machine machine;
    auto& bus = machine.Bus();
    constexpr u32 ide = 0x35000000;
    constexpr u32 fifo = 0x35c00000;
    constexpr u32 board = 0x3f800000;
    constexpr u32 cde = mem::kCdeBase;
    constexpr u32 sectors = 2;
    constexpr u32 ram = mem::kSdramBase + 0x800;
    constexpr u8 ready = 0x40;
    constexpr u8 drq = 0x08;
    constexpr u8 err = 0x01;

    CHECK(bus.Read32(cde + 0x280) == ~0x04040000U);
    CHECK(bus.Read32(cde + 0x200) == 0x80);
    CHECK(bus.Read32(mem::kBdaMctlBase) == 0x1400);
    CHECK(bus.Read8(board + 9U) == 0x20);
    bus.Write8(board + 9U, 0);
    CHECK(bus.Read8(board + 9U) == 0x20);
    {
        Machine expanded({HardwareProfile::ConsumerFZ35S, CpuExecutionMode::Interpreter, mem::kSdram16MiB});
        CHECK(expanded.Bus().Read32(mem::kBdaMctlBase) == 0xb400);
    }
    constexpr u32 gpio = 0x3e800000;
    CHECK(bus.Read8(gpio + 2) == 0x40);
    bus.Write8(gpio + 6, 0x80);
    bus.Write8(gpio + 10, 0x80);
    CHECK(bus.Read8(gpio + 2) == 0xc0);
    bus.Write8(gpio + 14, 0x80);
    CHECK(bus.Read8(gpio + 2) == 0x40);
    CHECK(bus.Read8(ide + 8) == 0x14 && bus.Read8(ide + 10) == 0xeb);
    CHECK(bus.Read8(ide + 0x1c) == ready);
    bus.Write8(ide + 12, 0xb0);
    CHECK(bus.Read8(ide + 0x1c) == 0);
    bus.Write8(ide + 12, 0xa0);
    bus.Write8(ide + 14, 0xa1);
    CHECK(bus.Read8(board) == 0x40);
    CHECK(bus.Read8(ide + 0x1c) == (ready | drq) && bus.Read8(board) == 0x40);
    CHECK(bus.Read8(ide + 14) == (ready | drq) && bus.Read8(board) == 0);
    CHECK(bus.Read16(ide) == 0x8085);
    for (unsigned i = 1; i < 256; ++i) bus.Read16(ide);
    CHECK(bus.Read8(ide + 14) == ready);

    const auto packet = [&bus](std::array<u8, 12> bytes, u16 limit) {
        bus.Write8(ide + 8, static_cast<u8>(limit));
        bus.Write8(ide + 10, static_cast<u8>(limit >> 8U));
        bus.Write8(ide + 14, 0xa0);
        if (bus.Read8(ide + 0x1c) != (ready | drq) || bus.Read8(ide + 4) != 1) std::abort();
        for (unsigned i = 0; i < bytes.size(); i += 2) bus.Write16(ide, ReadBe16(bytes.data() + i));
    };

    packet({0x00}, 0);
    CHECK(bus.Read8(ide + 14) == (ready | err) && bus.Read8(ide + 2) == 0x24);
    packet({0x03, 0, 0, 0, 18}, 18);
    CHECK(bus.Read8(ide + 4) == 2 && bus.Read8(ide + 8) == 18);
    CHECK(bus.Read16(ide) == 0x7000 && bus.Read16(ide) == 0x0200);
    for (unsigned i = 2; i < 6; ++i) bus.Read16(ide);
    CHECK(bus.Read16(ide) == 0x3a00);
    bus.Read16(ide);
    bus.Read16(ide);
    CHECK(bus.Read8(ide + 14) == ready && bus.Read8(ide + 4) == 3);

    // Serial A and B have independent scratch and divisor latches.
    constexpr u32 serial_a = 0x3e000000, serial_b = 0x3e400000;
    bus.Write8(serial_a + 7, 0x5a);
    bus.Write8(serial_b + 7, 0xa5);
    CHECK(bus.Read8(serial_a + 7) == 0x5a && bus.Read8(serial_b + 7) == 0xa5);
    bus.Write8(serial_a + 3, 0x83);
    bus.Write8(serial_a, 12);
    bus.Write8(serial_a + 1, 1);
    CHECK(bus.Read8(serial_a) == 12 && bus.Read8(serial_a + 1) == 1);
    bus.Write8(serial_a + 3, 3);
    bus.Write8(serial_a + 4, 0x10);
    bus.Write8(serial_a + 2, 1);
    bus.Write8(serial_a + 1, 1);
    bus.Write8(serial_a, 0x69);
    CHECK(bus.Read8(serial_a + 2) == 0xc4 && bus.Read8(serial_a + 5) == 0x61);
    CHECK(bus.Read8(serial_a) == 0x69 && bus.Read8(serial_a + 5) == 0x60);

    packet({0x55, 0x10, 0, 0, 0, 0, 0, 0, 16}, 16);
    CHECK(bus.Read8(ide + 4) == 0 && bus.Read8(ide + 8) == 16);
    for (const u16 word : std::array<u16, 8>{0, 0, 0, 0, 0x0d06, 0, 44, 75}) bus.Write16(ide, word);
    CHECK(bus.Read8(ide + 14) == ready);
    packet({0x5a, 0, 0x0d, 0, 0, 0, 0, 0, 16}, 16);
    CHECK(bus.Read8(ide + 4) == 2 && bus.Read16(ide) == 14);
    for (unsigned i = 1; i < 6; ++i) bus.Read16(ide);
    CHECK(bus.Read16(ide) == 44 && bus.Read16(ide) == 75);

    std::array<u8, DiscImage::kSectorSize> bytes{};
    for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<u8>(i);
    auto cd = std::make_shared<DiscImage>();
    CHECK(cd->Assign(bytes));
    machine.MountDisc(cd);
    packet({0x43, 2, 2, 0, 0, 0, 0, 0, 48, 0x80}, 48);
    CHECK(bus.Read8(ide + 8) == 48);
    CHECK(bus.Read16(ide) == 46 && bus.Read16(ide) == 0x0101);
    CHECK(bus.Read16(ide) == 0x0114 && bus.Read16(ide) == 0x00a0);
    for (unsigned i = 4; i < 24; ++i) bus.Read16(ide);
    packet({0xbe, 8, 0, 0, 0, 0, 0, 0, 1, 0x10}, 0x800);
    CHECK(bus.Read8(ide + 14) == (ready | drq));
    CHECK(bus.Read16(ide) == 1 && bus.Read16(ide) == 0x0203);

    {
        std::ofstream file(dvd_path, std::ios::binary | std::ios::trunc);
        for (u32 i = 0; i < sectors; ++i) {
            CHECK(file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
        }
    }
    auto dvd = std::make_shared<DiscImage>();
    std::string error;
    CHECK(dvd->Load(dvd_path, error, DiscImage::Medium::Dvd));
    machine.MountDisc(dvd);
    CHECK(bus.Read32(cde + 0x204) & 0x104);
    packet({0xad, 0, 0, 0, 0, 0, 0, 1, 0, 8}, 8);
    CHECK(bus.Read16(ide) == 6 && bus.Read16(ide) == 0 && bus.Read16(ide) == 0 && bus.Read16(ide) == 0);
    packet({0x25}, 4);
    CHECK(bus.Read8(ide + 8) == 4 && bus.Read8(ide + 14) == (ready | drq));
    CHECK(bus.Read16(ide) == (sectors - 1U) >> 16U);
    CHECK(bus.Read16(ide) == static_cast<u16>(sectors - 1U));
    CHECK(bus.Read8(board) == 0x40 && bus.Read8(ide + 8) == 4);
    CHECK(bus.Read16(ide) == 0 && bus.Read16(ide) == 0x800);
    CHECK(bus.Read8(ide + 14) == ready && bus.Read8(ide + 4) == 3);

    // The ROM polls ATA IRQ at the board, while the kernel masks it through
    // the board and receives its falling edge via CDE GPIO1.
    bus.Write32(cde + 0x30, 8);
    bus.Write8(board + 2, 0x40);
    machine.RunCycles(1);
    CHECK(bus.Read32(cde + 0x30) == 0x28);
    packet({0xa8, 0, 0, 0, 0, 0, 0, 0, 0, 1}, 0x800);
    machine.RunCycles(1);
    CHECK(bus.Read32(cde + 0x30) == 8 && (bus.Read32(cde + 0x18) & 4) != 0);
    CHECK(bus.Read8(ide + 14) == (ready | drq));
    bus.Write32(cde + 0x418, 4);
    machine.RunCycles(1);
    CHECK((bus.Read32(cde + 0x18) & 4) == 0);

    // Unaligned head via the FIFO, aligned bulk via CDE 16-bit DMA.
    CHECK(bus.Read16(fifo) == 1 && bus.Read16(fifo + 2) == 0x0203);
    bus.Write32(cde + 0x268, 0x4929);
    bus.Write32(cde + 0x26c, 5);
    bus.Write32(cde + 0x20c, 6);
    CHECK(bus.Read32(cde + 0x268) == 0x4929 && bus.Read32(cde + 0x26c) == 5);
    bus.Write32(cde + 0x60c, 2);
    CHECK(bus.Read32(cde + 0x20c) == 4);
    bus.Write32(cde + 0x1004, fifo + 4);
    bus.Write32(cde + 0x1008, ram);
    bus.Write32(cde + 0x100c, DiscImage::kSectorSize - 4);
    bus.Write32(cde + 0x1000, 0x80);
    machine.RunCycles(512);
    CHECK(bus.Read32(cde + 0x1004) == fifo + 4);
    CHECK((bus.Read32(cde + 0x18) & 0x80U) != 0);
    CHECK(bus.Read32(ram) == 0x04050607 && bus.Read32(ram + 2040) == 0xfcfdfeff);
    CHECK(bus.Read8(ide + 14) == ready);

    packet({0x1b, 0, 0, 0, 2}, 0);
    packet({0x25}, 8);
    CHECK(bus.Read8(ide + 14) == (ready | err));
    packet({0x1b, 0, 0, 0, 3}, 0);
    packet({0x00}, 0); // closing the optical tray reports medium changed once
    CHECK(bus.Read8(ide + 14) == (ready | err) && bus.Read8(ide + 2) == 0x64);
    packet({0x00}, 0);
    CHECK(bus.Read8(ide + 14) == ready);
    packet({0x28, 0, 0xff, 0xff, 0xff, 0xff, 0, 0, 1}, 0x800);
    CHECK(bus.Read8(ide + 14) == (ready | err) && bus.Read8(ide + 2) == 0x54);
    machine.MountDisc(nullptr);

    {
        std::ofstream file(disk_path, std::ios::binary | std::ios::trunc);
        CHECK(file.write(reinterpret_cast<const char*>(bytes.data()), 2048));
    }
    {
        Machine kiosk_disk;
        std::string disk_error;
        CHECK(kiosk_disk.LoadHardDisk(disk_path, disk_error));
        auto& disk_bus = kiosk_disk.Bus();
        CHECK(disk_bus.Read32(cde + 0x280) == ~0x06040000U);
        disk_bus.Write8(ide + 12, 0xf0);
        disk_bus.Write8(ide + 14, 0xec);
        CHECK(disk_bus.Read8(ide + 14) == 0x58 && disk_bus.Read16(ide) == 0x4000);
        for (unsigned i = 1; i < 47; ++i) disk_bus.Read16(ide);
        CHECK(disk_bus.Read16(ide) == 0x1080); // maximum multiple block size
        for (unsigned i = 48; i < 59; ++i) disk_bus.Read16(ide);
        CHECK(disk_bus.Read16(ide) == 0x0001); // current multiple setting is valid and disabled
        CHECK(disk_bus.Read16(ide) == 0x0400);
        for (unsigned i = 61; i < 256; ++i) disk_bus.Read16(ide);
        CHECK(disk_bus.Read8(ide + 14) == 0x50);
        disk_bus.Write8(ide + 4, 1);
        disk_bus.Write8(ide + 6, 1);
        disk_bus.Write8(ide + 14, 0x30);
        for (unsigned i = 0; i < 256; ++i) disk_bus.Write16(ide, 0x4812);
        CHECK(disk_bus.Read8(ide + 14) == 0x50);
        kiosk_disk.Reset();
        disk_bus.Write8(ide + 12, 0xf0);
        disk_bus.Write8(ide + 4, 1);
        disk_bus.Write8(ide + 6, 1);
        disk_bus.Write8(ide + 14, 0x20);
        for (unsigned i = 0; i < 256; ++i) CHECK(disk_bus.Read16(fifo) == 0x4812);
        CHECK(disk_bus.Read8(ide + 14) == 0x50);
        disk_bus.Write8(ide + 14, 0xc4);
        CHECK(disk_bus.Read8(ide + 14) == 0x51 && disk_bus.Read8(ide + 2) == 4);
        disk_bus.Write8(ide + 4, 3);
        disk_bus.Write8(ide + 14, 0xc6);
        CHECK(disk_bus.Read8(ide + 14) == 0x51);
        disk_bus.Write8(ide + 4, 2);
        disk_bus.Write8(ide + 14, 0xc6);
        CHECK(disk_bus.Read8(ide + 14) == 0x50);
        disk_bus.Write8(ide + 14, 0xec);
        CHECK(disk_bus.Read8(ide + 14) == 0x58);
        for (unsigned i = 0; i < 59; ++i) disk_bus.Read16(ide);
        CHECK(disk_bus.Read16(ide) == 0x0201);
        for (unsigned i = 60; i < 256; ++i) disk_bus.Read16(ide);
        const auto multiple = [&](u8 command) {
            disk_bus.Write8(ide + 4, 3);
            disk_bus.Write8(ide + 6, 0);
            disk_bus.Write8(ide + 14, command);
        };
        multiple(0xc5); // three sectors in blocks of two and one
        CHECK(disk_bus.Read8(ide + 28) == 0x58 && disk_bus.Read8(board) == 0);
        for (unsigned sector = 0; sector < 3; ++sector) {
            for (unsigned word = 0; word < 256; ++word)
                disk_bus.Write16(fifo, static_cast<u16>(0x5210U + sector));
            CHECK(disk_bus.Read8(board) == (sector == 0 ? 0 : 0x40));
            CHECK(disk_bus.Read8(ide + 14) == (sector == 2 ? 0x50 : 0x58));
        }
        multiple(0xc4);
        CHECK(disk_bus.Read8(board) == 0x40 && disk_bus.Read8(ide + 14) == 0x58);
        for (unsigned sector = 0; sector < 3; ++sector) {
            for (unsigned word = 0; word < 256; ++word)
                CHECK(disk_bus.Read16(fifo) == 0x5210U + sector);
            CHECK(disk_bus.Read8(board) == (sector == 1 ? 0x40 : 0));
            CHECK(disk_bus.Read8(ide + 14) == (sector == 2 ? 0x50 : 0x58));
        }
        disk_bus.Write8(ide + 4, 0);
        disk_bus.Write8(ide + 14, 0xc6);
        CHECK(disk_bus.Read8(ide + 14) == 0x50);
        multiple(0xc5);
        CHECK(disk_bus.Read8(ide + 14) == 0x51 && disk_bus.Read8(ide + 2) == 4);
        disk_bus.Write8(ide + 12, 0xa0);
        CHECK(disk_bus.Read8(ide + 8) == 0x14 && disk_bus.Read8(ide + 10) == 0xeb);
    }

    // Both physical ROM sizes share the vector alias. Only the 1 MiB
    // device mirrors at the upper half of the 2 MiB BioBus ROM window.
    for (const auto profile : {HardwareProfile::ConsumerFZ35S, HardwareProfile::KioskM2X}) {
        Machine retail({profile});
        const bool kiosk = profile == HardwareProfile::KioskM2X;
        std::vector<u8> rom(kiosk ? 0x200000 : 0x100000);
        WriteBe32(rom.data() + 0x100, 0x3860002a); // li r3,42
        if (kiosk) WriteBe32(rom.data() + 0x100100, 0x38600015);
        retail.LoadBootRom(rom);
        retail.RunCycles(1);
        CHECK(retail.MasterCpu().State().gpr[3] == 42);
        CHECK(retail.Bus().Read32(mem::kBootRomBase + 0x100100) == (kiosk ? 0x38600015U : 0x3860002aU));
        CHECK(retail.Bus().Read32(cde + 0x200) == (kiosk ? 0U : 0x80U));
        if (kiosk) {
            retail.MountDisc(dvd);
            CHECK(retail.Bus().Read32(cde + 0x204) == 0 && retail.Bus().Read8(ide + 0x1c) == 0);
        }
    }
    return EXIT_SUCCESS;
}
