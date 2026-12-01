#include <array>
#include <cstdlib>
#include <iostream>

#include "../src/core/src/boards/ymz280b.h"

#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; return EXIT_FAILURE; } } while (0)

int main() {
    using namespace m2;
    Ymz280b chip;
    const auto reg = [&](u8 address, u8 data) {
        chip.SelectRegister(address);
        chip.WriteData(data);
    };
    const auto sample = [&] {
        std::array<i32, 2> pcm{};
        chip.Sample(pcm[0], pcm[1]);
        return pcm;
    };
    const auto start = [&](u8 voice, u8 start_addr, u8 stop, u8 mode, u8 pan,
                           u8 loop_start = 0, u8 loop_end = 0, u8 pitch = 0xff) {
        const u8 base = static_cast<u8>(voice * 4U);
        reg(base + 0x60, start_addr);
        reg(base + 0x61, loop_start);
        reg(base + 0x62, loop_end);
        reg(base + 0x63, stop);
        reg(base, pitch);
        reg(base + 2, 0xff);
        reg(base + 3, pan);
        reg(base + 1, mode);
    };
    const std::array<i32, 2> silence{};
    CHECK(chip.ReadMemory() == 0xff);
    CHECK(chip.LoadRom(std::array<u8, 7>{0x78, 0x80, 0xfe, 0x34, 0x92, 0x20, 0x60}));
    reg(0xff, 0xd0);
    reg(0x86, 1);
    CHECK(chip.ReadMemory() == 0x80 && chip.ReadMemory() == 0xfe);
    reg(0x86, 1);
    reg(0x87, 0);
    reg(0x86, 1);
    CHECK(chip.ReadMemory() == 0x80);
    reg(0x86, 7);
    CHECK(chip.ReadMemory() == 0xff);

    // Signed PCM and little-endian PCM16 on simultaneous hard-panned voices.
    reg(0xfe, 0x80);
    start(0, 1, 3, 0xc0, 1);
    start(7, 3, 5, 0xe0, 15);
    CHECK(sample() == silence);
    CHECK(chip.InterruptPending());
    CHECK(chip.ReadStatus() == 0x80 && !chip.InterruptPending());
    CHECK((sample() == std::array<i32, 2>{-32640, -27998}));
    CHECK(!chip.InterruptPending() && chip.ReadStatus() == 1);
    CHECK((sample() == std::array<i32, 2>{-510, 0}));
    CHECK(sample() == silence && chip.ReadStatus() == 0);

    chip.Reset();
    reg(0xff, 0x80);
    // ADPCM reads the high nibble first, with a growing step after code 7.
    start(0, 0, 1, 0xa1, 8);
    CHECK(sample() == silence);
    CHECK((sample() == std::array<i32, 2>{237, 237}));
    CHECK((sample() == std::array<i32, 2>{199, 199}));
    CHECK(chip.ReadStatus() == 1 && sample() == silence);

    chip.Reset();
    reg(0xff, 0x80);
    start(0, 0, 3, 0xb0, 8, 1, 2);
    const auto first_pass = sample();
    CHECK(first_pass == silence);
    sample();
    sample();
    const auto loop0 = sample();
    const auto loop1 = sample();
    CHECK(loop0 != loop1 && sample() == loop0 && sample() == loop1);
    CHECK(chip.ReadStatus() == 0);
    reg(0x01, 0x30);
    CHECK(sample() == silence && chip.ReadStatus() == 0);

    chip.Reset();
    reg(0xff, 0x80);
    start(0, 5, 7, 0xd0, 8, 5, 7, 127);
    CHECK(sample() == silence);
    CHECK((sample() == std::array<i32, 2>{4080, 4080}));
    CHECK((sample() == std::array<i32, 2>{8160, 8160}));
    CHECK((sample() == std::array<i32, 2>{16320, 16320}));
    CHECK((sample() == std::array<i32, 2>{24480, 24480}));
    reg(0xff, 0);
    CHECK(sample() == silence);
    reg(0xff, 0x80);
    CHECK((sample() == std::array<i32, 2>{16320, 16320}));

    CHECK(chip.InstallRam(2));
    reg(0xff, 0xc0);
    reg(0x86, 0);
    reg(0x87, 0x7f);
    reg(0x87, 0xff);
    reg(0x86, 0);
    CHECK(chip.ReadMemory() == 0x7f && chip.ReadMemory() == 0xff);
    chip.Reset();
    reg(0xff, 0xc0);
    CHECK(chip.ReadMemory() == 0x7f);

    CHECK(chip.LoadRom({}));
    reg(0xff, 0xc0);
    start(0, 0, 1, 0xa0, 8);
    CHECK(sample() == silence && sample() == silence && sample() == silence);
    CHECK(chip.ReadStatus() == 1 && chip.ReadMemory() == 0xff);
    return EXIT_SUCCESS;
}
