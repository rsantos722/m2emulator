#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "../src/frontend/persistent_memory.h"

#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; return EXIT_FAILURE; } } while (0)

int main() {
    using namespace m2;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path() /
                      ("m2-test-persistent-memory-" + std::to_string(stamp));
    CHECK(std::filesystem::create_directory(path));
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove_all(path, error); }
    } cleanup{path};

    frontend::PersistentMemory paths;
    paths.storage_rom_path = path / "config.rom";
    paths.storage_path = path / "card.bin";
    paths.nvram_path = path / "battmem.bin";
    paths.sram_disk_path = path / "sram.bin";
    // Synthetic TinyVolumeLabel accepted by the frontend's format checks.
    const std::array<u8, 80> rom{0xc2, 0xa5, 0, 80, 0, 8};
    {
        std::ofstream out(paths.storage_rom_path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(rom.data()),
                  static_cast<std::streamsize>(rom.size()));
        out.close();
        CHECK(out.good());
    }

    Machine first;
    constexpr PhysAddr sram = 0x3fc00000;
    constexpr PhysAddr gpio = 0x3e800000;
    constexpr PhysAddr board_options = 0x3f800009;
    CHECK(first.Bus().Read8(board_options) == 0x20);
    CHECK(paths.Load(first));
    CHECK(first.Bus().Read8(board_options) == 0x60);
    CHECK(paths.Save(first));
    CHECK(std::filesystem::file_size(paths.storage_path) == StorageCard::kCapacity);
    CHECK(std::filesystem::file_size(paths.nvram_path) == BattClock::Ram{}.size());
    CHECK(std::filesystem::file_size(paths.sram_disk_path) == BoardExpansion::kSramDiskSize);

    Machine second;
    auto updated = paths;
    CHECK(updated.Load(second));
    auto& bus = second.Bus();
    bus.Write8(gpio + 7, 0x10);
    bus.Write8(sram, 0x12);
    CHECK(bus.Read8(sram) == 0);
    bus.Write8(gpio + 7, 0);
    CHECK(bus.Read8(gpio + 3) == 0);
    bus.Write32(sram, 0x12345678);
    bus.Write8(sram + 3, 0xab);
    CHECK(bus.Read16(sram + 2) == 0x56ab);
    bus.Write8(gpio + 5, 0x80);
    CHECK(bus.Read32(sram) == 0 && bus.Read8(gpio + 1) == 0x80);
    bus.Write16(sram + 2, 0x56ab);
    second.Reset();
    CHECK(bus.Read32(sram) == 0x123456ab);
    CHECK(bus.Read8(gpio + 3) == 0);
    auto& card = second.SystemCde().Microslot();
    CHECK(card.Media().front() == 0xff && !card.Dirty());
    BattClock::Ram batterymem{};
    batterymem.back() = 0xa5;
    second.SystemCde().BatteryClock().SetBatteryRam(batterymem);
    card.Send(0x340); // Select slot zero.
    for (const u32 packet : {0x280U, 0x200U, 0x200U, 0x200U, 0x200U, 0x27fU})
        card.Send(packet); // Program the first complete flash page.
    for (u32 byte = 0; byte < 128U; ++byte)
        card.Send(0x200U | byte);
    CHECK(card.Dirty());
    CHECK(updated.Save(second));

    Machine third;
    auto restored = paths;
    CHECK(restored.Load(third));
    CHECK(third.SystemCde().BatteryClock().BatteryRam() == batterymem);
    const auto media = third.SystemCde().Microslot().Media();
    CHECK(media[0] == 0 && media[127] == 127 && media[128] == 0xff);
    CHECK(third.Bus().Read32(sram) == 0x123456ab);
    CHECK(!third.Board().LoadSramDisk(std::array<u8, 1>{0}));
    Machine kiosk({HardwareProfile::KioskM2X});
    CHECK(!kiosk.Board().LoadSramDisk(third.Board().SramDiskImage()));
    return EXIT_SUCCESS;
}
