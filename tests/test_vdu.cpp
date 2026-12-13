#include <cstdlib>
#include <iostream>
#include "m2/machine/machine.h"
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; return EXIT_FAILURE; } } while (0)
int main() {
    using namespace m2;
    Machine machine;
    auto& bus = machine.Bus();
    auto& vdu = machine.Bulldog().VideoUnit();
    constexpr u32 list = 0x40001000, pixels = 0x40002000;
    auto header = [&](u32 address, u32 dma, u32 lower, u32 upper, u32 next) {
        bus.Write32(address, dma); bus.Write32(address + 4, lower);
        bus.Write32(address + 8, upper); bus.Write32(address + 12, next);
    };
    // Fifteen blank porch lines, then a two-line RGB555 region, then blank
    // through field end. FV0 supplies odd output lines; FV1 supplies even.
    header(list, (4U << 9U) | 15U, 0, 0, list + 16);
    header(list + 16, 0x01218002U | (8U << 9U), pixels, pixels, list + 48);
    bus.Write32(list + 32, 0x80000000); bus.Write32(list + 36, 0x90000000);
    bus.Write32(list + 40, 0xA0000000U | (112U << 18U) | (2U << 6U) | 0x20026U);
    bus.Write32(list + 44, 0xC0001000);
    header(list + 48, 4U << 9U, 0, 0, list + 48);
    bus.Write16(pixels, 0x7c00); bus.Write16(pixels + 2, 0x03e0);
    bus.Write16(pixels + 32, 0x001f);
    vdu.Write32(0x10, list); vdu.Write32(0x14, list); vdu.Write32(0x34, 0);
    vdu.RenderFrame();
    auto fb = vdu.Framebuffer();
    CHECK(fb.width == 640 && fb.height == 480);
    CHECK(fb.rgba8888[0] == 0xffff0000 && fb.rgba8888[1] == 0xff00ff00);
    CHECK(fb.rgba8888[640] == 0xffff0000 && fb.rgba8888[1280] == 0xff0000ff);
    CHECK(fb.rgba8888[2560] == 0xff000000);
    // Clip a doubled pair on either edge. The last visible half still
    // interpolates against the next source pixel outside the viewport.
    bus.Write32(list + 32, 0x80020000);
    bus.Write32(list + 40, 0xa0000000U | (111U << 18U) | (2U << 6U) | 0x20036U);
    vdu.RenderFrame(); fb = vdu.Framebuffer();
    CHECK(fb.rgba8888[0] == 0xff7f7f00 && fb.rgba8888[1] == 0xff00ff00);
    CHECK(fb.rgba8888[2] == 0xff00ff00 && fb.rgba8888[3] == 0xff000000);
    bus.Write32(list + 40, 0xa0000000U | (750U << 18U) | (2U << 6U) | 0x20036U);
    vdu.RenderFrame(); fb = vdu.Framebuffer();
    CHECK(fb.rgba8888[638] == 0xffff0000 && fb.rgba8888[639] == 0xff7f7f00);
    CHECK(fb.rgba8888[640] == 0xff000000);
    // A full-row lookup fails here, but the first RGB555 pixel is valid.
    const u32 tail = 0x40000000U + static_cast<u32>(bus.Sdram().size()) - 2U;
    bus.Write16(tail, 0xffff);
    bus.Write32(list + 20, tail);
    bus.Write32(list + 32, 0x80000000);
    bus.Write32(list + 40, 0xa0000000U | (112U << 18U) | (2U << 6U) | 0x20026U);
    vdu.RenderFrame(); fb = vdu.Framebuffer();
    CHECK(fb.rgba8888[0] == 0xffffffff && fb.rgba8888[1] == 0xff000000);
    bus.Write32(list + 20, pixels);
    // Change the even field's pointer and use RGB888 plus horizontal doubling.
    header(list + 64, 0x01218001U | (8U << 9U), pixels + 64, pixels + 64, list + 48);
    bus.Write32(list + 80, 0x80000000); bus.Write32(list + 84, 0x90000000);
    bus.Write32(list + 88, 0xA0000000U | (113U << 18U) | (1U << 6U) | 0x20036U);
    bus.Write32(list + 92, 0xC0801000); bus.Write32(pixels + 64, 0x00123456);
    header(list + 112, (4U << 9U) | 15U, 0, 0, list + 64);
    vdu.Write32(0x14, list + 112); vdu.RenderFrame(); fb = vdu.Framebuffer();
    CHECK(fb.rgba8888[0] == 0xff000000 && fb.rgba8888[1] == 0xff123456 && fb.rgba8888[2] == 0xff123456);
    CHECK(fb.rgba8888[640] == 0xffff0000);
    // VDOUBLE interpolation uses UpperPtr; NOBUCKET retains that line.
    bus.Write32(list + 64, 0x01238002U | (8U << 9U));
    bus.Write32(list + 68, pixels + 64); bus.Write32(list + 72, pixels + 128);
    bus.Write32(pixels + 64, 0x00ff0000); bus.Write32(pixels + 96, 0x0000ff00);
    bus.Write32(pixels + 128, 0x000000ff);
    bus.Write32(list + 80, 0x80008000); bus.Write32(list + 84, 0x90008000);
    bus.Write32(list + 88, 0xA0000000U | (112U << 18U) | (1U << 6U) | 0x2002eU);
    vdu.RenderFrame(); fb = vdu.Framebuffer();
    CHECK(fb.rgba8888[0] == 0xff7f007f && fb.rgba8888[1280] == 0xff007f7f);
    // The two control words apply to DSB 0 and 1 within each field.
    // Chain a new view with its own control words, pixel format and position.
    bus.Write32(list + 64, 0x01238001U | (8U << 9U));
    bus.Write32(list + 76, list + 144);
    bus.Write32(list + 80, 0x80000000);
    bus.Write32(list + 84, 0x90028000); // H and V average only for DSB=1
    bus.Write32(list + 88, 0xa0000000U | (112U << 18U) | (2U << 6U) | 0x2003eU);
    bus.Write32(pixels + 64, 0x80ff0000);
    bus.Write32(pixels + 68, 0x0000ff00);
    bus.Write32(pixels + 132, 0x00ffffff);
    header(list + 144, 0x01218001U | (8U << 9U), pixels, pixels, list + 48);
    bus.Write32(list + 160, 0x80000000);
    bus.Write32(list + 164, 0x90000000);
    bus.Write32(list + 168, 0xa0000000U | (115U << 18U) | (1U << 6U) | 0x20026U);
    bus.Write32(list + 172, 0xc0001000);
    vdu.RenderFrame(); fb = vdu.Framebuffer();
    CHECK(fb.rgba8888[0] == 0xff7f007f && fb.rgba8888[1] == 0xff3f7f3f);
    CHECK(fb.rgba8888[2] == 0xff00ff00 && fb.rgba8888[3] == 0xff00ff00);
    CHECK(fb.rgba8888[1280] == 0xff000000 && fb.rgba8888[1283] == 0xffff0000);
    // Portfolio's projector uses 15 blank lines in NTSC and PAL. A 576x216
    // bitmap doubled across fields at (32,24) must occupy exactly 576x432.
    constexpr u32 centered = 0x40010000;
    for (u32 i = 0; i < 576U * 216U; ++i) bus.Write16(centered + i * 2U, 0x7c00);
    header(list, (4U << 9U) | 27U, 0, 0, list + 16);
    header(list + 16, (36U << 24U) | 0x218000U | (8U << 9U) | 216U,
           centered, centered, list + 48);
    bus.Write32(list + 32, 0x80000000); bus.Write32(list + 36, 0x90000000);
    bus.Write32(list + 40, 0xa0000000U | (144U << 18U) | (576U << 6U) | 0x20026U);
    bus.Write32(list + 44, 0xc0001000U);
    vdu.Write32(0x10, list); vdu.Write32(0x14, list); vdu.RenderFrame(); fb = vdu.Framebuffer();
    for (u32 y = 0; y < 480U; ++y)
        for (u32 x = 0; x < 640U; ++x)
            CHECK(fb.rgba8888[y * 640U + x] ==
                  (x >= 32U && x < 608U && y >= 24U && y < 456U ? 0xffff0000U : 0xff000000U));
    vdu.Reset(true);
    vdu.Write32(0x10, list); vdu.Write32(0x14, list); vdu.Write32(0x34, 0);
    vdu.RenderFrame(); fb = vdu.Framebuffer();
    CHECK(fb.height == 576);
    CHECK(fb.rgba8888[23U * 640U + 32U] == 0xff000000U);
    CHECK(fb.rgba8888[24U * 640U + 32U] == 0xffff0000U);
    CHECK(fb.rgba8888[455U * 640U + 607U] == 0xffff0000U);
    CHECK(fb.rgba8888[456U * 640U + 607U] == 0xff000000U);
    vdu.Reset(false); vdu.Write32(0x34, 0);
    // Null and malformed lists must blank and terminate without host reads.
    vdu.Write32(0x10, list + 48); vdu.Write32(0x14, 0xffffffff); vdu.RenderFrame(); fb = vdu.Framebuffer();
    for (u32 i = 0; i < 640U * 480U; ++i) CHECK(fb.rgba8888[i] == 0xff000000);
    vdu.Write32(4, (1U << 20U) | (2U << 4U));
    vdu.AdvanceCycles(4237); CHECK((machine.Bulldog().Read32(0x10050) & 0x01800000) == 0x01000000);
    vdu.AdvanceCycles(4237); CHECK((machine.Bulldog().Read32(0x10050) & 0x01800000) == 0x01800000);
    machine.Bulldog().Write32(0x10450, 0x01800000);
    vdu.Write32(0x404, 0x80008000);
    CHECK((vdu.Read32(4) & 0x80008000) == 0);
    CHECK((machine.Bulldog().Read32(0x10050) & 0x01800000) == 0);
    vdu.AdvanceCycles(4237U * 263U);
    CHECK((machine.Bulldog().Read32(0x10050) & 0x01800000) == 0x01800000); // comparators rearm after acknowledgement
    // Monitor protocol: ask cause, accept lifecycle events, preserve faults.
    auto& bridge = machine.DebugBridge();
    constexpr u32 info = 0x407fff00, in = 0x40003000, out = 0x40004000;
    bus.Write32(info, 0xe36ca3c8); bus.Write32(info + 0x28, in); bus.Write32(info + 0x30, out);
    for (u32 cause : {4U, 13U, 14U, 15U, 1U, 6U}) {
        bridge.Write32(0x34, 0x00828000); CHECK(bus.Read32(in) == 18);
        bus.Write32(out, 15); bus.Write32(out + 8, cause);
        bridge.ServiceMonitor(); CHECK(bus.Read32(in) == 18); // guest has not consumed query
        bus.Write32(in, 0); bridge.ServiceMonitor();
        CHECK(bus.Read32(in) == ((cause == 1 || cause == 6) ? 0U : 9U));
    }
    // General CDE DMA transfers bytes asynchronously and latches completion.
    auto& cde = machine.SystemCde();
    for (u32 i = 0; i < 64; ++i) bus.Write8(pixels + i, static_cast<u8>(i));
    cde.Write32(0x1004, pixels); cde.Write32(0x1008, pixels + 256); cde.Write32(0x100c, 32);
    cde.Write32(0x1014, pixels + 32); cde.Write32(0x1018, pixels + 288); cde.Write32(0x101c, 32);
    cde.Write32(0x1000, 0xc0); cde.AdvanceCycles(4);
    CHECK(cde.Read32(0x100c) == 16 && (cde.Read32(0x18) & 0x80) == 0);
    cde.AdvanceCycles(4); CHECK(cde.Read32(0x100c) == 32 && (cde.Read32(0x18) & 0x80));
    cde.Write32(0x418, 0x80); cde.AdvanceCycles(8);
    CHECK((cde.Read32(0x1000) & 0xc0) == 0 && (cde.Read32(0x18) & 0x80));
    for (u32 i = 0; i < 64; ++i) CHECK(bus.Read8(pixels + 256 + i) == i);
    // Channel two, reverse direction, reset and clear aliases.
    cde.Write32(0x1024, pixels + 512); cde.Write32(0x1028, pixels); cde.Write32(0x102c, 32);
    cde.Write32(0x1020, 0x480); cde.AdvanceCycles(8);
    CHECK((cde.Read32(0x18) & 0x100) && bus.Read8(pixels + 529) == 17);
    cde.Write32(0x1024, pixels); CHECK(cde.Read32(0x1024) == pixels);
    cde.Write32(0x1020, 0x200); CHECK(cde.Read32(0x1024) == 0);
    cde.Write32(0x1000, 0x180); cde.Write32(0x1400, 0x80);
    CHECK(cde.Read32(0x1000) == 0x100);
    // FIFO-empty serial handshake must not lose the next packet's flush edge
    // when the OS acknowledges the preceding packet after sending SFE.
    cde.Write32(0x28, 0x0b); cde.Write32(0x28, 1);
    CHECK(cde.Read32(0x2c) == 0x10b && cde.Read32(0x2c) == 0);
    cde.Write32(0x28, 0x180); cde.Write32(0x418, 0x18);
    cde.AdvanceCycles(511); CHECK((cde.Read32(0x18) & 8U) == 0);
    cde.AdvanceCycles(1); CHECK(cde.Read32(0x18) & 8U);
    CHECK(cde.Read32(0x2c) == 0x11b);
    // CD prefetch GO_FOREVER keeps the next descriptor valid for refills.
    auto cd_image = std::make_shared<DiscImage>();
    std::vector<u8> cd_bytes(8192, 0x5a); CHECK(cd_image->Assign(cd_bytes));
    machine.MountDisc(cd_image);
    cde.Write32(0x308, pixels + 1024); cde.Write32(0x30c, 2344);
    cde.Write32(0x318, pixels + 4096); cde.Write32(0x31c, 2344);
    cde.Write32(0x300, 0xe0); cde.Write32(0x28, 8); cde.Write32(0x28, 3);
    for (u32 i = 0; i < 3; ++i) {
        cde.AdvanceCycles(444444);
        CHECK((cde.Read32(0x300) & 0xe0) == 0xe0);
        CHECK(cde.Read32(0x30c) == 2344);
    }
    CHECK(bus.Read32(pixels + 4096) == 0x00020201);
    return EXIT_SUCCESS;
}
