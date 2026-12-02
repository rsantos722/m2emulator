#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include "m2/media/disc_image.h"

#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; return EXIT_FAILURE; } } while (0)
int main() {
    using namespace m2;
    const std::filesystem::path root = "test-cdrdao";
    struct Cleanup { std::filesystem::path path; ~Cleanup() { std::error_code ec; std::filesystem::remove_all(path, ec); } } cleanup{root};
    std::filesystem::create_directories(root);
    const auto toc_path = root / "Mixed.toc";
    std::array<u8, DiscImage::kSectorSize> data{};
    std::array<u8, DiscImage::kRawSectorSize> audio{};
    data.fill(0x5a); audio.fill(0x12);
    {
        std::ofstream bin(root / "Mixed.bin", std::ios::binary);
        bin.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        for (int i = 0; i < 4; ++i) bin.write(reinterpret_cast<const char*>(audio.data()), static_cast<std::streamsize>(audio.size()));
    }
    const auto write_toc = [&](const char* contents) { std::ofstream(toc_path) << contents; };
    write_toc("CD_ROM\nTRACK MODE1\nNO COPY\nDATAFILE \"renamed.bin\" 00:00:01\n"
              "TRACK AUDIO\nSILENCE 00:00:02\nFILE \"renamed.bin\" #2048 0 00:00:02\nSTART 00:00:02\n"
              "TRACK AUDIO\nFILE \"renamed.bin\" #2048 00:00:02 00:00:02\nSTART 00:00:01\n");
    DiscImage disc;
    std::string error;
    CHECK(disc.Load(toc_path, error));
    CHECK(disc.SectorCount() == 7 && disc.Tracks().size() == 3);
    CHECK(disc.Tracks()[1].pregap_lba == 1 && disc.Tracks()[1].index_lba == 3);
    CHECK(disc.Tracks()[2].pregap_lba == 5 && disc.Tracks()[2].index_lba == 6);
    std::array<u8, DiscImage::kSectorSize> sector{};
    CHECK(disc.ReadSector(0, sector) && sector == data);
    std::array<u8, DiscImage::kRawSectorSize> raw{};
    CHECK(disc.ReadRawSector(0, raw) && raw[15] == 1 && raw[16] == 0x5a);
    CHECK(!disc.ReadSector(3, sector));
    std::array<i16, DiscImage::kAudioFramesPerSector * 2> pcm{};
    CHECK(disc.ReadAudioSector(1, pcm) && pcm[0] == 0);
    CHECK(disc.ReadAudioSector(3, pcm) && pcm[0] == 0x1212);
    CHECK(disc.ReadRawSector(5, raw) && raw == audio);
    write_toc("CD_ROM\nTRACK MODE1\nDATAFILE \"Mixed.bin\" 00:00:01\n"
              "TRACK AUDIO\nPREGAP 00:00:02\nFILE \"Mixed.bin\" #2048 0\n");
    CHECK(disc.Load(toc_path, error) && disc.SectorCount() == 7 && disc.Tracks()[1].index_lba == 3);
    // Reject malformed offsets, lengths, unsupported modes and out-of-track START.
    for (const char* invalid : {
        "CD_ROM\nTRACK MODE1\nDATAFILE \"Mixed.bin\" #9999999 1\n",
        "CD_ROM\nTRACK AUDIO\nFILE \"Mixed.bin\" #2048 0 00:60:00\n",
        "CD_ROM\nTRACK MODE2\nDATAFILE \"Mixed.bin\"\n",
        "CD_ROM\nTRACK AUDIO\nFILE \"Mixed.bin\" #2048 0 00:00:01\nSTART 00:00:02\n",
        "CD_ROM\nTRACK MODE1\nDATAFILE \"Mixed.bin\" 1000\n"}) {
        write_toc(invalid);
        CHECK(!disc.Load(toc_path, error) && !error.empty());
        CHECK(disc.SectorCount() == 7); // failure leaves the mounted image intact
    }
    write_toc("CD_DA\nTRACK AUDIO\nSILENCE 00:00:01\nFILE \"Mixed.bin\" #2048 0 00:00:02\nSTART 00:00:01\n");
    CHECK(disc.Load(toc_path, error) && disc.SectorCount() == 2 && disc.Tracks()[0].index_lba == 0);
    CHECK(disc.ReadRawSector(0, raw) && raw == audio);
    CHECK(!disc.Load(toc_path, error, DiscImage::Medium::Dvd));
    write_toc("CD_DA\nTRACK AUDIO\nSILENCE 00:00:03\n");
    CHECK(disc.Load(toc_path, error) && disc.SectorCount() == 3);
    CHECK(disc.ReadAudioSector(2, pcm) && pcm[0] == 0);
    // An existing internal filename wins over the sibling fallback.
    { std::ofstream bin(root / "Other.bin", std::ios::binary);
      data.fill(0x37); bin.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size())); }
    write_toc("CD_ROM\nTRACK MODE1\nDATAFILE \"Other.bin\" 00:00:01\n");
    CHECK(disc.Load(toc_path, error) && disc.ReadSector(0, sector) && sector[0] == 0x37);
    std::cout << "CDRDAO TOC tests passed\n";
}
