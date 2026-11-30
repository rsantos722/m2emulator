#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include "m2/machine/machine.h"
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; return EXIT_FAILURE; } } while (0)
int main() {
    using namespace m2;
    const auto path = std::filesystem::temp_directory_path() / "m2-test-streaming.synthetic";
    struct Cleanup { std::filesystem::path path; ~Cleanup() { std::error_code ec; std::filesystem::remove(path, ec); } } cleanup{path};
    // Sparse fixture exercises offsets beyond 32 bits without allocating an ISO in RAM.
    constexpr u32 last = 0x200003U;
    std::array<u8, DiscImage::kSectorSize> first{}, tail{}, read{};
    first.fill(0x17); tail.fill(0xe9);
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(first.data()), static_cast<std::streamsize>(first.size()));
        out.seekp(static_cast<std::streamoff>(last) * static_cast<std::streamoff>(tail.size()));
        out.write(reinterpret_cast<const char*>(tail.data()), static_cast<std::streamsize>(tail.size()));
        CHECK(out.good());
    }
    auto mounted = std::make_shared<DiscImage>();
    auto& disc = *mounted;
    std::string error;
    CHECK(disc.Load(path, error) && error.empty());
    CHECK(disc.SectorCount() == last + 1U);
    CHECK(disc.ReadSector(last, read) && read == tail);
    CHECK(disc.ReadSector(0, read) && read == first);
    CHECK(!disc.ReadSector(last + 1U, read));
    CHECK(!disc.ReadSector(0, std::span<u8>(read).first(17)));
    CHECK(!disc.Load(path / "missing", error));
    CHECK(disc.ReadSector(last, read) && read == tail); // failed replacement preserves mount
    // LCCD double-buffer DMA reads consecutive sectors after a large seek.
    Machine machine;
    machine.MountDisc(mounted);
    auto& cd = machine.SystemCde();
    cd.Write32(0x28, 0x0b);
    cd.Write32(0x28, 3); // enable detailed drive-state reports
    CHECK(cd.Read32(0x2c) == 0x10b);
    CHECK(cd.Read32(0x2c) == 0x11b);
    CHECK(cd.Read32(0x2c) == 0x102); // paused, in the same status flush
    CHECK(cd.Read32(0x2c) == 0);
    cd.Write32(0x28, 0x180);
    cd.Write32(0x28, 8);
    cd.Write32(0x28, 3); // switch to playing
    CHECK(cd.Read32(0x2c) == 0x108);
    CHECK(cd.Read32(0x2c) == 0);
    cd.Write32(0x28, 0x180);
    cd.AdvanceCycles(512);
    CHECK(cd.Read32(0x2c) == 0x11b);
    CHECK(cd.Read32(0x2c) == 0x103);
    cd.Write32(0x28, 0x180);
    cd.Write32(0x28, 0x0b);
    cd.Write32(0x28, 0); // disable reports
    CHECK(cd.Read32(0x2c) == 0x10b);
    cd.Write32(0x28, 0x180);
    const u32 seek = last - 1U + 150U;
    for (u32 byte : {9U, seek >> 16U, (seek >> 8U) & 255U, seek & 255U}) cd.Write32(0x28, byte);
    for (u32 byte : {6U, 0U, 0U}) cd.Write32(0x28, byte); // cooked data, no header
    cd.Write32(0x308, 0x40001000); cd.Write32(0x30c, 2048);
    cd.Write32(0x318, 0x40002000); cd.Write32(0x31c, 2048);
    cd.Write32(0x300, 0xc0);
    cd.Write32(0x28, 8); cd.Write32(0x28, 3);
    cd.AdvanceCycles(444444);
    CHECK(machine.Bus().Read32(0x40001000) == 0);
    CHECK(cd.Read32(0x308) == 0x40002000);
    cd.AdvanceCycles(444444);
    CHECK(machine.Bus().Read32(0x40002000) == 0xe9e9e9e9U);
    CHECK((cd.Read32(0x300) & 0x80U) == 0);
    // A short disk read fails, then a valid request recovers from failbit/EOF.
    std::filesystem::resize_file(path, first.size());
    CHECK(!disc.ReadSector(last, read));
    CHECK(disc.ReadSector(0, read) && read == first);
    CHECK(disc.Assign(tail));
    CHECK(disc.SectorCount() == 1 && disc.ReadSector(0, read) && read == tail);
    CHECK(!disc.Assign({}) && disc.SectorCount() == 1);
    { std::ofstream out(path, std::ios::binary | std::ios::trunc); out.put('x'); }
    CHECK(!disc.Load(path, error));
    CHECK(disc.ReadSector(0, read) && read == tail);
    { std::ofstream out(path, std::ios::binary | std::ios::trunc); }
    CHECK(!disc.Load(path, error));
    return EXIT_SUCCESS;
}
