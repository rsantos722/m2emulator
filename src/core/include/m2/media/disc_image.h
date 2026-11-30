#pragma once
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>
#include "m2/common/types.h"
namespace m2 {
/// Read-only cooked CD-ROM image; LBA zero is the first data sector (MSF 00:02:00).
/// Load retains a file stream; Assign owns an in-memory copy. Reads are serialized
/// by the machine scheduler and must not run concurrently on the same image.
class DiscImage {
public:
    static constexpr std::size_t kSectorSize = 2048;
    bool Load(const std::filesystem::path& path, std::string& error);
    bool Assign(std::span<const u8> bytes);
    [[nodiscard]] u32 SectorCount() const noexcept { return sector_count_; }
    [[nodiscard]] bool ReadSector(u32 lba, std::span<u8> destination) const noexcept;
private:
    std::vector<u8> bytes_;
    mutable std::ifstream file_;
    u32 sector_count_ = 0;
};
}
