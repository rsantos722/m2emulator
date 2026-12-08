#include <array>
#include <cstdlib>
#include <fstream>
#include <iostream>

#include "m2/machine/machine.h"

#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; return EXIT_FAILURE; } } while (0)

int main() {
    using namespace m2;
    const std::filesystem::path root = "test-bin-cue";
    struct Cleanup {
        const std::filesystem::path& path;
        ~Cleanup() { std::error_code error; std::filesystem::remove_all(path, error); }
    } cleanup{root};
    std::filesystem::create_directories(root);
    std::array<u8, DiscImage::kRawSectorSize> raw{};
    std::array<u8, DiscImage::kRawSectorSize> data_sector{};
    for (std::size_t i = 0; i < data_sector.size(); ++i) data_sector[i] = static_cast<u8>(i);
    std::array<u8, DiscImage::kRawSectorSize> music{};
    for (std::size_t i = 0; i < music.size(); i += 4) {
        music[i] = 0xe8; music[i + 1] = 0x03;      // +1000 left
        music[i + 2] = 0x30; music[i + 3] = 0xf8;  // -2000 right
    }
    {
        std::ofstream bin(root / "Mixed Disc.bin", std::ios::binary);
        for (const auto* sector : {&data_sector, &data_sector, &music, &music})
            CHECK(bin.write(reinterpret_cast<const char*>(sector->data()), static_cast<std::streamsize>(sector->size())));
    }
    {
        std::ofstream bin(root / "Extra.bin", std::ios::binary);
        CHECK(bin.write(reinterpret_cast<const char*>(music.data()), static_cast<std::streamsize>(music.size())));
    }
    const auto cue_path = root / "Test.cue";
    {
        std::ofstream cue(cue_path);
        cue << "FILE \"Mixed Disc.bin\" BINARY\n"
               "  TRACK 01 MODE1/2352\n"
               "    INDEX 01 00:00:00\n"
               "  TRACK 02 AUDIO\n"
               "    PREGAP 00:00:02\n"
               "    INDEX 00 00:00:02\n"
               "    INDEX 01 00:00:03\n"
               "FILE \"Extra.bin\" BINARY\n"
               "  TRACK 03 AUDIO\n"
               "    INDEX 01 00:00:00\n";
    }

    auto disc = std::make_shared<DiscImage>();
    std::string error;
    CHECK(disc->Load(cue_path, error));
    CHECK(!disc->IsDvd() && disc->HasRawSectors() && disc->SectorCount() == 7);
    CHECK(disc->Tracks().size() == 3);
    CHECK(disc->Tracks()[1].pregap_lba == 2 && disc->Tracks()[1].index_lba == 5);
    CHECK(disc->TrackAt(2)->audio && disc->TrackAt(6)->number == 3 && !disc->TrackAt(7));
    CHECK(disc->ReadRawSector(1, raw) && raw == data_sector);
    CHECK(disc->ReadRawSector(6, raw) && raw == music);
    std::array<u8, DiscImage::kSectorSize> cooked{};
    CHECK(disc->ReadSector(1, cooked) && cooked[0] == 16 && cooked.back() == 15);

    {
        // ISO data track plus WAVE audio, as in redump-style "GQ639" sets.
        std::array<u8, DiscImage::kSectorSize> iso_sector{};
        iso_sector.fill(0x42);
        {
            std::ofstream iso(root / "Data.iso", std::ios::binary);
            for (int i = 0; i < 3; ++i)
                CHECK(iso.write(reinterpret_cast<const char*>(iso_sector.data()), static_cast<std::streamsize>(iso_sector.size())));
        }
        {
            // An extra LIST chunk before "data" and a partial tail frame.
            const auto le = [](std::ofstream& out, u32 value, int bytes) {
                for (int i = 0; i < bytes; ++i) out.put(static_cast<char>((value >> (8 * i)) & 0xffU));
            };
            const u32 pcm = 2 * DiscImage::kRawSectorSize + 100;
            std::ofstream wav(root / "Song.wav", std::ios::binary);
            wav << "RIFF"; le(wav, 4 + 24 + 12 + 8 + pcm, 4); wav << "WAVE";
            wav << "fmt "; le(wav, 16, 4); le(wav, 1, 2); le(wav, 2, 2); le(wav, 44100, 4); le(wav, 176400, 4); le(wav, 4, 2); le(wav, 16, 2);
            wav << "LIST"; le(wav, 3, 4); wav << "abc"; wav.put(0);
            wav << "data"; le(wav, pcm, 4);
            for (int i = 0; i < 2; ++i)
                CHECK(wav.write(reinterpret_cast<const char*>(music.data()), static_cast<std::streamsize>(music.size())));
            for (u32 i = 0; i < 100; ++i) wav.put(0);
            CHECK(wav.good());
        }
        const auto mixed = root / "Mixed.cue";
        {
            std::ofstream cue(mixed);
            cue << "FILE \"Data.iso\" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n"
                   "FILE \"Song.wav\" WAVE\n  TRACK 02 AUDIO\n    PREGAP 00:00:01\n    INDEX 01 00:00:00\n";
        }
        DiscImage iso_disc;
        CHECK(iso_disc.Load(mixed, error));
        CHECK(iso_disc.SectorCount() == 3 + 1 + 2 && iso_disc.Tracks().size() == 2);
        CHECK(iso_disc.Tracks()[1].pregap_lba == 3 && iso_disc.Tracks()[1].index_lba == 4);
        CHECK(iso_disc.ReadSector(2, cooked) && cooked == iso_sector);
        CHECK(iso_disc.ReadRawSector(1, raw) && raw[15] == 1 && raw[16] == 0x42);  // Synthesized Mode 1 header.
        CHECK(iso_disc.ReadRawSector(5, raw) && raw == music);
        std::array<i16, DiscImage::kAudioFramesPerSector * 2> pcm_out{};
        CHECK(iso_disc.ReadAudioSector(4, pcm_out) && pcm_out[0] == 1000 && pcm_out[1] == -2000);
        {
            std::ofstream cue(mixed);
            cue << "FILE \"Song.wav\" WAVE\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n";
        }
        CHECK(!iso_disc.Load(mixed, error));  // WAVE files hold audio only.
    }
    CHECK(!disc->ReadSector(4, cooked));
    std::array<i16, DiscImage::kAudioFramesPerSector * 2> pcm{};
    CHECK(disc->ReadAudioSector(4, pcm) && pcm[0] == 1000 && pcm[1] == -2000);
    CHECK(disc->ReadAudioSector(3, pcm) && pcm[0] == 0 && pcm[1] == 0);
    CHECK(!disc->ReadAudioSector(0, pcm));
    {
        std::ofstream invalid(root / "Bad.cue");
        invalid << "FILE \"Extra.bin\" BINARY\nTRACK 01 AUDIO\nINDEX 01 00:00:01\n";
    }
    CHECK(!disc->Load(root / "Bad.cue", error) && disc->SectorCount() == 7);

    Machine machine({HardwareProfile::KonamiArcade});
    machine.MountDisc(disc);
    auto& bus = machine.Bus();
    constexpr PhysAddr ide = 0x3f000000;
    constexpr PhysAddr cde = 0x04000000, ram = 0x40000020;
    const auto packet = [&](std::array<u8, 12> bytes, u16 limit = DiscImage::kSectorSize) {
        bus.Write8(ide + 8, static_cast<u8>(limit));
        bus.Write8(ide + 10, static_cast<u8>(limit >> 8U));
        bus.Write8(ide + 14, 0xa0);
        if (bus.Read8(ide + 14) != 0x48) std::abort();
        for (std::size_t i = 0; i < bytes.size(); i += 2) bus.Write16(ide, ReadBe16(bytes.data() + i));
    };
    const auto read = [&](std::span<u8> bytes) {
        for (std::size_t i = 0; i < bytes.size(); i += 2) WriteBe16(bytes.data() + i, bus.Read16(ide));
    };

    packet({0x43, 0, 0, 0, 0, 0, 0, 0, 36}, 12);
    std::array<u8, 36> toc{};
    CHECK(bus.Read8(ide + 8) == 12);
    read(toc);
    CHECK(ReadBe16(toc.data()) == 34 && toc[2] == 1 && toc[3] == 3);
    CHECK(toc[5] == 0x14 && toc[13] == 0x10 && ReadBe32(toc.data() + 16) == 5);
    CHECK(toc[30] == 0xaa && ReadBe32(toc.data() + 32) == 7);
    packet({0x43, 2, 0, 0, 0, 0, 0xaa, 0, 12});
    std::array<u8, 12> lead{};
    read(lead);
    CHECK(lead[6] == 0xaa && ReadBe32(lead.data() + 8) == 0x00000207);
    packet({0x43, 2, 2, 0, 0, 0, 0, 0, 70});
    std::array<u8, 70> full{};
    read(full);
    CHECK(ReadBe16(full.data()) == 68 && full[7] == 0xa0 && full[18] == 0xa1 && full[29] == 0xa2);
    CHECK(full[35] == 2 && full[36] == 7 && full[51] == 2 && full[58] == 5);

    bus.Write8(ide + 2, 1); // The arcade board transfers packet data via CDE DMA.
    packet({0x28, 0, 0, 0, 0, 1, 0, 0, 1});
    CHECK(bus.Read16(0x37e00006) & 0x2000);
    bus.Write16(0x37600000, 0xc000);
    bus.Write32(cde + 0x278, 0x4929);
    bus.Write32(cde + 0x1004, ide);
    bus.Write32(cde + 0x1008, ram);
    bus.Write32(cde + 0x100c, DiscImage::kSectorSize);
    bus.Write32(cde + 0x1000, 0x80);
    machine.RunCycles(512);
    CHECK(bus.Read32(ram) == 0x10111213 && bus.Read32(ram + 2044) == 0x0c0d0e0f);
    CHECK(bus.Read32(cde + 0x1004) == ide && (bus.Read32(cde + 0x18) & 0x80U));
    CHECK(bus.Read8(ide + 14) == 0x40 && !(bus.Read16(0x37e00006) & 0x2000));
    bus.Write8(ide + 2, 0);
    packet({0xbe, 0, 0, 0, 0, 0, 0, 0, 1, 0xf8});
    read(raw);
    CHECK(raw == data_sector);

    packet({0x45, 0, 0, 0, 0, 0, 0, 0, 1}); // A data track cannot be played.
    CHECK(bus.Read8(ide + 14) == 0x41);
    packet({0x47, 0, 0, 0, 2, 5, 0, 2, 6});
    CHECK(bus.Read8(ide + 14) == 0x40);
    std::array<u8, 16> subchannel{};
    const auto subq = [&] {
        packet({0x42, 2, 0x40, 1, 0, 0, 0, 0, 16});
        read(subchannel);
    };
    subq();
    CHECK(subchannel[1] == 0x11 && subchannel[6] == 2 && subchannel[7] == 1 && subchannel[11] == 5);
    auto& dsp = machine.Bulldog().AudioDsp();
    constexpr PhysAddr ymz = 0x3e800000;
    const auto write_ymz = [&](u8 reg, u8 data) {
        bus.Write32(ymz, (u32{reg} << 24U) | (u32{data} << 8U));
    };
    CHECK(machine.LoadYmzRom(std::array<u8, 2>{0x40, 0x80}));
    bus.Write8(ymz + 8, 0xff);
    bus.Write8(ymz + 10, 0x40);
    CHECK(bus.Read32(ymz + 4) == 0xffffffff);
    CHECK(bus.Read8(ymz + 8) == 0x40 && bus.Read8(ymz) == 0x80);
    write_ymz(0xff, 0x80);
    write_ymz(0x63, 2);
    write_ymz(0x00, 0xff);
    write_ymz(0x02, 0xff);
    write_ymz(0x03, 0x01);
    write_ymz(0x01, 0xc0);
    // Prime the first voice sample and advance the CD by one frame.
    machine.RunCycles(1512);
    machine.DrainStereoSamples();
    dsp.Write32(0x1b80, 0x123); dsp.Write32(0x1b84, 0xfedd);
    dsp.Write32(0x1f5c, 1);
    machine.RunCycles(1512);
    auto samples = machine.DrainStereoSamples();
    CHECK(samples.size() == 2 && samples[0] == 1291 + 8160 && samples[1] == -2291);
    CHECK(bus.Read8(ymz + 3) == 0xff); // Unwired lane must not acknowledge status.
    CHECK(bus.Read16(ymz + 2) == 0x01ff && bus.Read8(ymz + 2) == 0);
    write_ymz(0x01, 0x40);
    packet({0x4b}); // pause
    subq();
    CHECK(subchannel[1] == 0x12 && subchannel[11] == 5);
    machine.RunCycles(1512);
    samples = machine.DrainStereoSamples();
    CHECK(samples.size() == 2 && samples[0] == 0 && samples[1] == 0);
    packet({0x4b, 0, 0, 0, 0, 0, 0, 0, 1});
    machine.RunCycles(900000);
    subq();
    CHECK(subchannel[1] == 0x13 && subchannel[6] == 3 && subchannel[11] == 6);
    packet({0x55, 0x10, 0, 0, 0, 0, 0, 0, 24});
    for (const u16 word : std::array<u16, 12>{0, 0, 0, 0, 0x0e0e, 0x0400, 0, 0, 0x0280, 0, 0, 0})
        bus.Write16(ide, word);
    packet({0xa5, 0, 0, 0, 0, 6, 0, 0, 0, 1});
    machine.DrainStereoSamples();
    machine.RunCycles(1512);
    samples = machine.DrainStereoSamples();
    CHECK(samples.size() == 2 && samples[0] == -1003 && samples[1] == 0);
    packet({0x4e});
    subq();
    CHECK(subchannel[1] == 0x15);
    return EXIT_SUCCESS;
}
