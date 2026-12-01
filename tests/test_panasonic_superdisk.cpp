#include <array>
#include <cstdlib>
#include <fstream>
#include <iostream>

#include "m2/machine/machine.h"

#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; return EXIT_FAILURE; } } while (0)

int main() {
    using namespace m2;
    const std::filesystem::path path = "test-panasonic-floppy.synthetic";
    const std::filesystem::path invalid_path = "test-panasonic-floppy-short.synthetic";
    struct RemoveFixture {
        const std::filesystem::path& path;
        ~RemoveFixture() { std::error_code error; std::filesystem::remove(path, error); }
    } cleanup{path}, invalid_cleanup{invalid_path};
    {
        std::ofstream image(path, std::ios::binary | std::ios::trunc);
        image.seekp(512);
        image.write("M2", 2);
        image.seekp(1440 * 1024 - 1);
        image.put(0);
        CHECK(image);
        std::ofstream short_image(invalid_path, std::ios::binary | std::ios::trunc);
        short_image.put(0);
        CHECK(short_image);
    }

    Machine machine;
    auto& bus = machine.Bus();
    constexpr u32 ide = 0x35000000;
    constexpr u32 fifo = 0x35c00000;
    constexpr u32 interrupts = 0x3f800000;
    constexpr u32 config = mem::kCdeBase + 0x280;
    std::string error;

    CHECK((bus.Read32(config) & (1U << 25U)) != 0);
    CHECK(machine.LoadFloppy(path, error) && error.empty());
    CHECK((bus.Read32(config) & (1U << 25U)) == 0);
    CHECK(!machine.LoadFloppy(invalid_path, error));
    CHECK(!machine.LoadHardDisk(path, error));
    {
        Machine kiosk({HardwareProfile::KioskM2X});
        CHECK(!kiosk.LoadFloppy(path, error));
    }

    CHECK(bus.Read8(ide + 0x1c) == 0x40);
    bus.Write8(ide + 12, 0xb0);
    bus.Write8(ide + 0x1c, 4);
    CHECK(bus.Read8(ide + 0x1c) == 0x80);
    bus.Write8(ide + 0x1c, 0);
    CHECK(bus.Read8(ide + 8) == 0x14 && bus.Read8(ide + 10) == 0xeb);
    bus.Write8(ide + 14, 0xec);
    CHECK(bus.Read8(ide + 14) == 0x41);
    bus.Write8(ide + 14, 0xa1);
    CHECK(bus.Read8(interrupts) == 0x40);
    CHECK(bus.Read8(ide + 14) == 0x48 && bus.Read8(interrupts) == 0);
    CHECK(bus.Read16(fifo) == 0x8080);
    for (unsigned i = 1; i < 256; ++i) bus.Read16(fifo);
    CHECK(bus.Read8(ide + 14) == 0x40);

    const auto packet = [&](const std::array<u8, 12>& bytes, u16 limit = 512) {
        bus.Write8(ide + 8, static_cast<u8>(limit));
        bus.Write8(ide + 10, static_cast<u8>(limit >> 8U));
        bus.Write8(ide + 14, 0xa0);
        if (bus.Read8(ide + 0x1c) != 0x48 || bus.Read8(ide + 4) != 1) std::abort();
        for (unsigned i = 0; i < bytes.size(); i += 2) bus.Write16(ide, ReadBe16(bytes.data() + i));
    };
    packet({0x23, 0, 0, 0, 0, 0, 0, 0, 12});
    for (u16 expected : std::array<u16, 6>{0x0000, 0x0008, 0x0000, 0x0b40, 0x0200, 0x0200}) {
        CHECK(bus.Read16(ide) == expected);
    }
    packet({0x5a, 0, 5, 0, 0, 0, 0, 0, 40});
    for (u16 expected : std::array<u16, 9>{0x0026, 0x2400, 0x0000, 0x0000, 0x051e, 0x01f4, 0x0212, 0x0200, 0x0050}) {
        CHECK(bus.Read16(ide) == expected);
    }
    for (unsigned i = 9; i < 20; ++i) bus.Read16(ide);

    packet({0x28, 0, 0, 0, 0, 1, 0, 0, 2}, 128);
    CHECK(bus.Read8(ide + 4) == 2 && bus.Read8(ide + 8) == 128);
    CHECK(bus.Read16(fifo) == 0x4d32);
    for (unsigned i = 1; i < 512; ++i) CHECK(bus.Read16(fifo) == 0);
    CHECK(bus.Read8(ide + 14) == 0x40 && bus.Read8(ide + 4) == 3);

    packet({0x2a, 0, 0, 0, 0, 2, 0, 0, 2}, 128);
    CHECK(bus.Read8(ide + 4) == 0 && bus.Read8(ide + 8) == 128);
    for (unsigned i = 0; i < 512; ++i) bus.Write16(fifo, static_cast<u16>(i));
    CHECK(bus.Read8(ide + 14) == 0x40);
    {
        std::ifstream image(path, std::ios::binary);
        image.seekg(3 * 512);
        CHECK(image.get() == 1 && image.get() == 0);
    }
    packet({0x28, 0, 0, 0, 0x0b, 0x3f, 0, 0, 2});
    CHECK(bus.Read8(ide + 14) == 0x41 && bus.Read8(ide + 2) == 0x54);

    packet({0x1b, 0, 0, 0, 2});
    packet({0x00});
    CHECK(bus.Read8(ide + 14) == 0x41 && bus.Read8(ide + 2) == 0x24);
    packet({0x1b, 0, 0, 0, 3});
    packet({0x00});
    CHECK(bus.Read8(ide + 14) == 0x40);

    bus.Write8(ide + 12, 0xa0);
    bus.Write8(ide + 14, 0xa1);
    CHECK(bus.Read16(fifo) == 0x8085);
    return EXIT_SUCCESS;
}
