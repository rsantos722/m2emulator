#pragma once

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <vector>

#include "m2/machine/machine.h"

namespace m2::frontend {

inline bool LoadSmallFile(const std::filesystem::path& path, std::vector<m2::u8>& out) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return false;
    }
    const std::streamoff size = file.tellg();
    if (size <= 0 || size > 4096) {
        return false;
    }
    out.resize(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(out.data()), size));
}

inline bool LoadBacking(const std::filesystem::path& path, std::span<m2::u8> bytes, bool& exists) {
    std::error_code error;
    exists = std::filesystem::exists(path, error);
    if (error || !exists) return !error;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() != static_cast<std::streamoff>(bytes.size())) return false;
    file.seekg(0);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(bytes.data()),
                                       static_cast<std::streamsize>(bytes.size())));
}

inline bool SaveBacking(const std::filesystem::path& path, std::span<const m2::u8> bytes) {
    auto staging = path;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    staging += ".m2emulator-save-" + std::to_string(stamp);
    std::error_code error;
    if (!std::filesystem::create_directory(staging, error)) return false;
    const auto temp = staging / "image";
    std::ofstream file(temp, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (file) std::filesystem::rename(temp, path, error);
    const bool saved = file && !error;
    std::filesystem::remove(temp, error);
    std::filesystem::remove(staging, error);
    return saved;
}

class PersistentMemory {
public:
    std::filesystem::path storage_rom_path;
    std::filesystem::path storage_path;
    std::filesystem::path nvram_path;
    std::filesystem::path sram_disk_path;
    std::filesystem::path eeprom_path, timekeeper_path;
    // Factory images from the title's MAME set. They seed a save that is
    // missing or still blank; an existing save the game has written always wins.
    std::vector<m2::u8> eeprom_default, timekeeper_default;

    bool Load(Machine& machine) {
        auto& storage = machine.SystemCde().Microslot();
        auto& clock = machine.SystemCde().BatteryClock();
        if (!storage_path.empty() && storage_rom_path.empty()) {
            std::cerr << "--storage-card requires --storage-card-rom\n";
            return false;
        }
        if (!storage_rom_path.empty()) {
            std::vector<m2::u8> rom;
            constexpr std::size_t min_tiny_volume_size = 16U + 64U; // header plus signature field
            if (!LoadSmallFile(storage_rom_path, rom) || rom.size() < min_tiny_volume_size ||
                rom.size() > m2::StorageCard::kConfigRomSize || rom[0] != 0xc2 || rom[1] != 0xa5 ||
                m2::ReadBe16(rom.data() + 2) < min_tiny_volume_size ||
                m2::ReadBe16(rom.data() + 2) > rom.size() || m2::ReadBe16(rom.data() + 4) != 8U) {
                std::cerr << "Invalid Microslot configuration ROM: " << storage_rom_path << "\n";
                return false;
            }
            storage.Insert(rom);
            if (!storage_path.empty() && !LoadBacking(storage_path, storage.Media(), storage_exists)) {
                std::cerr << "Invalid 128 KiB storage card image: " << storage_path << "\n";
                return false;
            }
        }
        if (!nvram_path.empty()) {
            if (!LoadBacking(nvram_path, initial_nvram, nvram_exists)) {
                std::cerr << "Invalid 15-byte BattMem image: " << nvram_path << "\n";
                return false;
            }
            clock.SetBatteryRam(initial_nvram);
        }
        if (!sram_disk_path.empty()) {
            sram_disk_.assign(BoardExpansion::kSramDiskSize, 0);
            if (!LoadBacking(sram_disk_path, sram_disk_, sram_disk_exists_) ||
                !machine.Board().LoadSramDisk(sram_disk_)) {
                std::cerr << "Expected a 128 KiB SRAM image on the FZ-35S board: " << sram_disk_path << '\n';
                return false;
            }
        }
        return LoadArcade(machine.Board(), ArcadeMemory::Eeprom, eeprom_path, eeprom_default, eeprom_) &&
               LoadArcade(machine.Board(), ArcadeMemory::Timekeeper, timekeeper_path, timekeeper_default, timekeeper_);
    }

    bool Save(Machine& machine) const {
        auto& storage = machine.SystemCde().Microslot();
        auto& clock = machine.SystemCde().BatteryClock();
        if (!storage_path.empty() && (!storage_exists || storage.Dirty()) &&
            !SaveBacking(storage_path, storage.Media())) {
            std::cerr << "Failed to save storage card image: " << storage_path << "\n";
            return false;
        }
        if (!nvram_path.empty() && (!nvram_exists || clock.BatteryRam() != initial_nvram) &&
            !SaveBacking(nvram_path, clock.BatteryRam())) {
            std::cerr << "Failed to save BattMem image: " << nvram_path << "\n";
            return false;
        }
        if (!sram_disk_path.empty()) {
            const auto image = machine.Board().SramDiskImage();
            if ((!sram_disk_exists_ || !std::equal(image.begin(), image.end(), sram_disk_.begin(), sram_disk_.end())) &&
                !SaveBacking(sram_disk_path, image)) {
                std::cerr << "Failed to save SRAM image: " << sram_disk_path << '\n';
                return false;
            }
        }
        return SaveArcade(machine.Board(), ArcadeMemory::Eeprom, eeprom_path, eeprom_) &&
               SaveArcade(machine.Board(), ArcadeMemory::Timekeeper, timekeeper_path, timekeeper_);
    }

private:
    struct ArcadeBacking {
        std::vector<u8> initial;
        bool exists = false;
    };
    // An erased 93C46 reads 0xFF; a fresh M48T58 is zero outside its clock
    // registers (0x1FF8-0x1FFF), which tick even when nothing was saved.
    static bool IsBlank(ArcadeMemory kind, std::span<const u8> image) {
        if (kind == ArcadeMemory::Eeprom)
            return std::all_of(image.begin(), image.end(), [](u8 b) { return b == 0xff; });
        const auto data = image.first(std::min<std::size_t>(image.size(), 0x1ff8U));
        return std::all_of(data.begin(), data.end(), [](u8 b) { return b == 0; });
    }
    static bool LoadArcade(BoardExpansion& board, ArcadeMemory kind, const std::filesystem::path& path,
                           const std::vector<u8>& seed, ArcadeBacking& backing) {
        if (path.empty()) return true;
        const auto factory = board.ArcadeMemoryImage(kind);
        if (factory.empty()) {
            std::cerr << "Konami profile required for arcade memory image: " << path << '\n';
            return false;
        }
        backing.initial.assign(factory.begin(), factory.end());
        const bool loaded = LoadBacking(path, backing.initial, backing.exists);
        if (loaded && seed.size() == backing.initial.size() && IsBlank(kind, backing.initial)) {
            backing.initial = seed;
            backing.exists = false;  // Persist the seeded image on the next save.
        }
        if (!loaded || !board.LoadArcadeMemory(kind, backing.initial)) {
            std::cerr << "Invalid " << factory.size() << "-byte arcade memory image: " << path << '\n';
            return false;
        }
        return true;
    }
    static bool SaveArcade(BoardExpansion& board, ArcadeMemory kind, const std::filesystem::path& path,
                           const ArcadeBacking& backing) {
        if (path.empty()) return true;
        const auto image = board.ArcadeMemoryImage(kind);
        if (backing.exists && std::equal(image.begin(), image.end(), backing.initial.begin(), backing.initial.end()))
            return true;
        if (SaveBacking(path, image)) return true;
        std::cerr << "Failed to save arcade memory image: " << path << '\n';
        return false;
    }

    ArcadeBacking eeprom_, timekeeper_;
    bool storage_exists = false;
    bool nvram_exists = false;
    BattClock::Ram initial_nvram{};
    std::vector<u8> sram_disk_;
    bool sram_disk_exists_ = false;
};

} // namespace m2::frontend
