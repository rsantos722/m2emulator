#include "m2/media/disc_image.h"
#include <algorithm>
#include <fstream>
#include <limits>
namespace m2 {
bool DiscImage::Assign(std::span<const u8> bytes) {
    if (bytes.empty() || bytes.size() % kSectorSize != 0 || bytes.size() / kSectorSize > std::numeric_limits<u32>::max()) return false;
    bytes_.assign(bytes.begin(), bytes.end());
    return true;
}
bool DiscImage::Load(const std::filesystem::path& path, std::string& error) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) { error = "Failed to open disc image: " + path.string(); return false; }
    const auto size = file.tellg();
    if (size <= 0 || static_cast<u64>(size) % kSectorSize != 0 || static_cast<u64>(size) / kSectorSize > std::numeric_limits<u32>::max()) {
        error = "Expected a nonempty ISO-2048 sector image: " + path.string(); return false;
    }
    std::vector<u8> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) { error = "Failed to read disc image: " + path.string(); return false; }
    bytes_ = std::move(bytes); error.clear(); return true;
}
bool DiscImage::ReadSector(u32 lba, std::span<u8> destination) const noexcept {
    if (lba >= SectorCount() || destination.size() != kSectorSize) return false;
    std::copy_n(bytes_.data() + static_cast<std::size_t>(lba) * kSectorSize, kSectorSize, destination.data());
    return true;
}
}
