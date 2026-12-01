#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>

#include <miniz.h>

#include "m2/machine/machine.h"
#include "m2/media/disc_image.h"

#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; return EXIT_FAILURE; } } while (0)

namespace {
using namespace m2;

constexpr std::size_t kFrame = 2448;
constexpr std::size_t kHunk = 4 * kFrame;
constexpr std::size_t kRaw = DiscImage::kRawSectorSize;
constexpr std::size_t kHeader = 124;
using Hunk = std::array<u8, kHunk>;

void Append(std::vector<u8>& bytes, u64 number, std::size_t width) {
    while (width) bytes.push_back(static_cast<u8>(number >> (--width * 8)));
}

u16 Crc16(std::span<const u8> bytes) {
    u32 crc = 0xffff;
    for (const u8 byte : bytes) {
        crc ^= u32{byte} << 8;
        for (int bit = 0; bit < 8; ++bit)
            crc = ((crc << 1) ^ ((crc & 0x8000) ? 0x1021U : 0)) & 0xffff;
    }
    return static_cast<u16>(crc);
}

std::vector<u8> Deflate(std::span<const u8> bytes) {
    mz_stream stream{};
    if (mz_deflateInit2(&stream, 6, MZ_DEFLATED, -15, 8, MZ_DEFAULT_STRATEGY) != MZ_OK) std::abort();
    std::vector<u8> output(mz_deflateBound(&stream, static_cast<mz_ulong>(bytes.size())));
    stream.next_in = bytes.data();
    stream.avail_in = static_cast<unsigned>(bytes.size());
    stream.next_out = output.data();
    stream.avail_out = static_cast<unsigned>(output.size());
    if (mz_deflate(&stream, MZ_FINISH) != MZ_STREAM_END) std::abort();
    output.resize(stream.total_out);
    mz_deflateEnd(&stream);
    return output;
}

std::vector<u8> CdDeflate(const Hunk& hunk) {
    std::vector<u8> main, subcode;
    for (std::size_t frame = 0; frame < hunk.size(); frame += kFrame) {
        const auto bytes = std::span(hunk).subspan(frame, kFrame);
        main.insert(main.end(), bytes.begin(), bytes.begin() + kRaw);
        subcode.insert(subcode.end(), bytes.begin() + kRaw, bytes.end());
    }
    const auto data = Deflate(main);
    const auto subs = Deflate(subcode);
    std::vector<u8> output{0};  // No sectors with omitted sync/ECC.
    Append(output, data.size(), 2);
    output.insert(output.end(), data.begin(), data.end());
    output.insert(output.end(), subs.begin(), subs.end());
    return output;
}

std::vector<u8> MakeChd(bool compressed) {
    std::array<Hunk, 3> hunks{};
    std::fill_n(hunks[0].begin(), 2048, 0x11);
    std::fill_n(hunks[0].begin() + kFrame, 2048, 0x22);
    std::fill_n(hunks[0].begin() + 2 * kFrame, 2048, 0x33);
    for (std::size_t frame = 0; frame < 4; ++frame) {
        auto raw = std::span(hunks[1]).subspan(frame * kFrame, kFrame);
        std::fill_n(raw.begin() + 16, 2048, static_cast<u8>(0x50 + frame));
        raw[15] = 1;
        raw[2352] = 0xfe;
    }
    for (std::size_t frame = 0; frame < 3; ++frame) {
        for (std::size_t pos = 0; pos < kRaw; pos += 4) {
            auto* pcm = hunks[2].data() + frame * kFrame + pos;
            WriteBe16(pcm, static_cast<u16>(1000 + frame));
            WriteBe16(pcm + 2, static_cast<u16>(-2000 - static_cast<i16>(frame)));
        }
        hunks[2][frame * kFrame + kRaw] = 0xba;
    }

    std::vector<u8> file(kHeader);
    std::ranges::copy(std::string_view("MComprHD"), file.begin());
    WriteBe32(file.data() + 8, kHeader);
    WriteBe32(file.data() + 12, 5);
    WriteBe64(file.data() + 32, hunks.size() * kHunk);
    WriteBe32(file.data() + 56, kHunk);
    WriteBe32(file.data() + 60, kFrame);

    // Uncompressed maps contain aligned hunk numbers. For compressed images
    // the map follows the payload, and uses three distinct entry types.
    if (!compressed) {
        WriteBe64(file.data() + 40, kHeader);
        for (u32 hunk = 1; hunk <= hunks.size(); ++hunk) Append(file, hunk, 4);
    }
    WriteBe64(file.data() + 48, file.size());
    const std::array metadata{
        "TRACK:1 TYPE:MODE1 SUBTYPE:NONE FRAMES:3",
        "TRACK:2 TYPE:MODE1_RAW SUBTYPE:RW_RAW FRAMES:4 PREGAP:2 PGTYPE:MODE1 PGSUB:NONE POSTGAP:1",
        "TRACK:3 TYPE:AUDIO SUBTYPE:RW FRAMES:3 PREGAP:1 PGTYPE:VAUDIO PGSUB:RW POSTGAP:0",
    };
    for (std::size_t i = 0; i < metadata.size(); ++i) {
        const std::string_view record(metadata[i]);
        const std::string_view tag = i == 0 ? "CHTR" : "CHT2";
        const std::size_t length = record.size() + 1;
        const std::size_t next = i + 1 == metadata.size() ? 0 : file.size() + 16 + length;
        file.insert(file.end(), tag.begin(), tag.end());
        Append(file, 0x01000000 | length, 4);
        Append(file, next, 8);
        file.insert(file.end(), record.begin(), record.end());
        file.push_back(0);
    }
    if (!compressed) {
        file.resize(kHunk);
        for (const auto& hunk : hunks) file.insert(file.end(), hunk.begin(), hunk.end());
        return file;
    }

    std::ranges::copy(std::string_view("zlibcdzl"), file.begin() + 16);
    const std::size_t first_hunk = file.size();
    const std::array payloads{Deflate(hunks[0]), CdDeflate(hunks[1]),
                              std::vector<u8>(hunks[2].begin(), hunks[2].end())};
    const std::array<u8, 3> codec{0, 1, 4};
    // The canonical tree assigns each of the 16 symbols a four-bit code.
    std::vector<u8> map(8, 0x44);
    map.push_back(0x01);
    std::vector<u8> raw_map;
    unsigned bits = 8;
    auto push_bits = [&](u32 value, unsigned count) {
        while (count) {
            if (bits % 8 == 0) map.push_back(0);
            map.back() |= static_cast<u8>(((value >> --count) & 1U) << (7 - bits % 8));
            ++bits;
        }
    };
    push_bits(4, 4);
    for (std::size_t i = 0; i < codec.size(); ++i) {
        const auto crc = Crc16(hunks[i]);
        Append(raw_map, codec[i], 1);
        Append(raw_map, payloads[i].size(), 3);
        Append(raw_map, file.size(), 6);
        Append(raw_map, crc, 2);
        if (codec[i] != 4) push_bits(static_cast<u32>(payloads[i].size()), 12);
        push_bits(crc, 16);
        file.insert(file.end(), payloads[i].begin(), payloads[i].end());
    }
    WriteBe64(file.data() + 40, file.size());
    Append(file, map.size(), 4);
    Append(file, first_hunk, 6);
    Append(file, Crc16(raw_map), 2);
    file.insert(file.end(), {12, 0, 0, 0});
    file.insert(file.end(), map.begin(), map.end());
    return file;
}

bool WriteFile(const std::filesystem::path& path, std::span<const u8> bytes) {
    std::ofstream output(path, std::ios::binary);
    return static_cast<bool>(output.write(reinterpret_cast<const char*>(bytes.data()),
                                          static_cast<std::streamsize>(bytes.size())));
}
}  // namespace

int main() {
    using namespace m2;

    const auto root = std::filesystem::path("test-chd-images");
    std::filesystem::create_directories(root);
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove_all(path, error); }
    } cleanup{root};

    auto disc = std::make_shared<DiscImage>();
    std::string error;
    std::array<u8, DiscImage::kSectorSize> cooked{};
    std::array<u8, kRaw> raw{};
    std::array<i16, DiscImage::kAudioFramesPerSector * 2> pcm{};
    for (bool compressed : {false, true}) {
        const auto path = root / (compressed ? "packed.CHD" : "plain.chd");
        const auto bytes = MakeChd(compressed);
        CHECK(WriteFile(path, bytes));
        CHECK(disc->Load(path, error) && error.empty());
        CHECK(disc->HasRawSectors() && !disc->IsDvd() && disc->SectorCount() == 13);
        CHECK(disc->Tracks().size() == 3);
        CHECK(disc->Tracks()[0].index_lba == 0 && !disc->Tracks()[0].audio);
        CHECK(disc->Tracks()[1].pregap_lba == 3 && disc->Tracks()[1].index_lba == 5);
        CHECK(disc->Tracks()[2].pregap_lba == 10 && disc->Tracks()[2].index_lba == 11);
        CHECK(disc->TrackAt(10)->audio && disc->TrackAt(12)->number == 3);
        CHECK(disc->ReadSector(2, cooked) && cooked.front() == 0x33 && cooked.back() == 0x33);
        CHECK(disc->ReadRawSector(2, raw) && ReadBe32(raw.data() + 12) == 0x00020201);
        CHECK(raw[16] == 0x33 && raw[2063] == 0x33 && raw[1] == 0xff && raw[11] == 0);
        CHECK(std::ranges::any_of(std::span(raw).subspan(2076), [](u8 byte) { return byte != 0; }));
        CHECK(disc->ReadSector(3, cooked) && cooked.front() == 0 && cooked.back() == 0);
        CHECK(disc->ReadSector(5, cooked) && cooked.front() == 0x50 && cooked.back() == 0x50);
        CHECK(disc->ReadRawSector(8, raw) && raw[16] == 0x53 && raw.back() == 0);
        CHECK(disc->ReadSector(9, cooked) && cooked.front() == 0 && cooked.back() == 0);
        CHECK(!disc->ReadSector(10, cooked) && !disc->ReadAudioSector(8, pcm));
        CHECK(disc->ReadRawSector(11, raw) && raw[0] == 0xe9 && raw[1] == 0x03);
        CHECK(disc->ReadAudioSector(10, pcm) && pcm[0] == 1000 && pcm[1] == -2000);
        CHECK(disc->ReadAudioSector(12, pcm) && pcm[0] == 1002 && pcm[1] == -2002);
        CHECK(disc->ReadSector(0, cooked) && cooked[0] == 0x11);  // Revisit an evicted hunk.
        CHECK(!disc->ReadRawSector(13, raw) && !disc->TrackAt(13));
        CHECK(!disc->Load(path, error, DiscImage::Medium::Dvd));
        CHECK(disc->ReadAudioSector(11, pcm) && pcm[0] == 1001);
    }

    auto bad_map = MakeChd(true);
    const auto map_offset = ReadBe64(bad_map.data() + 40);
    bad_map[static_cast<std::size_t>(map_offset) + 10] ^= 1;
    CHECK(WriteFile(root / "corrupt.chd", bad_map));
    CHECK(!disc->Load(root / "corrupt.chd", error));
    CHECK(disc->ReadSector(1, cooked) && cooked[0] == 0x22);

    Machine machine({HardwareProfile::DevKit16MB});
    machine.MountDisc(disc);
    auto& cd = machine.SystemCde();
    for (const u8 byte : std::array<u8, 9>{6, 0, 0, 9, 0, 0, 161, 8, 3})
        cd.Write32(0x28, byte);
    cd.Write32(0x308, 0x40001000);
    cd.Write32(0x30c, kRaw);
    cd.Write32(0x300, 0x80);
    cd.AdvanceCycles(444444);
    CHECK(machine.Bus().Read32(0x40001000) == 0x03e9f82f);
    for (const u8 byte : std::array<u8, 9>{6, 0x78, 0, 9, 0, 0, 150, 8, 3})
        cd.Write32(0x28, byte);
    cd.Write32(0x308, 0x40002000);
    cd.Write32(0x30c, 2344);
    cd.Write32(0x300, 0x80);
    cd.AdvanceCycles(444444);
    CHECK(machine.Bus().Read32(0x40002000) == 0x00020001);
    CHECK(machine.Bus().Read32(0x40002004) == 0x11111111);
    CHECK(machine.Bus().Read32(0x40002000 + 2340) == 0x00020001);

    Machine arcade({HardwareProfile::KonamiArcade});
    arcade.MountDisc(disc);
    auto& bus = arcade.Bus();
    constexpr PhysAddr ide = 0x3f000000;
    const auto packet = [&](std::array<u8, 12> bytes, u16 limit) {
        bus.Write8(ide + 8, static_cast<u8>(limit));
        bus.Write8(ide + 10, static_cast<u8>(limit >> 8));
        bus.Write8(ide + 14, 0xa0);
        for (std::size_t i = 0; i < bytes.size(); i += 2)
            bus.Write16(ide, ReadBe16(bytes.data() + i));
    };
    const auto read = [&](std::span<u8> bytes) {
        for (std::size_t i = 0; i < bytes.size(); i += 2)
            WriteBe16(bytes.data() + i, bus.Read16(ide));
    };
    packet({0x43, 0, 0, 0, 0, 0, 0, 0, 36}, 36);
    std::array<u8, 36> toc{};
    read(toc);
    CHECK(toc[2] == 1 && toc[3] == 3 && toc[21] == 0x10 && toc[22] == 3);
    CHECK(ReadBe32(toc.data() + 24) == 11 && ReadBe32(toc.data() + 32) == 13);
    packet({0x28, 0, 0, 0, 0, 5, 0, 0, 1}, DiscImage::kSectorSize);
    read(cooked);
    CHECK(cooked.front() == 0x50 && cooked.back() == 0x50);
    packet({0xbe, 4, 0, 0, 0, 11, 0, 0, 1, 0x10}, kRaw);
    read(raw);
    CHECK(raw[0] == 0xe9 && raw[1] == 0x03 && raw[2] == 0x2f && raw[3] == 0xf8);

    CHECK(disc->Assign(cooked));
    CHECK(!disc->HasRawSectors() && disc->SectorCount() == 1);
    return EXIT_SUCCESS;
}
