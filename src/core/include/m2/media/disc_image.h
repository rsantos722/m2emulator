#pragma once
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>
#include "m2/common/types.h"
namespace m2 {
/// Read-only cooked CD-ROM or DVD-ROM image. LBA zero is the first data sector.
/// Load retains a file stream; Assign owns an in-memory copy. Reads are serialized
/// by the machine scheduler and must not run concurrently on the same image.
class DiscImage {
public:
    static constexpr std::size_t kSectorSize = 2048;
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
private:
    std::vector<u8> bytes_;
    mutable std::ifstream file_;
    u32 sector_count_ = 0;
    Medium medium_ = Medium::Automatic;
};
}
