#include "m2/bda/triangle_engine.h"
#include "m2/bus/address_bus.h"
#include "m2/bus/memory_map.h"

#include <array>
#include <bit>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <optional>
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
    bool varying_w = false, varying_uv = false, alternate_zero = false, alias_source = false;
    bool source_wide = false;
    bool inert_snooper = false;
    unsigned varying_component = 0;
    bool address_case = false;
    u32 ram_size = 1024U * 1024U;
    u32 color_base = kFb, source_base = 0;
    u32 color_stride = 16, source_stride = 16;
    u32 source_origin = 0, depth_origin = 0, depth_size = 0x00100010;
    u32 user = 15, dma = 0, discard = 0, alpha = 0, dsb = 0;
    u32 blend = 0, ac = 0, bc = 0, clamp = 0;
    u32 texture_blend = 0x8200;
    u32 texture_format = 0x1605, texture_control = 0x4100, texture_filter = 0x2000;
    u32 texture_max = 0x000f000f, texture_mask = 0x000f000f;
    std::array<u32, 4> texture_bases{};
    float texture_u = 0, texture_v = 0, texture_du = 15, texture_dv = 15;
    u32 bc_constant = 0x7f789abcU, bc_ssb_constant = 0xff654321U;
    float x = 0, y = 0, extent = 16;
    // Explicit screen positions (x0, y0, x1, y1, x2, y2) replace the right
    // triangle built from x, y and extent.
    std::optional<std::array<float, 6>> positions;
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
    bool inert;
    mutable unsigned probes = 0;
    Snooper(AddressBus& b, bool inert_) : bus(b), inert(inert_) {}
    bool DmaSnoopNeeded(PhysAddr, u32, bool) const override {
        ++probes;
        return !inert;
    }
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
    unsigned snoop_probes = 0;
    u64 triangles_after_reset = 0, triangles_after_clear = 0;
    u32 status = 0, destination_status = 0, read_pointer = 0;
    TriangleEngine::RasterStats stats;
};

Result Render(const Draw& draw, bool fast) {
    AddressBus bus;
    bus.ConfigureRam(draw.ram_size);
    TriangleEngine te(bus);
    Snooper snooper(bus, draw.inert_snooper);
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
    te.Write32(0x8028, draw.color_base);
    te.Write32(0x802c, draw.color_stride);
    te.Write32(0x801c, 0x0002000c);
    te.Write32(0x8020, 0x0001000d);
    te.Write32(0x8034, draw.source_base != 0 ? draw.source_base
                       : draw.alias_source   ? kFb
                                             : kFb + 0x1000U);
    te.Write32(0x8030, draw.source_wide ? 1U : 0U);
    te.Write32(0x8038, draw.source_stride);
    te.Write32(0x803c, draw.source_origin);
    te.Write32(0x8048, draw.depth_origin);
    te.Write32(0x8044, kFb + 0x2000U);
    te.Write32(0x804c, draw.depth_size);
    te.Write32(0x8040, 0x3f);
    te.Write32(0x8050, draw.dsb);
    te.Write32(0x8054, 0x7f90b0d0);
    te.Write32(0x8058, draw.ac);
    te.Write32(0x805c, 0x7f123456);
    te.Write32(0x8060, 0xffabcdef);
    te.Write32(0x8064, draw.bc);
    te.Write32(0x8068, draw.bc_constant);
    te.Write32(0x806c, draw.bc_ssb_constant);
    te.Write32(0x8070, draw.blend);
    te.Write32(0x8074, draw.clamp);
    te.Write32(0x8078, draw.alpha);
    te.Write32(0x807c, 0x005a00c3);
    te.Write32(0x6408, draw.texture_filter);
    te.Write32(0x643c, draw.texture_format);
    te.Write32(0x640c, draw.texture_control);
    te.Write32(0x6440, 0x7f123456);
    te.Write32(0x6448, 0x5a3c7e12); // TAB constants: alpha differs from RGB.
    te.Write32(0x644c, 0xc6e1b4d8);
    te.Write32(0x6410, draw.texture_blend);
    te.Write32(0x642c, draw.texture_max);
    te.Write32(0x6430, draw.texture_mask);
    for (u32 i = 0; i < 4U; ++i)
        te.Write32(0x6414U + i * 4U, draw.texture_bases[i]);
    for (u32 i = 0; i < 256U; ++i)
        te.Write32(0x6000U + i * 4U, 0x7f000000U | (i * 0x13579bdfU));
    for (u32 i = 0; i < TriangleEngine::kTramSizeBytes / 4U; ++i)
        te.WriteTram(i * 4U, i * 0x13579bdfU);
    for (u32 i = 0; i < 0x3000U; ++i)
        *bus.SdramPointer(kFb + i) = static_cast<u8>(i * 37U);
    if (draw.ram_size > 16U * 1024U * 1024U)
        for (u32 i = 0; i < 0x1000U; ++i)
            *bus.SdramPointer(0x41011000U + i) = static_cast<u8>(i * 13U + 7U);
    u32 ptr = kList;
    auto word = [&](u32 value) {
        bus.Write32(ptr, value);
        ptr += 4;
    };
    word(0x200d0002U | (draw.textured ? 0x20000U : 0U));
    for (u32 v = 0; v < 3; ++v) {
        auto c = draw.color;
        if (draw.varying && v == 1U)
            c[draw.varying_component] += 0.1F;
        if (draw.alternate_zero)
            c.fill(v == 1U ? -0.0F : 0.0F);
        const float w = draw.varying_w ? 0.25F + static_cast<float>(v) * 0.125F : 0.5F;
        const float px = draw.positions ? (*draw.positions)[v * 2U]
                                        : draw.x + (v == 1 ? draw.extent : 0.0F);
        const float py = draw.positions ? (*draw.positions)[v * 2U + 1U]
                                        : draw.y + (v == 2 ? draw.extent : 0.0F);
        for (const float value : {px, py, c[0], c[1], c[2], c[3], w})
            word(std::bit_cast<u32>(value));
        if (draw.textured) {
            word(std::bit_cast<u32>(
                (draw.texture_u + (draw.varying_uv && v == 1U ? draw.texture_du : 0.0F)) * w));
            word(std::bit_cast<u32>(
                (draw.texture_v + (draw.varying_uv && v == 2U ? draw.texture_dv : 0.0F)) * w));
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
    const u32 snapshot_base = draw.address_case ? 0x40000000U : kFb;
    const u32 snapshot_size = draw.address_case ? draw.ram_size : 0x3000U;
    const auto* begin = bus.SdramPointer(snapshot_base, snapshot_size);
    result.memory.assign(begin, begin + snapshot_size);
    result.dma = std::move(snooper.events);
    result.snoop_probes = snooper.probes;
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
    CHECK(basic.stats.blends.empty());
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

    // Source reads prevent the packed-fill cache, but finite flat primitive
    // RGBA can still be reused. Exercise changing source pixels, texture UVs
    // and depth, and compare the complete memory/transaction/timing results.
    for (const bool wide : {false, true}) {
        for (u32 op = 0; op < 32U; ++op) {
            Draw d;
            d.wide = wide;
            d.user |= 0x20U | 0x40U;
            d.dma = 3;
            d.blend = (op << 3U) | (op % 4U);
            d.ac = (op * 13U) & 0xffU;
            d.bc = (op * 23U) & 0xffU;
            d.alpha = op % 10U;
            d.dsb = op % 8U;
            d.clamp = op % 4U;
            d.textured = (op % 4U) == 1U;
            d.varying_uv = d.textured;
            d.texture_blend = 0x2040bU; // Texture RGB * primitive RGB.
            d.varying_w = true;
            if (op % 4U == 2U) {
                d.user |= 0x600U;
                d.dma |= 12U;
            }
            if (op % 5U == 0U)
                d.user &= ~8U; // Preserve varying destination alpha/SSB.
            if (op % 7U == 0U)
                d.discard = 1;
            d.alias_source = op % 3U == 0U;
            const auto reference = Render(d, false), fast = Render(d, true);
            CHECK(fast.stats.fast_path_triangles == 0U);
            CHECK(fast.memory == reference.memory && fast.dma == reference.dma);
            CHECK(fast.cycles == reference.cycles && fast.writes == reference.writes);
            CHECK(fast.interrupts == reference.interrupts);
            CHECK(fast.status == reference.status &&
                  fast.destination_status == reference.destination_status);
            CHECK(fast.read_pointer == reference.read_pointer);
        }
    }
    // All channels must be constant, and nonfinite/tiny-area cases must retain
    // reference interpolation. Also check signed-zero colors through blending.
    for (unsigned variant = 0; variant < 8U; ++variant) {
        Draw d;
        d.user |= 0x20U | 0x40U;
        d.dma = 3;
        if (variant < 4U) {
            d.varying = true;
            d.varying_component = variant;
        }
        if (variant == 4U)
            d.color[0] = std::numeric_limits<float>::quiet_NaN();
        if (variant == 5U)
            d.color[3] = std::numeric_limits<float>::infinity();
        if (variant == 6U)
            d.extent = 0.5F;
        if (variant == 7U) {
            d.alternate_zero = true;
            d.alpha = 3;
            d.blend = 0x1aU << 3U;
        }
        const auto reference = Render(d, false), fast = Render(d, true);
        CHECK(fast.memory == reference.memory && fast.dma == reference.dma);
        CHECK(fast.cycles == reference.cycles && fast.writes == reference.writes);
        CHECK(fast.interrupts == reference.interrupts);
        CHECK(fast.status == reference.status &&
              fast.destination_status == reference.destination_status);
    }

    // These dependencies prevent final packed-pixel reuse. Primitive-color
    // reuse remains possible for finite flat colors in the general pipeline.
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
    // VizHouse's dominant non-fill blend is B = source RGB * BC constant,
    // followed by the copy-B byte truth table. A must not affect RGB. Vary
    // both pixel formats, texture SSB (selecting BC0/BC1), constants, alpha,
    // source overlap, depth and scissoring while retaining all transactions.
    for (const bool wide : {false, true}) {
        for (const bool source_wide : {false, true}) {
            for (const u32 ac : {0U, 2U, 0x20U, 0x42U, 0x60U, 0xffU}) {
                for (unsigned variant = 0; variant < 4U; ++variant) {
                    Draw d;
                    d.wide = wide;
                    d.source_wide = source_wide;
                    d.user |= 0x20U | 0x40U;
                    d.dma = 3;
                    d.ac = ac;
                    d.bc = 0x20U;
                    d.blend = 0xd0U;
                    d.varying = true; // Exercise the new ALU path without RGBA reuse.
                    d.varying_w = true;
                    // Alpha can consume quantized RGB, either SSB or source
                    // alpha. Clamp each source-alpha class the same way.
                    d.alpha = std::array<u32, 4>{3, 1, 2, 9}[variant];
                    d.dsb = (ac + variant) % 8U;
                    d.clamp = variant * 0x15U;
                    d.alias_source = variant == 3U;
                    if (variant == 3U)
                        d.bc_constant = 0x7fffffffU;
                    if (variant == 1U) {
                        d.textured = d.varying_uv = true;
                        d.bc_constant = 0;
                        d.bc_ssb_constant = 0xffffffffU;
                    }
                    if (variant == 2U) {
                        d.user |= 0x600U | 0x80U;
                        d.dma |= 12U;
                    }
                    if (variant == 3U)
                        d.user |= 0x100U;
                    const auto reference = Render(d, false), fast = Render(d, true);
                    CHECK(fast.memory == reference.memory && fast.dma == reference.dma);
                    CHECK(fast.interrupts == reference.interrupts);
                    CHECK(fast.cycles == reference.cycles && fast.writes == reference.writes);
                    CHECK(fast.status == reference.status &&
                          fast.destination_status == reference.destination_status);
                    CHECK(fast.read_pointer == reference.read_pointer);
                    CHECK(fast.stats.fast_path_triangles == 0U);
                    const std::array<u32, 3> key{ac, 0x20U, 0xd0U};
                    CHECK(fast.stats.blends.size() == 1U);
                    const auto& counted = fast.stats.blends.at(key);
                    CHECK(counted.triangles == 1U);
                    CHECK(counted.covered_pixels == fast.stats.covered_pixels);
                    CHECK(counted.general_covered_pixels == counted.covered_pixels);
                    CHECK(counted.specialized_covered_pixels == counted.covered_pixels);
                    CHECK(reference.stats.blends.at(key).specialized_covered_pixels == 0U);
                }
            }
        }
    }
    for (unsigned variant = 0; variant < 8U; ++variant) {
        Draw d;
        d.source_wide = true;
        d.user |= 0x20U | 0x40U;
        d.dma = 3;
        d.ac = 0x60U;
        d.bc = 0x20U;
        d.blend = 0xd0U;
        if (variant == 0U)
            d.bc = 0x22U; // Inverted factor: retain the general path.
        if (variant == 1U)
            d.blend = 0xd1U; // Half-scale output.
        if (variant == 2U)
            d.blend = 0xe0U; // Copy A instead of B.
        if (variant == 3U)
            d.user &= ~0x40U; // Blending disabled.
        if (variant == 4U) {
            d.ac = 0; // The unused A product becomes NaN.
            d.color[0] = std::numeric_limits<float>::quiet_NaN();
        }
        if (variant == 5U) {
            d.ac = 0; // Nonfinite alpha cannot affect copied RGB.
            d.color[3] = std::numeric_limits<float>::infinity();
        }
        if (variant == 6U)
            d.user &= ~8U; // Preserve destination alpha/SSB.
        if (variant == 7U)
            d.user &= ~0x20U; // No source read: B receives zero RGB.
        const auto reference = Render(d, false), fast = Render(d, true);
        CHECK(fast.memory == reference.memory && fast.dma == reference.dma);
        CHECK(fast.interrupts == reference.interrupts && fast.cycles == reference.cycles);
        CHECK(fast.writes == reference.writes && fast.status == reference.status);
        CHECK(fast.destination_status == reference.destination_status);
        if (variant < 3U) {
            const std::array<u32, 3> key{d.ac, d.bc, d.blend};
            CHECK(fast.stats.blends.at(key).specialized_covered_pixels == 0U);
        }
        if (variant == 3U)
            CHECK(fast.stats.blends.empty());
    }
    Draw copy;
    copy.source_wide = true;
    copy.user |= 0x20U | 0x40U;
    copy.bc = 0x20U;
    copy.blend = 0xd0U;
    copy.bc_constant = 0x7fffffffU;
    const auto copied = Render(copy, true);
    const auto at = (1U * 16U + 1U) * 4U;
    CHECK((ReadBe32(copied.memory.data() + at) & 0xffffffU) ==
          (ReadBe32(copied.memory.data() + 0x1000U + at) & 0xffffffU));
    CHECK(ReadBe32(copied.memory.data() + at) != ReadBe32(copied.memory.data() + at + 4U));

    // Direct SDRAM access must keep depth, source and masked color order,
    // even with overlapping buffers, unaligned pixels and a mirrored source.
    // The probes scale with scanlines while the reference snoops each pixel.
    for (const bool wide : {false, true}) {
        Draw d = copy;
        d.wide = wide;
        d.color_base = kFb + 1;
        d.source_base = d.color_base + 0x01000000U;
        d.source_origin = 0x0fff0000U;
        d.depth_origin = 0x0ffe0001U;
        d.depth_size = 0x000e000fU;
        d.dma = 15;
        d.user = 0x6e7;
        d.inert_snooper = true;
        const auto reference = Render(d, false), fast = Render(d, true);
        CHECK(fast.memory == reference.memory);
        CHECK(fast.writes == reference.writes && fast.cycles == reference.cycles);
        CHECK(fast.interrupts == reference.interrupts);
        CHECK(fast.destination_status == reference.destination_status);
        CHECK(fast.dma.empty() && reference.dma.size() > 16U * 3U);
        CHECK(fast.snoop_probes > 0 && fast.snoop_probes <= 16U * 3U);
    }

    // Address arithmetic must retain unsigned wrap and signed offsets, even
    // across the source workaround bank and RAM boundaries. Compare every
    // RAM byte and DMA transaction, including rejected/scissored samples.
    for (const bool wide : {false, true}) {
        for (unsigned variant = 0; variant < 20U; ++variant) {
            Draw d;
            d.address_case = true;
            d.wide = wide;
            d.source_wide = (variant & 1U) != 0;
            d.user |= 0x20U | 0x40U | 0x600U;
            d.dma = 15;
            d.bc = 0x20U;
            d.blend = 0xd0U;
            d.alpha = 2;
            d.color_stride = std::array<u32, 4>{0, 1, 17, 2047}[variant % 4U];
            d.source_stride = std::array<u32, 4>{17, 0, 2047, 1}[variant % 4U];
            d.source_origin =
                std::array<u32, 4>{0, 0x0fff0fff, 0x00030002, 0x080007ff}[variant % 4U];
            d.depth_origin =
                std::array<u32, 4>{0x0ffe0001, 0x00020fff, 0, 0x07ff0800}[variant % 4U];
            d.depth_size = 0x000d000b;
            if (variant >= 4U) {
                d.source_origin = 0;
                d.source_stride = 16;
                d.source_base =
                    std::array<u32, 6>{0x41011000, 0x410ffff0, 0x40fffffc,
                                       0x411ffff0, 0xfffffff0, 0x400ffff0}[(variant - 4U) % 6U];
            }
            if (variant == 10U || variant == 11U) {
                d.ram_size = 20U * 1024U * 1024U;
                d.source_base = 0x41011000; // Real RAM above 16 MiB takes precedence.
            }
            if (variant == 12U)
                d.color_base = 0xfffffff0;
            if (variant == 13U)
                d.color_base = 0x400ffff0;
            if (variant == 14U)
                d.user |= 0x80U;
            if (variant == 15U) {
                d.user |= 0x100U;
                d.discard = 8;
            }
            if (variant >= 16U) {
                d.user = 15; // Packed-fill path with zero/overlapping/wide strides.
                d.dma = 1;
            }
            const auto reference = Render(d, false), fast = Render(d, true);
            CHECK(fast.memory == reference.memory && fast.dma == reference.dma);
            CHECK(fast.interrupts == reference.interrupts && fast.cycles == reference.cycles);
            CHECK(fast.writes == reference.writes && fast.status == reference.status);
            CHECK(fast.destination_status == reference.destination_status);
            CHECK(fast.read_pointer == reference.read_pointer);
            CHECK(fast.stats.covered_pixels == reference.stats.covered_pixels);
            if (variant != 15U) // Scissor + depth discard can reject every sample.
                CHECK(!fast.dma.empty());
        }
    }

    // Packed fast decoders and point-only sampling must agree with the
    // general sampler through palette routing, filters, mip selection, TRAM
    // wrapping, and nearby formats that must retain the generic bit reader.
    for (const u32 format :
         {0x1605U, 0x1e78U, 0x1e05U, 0x1405U, 0x1e88U, 0x608U, 0x1effU, 0x1c78U,
          // Fields of eight bits or fewer use the routed-texel cache: indexed
          // 1/4/6/8 bits, SSB + index, alpha only, alpha + SSB + index, and
          // literal 2-bit color.
          0x401U, 0x404U, 0x406U, 0x408U, 0x604U, 0x830U, 0xe24U, 0x1402U}) {
        for (const u32 routing : {0x4900U, 0x4200U, 0x5100U, 0x8900U, 0U, 0x1ff00U}) {
            for (u32 variant = 0; variant < 4U; ++variant) {
                Draw d;
                d.textured = d.varying_uv = d.varying = true;
                d.varying_w = (variant & 1U) != 0;
                d.wide = (variant & 2U) != 0;
                d.texture_format = format;
                d.texture_control = routing | 0xfaU; // Palette index wrap.
                d.texture_filter = std::array<u32, 4>{0x2000U, 0x2820U, 0x2092U, 0x2193U}[variant];
                d.texture_bases = {16383U, 0xffffffffU, 63U, 4093U};
                d.texture_max = 0x00020001;
                d.texture_mask = variant == 3U ? 0x000f0007U : 0x003f001fU;
                d.texture_u = -3.25F;
                d.texture_v = 2.75F;
                d.texture_du = variant >= 2U ? 48.0F : 9.0F;
                d.texture_dv = 19.0F;
                d.dma = 1;
                const auto reference = Render(d, false), fast = Render(d, true);
                CHECK(fast.memory == reference.memory && fast.dma == reference.dma);
                CHECK(fast.interrupts == reference.interrupts && fast.cycles == reference.cycles);
                CHECK(fast.writes == reference.writes && fast.status == reference.status);
                CHECK(fast.destination_status == reference.destination_status);
                CHECK(fast.read_pointer == reference.read_pointer);
            }
        }
    }

    // Arbitrary triangles: slivers, both windings, vertices off screen and
    // edges through exact sample centers, where the top-left rule decides
    // ownership. Scanline spans must cover exactly the reference samples.
    u32 seed = 0x2468aceU;
    auto next = [&seed]() {
        seed = seed * 1664525U + 1013904223U;
        return seed >> 8U;
    };
    for (unsigned shape = 0; shape < 240U; ++shape) {
        std::array<float, 6> positions{};
        for (unsigned i = 0; i < 6U; ++i) {
            const float whole = static_cast<float>(next() % 21U) - 2.0F;
            // Mostly integer or half-integer positions to force edge ties.
            const u32 fraction = next() % 8U;
            positions[i] = whole + (fraction < 4U ? 0.0F
                                    : fraction < 6U ? 0.5F
                                                    : static_cast<float>(next() % 1000U) / 1000.0F);
        }
        if (shape % 12U == 0U) { // Near-degenerate sliver.
            positions[4] = positions[2] + 0.001F;
            positions[5] = positions[3] + 0.002F;
        }
        Draw d;
        d.positions = positions;
        d.dma = 1;
        switch (shape % 4U) {
        case 0: // Packed flat fill.
            break;
        case 1: // Flat source-read blend (fade overlay state).
            d.user |= 0x20U | 0x40U;
            d.dma = 3;
            d.ac = 0x70U;
            d.bc = 0x2U;
            d.blend = 0xe0U;
            d.source_wide = (shape & 8U) != 0;
            break;
        case 2: // Depth plus source-read blending.
            d.user |= 0x20U | 0x40U | 0x600U;
            d.dma = 15;
            d.ac = 0x60U;
            d.bc = 0x20U;
            d.varying_w = true;
            break;
        default: // Textured, varying color and depth.
            d.textured = d.varying_uv = d.varying = d.varying_w = true;
            d.user |= 0x600U;
            d.dma = 13;
            break;
        }
        const auto reference = Render(d, false), fast = Render(d, true);
        CHECK(fast.memory == reference.memory && fast.dma == reference.dma);
        CHECK(fast.interrupts == reference.interrupts && fast.cycles == reference.cycles);
        CHECK(fast.writes == reference.writes && fast.status == reference.status);
        CHECK(fast.destination_status == reference.destination_status);
        CHECK(fast.stats.covered_pixels == reference.stats.covered_pixels);
        CHECK(fast.stats.bounding_box_pixels == reference.stats.bounding_box_pixels);
    }

    // TAB color combine: every mode, multiply and lerp, and every operand
    // select (6 and 7 alias constant RGB), with varying primitive color and
    // SSB-selected texture constants.
    for (u32 mode = 0; mode < 4U; ++mode) {
        for (u32 select = 0; select < 8U; ++select) {
            for (const bool multiply : {false, true}) {
                Draw d;
                d.textured = d.varying_uv = d.varying = d.varying_w = true;
                d.texture_format = 0x604U; // SSB + 4-bit index: both constants.
                d.texture_control = 0x4900U;
                d.varying_component = select % 4U;
                d.texture_blend = (mode << 9U) | select | (((select + 3U) & 7U) << 3U) |
                                  (((select + 5U) & 7U) << 6U) | (multiply ? 0x20000U : 0U) |
                                  (2U << 15U) | ((select & 3U) << 11U);
                const auto reference = Render(d, false), fast = Render(d, true);
                CHECK(fast.memory == reference.memory && fast.dma == reference.dma);
                CHECK(fast.cycles == reference.cycles && fast.interrupts == reference.interrupts);
            }
        }
    }

    Draw disabled;
    disabled.stats = false;
    const auto unprofiled = Render(disabled, true);
    CHECK(unprofiled.stats.triangles == 0U && unprofiled.stats.covered_pixels == 0U);
    CHECK(unprofiled.stats.blends.empty());
    CHECK(unprofiled.memory == basic.memory && unprofiled.cycles == basic.cycles);

    return EXIT_SUCCESS;
}
