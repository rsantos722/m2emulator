#include "m2/machine/machine.h"

#include <array>
#include <bit>
#include <cstdlib>
#include <iostream>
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
    auto& te = machine.Bulldog().GraphicsEngine();
    constexpr u32 list = 0x40001000, fb = 0x40010000, zbuf = 0x40020000, src = 0x40030000;
    auto reset = [&]() {
        te.Reset();
        te.Write32(0x8004, 1);
        te.Write32(0x8018, 0x80008);
        te.Write32(0x8028, fb);
        te.Write32(0x802c, 8);
        te.Write32(0x8024, 1);
        te.Write32(0x8008, 15);
        for (u32 i = 0; i < 64; ++i) {
            bus.Write32(fb + i * 4, 0);
            bus.Write16(zbuf + i * 2, 0);
        }
    };
    auto draw = [&](bool textured, float w, float r, float g, float b, float a, float u = 0,
                    float v = 0, float du = 0, float extent = 8.0F) {
        u32 ptr = list;
        auto word = [&](u32 value) {
            bus.Write32(ptr, value);
            ptr += 4;
        };
        word(0x200d0002U | (textured ? 0x20000U : 0U));
        for (u32 i = 0; i < 3; ++i) {
            for (float f : {i == 1 ? extent : 0.0F, i == 2 ? extent : 0.0F, r, g, b, a, w})
                word(std::bit_cast<u32>(f));
            if (textured) {
                word(std::bit_cast<u32>((u + (i == 1 ? du * 8.0F : 0.0F)) * w));
                word(std::bit_cast<u32>(v * w));
            }
        }
        word(0x10000014);
        word(16);
        te.Write32(8, list);
        te.Write32(0x18, ptr);
        te.Write32(0xc, 0x21);
        te.AdvanceCycles(100000);
    };
    // The SDK's F2_Point packet covers exactly one integer sample.
    reset();
    draw(false, 0.999998F, 1, 0, 0, 1, 0, 0, 0, 1);
    CHECK((bus.Read32(fb) & 0xffffffU) == 0xff0000U);
    CHECK(bus.Read32(fb + 4) == 0 && bus.Read32(fb + 32) == 0);

    // A flat 16-bit clear must stay on the same side of the quantization
    // boundary across a span, even when the vertex weights are inexact.
    reset();
    te.Write32(0x8024, 0);
    draw(false, 0, 0.5F, 0.5F, 0.5F, 1, 0, 0, 0, 12);
    CHECK((bus.Read16(fb + 18) & 0x7fffU) == 0x4210U);

    auto mode_switch = [&](bool first_fan) {
        reset();
        u32 ptr = list;
        auto word = [&](u32 v) {
            bus.Write32(ptr, v);
            ptr += 4;
        };
        auto vertex = [&](float x, float y) {
            for (float f : {x, y, 1.0F, 0.0F, 0.0F, 1.0F})
                word(std::bit_cast<u32>(f));
        };
        word(0x20090002U | (first_fan ? 0x100000U : 0U));
        vertex(0, 0);
        vertex(8, 0);
        vertex(first_fan ? 0.0F : 8.0F, 8);
        word(0x20010000U | (first_fan ? 0U : 0x100000U));
        vertex(first_fan ? 8.0F : 0.0F, 8);
        word(0x10000014);
        word(16);
        te.Write32(8, list);
        te.Write32(0x18, ptr);
        te.Write32(0xc, 0x21);
        te.AdvanceCycles(100000);
    };
    // Continuation replacement mode can change without resetting the three
    // vertex slots. Both transitions must cover the rest of this rectangle.
    mode_switch(false);
    CHECK((bus.Read32(fb + (3U * 8U + 1U) * 4U) & 0xffffffU) == 0xff0000U);
    mode_switch(true);
    CHECK((bus.Read32(fb + (5U * 8U + 6U) * 4U) & 0xffffffU) == 0xff0000U);
    auto pixel = [&]() { return bus.Read32(fb + 36); };
    auto texture = [&]() {
        te.Write32(0x6408, 0x2000);
        te.Write32(0x643c, 0x1605);
        te.Write32(0x640c, 0x4100);
        te.Write32(0x6440, 0x7f000000);
        te.Write32(0x6444, 0xff000000);
        te.Write32(0x6410, 0x8200);
        te.Write32(0x6430, 0x3ff03ff);
    };
    reset();
    texture();
    // CLT wrapping encodes the finest period in UVMASK, not in UVMAX.
    // Two LODs: level 0 is 4x4, level 1 is 2x2. Row 1 starts at byte 8.
    te.Write32(0x6408, 0x2001);
    te.Write32(0x642c, 0x1ff01ff);
    te.Write32(0x6430, 0x30003);
    te.WriteTram(8, 0x7c000000);
    te.WriteTram(16, 0x03e00000);
    draw(true, 1, 1, 1, 1, 1, 0, 1);
    CHECK((pixel() & 0xffffffU) == 0xff0000U);
    draw(true, 1, 1, 1, 1, 1, 4, 5); // both axes wrap
    CHECK((pixel() & 0xffffffU) == 0xff0000U);
    // Clamping includes the last fine texel, not only the first texel in
    // the last coarse cell. A two-level 2x2 coarse image has four fine rows.
    te.Write32(0x642c, 0x10001);
    te.Write32(0x6430, 0x3ff03ff);
    te.WriteTram(28, 0x0000001f); // fine (3,3), blue
    draw(true, 1, 1, 1, 1, 1, 100, 100);
    CHECK((pixel() & 0xffffffU) == 0xffU);
    // Level selection must use the other programmed LOD bases. A 2:1
    // span footprint selects the green 2x2 map rather than the red 4x4 map.
    te.Write32(0x642c, 0x10001);
    te.Write32(0x6418, 32);
    for (u32 at = 0; at < 32; at += 4)
        te.WriteTram(at, 0x7c007c00);
    te.WriteTram(32, 0x03e003e0);
    te.WriteTram(36, 0x03e003e0);
    draw(true, 1, 1, 1, 1, 1, 0, 0, 2);
    CHECK((pixel() & 0xffffffU) == 0xff00U);
    // Inter-map linear filtering blends maps; magnification remains point.
    te.Write32(0x6408, 0x2081);
    draw(true, 1, 1, 1, 1, 1, 0, 0, 1.25F);
    CHECK((pixel() & 0xffffffU) == 0xbf4000U);
    draw(true, 1, 1, 1, 1, 1, 0, 0, 0.25F);
    CHECK((pixel() & 0xffffffU) == 0xff0000U);
    // MINFILTER occupies bits 12:10. It must not be confused with the
    // inter-map filter at bits 9:7, even when only one map is resident.
    te.Write32(0x6408, 0x2800);
    te.Write32(0x642c, 0x10000);
    te.WriteTram(0, 0x7c0003e0);
    draw(true, 1, 1, 1, 1, 1, -1.75F, 0, 2);
    CHECK((pixel() & 0xffffffU) == 0xbf4000U);
    reset();
    texture();
    // TAB LERP = A*(1-C) + B*C, including the endpoint cases.
    te.WriteTram(0, 0x001f001f);
    te.Write32(0x6410, 0x400U | 1U | (3U << 3U));
    draw(true, 1, 1, 0, 0, 0);
    CHECK((pixel() & 0xffffffU) == 0xff0000U);
    draw(true, 1, 1, 0, 0, 1);
    CHECK((pixel() & 0xffffffU) == 0xffU);
    draw(true, 1, 1, 0, 0, 0.25F);
    CHECK((pixel() & 0xffffffU) == 0xbf0040U);
    // Expanded texture SSB chooses TABCONST2/3 independently of PIP constants.
    te.Write32(0x6448, 0x7f00ff00);
    te.Write32(0x644c, 0x7fff0000);
    te.Write32(0x6410, 0x20400U | 5U | (3U << 3U));
    te.WriteTram(0, 0xffffffff);
    draw(true, 1, 1, 1, 1, 1);
    CHECK((pixel() & 0xffffffU) == 0xff0000U);
    te.WriteTram(0, 0x7fff7fff);
    draw(true, 1, 1, 1, 1, 1);
    CHECK((pixel() & 0xffffffU) == 0xff00U);
    // Object and source SSB must survive RGB555/RGB888 destination writes.
    te.WriteTram(0, 0xffffffff);
    te.Write32(0x6410, 0x8200);
    te.Write32(0x8050, 0);
    draw(true, 1, 1, 1, 1, 1);
    CHECK((pixel() >> 31U) == 1);
    te.Write32(0x8024, 0);
    draw(true, 1, 1, 1, 1, 1);
    CHECK(bus.Read16(fb + 18) == 0xffff);
    te.Write32(0x8024, 1);
    te.Write32(0x8050, 2);
    te.Write32(0x8030, 1);
    te.Write32(0x8034, src);
    te.Write32(0x8038, 8);
    te.Write32(0x8008, 0x2f);
    bus.Write32(src + 36, 0xff000000);
    draw(false, 1, 1, 1, 1, 1);
    CHECK((pixel() >> 31U) == 1);
    // AMULT/BMULT constant-controller field is bits 3:2, not bits 4:3.
    te.Write32(0x8008, 0x6f);
    te.Write32(0x8058, 0x24);
    te.Write32(0x805c, 0xff0000);
    te.Write32(0x8060, 0x00ff00);
    te.Write32(0x8070, 0xe0);
    draw(false, 1, 1, 1, 1, 1);
    CHECK((pixel() & 0xffffffU) == 0xff00U);
    te.Write32(0x8064, 0x24);
    te.Write32(0x8068, 0xff0000);
    te.Write32(0x806c, 0xff);
    bus.Write32(src + 36, 0xffffffff);
    te.Write32(0x8070, 0xd0);
    draw(false, 1, 1, 1, 1, 1);
    CHECK((pixel() & 0xffffffU) == 0xffU);
    // Source-alpha clamps feed multiplication; destination alpha has its own mux.
    bus.Write32(src + 36, 0x40000000);
    te.Write32(0x8058, 0x10);
    te.Write32(0x8070, 0xe0);
    te.Write32(0x8074, 2U << 2U);
    draw(false, 1, 1, 1, 1, 1);
    CHECK((pixel() & 0xffffffU) == 0);
    te.Write32(0x8074, 1U << 2U);
    te.Write32(0x8078, 2);
    draw(false, 1, 1, 1, 1, 1);
    CHECK((pixel() & 0x7fffffffU) == 0x7fffffffU);
    te.Write32(0x8078, 9);
    te.Write32(0x807c, 0xff0080);
    bus.Write32(src + 36, 0xc0000000);
    draw(false, 1, 1, 1, 1, 1);
    CHECK(((pixel() >> 24U) & 127U) == 63U);
    // Packed fields are read MSB-first across byte boundaries. A slow
    // bit-by-bit reference over the seeded TRAM supplies expected samples.
    std::array<u8, TriangleEngine::kTramSizeBytes> tram{};
    u32 random = 0x31415926U;
    for (auto& byte : tram) {
        random = random * 1664525U + 1013904223U;
        byte = static_cast<u8>(random >> 24U);
    }
    auto seed_tram = [&]() {
        for (u32 offset = 0; offset < tram.size(); offset += 4U)
            te.WriteTram(offset, (static_cast<u32>(tram[offset]) << 24U) |
                                     (static_cast<u32>(tram[offset + 1U]) << 16U) |
                                     (static_cast<u32>(tram[offset + 2U]) << 8U) |
                                     static_cast<u32>(tram[offset + 3U]));
    };
    auto slow = [&](u32 at, u32 width) {
        u32 value = 0;
        for (u32 i = 0; i < width; ++i, ++at)
            value = (value << 1U) |
                    ((tram[(at / 8U) & (tram.size() - 1U)] >> (7U - at % 8U)) & 1U);
        return value;
    };
    auto tone = [](u32 value, u32 width) {
        return static_cast<u32>((static_cast<float>(value) /
                                 static_cast<float>((1U << width) - 1U)) *
                                    255.0F +
                                0.5F);
    };
    auto opacity = [](u32 value, u32 width) {
        return static_cast<u32>((static_cast<float>(value) /
                                 static_cast<float>((1U << width) - 1U)) *
                                127.0F);
    };
    auto palette = [](u32 index) {
        return 0x7f000000U | (((index * 73U) & 255U) << 16U) |
               (((index * 151U + 2U) & 255U) << 8U) | ((index * 199U + 3U) & 255U);
    };
    auto configure = [&](u32 format, u32 routing, u32 base) {
        te.Write32(0x6408, 0x2000);
        te.Write32(0x643c, format);
        te.Write32(0x640c, routing);
        te.Write32(0x6410, 0x8200);
        te.Write32(0x642c, 7U << 16U);
        te.Write32(0x6430, 0x3ff03ffU);
        te.Write32(0x6414, base);
    };
    // Maximum literal color width spans two or three bytes at every bit
    // alignment while the three packed channels advance the cursor.
    reset();
    seed_tram();
    configure(0x140f, 0x4900, 0);
    for (u32 i = 0; i < 8; ++i) {
        const u32 at = i * 45U, r = slow(at, 15), g = slow(at + 15U, 15),
                  b = slow(at + 30U, 15);
        draw(true, 1, 1, 1, 1, 1, static_cast<float>(i));
        CHECK((pixel() & 0xffffffU) ==
              ((tone(r, 15) << 16U) | (tone(g, 15) << 8U) | tone(b, 15)));
        CHECK(((pixel() >> 24U) & 127U) == 127U && (pixel() >> 31U) == 0);
    }
    // An interleaved SSB bit gives the indexed field every alignment while
    // palette entries make any wrong index visible.
    reset();
    seed_tram();
    for (u32 index = 0; index < 256U; ++index)
        te.Write32(0x6000U + index * 4U, palette(index));
    configure(0x608, 0x4a00, 0);
    for (u32 i = 0; i < 8; ++i) {
        const u32 at = i * 9U, sb = slow(at, 1), index = slow(at + 1U, 8);
        draw(true, 1, 1, 1, 1, 1, static_cast<float>(i));
        CHECK((pixel() & 0x7fffffffU) == palette(index));
        CHECK((pixel() >> 31U) == sb && ((pixel() >> 24U) & 127U) == 127U);
    }
    // Zero-width literal color stays black while packed alpha and SSB survive.
    reset();
    seed_tram();
    configure(0x1e50, 0x4900, 0);
    for (u32 i = 0; i < 8; ++i) {
        const u32 at = i * 6U, sb = slow(at, 1), alpha = slow(at + 1U, 5);
        draw(true, 1, 1, 1, 1, 1, static_cast<float>(i));
        CHECK((pixel() & 0xffffffU) == 0);
        CHECK((pixel() >> 31U) == sb && ((pixel() >> 24U) & 127U) == opacity(alpha, 5));
    }
    // Zero-width alpha must not advance the cursor before the color fields.
    reset();
    seed_tram();
    configure(0x1e05, 0x4900, 0);
    for (u32 i = 0; i < 8; ++i) {
        const u32 at = i * 16U, sb = slow(at, 1), r = slow(at + 1U, 5),
                  g = slow(at + 6U, 5), b = slow(at + 11U, 5);
        draw(true, 1, 1, 1, 1, 1, static_cast<float>(i));
        CHECK((pixel() & 0xffffffU) ==
              ((tone(r, 5) << 16U) | (tone(g, 5) << 8U) | tone(b, 5)));
        CHECK((pixel() >> 31U) == sb && ((pixel() >> 24U) & 127U) == 0);
    }
    // Maximum alpha width, cursor overflow and per-byte TRAM wrapping. The
    // programmed base is multiplied by eight in u32 before the texel offset.
    reset();
    seed_tram();
    configure(0x1eff, 0x4900, 0);
    for (u32 base : {16380U, 0xffffffffU}) {
        te.Write32(0x6414, base);
        const u32 base_bits = base * 8U;
        for (u32 i = 0; i < 8; ++i) {
            const u32 at = base_bits + i * 61U, sb = slow(at, 1),
                      alpha = slow(at + 1U, 15), r = slow(at + 16U, 15),
                      g = slow(at + 31U, 15), b = slow(at + 46U, 15);
            draw(true, 1, 1, 1, 1, 1, static_cast<float>(i));
            CHECK((pixel() & 0xffffffU) ==
                  ((tone(r, 15) << 16U) | (tone(g, 15) << 8U) | tone(b, 15)));
            CHECK((pixel() >> 31U) == sb);
            CHECK(((pixel() >> 24U) & 127U) == opacity(alpha, 15));
        }
    }
    // The byte-aligned SSB/A7/RGB888 fast decoder must also match the
    // independent bit reader, including TRAM wrap and u32 base overflow.
    reset();
    seed_tram();
    configure(0x1e78, 0x4900, 0);
    for (u32 base : {16383U, 0xffffffffU}) {
        te.Write32(0x6414, base);
        for (u32 i = 0; i < 8U; ++i) {
            const u32 at = base * 8U + i * 32U;
            const u32 sb = slow(at, 1), alpha = slow(at + 1U, 7),
                      r = slow(at + 8U, 8), g = slow(at + 16U, 8), b = slow(at + 24U, 8);
            draw(true, 1, 1, 1, 1, 1, static_cast<float>(i));
            CHECK((pixel() & 0xffffffU) == ((r << 16U) | (g << 8U) | b));
            CHECK((pixel() >> 31U) == sb);
            CHECK(((pixel() >> 24U) & 127U) == opacity(alpha, 7));
        }
    }
    reset();
    te.Write32(0x8044, zbuf);
    te.Write32(0x804c, 0x80008);
    te.Write32(0x8040, 3);
    te.Write32(0x8008, 0x60f);
    // Small reciprocal depths that previously collapsed into the same 0.16
    // cell retain distinct values in range 3. A later, closer surface wins.
    draw(false, 0.001F, 1, 0, 0, 1);
    CHECK(bus.Read16(zbuf + 18) == 0xe0c4);
    draw(false, 0.001001F, 0, 1, 0, 1);
    CHECK((pixel() & 0xffffffU) == 0xff00U);
    // Cross-range order is opposite to packed-word order.
    draw(false, 0.02F, 0, 0, 1, 1);
    CHECK((pixel() & 0xffffffU) == 0xffU);
    CHECK(bus.Read16(zbuf + 18) == 0x4a3d);
    draw(false, 0.001F, 1, 0, 0, 1);
    CHECK((pixel() & 0xffffffU) == 0xffU);
    return EXIT_SUCCESS;
}
