#include "m2/media/disc_image.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <sstream>
#include <string_view>

extern "C" {
#include <libchdr/cdrom.h>
}

namespace m2 {
namespace {
constexpr u32 kMaxCdFrames = 449850;

constexpr core_file_callbacks kFileCallbacks{
    [](void* context) -> u64 {
        auto& file = *static_cast<std::ifstream*>(context);
        file.clear();
        file.seekg(0, std::ios::end);
        return static_cast<u64>(file.tellg());
    },
    [](void* destination, std::size_t size, std::size_t count, void* context) -> std::size_t {
        if (!size || count > static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max()) / size)
            return 0;
        auto& file = *static_cast<std::ifstream*>(context);
        file.read(static_cast<char*>(destination), static_cast<std::streamsize>(size * count));
        return static_cast<std::size_t>(file.gcount()) / size;
    },
    [](void*) { return 0; },
    [](void* context, std::int64_t offset, int origin) {
        auto& file = *static_cast<std::ifstream*>(context);
        const auto direction = origin == SEEK_SET ? std::ios::beg :
            origin == SEEK_CUR ? std::ios::cur : std::ios::end;
        file.clear();
        file.seekg(offset, direction);
        return file ? 0 : -1;
    },
};

bool ReadField(std::istream& fields, std::string_view prefix, std::string& value) {
    if (!(fields >> value) || !value.starts_with(prefix)) return false;
    value.erase(0, prefix.size());
    return !value.empty();
}

bool ReadNumber(std::istream& fields, std::string_view prefix, u32& value) {
    std::string token;
    if (!ReadField(fields, prefix, token)) return false;
    const auto result = std::from_chars(token.data(), token.data() + token.size(), value);
    return result.ec == std::errc{} && result.ptr == token.data() + token.size();
}

bool ValidSubcode(std::string_view subcode) {
    return subcode == "NONE" || subcode == "RW" || subcode == "RW_RAW";
}
}  // namespace

struct DiscImage::ChdState {
    std::ifstream stream;
    std::unique_ptr<chd_file, decltype(&chd_close)> handle{nullptr, chd_close};
    std::vector<u8> cache;
    u32 cached_hunk = std::numeric_limits<u32>::max();
};

void DiscImage::CloseChd::operator()(ChdState* state) const noexcept { delete state; }

bool DiscImage::LoadChd(const std::filesystem::path& path, std::string& error, Medium medium) {
    const auto invalid = [&](std::string_view reason) {
        error = "Cannot load CHD " + path.string() + ": " + std::string(reason);
        return false;
    };
    if (medium == Medium::Dvd) return invalid("expected a CD profile");

    DiscImage image;
    image.chd_.reset(new ChdState);
    auto& chd = *image.chd_;
    chd.stream.open(path, std::ios::binary);
    if (!chd.stream) return invalid("cannot open image");

    // Check the CD geometry before libchdr allocates the hunk map and codec buffers.
    std::array<u8, 124> header{};
    if (!chd.stream.read(reinterpret_cast<char*>(header.data()), header.size()) ||
        std::string_view(reinterpret_cast<const char*>(header.data()), 8) != "MComprHD" ||
        ReadBe32(header.data() + 8) != header.size() || ReadBe32(header.data() + 12) != 5)
        return invalid("expected a CHD v5 header");
    const u32 hunk_bytes = ReadBe32(header.data() + 56);
    const u64 logical_bytes = ReadBe64(header.data() + 32);
    const u64 stored_frames = logical_bytes / CD_FRAME_SIZE;
    if (ReadBe32(header.data() + 60) != CD_FRAME_SIZE || !hunk_bytes ||
        hunk_bytes % CD_FRAME_SIZE || logical_bytes % CD_FRAME_SIZE || !stored_frames ||
        stored_frames > kMaxCdFrames + CD_MAX_TRACKS * (CD_TRACK_PADDING - 1))
        return invalid("expected a CD-ROM image with 2448-byte frames");

    chd_file* handle = nullptr;
    auto status = chd_open_core_file_callbacks(&kFileCallbacks, &chd.stream, CHD_OPEN_READ, nullptr, &handle);
    if (status != CHDERR_NONE) return invalid(chd_error_string(status));
    chd.handle.reset(handle);
    chd.cache.resize(hunk_bytes);

    const auto layout_for = [](std::string_view type) {
        if (type == "MODE1") return SectorLayout::Mode1;
        if (type == "MODE1_RAW") return SectorLayout::Mode1Raw;
        if (type == "AUDIO") return SectorLayout::Audio;
        return SectorLayout::Blank;
    };

    u64 lba = 0;
    u64 stored = 0;
    for (u32 index = 0;; ++index) {
        std::array<char, 256> metadata{};
        u32 tag = 0, length = 0;
        status = chd_get_metadata(handle, CHDMETATAG_WILDCARD, index, metadata.data(),
                                  static_cast<u32>(metadata.size()), &length, &tag, nullptr);
        if (status == CHDERR_METADATA_NOT_FOUND) break;
        if (status != CHDERR_NONE) return invalid(chd_error_string(status));
        if (tag != CDROM_TRACK_METADATA_TAG && tag != CDROM_TRACK_METADATA2_TAG) continue;
        if (!length || length >= metadata.size() || image.tracks_.size() == CD_MAX_TRACKS)
            return invalid("invalid track metadata length or count");

        std::istringstream fields(metadata.data());
        std::string type, subcode, pgtype, pgsub;
        u32 number = 0, frames = 0, pregap = 0, postgap = 0;
        if (!ReadNumber(fields, "TRACK:", number) || !ReadField(fields, "TYPE:", type) ||
            !ReadField(fields, "SUBTYPE:", subcode) || !ReadNumber(fields, "FRAMES:", frames) ||
            (tag == CDROM_TRACK_METADATA2_TAG &&
             (!ReadNumber(fields, "PREGAP:", pregap) || !ReadField(fields, "PGTYPE:", pgtype) ||
              !ReadField(fields, "PGSUB:", pgsub) || !ReadNumber(fields, "POSTGAP:", postgap))))
            return invalid("malformed track metadata");

        const auto layout = layout_for(type);
        const bool recorded_gap = pgtype.starts_with('V');
        const auto gap_layout = recorded_gap ? layout_for(std::string_view(pgtype).substr(1)) :
            SectorLayout::Blank;
        if (number != image.tracks_.size() + 1 || !frames || layout == SectorLayout::Blank ||
            !ValidSubcode(subcode) || (!pgsub.empty() && !ValidSubcode(pgsub)) ||
            (recorded_gap && (pregap >= frames || gap_layout == SectorLayout::Blank)))
            return invalid("unsupported track layout");

        const u32 recorded = recorded_gap ? pregap : 0;
        const u32 visible_gap = number == 1 ? 0 : pregap;
        if (lba + visible_gap + frames - recorded + postgap > kMaxCdFrames ||
            stored + frames > stored_frames)
            return invalid("track extends beyond the CD image");

        image.tracks_.push_back({static_cast<u8>(number), layout == SectorLayout::Audio,
                                 static_cast<u32>(lba), static_cast<u32>(lba + visible_gap)});
        if (visible_gap) {
            image.segments_.push_back({static_cast<u32>(lba), 0, static_cast<u32>(stored), gap_layout});
            lba += visible_gap;
        }
        image.segments_.push_back({static_cast<u32>(lba), 0, static_cast<u32>(stored) + recorded, layout});
        lba += frames - recorded;
        if (postgap) {
            image.segments_.push_back({static_cast<u32>(lba), 0, 0, SectorLayout::Blank});
            lba += postgap;
        }
        stored += (u64{frames} + CD_TRACK_PADDING - 1) / CD_TRACK_PADDING * CD_TRACK_PADDING;
    }
    if (image.tracks_.empty() || stored != stored_frames)
        return invalid("track metadata does not match the CD frame count");

    image.sector_count_ = static_cast<u32>(lba);
    image.medium_ = Medium::Cd;
    *this = std::move(image);
    error.clear();
    return true;
}

std::span<const u8> DiscImage::ChdFrame(u32 frame) const noexcept {
    const auto frames_per_hunk = static_cast<u32>(chd_->cache.size() / CD_FRAME_SIZE);
    const u32 hunk = frame / frames_per_hunk;
    if (chd_->cached_hunk != hunk) {
        chd_->cached_hunk = std::numeric_limits<u32>::max();
        if (chd_read(chd_->handle.get(), hunk, chd_->cache.data()) != CHDERR_NONE) return {};
        chd_->cached_hunk = hunk;
    }
    return std::span<const u8>(chd_->cache).subspan((frame % frames_per_hunk) * CD_FRAME_SIZE, CD_FRAME_SIZE);
}

void DiscImage::EncodeMode1(u32 lba, std::span<u8> raw) noexcept {
    std::fill_n(raw.begin() + 1, 10, 0xff);
    const u32 msf = lba_to_msf(lba + 150);
    raw[12] = static_cast<u8>(msf >> 16);
    raw[13] = static_cast<u8>(msf >> 8);
    raw[14] = static_cast<u8>(msf);
    raw[15] = 1;

    // CD-ROM EDC covers the sync, header and user data.
    u32 edc = 0;
    for (u8 byte : raw.first(2064)) {
        edc ^= byte;
        for (int bit = 0; bit < 8; ++bit)
            edc = (edc >> 1) ^ ((edc & 1) ? 0xd8018001U : 0);
    }
    for (std::size_t i = 0; i < 4; ++i) raw[2064 + i] = static_cast<u8>(edc >> (i * 8));
    ecc_generate(raw.data());
}
}  // namespace m2
