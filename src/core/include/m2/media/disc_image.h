#pragma once
#include <array>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>
#include "m2/common/types.h"
namespace m2 {
/// Read-only CD-ROM or DVD-ROM image. LBA zero is the first track’s INDEX 01.
/// Load retains a file stream; Assign owns an in-memory copy. Reads are serialized
/// by the machine scheduler and must not run concurrently on the same image.
class DiscImage {
public:
    static constexpr std::size_t kSectorSize = 2048;
    static constexpr std::size_t kRawSectorSize = 2352;
    static constexpr std::size_t kAudioFramesPerSector = kRawSectorSize / 4;
    struct Track {
        u8 number;
        bool audio;
        u32 pregap_lba;
        u32 index_lba;
    };
    enum class Medium : u8 { Automatic, Cd, Dvd };
    bool Load(const std::filesystem::path& path, std::string& error, Medium medium = Medium::Automatic);
    bool Assign(std::span<const u8> bytes, Medium medium = Medium::Automatic);
    [[nodiscard]] u32 SectorCount() const noexcept { return sector_count_; }
    [[nodiscard]] bool IsDvd() const noexcept {
        // A cooked image carries no physical media type. Images beyond
        // the addressable CD MSF range require DVD capacity.
        return medium_ == Medium::Dvd || (medium_ == Medium::Automatic && sector_count_ > 449850U);
    }
    [[nodiscard]] bool ReadSector(u32 lba, std::span<u8> destination) const noexcept;
    [[nodiscard]] std::span<const Track> Tracks() const noexcept { return tracks_; }
    [[nodiscard]] const Track* TrackAt(u32 lba) const noexcept;
    [[nodiscard]] bool HasRawSectors() const noexcept { return !sources_.empty(); }
    [[nodiscard]] bool ReadRawSector(u32 lba, std::span<u8> destination) const noexcept;
    [[nodiscard]] bool ReadAudioSector(u32 lba, std::span<i16> destination) const noexcept;
private:
    struct Segment {
        u32 lba;
        std::size_t source;
        u32 file_sector;
        bool blank;
    };
    bool LoadCue(const std::filesystem::path& path, std::string& error, Medium medium);
    std::vector<u8> bytes_;
    mutable std::ifstream file_;
    mutable std::vector<std::ifstream> sources_;
    std::vector<Segment> segments_;
    std::vector<Track> tracks_;
    u32 sector_count_ = 0;
    Medium medium_ = Medium::Automatic;
};
}
