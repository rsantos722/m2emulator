#pragma once
#include "library.h"
namespace m2::frontend {
struct SoftwareEntry {
    // Exact fingerprint matches independently; otherwise volume_labels and arcade_sets are ANDed (alternatives within one key are OR).
    std::vector<std::string> volume_labels, arcade_sets, fingerprints;
    // nvram_set names the MAME set whose factory EEPROM/timekeeper belongs to
    // this exact disc version; empty when MAME ships no defaults for it.
    // nvram_region rewrites the header region code of those images for a disc
    // version MAME has no set for (e.g. Battle Tryst AAA from btltryst/JAC).
    // required_media blocks boot without it (an IDE hard disk is created
    // automatically); uses_media lists media the software asks for but can
    // start without. sound_rom marks Konami titles with a YMZ280B sub-board.
    std::string title, region, notes, arcade_rom_set, boot_rom_set, nvram_set, nvram_region, required_media;
    std::vector<std::string> uses_media;
    bool sound_rom{false};
    LaunchConfigOverrides recommended;
};
class SoftwareDatabase {
public:
    // Missing files successfully produce an empty database, without an error.
    bool Load(const std::filesystem::path&, std::string& error);
    const SoftwareEntry* Match(const MediaFingerprint&) const;
    std::size_t Size() const { return entries_.size(); }
private:
    std::vector<SoftwareEntry> entries_;
};
SoftwareDatabase LoadSoftwareDatabase(const std::filesystem::path& config_dir = {},
                                    const std::filesystem::path& executable_dir = {});
// Search the media location and library folders for a
// complete boot ROM. A donor set is accepted when a title-specific set is incomplete.
std::filesystem::path FindKonamiNvramSet(const GlobalSettings&, const MediaFingerprint&, const std::string& set);
std::filesystem::path FindKonamiBootRom(const GlobalSettings&, const MediaFingerprint&,
                                        const std::string& set, const std::string& donor = {});
LaunchConfig ResolveMediaLaunchConfig(const GlobalSettings&, const MediaFingerprint&,
                                      const SoftwareEntry*, const LaunchConfigOverrides& user = {});
}
