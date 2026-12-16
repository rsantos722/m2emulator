#include "readiness.h"
#include "zip_rom.h"
#include <algorithm>
#include <fstream>
#include <iterator>
namespace m2::frontend {
namespace {
using Bytes = std::vector<std::uint8_t>;
bool IsFile(const std::string& path) {
    std::error_code ec;
    return !path.empty() && std::filesystem::is_regular_file(path, ec);
}
Bytes ReadAll(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(f), {});
}
// A save the game has written: right size and not erased (EEPROM reads 0xff when blank).
bool WrittenEeprom(const std::string& path) {
    if (!IsFile(path)) return false;
    const auto bytes = ReadAll(path);
    return bytes.size() == 128 && std::any_of(bytes.begin(), bytes.end(), [](std::uint8_t b) { return b != 0xff; });
}
std::string ZipName(const std::string& set) { return set + ".zip"; }
}
const char* ReadinessName(Readiness r) {
    switch (r) {
    case Readiness::Ready: return "Ready";
    case Readiness::Limited: return "Limited";
    case Readiness::Missing: return "Missing files";
    case Readiness::Unknown: return "Unknown";
    }
    return "Unknown";
}
ReadinessReport AssessReadiness(const LaunchConfig& c, const SoftwareEntry* entry) {
    ReadinessReport r;
    std::vector<std::string> critical, limited;
    const bool konami = c.preset == HardwarePreset::KonamiArcade;
    // The set that carries the boot ROM (and any YMZ280B ROM): hellngt boots from evilngt.
    const auto boot_set = entry ? (!entry->boot_rom_set.empty() ? entry->boot_rom_set : entry->arcade_rom_set) : std::string{};

    if (c.boot_rom.empty()) {
        if (konami) critical.push_back("Konami boot ROM: add " + (boot_set.empty() ? std::string("a MAME set with 623b01.8q or 636a01.8q") : ZipName(boot_set)) + " to a game folder");
        else critical.push_back(std::string(PresetName(c.preset)) + " boot ROM: not configured (Settings › System)");
    } else if (!IsFile(c.boot_rom)) {
        critical.push_back("Boot ROM not found: " + c.boot_rom);
    }

    if (konami && entry) {
        // Every Konami M2 disc checks its EEPROM header at boot.
        const bool defaults = !c.nvram_defaults.empty();
        if (!defaults && !WrittenEeprom(c.eeprom_path)) {
            critical.push_back(entry->nvram_set.empty()
                ? std::string("EEPROM and timekeeper images: set them in Properties › Saves")
                : "EEPROM and timekeeper defaults: add " + ZipName(entry->nvram_set) + " to a game folder, or set images in Properties › Saves");
        }
        if (entry->sound_rom) {
            bool found = IsFile(c.ymz_rom_path);
            if (!found && IsFile(c.boot_rom)) {
                Bytes boot, ymz; std::string error;
                found = LoadBootRomAsset(c.boot_rom, boot, ymz, error) && !ymz.empty();
            }
            if (!found) limited.push_back("YMZ280B sound ROM: add " + ZipName(boot_set) + " (runs without sampled audio)");
        }
    }

    if (entry) {
        const auto media_path = [&](const std::string& media) -> const std::string& {
            return media == "hard_disk" ? c.hard_disk_path : media == "superdisk" ? c.superdisk_path : c.storage_card_path;
        };
        const auto media_name = [](const std::string& media) {
            return media == "hard_disk" ? std::string("IDE hard disk") : media == "superdisk" ? std::string("SuperDisk image") : std::string("Storage card image");
        };
        // Missing media never blocks a boot: the title starts, but whatever
        // needs the disk fails. Launching offers to create one.
        if (!entry->required_media.empty() && media_path(entry->required_media).empty())
            limited.push_back(media_name(entry->required_media) + ": not set; the software needs one to work properly (Properties › Media)");
        for (const auto& media : entry->uses_media)
            if (media != entry->required_media && media_path(media).empty())
                limited.push_back(media_name(media) + ": not set; features that use it will not work (Properties › Media)");
        if (!c.nvram_region.empty())
            r.automatic.push_back("EEPROM and timekeeper: rebuilt from " + ZipName(entry->nvram_set) + " with region " + c.nvram_region + " (not a board dump)");
    }

    r.missing = critical;
    r.missing.insert(r.missing.end(), limited.begin(), limited.end());
    r.level = !critical.empty() ? Readiness::Missing : !limited.empty() ? Readiness::Limited : entry ? Readiness::Ready : Readiness::Unknown;
    return r;
}
}
