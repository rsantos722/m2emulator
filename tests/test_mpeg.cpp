#include "m2/machine/machine.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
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
    CHECK(bus.Read32(0x80000) == 0);
    bus.Write32(0x80000, 0xdeadbeef);
    CHECK(bus.Read32(0x80000) == 0);
    const u8 first[]{0, 0, 1, 1, 0x42, 0x70, 0, 0};
    const u8 second[]{1, 0xb7, 0xaa, 0xbb, 0xcc, 0x99};
    for (u32 i = 0; i < sizeof(first); ++i)
        bus.Write8(0x40003000 + i, first[i]);
    for (u32 i = 0; i < sizeof(second); ++i)
        bus.Write8(0x40004000 + i, second[i]);
    auto setup = [&](u32 format) {
        mpeg.Reset();
        std::fill_n(bus.SdramPointer(0x40010000, 384), 384, u8{128});
        mpeg.Write32(0x24, 2);
        mpeg.Write32(0x30, 0x40010000);
        mpeg.Write32(0x2c, 0x101); // one 16x16 macroblock
        mpeg.Write32(0x34, 0x40010000);
        mpeg.Write32(0x38, format);
        mpeg.Write32(0x44, 0x40020000);
        mpeg.Write32(0x60, 0x80);
        mpeg.Write32(4, 0x1fff);
        mpeg.Write32(8, 0x7f);
        mpeg.Write32(0x18, 0x40003000);
        mpeg.Write32(0x1c, static_cast<u32>(sizeof(first)));
    };
    setup(0x101001); // RGB555, 32-byte row
    mpeg.AdvanceCycles(7);
    CHECK(mpeg.Read32(0x14) == 1 && mpeg.Read32(0xc) == 0);
    mpeg.AdvanceCycles(1);
    CHECK(mpeg.Read32(0x14) == 0 && mpeg.Read32(0xc) == 1);
    CHECK((machine.Bulldog().Read32(0x10050) & 0x04100000U) == 0x00100000U);
    mpeg.Write32(0xc, 1);
    CHECK((machine.Bulldog().Read32(0x10050) & 0x04100000U) == 0);
    mpeg.Write32(0x18, 0x40004000);
    mpeg.Write32(0x1c, static_cast<u32>(sizeof(second)));
    mpeg.AdvanceCycles(5);
    CHECK(mpeg.Read32(0xc) == 0x3a && mpeg.Read32(0x14) == 1);
    CHECK(mpeg.Read32(0x10) == 0x4005);
    mpeg.AdvanceCycles(128);
    CHECK(mpeg.Read32(0x10) == 0x4005 && mpeg.Read32(0x14) == 1);
    CHECK((machine.Bulldog().Read32(0x10050) & 0x04100000U) == 0x04000000U);
    CHECK(bus.Read16(0x40020000) == 0xc210 && bus.Read16(0x400201fe) == 0xc210);
    CHECK(mpeg.Read32(0x5c) == 0x7b700 && mpeg.Read32(0x28) == 0xaa00);
    mpeg.Write32(4, 0x1fff);
    CHECK(mpeg.Read32(0x28) == 0xbb00);
    mpeg.Write32(4, 0x1fff);
    CHECK(mpeg.Read32(0x28) == 0xcc00);
    mpeg.Write32(8, 0);
    CHECK((machine.Bulldog().Read32(0x10050) & 0x04100000U) == 0);
    mpeg.Write32(8, 0x7f);
    CHECK((machine.Bulldog().Read32(0x10050) & 0x04000000U) != 0);
    mpeg.Write32(0xc, 0x3a);
    CHECK(mpeg.Read32(0xc) == 0);
    setup(0x1002); // RGB888, 64-byte row
    // Start with the original descriptor, then chain the suffix automatically.
    mpeg.Write32(0x10, 0x40003000);
    mpeg.Write32(0x14, static_cast<u32>(sizeof(first)));
    mpeg.Write32(0x18, 0x40004000);
    mpeg.Write32(0x1c, static_cast<u32>(sizeof(second)));
    mpeg.AdvanceCycles(13);
    CHECK(bus.Read32(0x40020000) == 0x80828282U);
    CHECK(bus.Read32(0x400203fc) == 0x80828282U);
    // The reconstructed YCbCr reference surface is bounded and deterministic.
    CHECK(bus.Read32(0x40010000) == 0x80808080U);
    CHECK(bus.Read32(0x4001017c) == 0x80808080U);
    // A CBR stream may stuff the end of a slice before the next start code.
    const auto stuffed_slice = [&](bool dangling_escape) {
        std::vector<u8> stream{0, 0, 1, 1};
        u32 bit = 32;
        const auto append = [&](u32 value, u32 count) {
            for (u32 i = count; i > 0; --i, ++bit) {
                if (bit % 8U == 0) stream.push_back(0);
                stream.back() |= static_cast<u8>(((value >> (i - 1U)) & 1U) << (7U - bit % 8U));
            }
        };
        append(0x427, 12); // quantizer, address increment, forward type, two zero vectors
        for (unsigned i = 0; i < 200; ++i) append(15, 11);
        if (dangling_escape) append(8, 11);
        stream.insert(stream.end(), {0, 0, 1, 0xb7, 0xaa, 0xbb, 0xcc});
        return stream;
    };
    for (const bool dangling_escape : {false, true}) {
        setup(0x101001);
        const auto stuffed = stuffed_slice(dangling_escape);
        std::copy(stuffed.begin(), stuffed.end(), bus.SdramPointer(0x40005000, stuffed.size()));
        mpeg.Write32(0x18, 0x40005000);
        mpeg.Write32(0x1c, static_cast<u32>(stuffed.size()));
        mpeg.AdvanceCycles(stuffed.size());
        CHECK(mpeg.Read32(0xc) == (dangling_escape ? 4U : 0x3aU));
    }
    // Full headers are accepted as well as Portfolio's already parsed slices.
    const u8 stream[]{0, 0, 1, 0xb3, 2, 0,    16,   0x13, 0, 0, 1,    0,    0,    8,   0,
                      0, 0, 0, 1,    1, 0x42, 0x70, 0,    0, 1, 0xb7, 0xaa, 0xbb, 0xcc};
    for (u32 n = 0; n < sizeof(stream); ++n)
        bus.Write8(0x40005000 + n, stream[n]);
    setup(0x101001);
    mpeg.Write32(0x18, 0x40005000);
    mpeg.Write32(0x1c, static_cast<u32>(sizeof(stream)));
    mpeg.AdvanceCycles(sizeof(stream));
    CHECK(mpeg.Read32(0x2c) == 0x102 && (mpeg.Read32(0x24) & 7U) == 1);
    CHECK(mpeg.Read32(0xc) == 4U); // malformed intra coefficients are not successful decode
    // Bad destination must fault, not report successful output or write MMIO.
    setup(0x101001);
    mpeg.Write32(0x44, 0x407fffff);
    mpeg.Write32(0x18, 0x40004000);
    mpeg.Write32(0x1c, static_cast<u32>(sizeof(second)));
    // Restore the first buffer as current so the queued second buffer follows it.
    mpeg.Write32(0x10, 0x40003000);
    mpeg.Write32(0x14, static_cast<u32>(sizeof(first)));
    mpeg.AdvanceCycles(13);
    CHECK((mpeg.Read32(0xc) & 4U) != 0);
    CHECK((mpeg.Read32(0xc) & 0x3aU) == 0);
    setup(0x101001);
    mpeg.Write32(0x10, 0x01800000);
    mpeg.Write32(0x14, 8);
    mpeg.AdvanceCycles(1);
    CHECK(mpeg.Read32(0xc) == 4U); // invalid guest source cannot recurse into MMIO
    mpeg.Reset();
    CHECK(mpeg.Read32(0xc) == 0 && mpeg.Read32(4) == 0);
    return EXIT_SUCCESS;
}
