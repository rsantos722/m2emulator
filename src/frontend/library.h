#pragma once
#include "config.h"
namespace m2::frontend {
enum class MediaKind { Disc, ArcadeZip, Folder };
struct MediaFingerprint {
    std::string fingerprint, display_name, volume_label;
    MediaKind media_kind{MediaKind::Disc};
    std::uintmax_t size_bytes{};
    std::filesystem::path path;
    std::vector<std::filesystem::path> track_files;  // Files a CUE/TOC references.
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
// Key for a title's default hard disk or SuperDisk image. Multi-disc kiosk sets share one
// disk, so the disc's volume label is used unless it is a generic "CD-ROM".
std::string HardDiskKey(const MediaFingerprint&);
// Default image for a title's hard disk or SuperDisk ("hard_disk" or
// "superdisk"): <saves>/hard_disks/<key>.img or <saves>/superdisks/<key>.img.
std::filesystem::path DefaultMediaImagePath(const std::filesystem::path& saves_root, const std::string& key, const std::string& media);
// Point an empty hard_disk_path or superdisk_path at the default image,
// creating a blank one if none exists. Leaves a configured path untouched.
bool ProvideMediaImage(LaunchConfig&, const std::filesystem::path& saves_root, const std::string& key,
                       const std::string& media, std::string& error);
bool ProvideHardDisk(LaunchConfig&, const std::filesystem::path& saves_root, const std::string& key, std::string& error);
const char* PresetName(HardwarePreset);
}
