#include "m2/machine/machine.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::cerr << __LINE__ << ": " #x "\n";                                                 \
            return EXIT_FAILURE;                                                                   \
        }                                                                                          \
    } while (false)
int main() {
    using namespace m2;
    Machine machine;
    auto& bus = machine.Bus();
    auto& mpg = machine.Bulldog().Mpeg();
    constexpr u32 width = 48, height = 16, length = width * height * 3 / 2;
    const auto decode = [&](u32 type, std::string_view macroblocks, u32 extra = 0,
                            u32 formatter = 0) {
        mpg.Reset();
        auto* fwd = bus.SdramPointer(0x40010000, length);
        auto* back = bus.SdramPointer(0x40020000, length);
        for (u32 i = 0; i < length; ++i) {
            fwd[i] = static_cast<u8>(i < width * height ? (i % width) * 4 + i / width : 128);
            back[i] = static_cast<u8>(i < width * height ? 200 : 128);
        }
        std::vector<u8> bytes;
        const auto slice = [&](std::string_view payload) {
            bytes.insert(bytes.end(), {0, 0, 1, 1});
            std::string bits = "010000"; // qscale 8, no extra information
            bits += payload;
            while (bits.size() % 8)
                bits += '0';
            for (std::size_t i = 0; i < bits.size(); i += 8) {
                u8 byte = 0;
                for (std::size_t j = 0; j < 8; ++j)
                    byte = static_cast<u8>((static_cast<u32>(byte) << 1U) |
                                           (bits[i + j] == '1' ? 1U : 0U));
                bytes.push_back(byte);
            }
        };
        std::size_t start = 0;
        for (;;) {
            const auto end = macroblocks.find('|', start);
            slice(macroblocks.substr(start, end == std::string_view::npos ? end : end - start));
            if (end == std::string_view::npos)
                break;
            start = end + 1;
        }
        bytes.insert(bytes.end(), {0, 0, 1, 0xb7, 0, 0, 0});
        std::copy(bytes.begin(), bytes.end(), bus.SdramPointer(0x40001000, bytes.size()));
        for (u32 i = 0; i < 64; ++i) {
            mpg.Write32(0x200 + i * 4, 16);
            mpg.Write32(0x300 + i * 4, 16);
        }
        mpg.Write32(0x24, type | extra);
        mpg.Write32(0x2c, 0x103);
        mpg.Write32(0x30, 0x40010000);
        mpg.Write32(0x54, 0x40020000);
        mpg.Write32(0x34, 0x40030000);
        mpg.Write32(0x3c, formatter);
        mpg.Write32(0x38, 6); // YCbCr, 192-byte stride
        mpg.Write32(0x40, 0x200);
        mpg.Write32(0x44, 0x40040000);
        mpg.Write32(4, 15);
        mpg.Write32(0x10, 0x40001000);
        mpg.Write32(0x14, static_cast<u32>(bytes.size()));
        mpg.AdvanceCycles(4096);
        return mpg.Read32(0xc) == 0x3a;
    };
    // Multiple slices can begin partway through a row. Their first MBA
    // increment names a column; it does not imply skipped I macroblocks.
    const std::string intra_block = "10010"
                                    "10010"
                                    "10010"
                                    "10010"
                                    "0010"
                                    "0010";
    CHECK(decode(1, "11" + intra_block + "|0111" + intra_block + "|0101" + intra_block));
    CHECK(bus.Read8(0x40030000) == 128 && bus.Read8(0x4003002f) == 128);
    // P forward-only, (+half pixel,0); skip resets vector, final vector zero.
    CHECK(decode(2, "1"
                    "001"
                    "010"
                    "1"
                    "011"
                    "001"
                    "1"
                    "1"));
    CHECK(bus.Read8(0x40030000) == 2);
    CHECK(bus.Read8(0x40030010) == 64);
    CHECK(bus.Read8(0x40030020) == 128);
    // Vertical and diagonal half-pel bilinear rounding.
    CHECK(decode(2, "10011010"
                    "01100111"));
    CHECK(bus.Read8(0x40030000) == 1);
    CHECK(decode(2, "1001010010"
                    "01100111"));
    CHECK(bus.Read8(0x40030000) == 3);
    // Full-pel scales the same predictor by two.
    CHECK(decode(2,
                 "10010101"
                 "01100111",
                 0x100000));
    CHECK(bus.Read8(0x40030000) == 4);
    // Negative half-pel at the left border clamps, then interpolates in range.
    CHECK(decode(2, "10010111"
                    "01100111"));
    CHECK(bus.Read8(0x40030000) == 0 && bus.Read8(0x40030001) == 2);
    // B bidirectional interpolation and inherited skipped-B prediction.
    CHECK(decode(3, "1101111"
                    "011101111"));
    CHECK(bus.Read8(0x40030000) == 100);
    CHECK(bus.Read8(0x40030010) == 132);
    // Backward-only B macroblocks use the future reference.
    CHECK(decode(3, "101011"
                    "01101011"));
    CHECK(bus.Read8(0x40030000) == 200 && bus.Read8(0x4003002f) == 200);
    // Reference output and formatter input differ during I/P display reordering.
    CHECK(decode(2,
                 "100111"
                 "01100111",
                 0, 0x40020000));
    CHECK(bus.Read8(0x40030000) == 0);
    CHECK(bus.Read32(0x40040000) == 0x00c88080);
    // P coded residual: CBP=32 (1010), first coefficient +1 (10), EOB (10).
    CHECK(decode(2, "10110101010"
                    "01100111"));
    CHECK(bus.Read8(0x40030000) > 0);
    // Motion residual bits for f_code=2: code +1, residual 1 -> +2 half pels.
    CHECK(decode(2,
                 "100101011"
                 "01100111",
                 0x10000));
    CHECK(bus.Read8(0x40030000) == 4);
    // All 64 non-intra coefficients may be present before EOB.
    std::string dense = "101101010";
    for (unsigned i = 1; i < 64; ++i)
        dense += "110";
    dense += "10"
             "01100111";
    CHECK(decode(2, dense));
    // Portfolio resets/rearms the parser between pictures, without resetting
    // guest reference memory. Complete a second picture through that sequence.
    const auto* reference = bus.SdramPointer(0x40030000, length);
    const std::vector<u8> previous(reference, reference + length);
    const u8 next_picture[]{0, 0, 1, 1, 0x42, 0x79, 0xe7, 0, 0, 1, 0xb7, 0, 0, 0};
    std::copy(std::begin(next_picture), std::end(next_picture),
              bus.SdramPointer(0x40001000, sizeof(next_picture)));
    mpg.Write32(4, 0);
    mpg.Write32(0xc, 0x7f);
    mpg.Write32(0x24, 2);
    mpg.Write32(0x30, 0x40030000);
    mpg.Write32(0x34, 0x40050000);
    mpg.Write32(4, 15);
    mpg.Write32(0x18, 0x40001000);
    mpg.Write32(0x1c, sizeof(next_picture));
    mpg.AdvanceCycles(4096);
    CHECK(mpg.Read32(0xc) == 0x3a);
    CHECK(std::equal(previous.begin(), previous.end(), bus.SdramPointer(0x40050000, length)));
    CHECK(!decode(3, "1")); // truncated VLC never produces successful output
    return EXIT_SUCCESS;
}
