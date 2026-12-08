#include "m2/media/disc_image.h"
#include <algorithm>
#include <bit>
#include <cctype>
#include <iomanip>
#include <optional>
#include <sstream>
#include <fstream>
#include <limits>
#include <string_view>
#include <utility>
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

u32 ReadLe(std::span<const u8> bytes) {
    u32 value = 0;
    for (std::size_t i = bytes.size(); i-- > 0;) value = (value << 8U) | bytes[i];
    return value;
}

// Locate the PCM payload of a RIFF/WAVE file as (byte offset, byte length).
// Only CD-DA layout is accepted: PCM, two channels, 44.1 kHz, 16 bits.
std::optional<std::pair<u64, u64>> FindWavePcm(std::ifstream& file, u64 length) {
    std::array<u8, 12> riff{};
    if (length < riff.size() || !ReadAt(file, 0, riff) ||
        std::string_view(reinterpret_cast<const char*>(riff.data()), 4) != "RIFF" ||
        std::string_view(reinterpret_cast<const char*>(riff.data()) + 8, 4) != "WAVE") return {};
    bool format_ok = false;
    for (u64 position = riff.size(); position + 8 <= length;) {
        std::array<u8, 8> header{};
        if (!ReadAt(file, position, header)) return {};
        const std::string_view id(reinterpret_cast<const char*>(header.data()), 4);
        const u64 size = ReadLe(std::span(header).subspan(4));
        const u64 body = position + 8;
        if (id == "fmt ") {
            std::array<u8, 16> fmt{};
            if (size < fmt.size() || !ReadAt(file, body, fmt)) return {};
            format_ok = ReadLe(std::span(fmt).first(2)) == 1 && ReadLe(std::span(fmt).subspan(2, 2)) == 2 &&
                        ReadLe(std::span(fmt).subspan(4, 4)) == 44100 && ReadLe(std::span(fmt).subspan(14, 2)) == 16;
        } else if (id == "data") {
            if (!format_ok) return {};
            return std::pair{body, std::min(size, length - body)};
        }
        position = body + size + (size & 1U);  // Chunks are word aligned.
    }
    return {};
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
        u64 data_offset;  // WAVE files start their PCM after the RIFF chunks.
        u64 data_bytes;
        bool wave;
        u32 sector_size = 0;  // Fixed by the file's first TRACK.
        u32 sectors = 0;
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
            if (!(fields >> std::quoted(filename) >> format) || (format != "BINARY" && format != "WAVE") ||
                (!files.empty() && files.back().tracks.empty())) return invalid();
            auto bin_path = path.parent_path() / filename;
            std::ifstream bin(bin_path, std::ios::binary | std::ios::ate);
            if (!bin) { error = "Cannot open CUE data file: " + bin_path.string(); return false; }
            const auto length = bin.tellg();
            if (length <= 0) return invalid();
            u64 offset = 0, bytes = static_cast<u64>(length);
            if (format == "WAVE") {
                const auto pcm = FindWavePcm(bin, bytes);
                if (!pcm) { error = "Unsupported WAVE track (expected 44.1 kHz 16-bit stereo PCM): " + bin_path.string(); return false; }
                offset = pcm->first; bytes = pcm->second;
            }
            files.push_back({std::move(bin), offset, bytes, format == "WAVE", 0, 0, {}});
        } else if (keyword == "TRACK") {
            u32 number = 0;
            std::string mode;
            if (!(fields >> number >> mode) || files.empty() || number <= last_track || number > 99 ||
                (mode != "MODE1/2352" && mode != "MODE1/2048" && mode != "AUDIO")) return invalid();
            auto& file = files.back();
            const u32 size = mode == "MODE1/2048" ? static_cast<u32>(kSectorSize) : static_cast<u32>(kRawSectorSize);
            if (file.wave && mode != "AUDIO") return invalid();
            if (file.sector_size == 0) {
                // CD-DA rips can end mid-frame; drop the incomplete tail sector.
                if ((!file.wave && file.data_bytes % size) || file.data_bytes / size == 0 ||
                    file.data_bytes / size > std::numeric_limits<u32>::max()) return invalid();
                file.sector_size = size;
                file.sectors = static_cast<u32>(file.data_bytes / size);
            } else if (file.sector_size != size) {
                return invalid();
            }
            last_track = number;
            file.tracks.push_back({static_cast<u8>(number), mode == "AUDIO", {}, {}, {}});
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
                track.audio ? SectorLayout::Audio :
                file.sector_size == kSectorSize ? SectorLayout::Mode1 : SectorLayout::Mode1Raw,
                file.data_offset});
            lba += end - start;
        }
    }
    image.sector_count_ = static_cast<u32>(lba);
    image.medium_ = Medium::Cd;
    *this = std::move(image);
    error.clear();
    return true;
}
bool DiscImage::LoadToc(const std::filesystem::path& path, std::string& error, Medium medium) {
    std::ifstream toc(path);
    if (!toc || medium == Medium::Dvd) {
        error = "Cannot open TOC as a CD image: " + path.string();
        return false;
    }
    DiscImage image;
    u64 lba = 0, track_start = 0;
    u32 line_no = 0;
    bool header = false, in_track = false, have_data = false, have_start = false;
    SectorLayout layout = SectorLayout::Mode1;
    const auto invalid = [&] {
        error = "Invalid or unsupported TOC at " + path.string() + ":" + std::to_string(line_no);
        return false;
    };
    const auto frames = [](const std::string& token) -> std::optional<u32> {
        if (token.find(':') != std::string::npos) return ParseMsf(token);
        u64 value = 0;
        if (token.empty()) return {};
        for (char c : token) {
            if (c < '0' || c > '9') return {};
            value = value * 10U + static_cast<unsigned>(c - '0');
            if (value > std::numeric_limits<u32>::max()) return {};
        }
        return static_cast<u32>(value);
    };
    std::string line;
    while (std::getline(toc, line)) {
        ++line_no;
        // Strip comments outside quoted filenames.
        bool quoted = false;
        for (std::size_t i = 0; i + 1 < line.size(); ++i) {
            if (line[i] == '"') quoted = !quoted;
            if (!quoted && line[i] == '/' && line[i + 1] == '/') { line.resize(i); break; }
        }
        std::istringstream fields(line);
        std::string key;
        if (!(fields >> key)) continue;
        if (key == "CD_ROM" || key == "CD_DA" || key == "CD_ROM_XA") {
            if (header || in_track) return invalid();
            header = true;
        } else if (key == "TRACK") {
            std::string mode;
            if (!header || (in_track && (!have_data || image.tracks_.back().index_lba >= lba)) || !(fields >> mode) || image.tracks_.size() >= 99)
                return invalid();
            if (mode == "MODE1") layout = SectorLayout::Mode1;
            else if (mode == "MODE1_RAW") layout = SectorLayout::Mode1Raw;
            else if (mode == "AUDIO") layout = SectorLayout::Audio;
            else return invalid();
            track_start = lba;
            image.tracks_.push_back({static_cast<u8>(image.tracks_.size() + 1U),
                layout == SectorLayout::Audio, static_cast<u32>(lba), static_cast<u32>(lba)});
            in_track = true; have_data = have_start = false;
        } else if (key == "START" || key == "PREGAP" || key == "SILENCE" || key == "ZERO") {
            if (!in_track) return invalid();
            std::string token;
            fields >> token;
            const auto length = token.empty() && key == "START" ?
                std::optional<u32>{static_cast<u32>(lba - track_start)} : frames(token);
            if (!length) return invalid();
            if (key == "START") {
                if (have_start || *length > lba - track_start) return invalid();
                have_start = true;
                image.tracks_.back().index_lba = static_cast<u32>(track_start + *length);
            } else {
                if (key == "PREGAP" && (have_data || lba != track_start || have_start)) return invalid();
                if (key == "SILENCE" && layout != SectorLayout::Audio) return invalid();
                if (lba + *length > std::numeric_limits<u32>::max() - 150U) return invalid();
                if (*length) image.segments_.push_back({static_cast<u32>(lba), 0, 0, SectorLayout::Blank});
                lba += *length;
                if (*length && key != "PREGAP") have_data = true;
                if (key == "PREGAP") {
                    image.tracks_.back().index_lba = static_cast<u32>(lba);
                    have_start = true;
                }
            }
        } else if (key == "DATAFILE" || key == "FILE") {
            if (!in_track) return invalid();
            std::string filename, token;
            if (!(fields >> std::quoted(filename))) return invalid();
            auto source_path = path.parent_path() / filename;
            std::error_code ec;
            if (!std::filesystem::exists(source_path, ec)) {
                source_path = path;
                source_path.replace_extension(".bin");
            }
            std::ifstream source(source_path, std::ios::binary | std::ios::ate);
            if (!source) { error = "Cannot open TOC data file: " + source_path.string(); return false; }
            const auto size = source.tellg();
            if (size <= 0) return invalid();
            u64 offset = 0;
            fields >> token;
            if (token.starts_with('#')) {
                const auto bytes = frames(token.substr(1));
                if (!bytes) return invalid();
                offset = *bytes;
                token.clear(); fields >> token;
            }
            const u64 sector_size = layout == SectorLayout::Mode1 ? kSectorSize : kRawSectorSize;
            if (key != "DATAFILE") {
                const auto start = frames(token);
                if (!start) return invalid();
                offset += u64{*start} * sector_size;
                token.clear(); fields >> token;
            }
            if (offset >= static_cast<u64>(size)) return invalid();
            const auto length = token.empty() ? std::optional<u32>{} : frames(token);
            if (!token.empty() && !length) return invalid();
            const u64 available = static_cast<u64>(size) - offset;
            const u64 count = length ? *length : available / sector_size;
            if ((!length && available % sector_size) || !count || count > available / sector_size ||
                lba + count > std::numeric_limits<u32>::max() - 150U) return invalid();
            image.segments_.push_back({static_cast<u32>(lba), image.sources_.size(), 0, layout, offset});
            image.sources_.push_back(std::move(source));
            lba += count; have_data = true;
        } else if (key != "NO" && key != "COPY" && key != "PRE_EMPHASIS" &&
                   key != "TWO_CHANNEL_AUDIO" && key != "FOUR_CHANNEL_AUDIO") {
            return invalid();
        }
    }
    if (!toc.eof() || !in_track || !have_data || !lba || image.tracks_.back().index_lba >= lba) return invalid();
    // LBA zero is INDEX 01 of track one, matching CUE/CHD loading.
    const u32 skip = image.tracks_.front().index_lba;
    if (skip) {
        while (image.segments_.size() > 1 && image.segments_[1].lba <= skip)
            image.segments_.erase(image.segments_.begin());
        auto& first = image.segments_.front();
        first.file_sector += skip - first.lba;
        first.lba = skip;
        for (auto& segment : image.segments_) segment.lba -= skip;
        for (auto& track : image.tracks_) {
            track.pregap_lba = track.pregap_lba < skip ? 0 : track.pregap_lba - skip;
            track.index_lba -= skip;
        }
        lba -= skip;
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
    if (extension == ".toc") return LoadToc(path, error, medium);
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
        if (!chd_ && segment.layout == SectorLayout::Mode1) {
            return ReadAt(sources_[segment.source], segment.byte_offset +
                (u64{segment.file_sector} + lba - segment.lba) * kSectorSize, destination);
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
    if (!chd_) {
        if (segment.layout == SectorLayout::Mode1) {
            std::ranges::fill(destination, 0);
            if (!ReadAt(sources_[segment.source], segment.byte_offset + file_sector * kSectorSize,
                        destination.subspan(16, kSectorSize))) return false;
            EncodeMode1(lba, destination);
            return true;
        }
        return ReadAt(sources_[segment.source], segment.byte_offset + file_sector * kRawSectorSize, destination);
    }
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
