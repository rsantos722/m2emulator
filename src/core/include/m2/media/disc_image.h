#pragma once
#include <filesystem>
#include <span>
#include <string>
#include <vector>
#include "m2/common/types.h"
namespace m2 {
/// Read-only cooked CD-ROM image; LBA zero is the first data sector (MSF 00:02:00).
class DiscImage {
public:
    static constexpr std::size_t kSectorSize = 2048;
    bool Load(const std::filesystem::path& path, std::string& error);
    bool Assign(std::span<const u8> bytes);
    [[nodiscard]] u32 SectorCount() const noexcept { return static_cast<u32>(bytes_.size() / kSectorSize); }
    [[nodiscard]] bool ReadSector(u32 lba, std::span<u8> destination) const noexcept;
private:
    std::vector<u8> bytes_;
};
}
