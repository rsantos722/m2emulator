#include "m2/machine/machine.h"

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
    } while (0)
int main() {
    using namespace m2;
    Machine machine;
    auto& bus = machine.Bus();
    auto& mpeg = machine.Bulldog().Mpeg();
    // Original synthetic MPEG-1 slices, no disc data or decoder dependency.
    // The first luma block establishes DC=96, the remaining three retain it.
    // Cb=160/Cr=128 exercises the chroma predictor and color-space conversion.
    auto stream = [](std::string_view ac, bool truncated = false) {
        std::vector<u8> bytes{0, 0, 1, 1};
        std::string bits = "01000011"; // qscale=8, extra=0, MBA increment=1, intra=1
        bits += "11110011111";         // luma DC size 6, difference -32
        bits += ac;
        bits += "10"; // AC and EOB
        for (u32 block = 1; block < 4; ++block)
            bits += "10010";      // DC size 0, EOB
        bits += "11111010000010"; // chroma DC size 6, +32, EOB
        bits += "0010";           // Cr DC size 0, EOB
        if (truncated)
            bits.resize(15);
        while (bits.size() % 8U != 0)
            bits += '0';
        for (std::size_t i = 0; i < bits.size(); i += 8) {
            u8 byte = 0;
            for (std::size_t b = 0; b < 8; ++b)
                byte = static_cast<u8>((static_cast<u32>(byte) << 1U) |
                                       (bits[i + b] == '1' ? 1U : 0U));
            bytes.push_back(byte);
        }
        bytes.insert(bytes.end(), {0, 0, 1, 0xb7, 0, 0, 0});
        return bytes;
    };
    auto decode = [&](const std::vector<u8>& bytes, bool rgb555, u32 crop = 0) {
        mpeg.Reset();
        for (u32 i = 0; i < 64; ++i)
            mpeg.Write32(0x200 + i * 4, 16);
        for (u32 i = 0; i < bytes.size(); ++i)
            bus.Write8(0x40001000 + i, bytes[i]);
        for (u32 i = 0; i < 512; i += 4)
            bus.Write32(0x40030000 + i, 0xdeadbeef);
        mpeg.Write32(0x24, 1);
        mpeg.Write32(0x2c, 0x101);
        mpeg.Write32(0x34, 0x40020000);
        mpeg.Write32(0x38, rgb555 ? 0x101001 : 0x1002);
        mpeg.Write32(0x40, crop);
        mpeg.Write32(0x44, 0x40030000);
        mpeg.Write32(0x60, 0x80);
        mpeg.Write32(4, 0x1fff);
        // Split in the middle of coefficient data to verify DMA continuity.
        mpeg.Write32(0x10, 0x40001000);
        mpeg.Write32(0x14, 7);
        mpeg.Write32(0x18, 0x40001007);
        mpeg.Write32(0x1c, static_cast<u32>(bytes.size()) - 7U);
        mpeg.AdvanceCycles(4096);
    };
    decode(stream(""), false);
    CHECK(mpeg.Read32(0xc) == 0x3a);
    // BT.601: Y=96, Cb=160, Cr=128 -> R=93 G=81 B=158.
    CHECK(bus.Read32(0x40030000) == 0x805d519eU);
    CHECK(bus.Read32(0x400303fc) == 0x805d519eU);
    decode(stream(""), true);
    CHECK(bus.Read16(0x40030000) == 0xad53);
    // A table-B.14 run=0, level=8 coefficient in the first horizontal AC.
    // Expected inverse DCT endpoints: Y=118 and 74 (other blocks stay Y=96).
    decode(stream("0000000111010"), false);
    CHECK(mpeg.Read32(0xc) == 0x3a);
    CHECK(bus.Read32(0x40030000) == 0x80776ab7U);
    CHECK(bus.Read32(0x4003001c) == 0x80443784U);
    CHECK(bus.Read32(0x40030020) == 0x805d519eU);
    // An unaligned 16-bit VLC for run=31, level=-1 must decode exactly
    // like the equivalent escape, including the following block boundary.
    decode(stream("00000000000110111"), false);
    CHECK(mpeg.Read32(0xc) == 0x3a);
    std::vector<u32> reference;
    for (u32 i = 0; i < 256; ++i)
        reference.push_back(bus.Read32(0x40030000 + i * 4));
    decode(stream("00000101111111111111"), false);
    CHECK(mpeg.Read32(0xc) == 0x3a);
    for (u32 i = 0; i < 256; ++i)
        CHECK(bus.Read32(0x40030000 + i * 4) == reference[i]);
    // Escape coefficient: run=0, level=-3. Signed escape decoding and
    // inverse quantization must darken the left and brighten the right.
    decode(stream("00000100000011111101"), false);
    CHECK(mpeg.Read32(0xc) == 0x3a);
    CHECK(((bus.Read32(0x40030000) >> 16U) & 255U) < 93);
    CHECK(((bus.Read32(0x4003001c) >> 16U) & 255U) > 93);
    // MPEG-1 escape extension bytes encode levels beyond signed 8-bit range.
    decode(stream("0000010000000000000010000010"), false); // +130
    CHECK(mpeg.Read32(0xc) == 0x3a);
    decode(stream("0000010000001000000001111101"), false); // -131
    CHECK(mpeg.Read32(0xc) == 0x3a);
    // A run that advances beyond the 64-coefficient block is malformed.
    decode(stream("00000111111100000001"), false);
    CHECK(mpeg.Read32(0xc) == 4 && bus.Read32(0x40030000) == 0xdeadbeefU);
    decode(stream("", true), false);
    CHECK(mpeg.Read32(0xc) == 4);
    CHECK(bus.Read32(0x40030000) == 0xdeadbeefU);
    // A crop outside the coded image must not underflow destination sizes.
    decode(stream(""), false, 0x01010000);
    CHECK(mpeg.Read32(0xc) == 4 && bus.Read32(0x40030000) == 0xdeadbeefU);
    return EXIT_SUCCESS;
}
