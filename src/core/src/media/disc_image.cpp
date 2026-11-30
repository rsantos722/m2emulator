#include "m2/media/disc_image.h"
#include <algorithm>
#include <fstream>
#include <limits>
namespace m2 {
bool DiscImage::Assign(std::span<const u8> bytes, Medium medium) {
    if (bytes.empty() || bytes.size() % kSectorSize != 0 || bytes.size() / kSectorSize > std::numeric_limits<u32>::max()) return false;
    bytes_.assign(bytes.begin(), bytes.end());
    file_ = std::ifstream{};
    sector_count_ = static_cast<u32>(bytes.size() / kSectorSize);
    medium_ = medium;
    return true;
}
bool DiscImage::Load(const std::filesystem::path& path, std::string& error, Medium medium) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) { error = "Failed to open disc image: " + path.string(); return false; }
    const auto size = file.tellg();
    if (size <= 0 || static_cast<u64>(size) % kSectorSize != 0 || static_cast<u64>(size) / kSectorSize > std::numeric_limits<u32>::max()) {
        error = "Expected a nonempty ISO-2048 sector image: " + path.string(); return false;
    }
    // Retain the open stream: a mounted image uses constant memory regardless of size.
    file_ = std::move(file);
    std::vector<u8>{}.swap(bytes_);
    sector_count_ = static_cast<u32>(static_cast<u64>(size) / kSectorSize);
    medium_ = medium;
    error.clear();
    return true;
}
bool DiscImage::ReadSector(u32 lba, std::span<u8> destination) const noexcept {
    if (lba >= SectorCount() || destination.size() != kSectorSize) return false;
    if (file_.is_open()) {
        // Clear EOF/fail after a short read so a later valid request can recover.
        file_.clear();
        file_.seekg(static_cast<std::streamoff>(lba) * static_cast<std::streamoff>(kSectorSize));
        return static_cast<bool>(file_.read(reinterpret_cast<char*>(destination.data()),
                                           static_cast<std::streamsize>(kSectorSize)));
    }
    std::copy_n(bytes_.data() + static_cast<std::size_t>(lba) * kSectorSize, kSectorSize, destination.data());
    return true;
}
}
