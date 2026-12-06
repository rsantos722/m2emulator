#include "m2/bda/triangle_engine.h"
#include "m2/bus/address_bus.h"
#include "m2/bus/memory_map.h"

#include <array>
#include <bit>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>

#define CHECK(c)                                                                                   \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            std::cerr << __LINE__ << ": " #c "\n";                                                 \
            return EXIT_FAILURE;                                                                   \
        }                                                                                          \
    } while (false)

namespace {
using namespace m2;
constexpr u32 kList = 0x40001000U, kFb = 0x40010000U;
struct Draw {
    bool wide = true, textured = false, varying = false, stats = true;
    u32 user = 15, dma = 0, discard = 0, alpha = 0, dsb = 0;
    u32 blend = 0, ac = 0, bc = 0, clamp = 0;
    float x = 0, y = 0, extent = 16;
    std::array<float, 4> color{0.5F, 0.25F, 0.75F, 0.6F};
};
struct Event {
    u32 address, size, previous;
    bool write;
    bool operator==(const Event&) const = default;
};
struct Snooper : CacheSnooper {
    AddressBus& bus;
    std::vector<Event> events;
    explicit Snooper(AddressBus& b) : bus(b) {}
    void SnoopInvalidate(PhysAddr, u32) override {}
    void SnoopDmaWrite(PhysAddr addr, u32 size) override {
        events.push_back({addr, size, size == 2 ? bus.Read16(addr) : bus.Read32(addr), true});
    }
    void SnoopDmaRead(PhysAddr addr, u32 size) override {
        events.push_back({addr, size, size == 2 ? bus.Read16(addr) : bus.Read32(addr), false});
    }
};
struct Result {
    std::vector<u8> memory;
    std::vector<Event> dma;
    std::vector<std::array<u64, 3>> interrupts;
    u64 cycles = 0, writes = 0;
    u64 triangles_after_reset = 0, triangles_after_clear = 0;
    u32 status = 0, destination_status = 0, read_pointer = 0;
    TriangleEngine::RasterStats stats;
};

Result Render(const Draw& draw, bool fast) {
    AddressBus bus;
    bus.ConfigureRam(1024U * 1024U);
    TriangleEngine te(bus);
    Snooper snooper(bus);
    bus.AttachCacheSnooper(CpuId::Master, &snooper);
    te.SetRasterFastPathEnabled(fast);
    te.SetRasterStatsEnabled(draw.stats);
    Result result;
    te.SetInterruptCallback(
        [&](u32 set, u32 clear) { result.interrupts.push_back({result.cycles, set, clear}); });
    te.Write32(0x8004, 1);
    te.Write32(0x8018, 0x00100010);
    te.Write32(0x8008, draw.user);
    te.Write32(0x800c, draw.discard);
    te.Write32(0x8000, draw.dma);
    te.Write32(0x8024, draw.wide ? 1U : 0U);
    te.Write32(0x8028, kFb);
    te.Write32(0x802c, 16);
    te.Write32(0x801c, 0x0002000c);
    te.Write32(0x8020, 0x0001000d);
    te.Write32(0x8034, kFb + 0x1000U);
    te.Write32(0x8038, 16);
    te.Write32(0x8044, kFb + 0x2000U);
    te.Write32(0x804c, 0x00100010);
    te.Write32(0x8040, 0x3f);
    te.Write32(0x8050, draw.dsb);
    te.Write32(0x8054, 0x7f90b0d0);
    te.Write32(0x8058, draw.ac);
    te.Write32(0x805c, 0x7f123456);
    te.Write32(0x8060, 0xffabcdef);
    te.Write32(0x8064, draw.bc);
    te.Write32(0x8068, 0x7f789abc);
    te.Write32(0x806c, 0xff654321);
    te.Write32(0x8070, draw.blend);
    te.Write32(0x8074, draw.clamp);
    te.Write32(0x8078, draw.alpha);
    te.Write32(0x807c, 0x005a00c3);
    te.Write32(0x6408, 0x2000);
    te.Write32(0x643c, 0x1605);
    te.Write32(0x640c, 0x4100);
    te.Write32(0x6440, 0x7f123456);
    te.Write32(0x6410, 0x8200);
    te.Write32(0x6430, 0x000f000f);
    for (u32 i = 0; i < 0x3000U; ++i)
        *bus.SdramPointer(kFb + i) = static_cast<u8>(i * 37U);
    u32 ptr = kList;
    auto word = [&](u32 value) {
        bus.Write32(ptr, value);
        ptr += 4;
    };
    word(0x200d0002U | (draw.textured ? 0x20000U : 0U));
    for (u32 v = 0; v < 3; ++v) {
        const auto& c = draw.color;
        for (const float value :
             {draw.x + (v == 1 ? draw.extent : 0.0F), draw.y + (v == 2 ? draw.extent : 0.0F),
              c[0] + (draw.varying && v == 1 ? 0.1F : 0.0F), c[1], c[2], c[3], 0.5F})
            word(std::bit_cast<u32>(value));
        if (draw.textured) {
            word(0);
            word(0);
        }
    }
    word(0x10000014U);
    word(16);
    te.Write32(8, kList);
    te.Write32(0x18, ptr);
    te.Write32(0xc, 0x21);
    const auto generation = bus.WriteGeneration();
    while (result.cycles < 10000U && (te.Read32(0x24) & 0x200U) == 0) {
        ++result.cycles;
        te.AdvanceCycles(1);
    }
    result.writes = bus.WriteGeneration() - generation;
    const auto* begin = bus.SdramPointer(kFb, 0x3000);
    result.memory.assign(begin, begin + 0x3000);
    result.dma = std::move(snooper.events);
    result.status = te.Read32(0x24);
    result.destination_status = te.Read32(0x8010);
    result.read_pointer = te.InstructionReadPointer();
    result.stats = te.GetRasterStats();
    te.SetInterruptCallback({});
    te.Reset();
    result.triangles_after_reset = te.GetRasterStats().triangles;
    te.ClearRasterStats();
    result.triangles_after_clear = te.GetRasterStats().triangles;
    return result;
}
} // namespace

int main() {
    using Te = m2::TriangleEngine;
    const auto basic = Render({}, true);
    CHECK(basic.cycles < 10000U && (basic.status & 0x600U) == 0x600U);
    CHECK(basic.stats.triangles == 1U && basic.stats.bounding_box_pixels == 256U);
    CHECK(basic.stats.covered_pixels == 136U && basic.stats.fast_path_triangles == 1U);
    CHECK(basic.stats.modes[Te::kRasterFlatColor].covered_pixels == 136U);
    CHECK(basic.triangles_after_reset == 1U && basic.triangles_after_clear == 0U);
    CHECK(m2::ReadBe32(basic.memory.data()) == 0x4c8040bfU);

    std::vector<Draw> cases;
    // Cover packing, clipping, alpha/SSB selection and constant-only blending.
    // Compare to the complete reference shader, including exact write order,
    // snoop-before-write contents, completion latency and interrupts.
    for (const bool wide : {false, true}) {
        for (m2::u32 op = 0; op < 32; ++op) {
            Draw d;
            d.wide = wide;
            d.user |= 0x40U;
            if (op % 3U == 1U)
                d.user |= 0x80U;
            if (op % 3U == 2U)
                d.user |= 0x100U;
            d.dma = 1;
            d.alpha = op % 10U;
            d.dsb = op % 8U;
            d.blend = (op << 3U) | (op % 4U);
            d.ac = (op * 13U) & 0xffU;
            d.bc = (op * 23U) & 0xffU;
            d.clamp = op % 4U;
            d.x = -1.25F;
            d.y = 0.5F;
            cases.push_back(d);
        }
    }
    for (const float color :
         {-1.0F, -0.0F, 0.0F, 0.5F, 1.0F, 2.0F, std::numeric_limits<float>::max()}) {
        Draw d;
        d.color = {color, color, color, color};
        cases.push_back(d);
    }
    for (const auto& d : cases) {
        const auto reference = Render(d, false), fast = Render(d, true);
        CHECK(fast.memory == reference.memory);
        CHECK(fast.dma == reference.dma);
        CHECK(fast.interrupts == reference.interrupts);
        CHECK(fast.cycles == reference.cycles && fast.writes == reference.writes);
        CHECK(fast.status == reference.status &&
              fast.destination_status == reference.destination_status);
        CHECK(fast.read_pointer == reference.read_pointer);
        CHECK(fast.stats.covered_pixels == reference.stats.covered_pixels);
        CHECK(reference.stats.fast_path_triangles == 0U && fast.stats.fast_path_triangles == 1U);
        CHECK(fast.stats.fast_path_pixels == fast.stats.covered_pixels);
        for (std::size_t i = 0; i < fast.stats.modes.size(); ++i) {
            CHECK(fast.stats.modes[i].triangles == reference.stats.modes[i].triangles);
            CHECK(fast.stats.modes[i].covered_pixels == reference.stats.modes[i].covered_pixels);
        }
    }

    // Each dependency below must keep using the reference pixel pipeline.
    for (unsigned dependency = 0; dependency < 8; ++dependency) {
        Draw d;
        switch (dependency) {
        case 0:
            d.textured = true;
            break;
        case 1:
            d.user |= 0x600U;
            d.dma = 12;
            break;
        case 2:
            d.user |= 0x20U;
            d.dma = 2;
            break;
        case 3:
            d.discard = 1;
            break;
        case 4:
            d.user = 7;
            break;
        case 5:
            d.varying = true;
            break;
        case 6:
            d.color[0] = std::numeric_limits<float>::infinity();
            break;
        case 7:
            d.extent = 0.5F;
            break;
        }
        const auto reference = Render(d, false), fast = Render(d, true);
        CHECK(fast.stats.fast_path_triangles == 0U);
        CHECK(fast.memory == reference.memory && fast.dma == reference.dma);
        CHECK(fast.cycles == reference.cycles && fast.interrupts == reference.interrupts);
        CHECK(fast.status == reference.status &&
              fast.destination_status == reference.destination_status);
    }
    Draw disabled;
    disabled.stats = false;
    const auto unprofiled = Render(disabled, true);
    CHECK(unprofiled.stats.triangles == 0U && unprofiled.stats.covered_pixels == 0U);
    CHECK(unprofiled.memory == basic.memory && unprofiled.cycles == basic.cycles);

    return EXIT_SUCCESS;
}
