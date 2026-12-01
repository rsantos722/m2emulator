#include "m2/media/disc_image.h"
#include <algorithm>
#include <bit>
#include <cctype>
#include <iomanip>
#include <optional>
#include <sstream>
#include <fstream>
#include <limits>
namespace m2 {
namespace {
bool ReadAt(std::ifstream& file, u64 position, std::span<u8> destination) {
    file.clear();
    file.seekg(static_cast<std::streamoff>(position));
    return static_cast<bool>(file.read(reinterpret_cast<char*>(destination.data()),
                                       static_cast<std::streamsize>(destination.size())));
}

std::optional<u32> ParseMsf(std::string_view time) {
    if (time.size() != 8 || time[2] != ':' || time[5] != ':') return {};
    for (std::size_t i : {0U, 1U, 3U, 4U, 6U, 7U})
        if (time[i] < '0' || time[i] > '9') return {};
    const auto pair = [time](std::size_t i) {
        return static_cast<u32>((time[i] - '0') * 10 + time[i + 1] - '0');
    };
    if (pair(3) >= 60 || pair(6) >= 75) return {};
    return (pair(0) * 60 + pair(3)) * 75 + pair(6);
}
}  // namespace

bool DiscImage::LoadCue(const std::filesystem::path& path, std::string& error, Medium medium) {
    struct CueTrack {
        u8 number;
        bool audio;
        std::optional<u32> index0, index1, pregap;
    };
    struct CueFile {
        std::ifstream stream;
        u32 sectors;
        std::vector<CueTrack> tracks;
    };
    std::ifstream cue(path);
    if (!cue || medium == Medium::Dvd) {
        error = "Cannot open CUE as a CD image: " + path.string();
        return false;
    }
    std::vector<CueFile> files;
    std::string line;
    u32 line_no = 0, last_track = 0;
    const auto invalid = [&] {
        error = "Invalid or unsupported CUE at " + path.string() + ":" + std::to_string(line_no);
        return false;
    };
    while (std::getline(cue, line)) {
        ++line_no;
        if (line_no == 1 && line.starts_with("\xef\xbb\xbf")) line.erase(0, 3);
        std::istringstream fields(line);
        std::string keyword;
        fields >> keyword;
        if (keyword == "FILE") {
            std::string filename, format;
            if (!(fields >> std::quoted(filename) >> format) || format != "BINARY" ||
                (!files.empty() && files.back().tracks.empty())) return invalid();
            auto bin_path = path.parent_path() / filename;
            std::ifstream bin(bin_path, std::ios::binary | std::ios::ate);
            if (!bin) { error = "Cannot open CUE data file: " + bin_path.string(); return false; }
            const auto length = bin.tellg();
            if (length <= 0 || static_cast<u64>(length) % kRawSectorSize ||
                static_cast<u64>(length) / kRawSectorSize > std::numeric_limits<u32>::max()) return invalid();
            files.push_back({std::move(bin), static_cast<u32>(static_cast<u64>(length) / kRawSectorSize), {}});
        } else if (keyword == "TRACK") {
            u32 number = 0;
            std::string mode;
            if (!(fields >> number >> mode) || files.empty() || number <= last_track || number > 99 ||
                (mode != "MODE1/2352" && mode != "AUDIO")) return invalid();
            last_track = number;
            files.back().tracks.push_back({static_cast<u8>(number), mode == "AUDIO", {}, {}, {}});
        } else if (keyword == "INDEX" || keyword == "PREGAP") {
            u32 index = 0;
            std::string time;
            if (files.empty() || files.back().tracks.empty() ||
                (keyword == "INDEX" && !(fields >> index)) || !(fields >> time)) return invalid();
            const auto frames = ParseMsf(time);
            if (!frames || index > 99) return invalid();
            auto& track = files.back().tracks.back();
            if (keyword == "INDEX" && index > 1) continue;
            auto& point = keyword == "PREGAP" ? track.pregap : (index == 0 ? track.index0 : track.index1);
            if (point) return invalid();
            point = frames;
        } else if (keyword != "" && keyword != "REM" && keyword != "TITLE" &&
                   keyword != "PERFORMER" && keyword != "SONGWRITER" && keyword != "CATALOG" &&
                   keyword != "ISRC" && keyword != "FLAGS" && keyword != "CDTEXTFILE") {
            return invalid();
        }
    }
    if (!cue.eof() || files.empty() || files.back().tracks.empty()) return invalid();
    DiscImage image;
    u64 lba = 0;
    for (auto& file : files) {
        const std::size_t source = image.sources_.size();
        image.sources_.push_back(std::move(file.stream));
        for (std::size_t i = 0; i < file.tracks.size(); ++i) {
            const auto& track = file.tracks[i];
            if (!track.index1) return invalid();
            const u32 index = *track.index1;
            const bool first = image.tracks_.empty();
            const u32 start = first ? index : track.index0.value_or(i == 0 ? 0 : index);
            const u32 end = i + 1 == file.tracks.size() ? file.sectors :
                file.tracks[i + 1].index0.value_or(file.tracks[i + 1].index1.value_or(0));
            const u32 pregap = first ? 0 : track.pregap.value_or(0);
            if ((track.index0 && *track.index0 > index) || start > index || index >= end ||
                end > file.sectors || lba + pregap + end - start > std::numeric_limits<u32>::max() - 150U)
                return invalid();
            image.tracks_.push_back({track.number, track.audio, static_cast<u32>(lba),
                                     static_cast<u32>(lba + pregap + index - start)});
            if (pregap) image.segments_.push_back({static_cast<u32>(lba), source, 0, SectorLayout::Blank});
            lba += pregap;
            image.segments_.push_back({static_cast<u32>(lba), source, start,
                track.audio ? SectorLayout::Audio : SectorLayout::Mode1Raw});
            lba += end - start;
        }
    }
    image.sector_count_ = static_cast<u32>(lba);
    image.medium_ = Medium::Cd;
    *this = std::move(image);
    error.clear();
    return true;
}
bool DiscImage::Assign(std::span<const u8> bytes, Medium medium) {
    if (bytes.empty() || bytes.size() % kSectorSize != 0 || bytes.size() / kSectorSize > std::numeric_limits<u32>::max()) return false;
    chd_.reset();
    sources_.clear();
    segments_.clear();
    tracks_ = {{1, false, 0, 0}};
    bytes_.assign(bytes.begin(), bytes.end());
    file_ = std::ifstream{};
    sector_count_ = static_cast<u32>(bytes.size() / kSectorSize);
    medium_ = medium;
    return true;
}
bool DiscImage::Load(const std::filesystem::path& path, std::string& error, Medium medium) {
    auto extension = path.extension().string();
    for (auto& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (extension == ".chd") return LoadChd(path, error, medium);
    if (extension == ".cue") return LoadCue(path, error, medium);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) { error = "Failed to open disc image: " + path.string(); return false; }
    const auto size = file.tellg();
    if (size <= 0 || static_cast<u64>(size) % kSectorSize != 0 || static_cast<u64>(size) / kSectorSize > std::numeric_limits<u32>::max()) {
        error = "Expected a nonempty ISO-2048 sector image: " + path.string(); return false;
    }
    // Retain the open stream: a mounted image uses constant memory regardless of size.
    chd_.reset();
    sources_.clear();
    segments_.clear();
    tracks_ = {{1, false, 0, 0}};
    file_ = std::move(file);
    std::vector<u8>{}.swap(bytes_);
    sector_count_ = static_cast<u32>(static_cast<u64>(size) / kSectorSize);
    medium_ = medium;
    error.clear();
    return true;
}
bool DiscImage::ReadSector(u32 lba, std::span<u8> destination) const noexcept {
    if (lba >= SectorCount() || destination.size() != kSectorSize) return false;
    if (HasRawSectors()) {
        const auto& segment = SegmentAt(lba);
        if (segment.layout == SectorLayout::Audio) return false;
        if (segment.layout == SectorLayout::Blank) {
            if (TrackAt(lba)->audio) return false;
            std::ranges::fill(destination, 0);
            return true;
        }
        if (chd_) {
            const auto frame = ChdFrame(segment.file_sector + (lba - segment.lba));
            if (frame.empty()) return false;
            const std::size_t offset = segment.layout == SectorLayout::Mode1 ? 0 : 16;
            std::ranges::copy(frame.subspan(offset, kSectorSize), destination.begin());
            return true;
        }
        std::array<u8, kRawSectorSize> raw{};
        if (!ReadRawSector(lba, raw)) return false;
        std::copy_n(raw.begin() + 16, kSectorSize, destination.begin());
        return true;
    }
    if (file_.is_open()) return ReadAt(file_, u64{lba} * kSectorSize, destination);
    std::copy_n(bytes_.data() + static_cast<std::size_t>(lba) * kSectorSize, kSectorSize, destination.data());
    return true;
}

const DiscImage::Track* DiscImage::TrackAt(u32 lba) const noexcept {
    if (lba >= sector_count_) return nullptr;
    const auto it = std::upper_bound(tracks_.begin(), tracks_.end(), lba,
        [](u32 sector, const Track& track) { return sector < track.pregap_lba; });
    return it == tracks_.begin() ? nullptr : &*std::prev(it);
}

const DiscImage::Segment& DiscImage::SegmentAt(u32 lba) const noexcept {
    const auto it = std::upper_bound(segments_.begin(), segments_.end(), lba,
        [](u32 sector, const Segment& segment) { return sector < segment.lba; });
    return *std::prev(it);
}

bool DiscImage::ReadRawSector(u32 lba, std::span<u8> destination) const noexcept {
    if (!HasRawSectors() || lba >= sector_count_ || destination.size() != kRawSectorSize) return false;
    const auto& segment = SegmentAt(lba);
    if (segment.layout == SectorLayout::Blank) {
        std::fill(destination.begin(), destination.end(), 0);
        return true;
    }
    const u64 file_sector = u64{segment.file_sector} + lba - segment.lba;
    if (!chd_) return ReadAt(sources_[segment.source], file_sector * kRawSectorSize, destination);
    const auto frame = ChdFrame(static_cast<u32>(file_sector));
    if (frame.empty()) return false;
    if (segment.layout == SectorLayout::Mode1) {
        std::ranges::fill(destination, 0);
        std::ranges::copy(frame.first(kSectorSize), destination.begin() + 16);
        EncodeMode1(lba, destination);
    } else {
        std::ranges::copy(frame.first(kRawSectorSize), destination.begin());
        // Keep the same little-endian PCM byte order as BIN/CUE images.
        if (segment.layout == SectorLayout::Audio) {
            for (std::size_t i = 0; i < destination.size(); i += 2)
                std::swap(destination[i], destination[i + 1]);
        }
    }
    return true;
}

bool DiscImage::ReadAudioSector(u32 lba, std::span<i16> destination) const noexcept {
    if (!HasRawSectors() || lba >= sector_count_ || destination.size() != kAudioFramesPerSector * 2)
        return false;
    const auto layout = SegmentAt(lba).layout;
    if (layout != SectorLayout::Audio && !(layout == SectorLayout::Blank && TrackAt(lba)->audio))
        return false;
    std::array<u8, kRawSectorSize> raw{};
    if (!ReadRawSector(lba, raw)) return false;
    for (std::size_t i = 0; i < destination.size(); ++i) {
        const auto word = static_cast<u16>(u32{raw[i * 2]} | (u32{raw[i * 2 + 1]} << 8U));
        destination[i] = std::bit_cast<i16>(word);
    }
    return true;
}
}
