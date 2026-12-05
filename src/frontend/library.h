#pragma once
#include "config.h"
namespace m2::frontend {
enum class MediaKind { Disc, ArcadeZip, Folder };
struct MediaFingerprint {
    std::string fingerprint, display_name, volume_label;
    MediaKind media_kind{MediaKind::Disc};
    std::uintmax_t size_bytes{};
    std::filesystem::path path;
    std::string error;
};
MediaFingerprint FingerprintMedia(const std::filesystem::path&);
std::vector<MediaFingerprint> ScanLibraryDirectories(const std::vector<std::string>&);
bool LoadTitleOverride(const std::filesystem::path&, const std::string&, LaunchConfigOverrides&, std::string&);
bool SaveTitleOverride(const std::filesystem::path&, const std::string&, const LaunchConfigOverrides&, std::string&);
bool DeleteTitleOverride(const std::filesystem::path&, const std::string&, std::string&);
std::string CustomProfileId(const std::string&);
struct CustomProfile { std::string name, id; LaunchConfigOverrides overrides; };
std::vector<CustomProfile> ListCustomProfiles(const std::filesystem::path&);
bool SaveCustomProfile(const std::filesystem::path&, const std::string&, const LaunchConfigOverrides&, std::string&);
bool LoadCustomProfile(const std::filesystem::path&, const std::string&, LaunchConfigOverrides&, std::string&);
bool DeleteCustomProfile(const std::filesystem::path&, const std::string&, std::string&);
void ApplyIsolatedSavePaths(LaunchConfig&, const std::filesystem::path&, const std::string&, bool);
const char* PresetName(HardwarePreset);
}
