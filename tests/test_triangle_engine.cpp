#include "m2/machine/machine.h"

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
    auto& bda = machine.Bulldog();
    auto& te = bda.GraphicsEngine();
    constexpr u32 list = 0x40001000, fb = 0x40010000, zbuf = 0x40020000;
    bda.Write32(0x10040, 0x70000000);
    // One CLT fetch per bus clock (two CPU clocks); no synchronous IWP work.
    bus.Write32(list, 0x10000014U);
    bus.Write32(list + 4, 16U); // PAUSE, complete immediate instruction
    te.Write32(8, list);
    te.Write32(0x18, list + 8);
    te.Write32(0xc, 0x21);
    CHECK(te.Read32(0x1c) == 0x1000 && (te.Read32(0x24) & 0x600U) == 0);
    te.AdvanceCycles(0);
    te.AdvanceCycles(1);
    CHECK(te.Read32(0x1c) == 0x1000 && !bda.HasPendingInterrupt());
    te.AdvanceCycles(1);
    CHECK(te.Read32(0x1c) == 0x1004 && (te.Read32(0x24) & 0x200U) == 0);
    te.AdvanceCycles(1);
    CHECK((te.Read32(0x24) & 0x200U) == 0);
    te.AdvanceCycles(1);
    CHECK(te.Read32(0x1c) == 0x1000 && (te.Read32(0x24) & 0x600U) == 0x600U);
    CHECK(bda.HasPendingInterrupt());
    te.Reset();
    // Texture traffic must drain before a following SYNC/PAUSE completes.
    te.Write32(0x6404, 0x100);
    te.Write32(0x6424, list + 256);
    te.Write32(0x6428, 16);
    bus.Write32(list + 256, 0x12345678);
    bus.Write32(list, 0x10000014U);
    te.Write32(0x10, 0x5a);
    bus.Write32(list + 4, 0x39U); // TLOD | INT | PAUSE | SYNC
    te.Write32(8, list);
    te.Write32(0x18, list + 8);
    te.Write32(0xc, 0x21);
    te.AdvanceCycles(27); // 4 fetch + 16 setup + 8 transfer CPU clocks
    CHECK((te.Read32(0x24) & 0x600U) == 0 && !bda.HasPendingInterrupt());
    te.Write32(0x10, 0xa5); // Must not replace the in-flight INT vector.
    te.AdvanceCycles(1);
    CHECK((te.Read32(0x24) & 0x600U) == 0x600U && bda.HasPendingInterrupt());
    CHECK((te.Read32(0x24) & 0x1ffU) == 0x15a);
    CHECK(te.ReadTram(0) == 0x12345678);
    te.Reset();
    // Nine words + three vertex setups + one triangle + 36 covered pixels:
    // 18 + 48 + 64 + 72 = 202 CPU clocks, including the final PAUSE.
    te.Write32(0x8004, 1); te.Write32(0x8018, 0x00080008);
    te.Write32(0x8008, 15); te.Write32(0x8024, 1);
    te.Write32(0x8028, fb); te.Write32(0x802c, 8);
    bus.Write32(list, 0x20080002U);
    constexpr float coordinates[]{0, 0, 8, 0, 0, 8};
    for (u32 i = 0; i < 6; ++i) bus.Write32(list + 4U + i * 4U, std::bit_cast<u32>(coordinates[i]));
    bus.Write32(list + 28, 0x10000014U); bus.Write32(list + 32, 16);
    te.Write32(8, list); te.Write32(0x18, list + 36); te.Write32(0xc, 0x21);
    te.AdvanceCycles(201);
    CHECK((te.Read32(0x24) & 0x200U) == 0 && !bda.HasPendingInterrupt());
    te.AdvanceCycles(1);
    CHECK((te.Read32(0x24) & 0x200U) != 0 && bda.HasPendingInterrupt());
    te.Reset();
    for (u32 i = 0; i < 64; ++i) bus.Write32(fb + i * 4U, 0);
    u32 ptr = list;
    auto word = [&](u32 v) {
        bus.Write32(ptr, v);
        ptr += 4;
    };
    auto reg = [&](u32 r, u32 v) {
        word(0x10000000U | r);
        word(v);
    };
    auto run = [&]() {
        te.Write32(8, list);
        te.Write32(0x18, ptr);
        te.Write32(0xc, 0x21);
        te.AdvanceCycles(100000);
    };
    reg(0x6440, 0x1234);
    reg(0x7440, 0x8000);
    reg(0x7c40, 0x30);
    reg(0x10, 0x5a);
    reg(0x14, 8);
    reg(0x14, 16);
    bda.Write32(0x10040, 0x70000000);
    run();
    CHECK(te.Read32(0x6440) == 0x9204);
    CHECK((te.Read32(0x24) & 0x75a) == 0x75a);
    CHECK(bda.HasPendingInterrupt());
    CHECK(te.InstructionReadPointer() == ptr - 8);
    te.Write32(0x1824, 0xffffffff);
    CHECK(!bda.HasPendingInterrupt());
    // Kernel SetTEReadPointer replaces the next command, including while paused.
    ptr = list + 128;
    reg(0x6440, 0xabcdef);
    reg(0x14, 16);
    te.Write32(0x1c, list + 128);
    CHECK(te.Read32(0x1c) == 0x1080);
    te.Write32(0x18, ptr);
    te.AdvanceCycles(100000);
    te.Write32(0xc, 0x11);
    te.AdvanceCycles(100000);
    CHECK(te.Read32(0x6440) == 0xabcdef);
    CHECK((te.Read32(0x24) & 0x2000U) == 0);
    // Low-latency producers may publish a prefix of a multiword packet.
    te.Reset();
    bus.Write32(list, 0x10010010U); // DCNTLDATA and DCNTL in one packet
    bus.Write32(list + 4, 0x5a);
    bus.Write32(list + 8, 8); // interrupt command, not yet published
    te.Write32(8, list);
    te.Write32(0x18, list + 8);
    te.Write32(0xc, 0x21);
    te.AdvanceCycles(100000);
    CHECK(te.Read32(0x1c) == 0x1008 && (te.Read32(0x24) & 0x300U) == 0);
    te.AdvanceCycles(64);
    CHECK(te.Read32(0x1c) == 0x1008);
    te.Write32(0x18, list + 12);
    te.AdvanceCycles(100000);
    CHECK(te.Read32(0x1c) == 0x100c && (te.Read32(0x24) & 0x1ffU) == 0x15a);
    // Explicit stop-at-list-end completes its immediate command and waits for
    // a continue, unlike ordinary producer backpressure.
    te.Reset();
    ptr = list;
    reg(0x6440, 0x11);
    reg(0x6440, 0x22);
    te.Write32(8, list);
    te.Write32(0x18, list + 8);
    te.Write32(0xc, 0x25);
    te.AdvanceCycles(100000);
    CHECK(te.Read32(0x6440) == 0x11 && (te.Read32(0x24) & 0x200U) != 0);
    te.Write32(0x18, ptr);
    te.AdvanceCycles(100000);
    te.AdvanceCycles(64);
    CHECK(te.Read32(0x6440) == 0x11);
    te.Write32(0xc, 0x11);
    te.AdvanceCycles(100000);
    CHECK(te.Read32(0x6440) == 0x22);
    // Absolute and relative jumps skip deliberately invalid opcodes.
    te.Reset();
    ptr = list;
    reg(0x10, list + 20);
    reg(0x14, 2);
    word(0xffffffff);
    reg(0x10, 12);
    reg(0x14, 4);
    word(0xffffffff);
    reg(0x6440, 0x55);
    reg(0x14, 16);
    run();
    CHECK(te.Read32(0x6440) == 0x55);
    CHECK((te.Read32(0x24) & 0x2000) == 0);
    // Raw texture DMA, PIP DMA and the shared TRAM aperture.
    te.Reset();
    bus.Write32(0x40008000, 0x01020304);
    te.Write32(0x6404, 0x100);
    te.Write32(0x6414, 16382);
    te.Write32(0x6424, 0x40008000);
    te.Write32(0x6428, 4);
    te.Write32(0x14, 1);
    CHECK(te.ReadTram(16382) == 0x01020304);
    CHECK(bda.Read32(0xc0000) == 0x03040000);
    te.Write32(0x6404, 0x200);
    te.Write32(0x6414, 0x46004);
    te.Write32(0x6428, 4);
    te.Write32(0x14, 1);
    CHECK(te.Read32(0x6004) == 0x01020304);
    auto setup = [&]() {
        te.Write32(0x8004, 1);
        te.Write32(0x8018, 0x00080008);
        te.Write32(0x8028, fb);
        te.Write32(0x802c, 8);
        te.Write32(0x8024, 1);
        te.Write32(0x8008, 15);
    };
    auto triangle = [&](bool texture, float w, float red, float green, float blue) {
        word(0x200d0002U | (texture ? 0x20000U : 0U));
        for (u32 i = 0; i < 3; ++i) {
            for (float f : {i == 1 ? 8.0F : 0.0F, i == 2 ? 8.0F : 0.0F, red, green, blue, 1.0F, w})
                word(std::bit_cast<u32>(f));
            if (texture) {
                word(0);
                word(0);
            }
        }
    };
    // Publication inside a shaded vertex preserves its fetched words and does
    // not draw or complete the IO until the remaining data and pause arrive.
    te.Reset();
    setup();
    ptr = list;
    triangle(false, 0.25F, 1, 0, 0);
    reg(0x14, 16);
    te.Write32(8, list);
    te.Write32(0x18, list + 12);
    te.AdvanceCycles(100000);
    te.Write32(0xc, 0x21);
    te.AdvanceCycles(100000);
    CHECK(te.Read32(0x1c) == 0x100c && (te.Read32(0x24) & 0x200U) == 0);
    CHECK(bus.Read32(fb + 36) == 0);
    te.Write32(0x18, list + 72); // midway through the third vertex
    te.AdvanceCycles(100000);
    CHECK(te.Read32(0x1c) == 0x1048 && (te.Read32(0x24) & 0x200U) == 0);
    CHECK(bus.Read32(fb + 36) == 0);
    te.Write32(0x18, ptr);
    te.AdvanceCycles(100000);
    CHECK((bus.Read32(fb + 36) & 0xffffffU) == 0xff0000U);
    CHECK((te.Read32(0x24) & 0x200U) != 0);
    te.Reset();
    setup();
    ptr = list;
    triangle(false, 0.25F, 1, 0, 0);
    reg(0x14, 16);
    run();
    CHECK((bus.Read32(fb + 36) & 0xffffffU) == 0xff0000);
    CHECK(bus.Read32(fb + 7U * 8U * 4U + 28) == 0);
    // Clip outside a [2,4) window, then verify depth independently.
    te.Write32(0x801c, 0x00020004);
    te.Write32(0x8020, 0x00020004);
    te.Write32(0x8008, 0x8f);
    ptr = list;
    triangle(false, 0.5F, 0, 1, 0);
    reg(0x14, 16);
    run();
    CHECK((bus.Read32(fb + 36) & 0xffffffU) == 0xff0000);
    CHECK((bus.Read32(fb + 72) & 0xffffffU) == 0x00ff00);
    te.Write32(0x8044, zbuf);
    te.Write32(0x804c, 0x00080008);
    te.Write32(0x8040, 3);
    te.Write32(0x8008, 0x60f);
    for (u32 i = 0; i < 64; ++i)
        bus.Write16(zbuf + i * 2, 0);
    ptr = list;
    triangle(false, 0.75F, 0, 0, 1);
    triangle(false, 0.25F, 1, 0, 0);
    reg(0x14, 16);
    run();
    CHECK((bus.Read32(fb + 36) & 0xffffffU) == 0xff);
    CHECK(bus.Read16(zbuf + 18) == 12288);
    // Indexed 8-bit texture -> PIP -> TAB -> destination.
    te.Write32(0x8008, 15);
    te.Write32(0x6408, 0x2000);
    te.Write32(0x643c, 0x408);
    te.Write32(0x640c, 0x1200);
    te.Write32(0x642c, 0);
    te.Write32(0x6430, 0x03ff03ff);
    te.Write32(0x6414, 0);
    te.WriteTram(0, 0x01010101);
    te.Write32(0x6004, 0x7f12ab34);
    te.Write32(0x6410, 0x8200);
    ptr = list;
    triangle(true, 1, 1, 1, 1);
    reg(0x14, 16);
    run();
    CHECK((bus.Read32(fb + 36) & 0xffffffU) == 0x12ab34);
    te.Write32(0x8024, 0);
    ptr = list;
    triangle(false, 1, 1, 0, 0);
    reg(0x14, 16);
    run();
    CHECK(bus.Read16(fb + 18) == 0x7c00);
    // Nonuniform Gouraud colors interpolate in screen space.
    te.Write32(0x8024, 1);
    te.Write32(0x6410, 0);
    ptr = list;
    triangle(false, 1, 1, 0, 0);
    bus.Write32(list + 4 + 7 * 4 + 2 * 4, std::bit_cast<u32>(0.0F));
    bus.Write32(list + 4 + 7 * 4 + 3 * 4, std::bit_cast<u32>(1.0F));
    bus.Write32(list + 4 + 14 * 4 + 2 * 4, std::bit_cast<u32>(0.0F));
    bus.Write32(list + 4 + 14 * 4 + 4 * 4, std::bit_cast<u32>(1.0F));
    reg(0x14, 16);
    run();
    CHECK((bus.Read32(fb + 36) & 0xffffffU) == 0xbf2020);
    // Continued vertex packets retain the fan center and previous edge.
    ptr = list;
    word(0x20190001);
    auto vertex = [&](float x, float y) {
        for (float f : {x, y, 1.0F, 0.0F, 1.0F, 1.0F})
            word(std::bit_cast<u32>(f));
    };
    vertex(0, 0);
    vertex(8, 0);
    word(0x20110000);
    vertex(0, 8);
    reg(0x14, 16);
    run();
    CHECK((bus.Read32(fb + 36) & 0xffffffU) == 0xff00ff);
    // Pause leaves IRP at its header; continue resumes immediately after it.
    ptr = list;
    reg(0x14, 16);
    reg(0x6440, 0xabcdef);
    reg(0x14, 16);
    run();
    CHECK(te.InstructionReadPointer() == list);
    te.Write32(0xc, 0x11);
    te.AdvanceCycles(100000);
    CHECK(te.Read32(0x6440) == 0xabcdef);
    // Source-copy DMA honors the SDK first-silicon +16 MiB alias and signed Y offset.
    te.Write32(0x8008, 0x6f);
    te.Write32(0x8030, 1);
    te.Write32(0x8034, 0x41030000);
    te.Write32(0x8038, 8);
    te.Write32(0x803c, 0x00000fff);
    te.Write32(0x8064, 0x20);
    te.Write32(0x8068, 0x00ffffff);
    te.Write32(0x8070, 0xd0);
    bus.Write32(0x40030000 + 4, 0x7f123456);
    ptr = list;
    triangle(false, 1, 0, 0, 0);
    reg(0x14, 16);
    run();
    CHECK((bus.Read32(fb + 36) & 0xffffffU) == 0x123456);
    // Mercury may spin on a jump slot until the CPU patches its target.
    ptr = list;
    reg(0x10, list);
    reg(0x14, 2);
    reg(0x6440, 0x9876);
    reg(0x14, 16);
    run();
    CHECK((te.Read32(0x24) & 0x2000U) == 0);
    bus.Write32(list + 4, list + 16);
    te.AdvanceCycles(64);
    CHECK(te.Read32(0x6440) == 0x9876);
    // DCI combines repeated samples, literal strings and transparent constant runs.
    te.Write32(0x643c, 0x404);
    te.Write32(0x6440, 0);
    te.Write32(0x6434, 0x01000404);
    te.Write32(0x6444, 0);
    te.Write32(0x6404, 0x400);
    te.Write32(0x6414, 0);
    te.Write32(0x6424, 0x40008000);
    te.Write32(0x6428, 8);
    // Repeat A twice, string B/C/D, then transparent constant 0 three times.
    bus.Write32(0x40008000, 0x01a22bcd);
    bus.Write32(0x40008004, 0x42000000);
    te.Write32(0x14, 1);
    CHECK(te.ReadTram(0) == 0xaabcd000);
    // Indexed DCI expansion adds the source type's constant before masking
    // to the expanded index width; it does not scale the source index.
    te.Write32(0x6434, 0x402);
    te.Write32(0x6440, 8);
    te.Write32(0x6428, 1);
    bus.Write32(0x40008000, 0x00400000);
    te.Write32(0x14, 1);
    CHECK((te.ReadTram(0) >> 28U) == 9);
    // Constant alpha narrowing takes the top four of the seven source bits.
    te.Write32(0x643c, 0xe44);
    te.Write32(0x6434, 0x100);
    te.Write32(0x6440, 0x90000005);
    bus.Write32(0x40008000, 0);
    te.Write32(0x14, 1);
    CHECK((te.ReadTram(0) >> 23U) == 0x125);
    // Invalid guest pointers produce a TE fault without accessing host memory.
    te.Write32(8, 0xffffffff);
    te.Write32(0xc, 0x21);
    te.AdvanceCycles(100000);
    CHECK((te.Read32(0x24) & 0x2000) != 0);
    return EXIT_SUCCESS;
}
