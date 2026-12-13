#include "m2/bda/triangle_engine.h"
#include "m2/bus/address_bus.h"

#include <algorithm>
#include <chrono>
#include <cmath>
namespace m2 {
namespace {
float Unit(float f) {
    return std::isfinite(f) ? std::clamp(f, 0.0F, 1.0F) : 0.0F;
}
u32 Byte(float f) {
    return static_cast<u32>(Unit(f) * 255.0F + 0.5F);
}
/// Exact integer-to-unit conversions. These replace repeated float division
/// in the per-pixel path with the same correctly rounded values.
template <unsigned N>
constexpr std::array<float, N + 1> UnitTable() {
    std::array<float, N + 1> table{};
    for (unsigned i = 0; i <= N; ++i)
        table[i] = static_cast<float>(i) / static_cast<float>(N);
    return table;
}
constexpr auto kUnit255 = UnitTable<255>();
constexpr auto kUnit127 = UnitTable<127>();
constexpr auto kUnit31 = UnitTable<31>();
std::array<float, 5> Unpack(u32 v) {
    return {kUnit255[(v >> 16U) & 255U], kUnit255[(v >> 8U) & 255U], kUnit255[v & 255U],
            kUnit127[(v >> 24U) & 127U], static_cast<float>(v >> 31U)};
}
std::array<float, 5> Unpack16(u16 v) {
    return {kUnit31[(v >> 10U) & 31U], kUnit31[(v >> 5U) & 31U], kUnit31[v & 31U], 1.0F,
            static_cast<float>(v >> 15U)};
}
int Signed12(u32 v) {
    const int n = static_cast<int>(v & 4095U);
    return n >= 2048 ? n - 4096 : n;
}

struct PixelSpan {
    u8* data = nullptr;
    u32 address = 0, size = 0;

    bool CanAccessDirectly(const AddressBus& bus, bool snoop, bool write) const {
        return size == 0 || (data != nullptr && (!snoop || !bus.DmaSnoopNeeded(address, size, write)));
    }
};

PixelSpan ResolvePixelSpan(AddressBus& bus, u32 row, int first, int end, u32 bytes) {
    if (first >= end)
        return {};
    const u32 size = static_cast<u32>(end - first) * bytes;
    const u32 address = row + static_cast<u32>(first) * bytes;
    return {bus.SdramPointer(address, size), address, size};
}
} // namespace
TriangleEngine::TextureState TriangleEngine::PrepareTexture() const {
    TextureState state;
    const u32 format = registers_[0x643cU / 4U];
    state.cd = format & 15U;
    state.ad = (format >> 4U) & 15U;
    state.literal = (format & 0x1000U) != 0;
    state.color = (format & 0x400U) != 0;
    state.alpha = (format & 0x800U) != 0;
    state.ssb = (format & 0x200U) != 0;
    state.bits = (state.color ? state.cd * (state.literal ? 3U : 1U) : 0U) +
                 (state.alpha ? state.ad : 0U) + (state.ssb ? 1U : 0U);
    const u32 umax = (registers_[0x642cU / 4U] >> 16U) & 1023U;
    const u32 vmax = registers_[0x642cU / 4U] & 1023U;
    state.umask = (registers_[0x6430U / 4U] >> 16U) & 1023U;
    state.vmask = registers_[0x6430U / 4U] & 1023U;
    state.lod = std::min(registers_[0x6408U / 4U] & 15U, 3U);
    // UVMAX describes the coarsest level, while a wrap mask describes the
    // finest level's period (CLT_CreateTxLoadCommandListMMDMA). Scale the
    // clamping bound before intersecting it with the mask.
    state.width = std::min((umax + 1U) << state.lod, state.umask + 1U);
    state.height = std::min((vmax + 1U) << state.lod, state.vmask + 1U);
    state.filter_word = registers_[0x6408U / 4U];
    state.control = registers_[0x640cU / 4U];
    for (u32 i = 0; i < 4; ++i)
        state.level_base[i] = registers_[(0x6414U + i * 4U) / 4U];
    state.constant0 = Unpack(registers_[0x6440U / 4U]);
    state.constant1 = Unpack(registers_[0x6444U / 4U]);
    if (raster_fast_path_enabled_) {
        // Mip geometry and routing stay fixed throughout the draw. Prepare
        // only reachable levels, retaining the reference per-tap TRAM wrap.
        for (u32 i = 0; i <= state.lod; ++i) {
            state.levels[i] = {std::max(state.width >> i, 1U),
                               std::max(state.height >> i, 1U),
                               state.umask >> i, state.vmask >> i,
                               state.level_base[i] * 8U, static_cast<float>(1U << i)};
        }
        state.palette_color = (state.control >> 8U) & 7U;
        state.palette_alpha = (state.control >> 11U) & 7U;
        state.palette_ssb = (state.control >> 14U) & 7U;
        // These layouts match the framebuffer unpackers exactly, including
        // SSB and alpha. Other packed widths retain the MSB-first reader.
        state.packed16 =
            state.literal && state.color && state.ssb && !state.alpha && state.cd == 5U;
        state.packed32 = state.literal && state.color && state.ssb && state.alpha &&
                         state.cd == 8U && state.ad == 7U;
        const u32 pc = (state.control >> 8U) & 7U, pa = (state.control >> 11U) & 7U,
                  ps = (state.control >> 14U) & 7U;
        state.needs_pip = pc == 2U || pa == 2U || ps == 2U;
        // With no other mip level, only filter 2 requests bilinear taps.
        // Both magnification and minification must agree before bypassing
        // footprint handling (including nonfinite footprints).
        state.point_only = state.lod == 0U && ((state.filter_word >> 4U) & 7U) != 2U &&
                           ((state.filter_word >> 10U) & 7U) != 2U;
        state.texel_cache = !state.packed16 && !state.packed32 && state.bits >= 1U &&
                            state.bits <= 8U;
        if (state.texel_cache && ++texel_cache_stamp_ == 0) {
            texel_cache_.fill({});
            texel_cache_stamp_ = 1;
        }
    }
    return state;
}
TriangleEngine::Color TriangleEngine::Texture(float u, float v, float footprint,
                                              const TextureState& state) const {
    const u32 cd = state.cd, ad = state.ad;
    const bool literal = state.literal, color = state.color, alpha = state.alpha,
               ssb = state.ssb;
    const u32 bits = state.bits, umask = state.umask, vmask = state.vmask;
    const u32 lod = state.lod, width = state.width, height = state.height;
    auto sample = [&](int x, int y, u32 level) {
        u32 at;
        if (raster_fast_path_enabled_) {
            const auto& mip = state.levels[level];
            const u32 tx = std::min(static_cast<u32>(x) & mip.umask, mip.width - 1U);
            const u32 ty = std::min(static_cast<u32>(y) & mip.vmask, mip.height - 1U);
            at = mip.base_bits + (ty * mip.width + tx) * bits;
        } else {
            const u32 level_width = std::max(width >> level, 1U);
            const u32 level_height = std::max(height >> level, 1U);
            const u32 tx = std::min(static_cast<u32>(x) & (umask >> level), level_width - 1U);
            const u32 ty = std::min(static_cast<u32>(y) & (vmask >> level), level_height - 1U);
            at = (state.level_base[level] * 8U) + (ty * level_width + tx) * bits;
        }
        auto read = [&](u32 n) {
            if (n == 0)
                return 0U;
            // A field is at most 15 bits, so its MSB-first window needs at
            // most three bytes, each wrapped independently within TRAM.
            constexpr u32 tram_mask = static_cast<u32>(kTramSizeBytes - 1U);
            const u32 byte = at >> 3U;
            u32 value = tram_[byte & tram_mask], available = 8U - (at & 7U);
            if (n > available) {
                value = (value << 8U) | tram_[(byte + 1U) & tram_mask];
                available += 8U;
                if (n > available) {
                    value = (value << 8U) | tram_[(byte + 2U) & tram_mask];
                    available += 8U;
                }
            }
            at += n;
            return (value >> (available - n)) & ((1U << n) - 1U);
        };
        TexelCacheEntry* cached = nullptr;
        if (state.texel_cache) {
            // A field of at most eight bits spans at most two bytes. Read
            // it with the reference reader's per-byte TRAM wrap.
            constexpr u32 tram_mask = static_cast<u32>(kTramSizeBytes - 1U);
            const u32 byte = at >> 3U;
            const u32 window =
                (static_cast<u32>(tram_[byte & tram_mask]) << 8U) | tram_[(byte + 1U) & tram_mask];
            const u32 raw = (window >> (16U - (at & 7U) - bits)) & ((1U << bits) - 1U);
            cached = &texel_cache_[raw];
            if (cached->stamp == texel_cache_stamp_)
                return cached->color;
        }
        Color tex{1, 1, 1, 1, 0};
        u32 sb = 0, index = 0;
        if (state.packed16 || state.packed32) {
            // The recognized layouts are byte aligned. Wrap each byte just
            // as the reference reader does; never assume contiguous TRAM.
            constexpr u32 tram_mask = static_cast<u32>(kTramSizeBytes - 1U);
            const u32 byte = at >> 3U;
            u32 packed =
                (static_cast<u32>(tram_[byte & tram_mask]) << 8U) | tram_[(byte + 1U) & tram_mask];
            if (state.packed16) {
                tex = Unpack16(static_cast<u16>(packed));
                sb = packed >> 15U;
            } else {
                packed = (packed << 16U) |
                         (static_cast<u32>(tram_[(byte + 2U) & tram_mask]) << 8U) |
                         tram_[(byte + 3U) & tram_mask];
                tex = Unpack(packed);
                sb = packed >> 31U;
            }
        } else {
            sb = ssb ? read(1) : 0;
            const u32 av = alpha ? read(ad) : 0;
            auto scale = [](u32 val, u32 n) {
                if (n == 8U)
                    return kUnit255[val];
                if (n == 5U)
                    return kUnit31[val];
                if (n == 7U)
                    return kUnit127[val];
                return n == 0U ? 0.0F
                               : static_cast<float>(val) / static_cast<float>((1U << n) - 1U);
            };
            if (color) {
                if (literal) {
                    for (u32 c = 0; c < 3; ++c)
                        tex[c] = scale(read(cd), cd);
                } else
                    index = read(cd);
            }
            tex[4] = static_cast<float>(sb);
            tex[3] = alpha ? scale(av, ad) : 1.0F;
        }
        const Color pip =
            state.needs_pip
                ? Unpack(
                      registers_[(0x6000U + (((index + (state.control & 255U)) & 255U) * 4U)) / 4U])
                : Color{};
        const Color& constant = sb ? state.constant1 : state.constant0;
        const u32 pc = raster_fast_path_enabled_ ? state.palette_color : (state.control >> 8U) & 7U,
                  pa = raster_fast_path_enabled_ ? state.palette_alpha : (state.control >> 11U) & 7U;
        for (u32 c = 0; c < 3; ++c)
            tex[c] = pc == 0 ? constant[c] : pc == 2 ? pip[c] : tex[c];
        tex[3] = pa == 0 ? constant[3] : pa == 2 ? pip[3] : tex[3];
        const u32 ps = raster_fast_path_enabled_ ? state.palette_ssb : (state.control >> 14U) & 7U;
        tex[4] = ps == 0 ? constant[4] : ps == 2 ? pip[4] : tex[4];
        if (cached) {
            cached->color = tex;
            cached->stamp = texel_cache_stamp_;
        }
        return tex;
    };
    if (!std::isfinite(u) || !std::isfinite(v) || std::abs(u) > 1048576.0F ||
        std::abs(v) > 1048576.0F)
        return Color{};
    if (state.point_only)
        return sample(static_cast<int>(std::floor(u)), static_cast<int>(std::floor(v)), 0);
    // CLT chapter 3: span-adjacent texture coordinates determine the map
    // interval. A distance of three texels lies halfway between levels 1 and 2.
    float distance = std::isfinite(footprint) ? std::max(footprint, 0.0F) : 1024.0F;
    u32 level = 0;
    while (distance >= 2 && level < lod) {
        distance *= 0.5F;
        ++level;
    }
    const float blend = std::clamp(distance - 1.0F, 0.0F, 1.0F);
    const u32 filter_shift = footprint <= 1 ? 4U : level == lod ? 10U : 7U;
    const u32 filter = (state.filter_word >> filter_shift) & 7U;
    auto filtered = [&](u32 mip, bool bilinear) {
        const float scale = raster_fast_path_enabled_ ? state.levels[mip].scale
                                                     : static_cast<float>(1U << mip);
        const float mu = u / scale, mv = v / scale;
        const int x = static_cast<int>(std::floor(mu)), y = static_cast<int>(std::floor(mv));
        Color result = sample(x, y, mip);
        if (bilinear) {
            const float fx = mu - std::floor(mu), fy = mv - std::floor(mv);
            const Color b = sample(x + 1, y, mip), c = sample(x, y + 1, mip),
                        d = sample(x + 1, y + 1, mip);
            for (u32 i = 0; i < 4; ++i)
                result[i] = (result[i] * (1 - fx) + b[i] * fx) * (1 - fy) +
                            (c[i] * (1 - fx) + d[i] * fx) * fy;
        }
        return result;
    };
    if (level < lod && (filter == 1U || filter == 3U)) {
        // Quasi-trilinear uses four taps at the nearer map and one at the
        // further map; SSB stays discrete through both filtering stages.
        Color first = filtered(level, filter == 3U && blend < 0.5F);
        const Color second = filtered(level + 1U, filter == 3U && blend >= 0.5F);
        for (u32 i = 0; i < 4; ++i)
            first[i] = first[i] * (1 - blend) + second[i] * blend;
        if (blend >= 0.5F)
            first[4] = second[4];
        return first;
    }
    const u32 nearest = level < lod && blend >= 0.5F ? level + 1U : level;
    return filtered(nearest, filter == 2U);
}
void TriangleEngine::DrawTriangle(Vertex a, Vertex b, Vertex c, bool textured, bool perspective) {
    work_cycles_ += 64; // 32 bus clocks of triangle setup (~1M triangles/s).
    if ((Reg(0x8004) & 1U) == 0)
        return;
    for (const auto& v : {a, b, c})
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || std::abs(v.x) > 1048576.0F ||
            std::abs(v.y) > 1048576.0F)
            return;
    auto edge = [](const Vertex& p, const Vertex& q, float x, float y) {
        return (q.x - p.x) * (y - p.y) - (q.y - p.y) * (x - p.x);
    };
    float area = edge(a, b, c.x, c.y);
    if (!std::isfinite(area) || area == 0)
        return;
    if (area < 0) {
        std::swap(b, c);
        area = -area;
    }
    const int width = static_cast<int>((Reg(0x8018) >> 16U) & 2047U),
              height = static_cast<int>(Reg(0x8018) & 2047U);
    if (std::min({a.x, b.x, c.x}) < 0 || std::min({a.y, b.y, c.y}) < 0 ||
        std::max({a.x, b.x, c.x}) > static_cast<float>(width) ||
        std::max({a.y, b.y, c.y}) > static_cast<float>(height)) {
        Reg(0x8010) |= 0x8000U;
        if ((Reg(0x8014) & 0x80000000U) != 0)
            Reg(0x24) |= 0x40000U;
    }
    const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
    const int y0 = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
    const int x1 = std::min(width, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
    const int y1 = std::min(height, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
    auto gradient_x = [&](float av, float bv, float cv) {
        return ((bv - av) * (c.y - a.y) - (cv - av) * (b.y - a.y)) / area;
    };
    const float du_dx = gradient_x(a.u, b.u, c.u), dv_dx = gradient_x(a.v, b.v, c.v),
                dw_dx = gradient_x(a.w, b.w, c.w);
    const u32 user = Reg(0x8008), tab = Reg(0x6410), discard = Reg(0x800c);
    // Registers are stable for the whole draw: the guest cannot run until
    // DrawTriangle returns, and the loop only writes status bits. Hoisting
    // them keeps the pixel loop free of repeated indexed loads that the
    // compiler cannot move across the bus calls.
    const u32 control0 = Reg(0);
    const u32 texture_control = Reg(0x6408);
    const bool texture_enabled =
        textured && (control0 & 2U) == 0 && (texture_control & 0x2000U) != 0;
    TextureState texture_state{};
    if (texture_enabled) texture_state = PrepareTexture();
    const Color texture_constant0 = Unpack(Reg(0x6448)), texture_constant1 = Unpack(Reg(0x644c));
    // TAB color combine, decoded once. Operand selects 0..5 read primitive
    // alpha/RGB, texture alpha/RGB, then constant alpha/RGB; 6 and 7 also
    // read constant RGB.
    struct CombineOperand {
        u32 group = 0;
        bool per_channel = false;
    };
    const auto combine_operand = [](u32 select) {
        const u32 clamped = std::min(select, 5U);
        return CombineOperand{clamped >> 1U, (clamped & 1U) != 0};
    };
    const u32 combine_mode = (tab >> 9U) & 3U;
    const bool combine_multiply = (tab & 0x20000U) != 0;
    const CombineOperand combine_first = combine_operand(tab & 7U),
                         combine_second = combine_operand((tab >> 3U) & 7U),
                         combine_third = combine_operand((tab >> 6U) & 7U);
    const bool perspective_correct = (Reg(0x4000) & 4U) == 0;
    const int scissor_x0 = static_cast<int>((Reg(0x801c) >> 16U) & 2047U);
    const int scissor_x1 = static_cast<int>(Reg(0x801c) & 2047U);
    const int scissor_y0 = static_cast<int>((Reg(0x8020) >> 16U) & 2047U);
    const int scissor_y1 = static_cast<int>(Reg(0x8020) & 2047U);
    const u32 color_stride = Reg(0x802c) & 2047U;
    const bool color_32bpp = (Reg(0x8024) & 1U) != 0;
    const u32 color_base = 0x40000000U | (Reg(0x8028) & 0x3fffffffU);
    const u32 color_mask = user & 15U;
    const bool color_dma_write = (Reg(0x8000) & 1U) != 0;
    const bool depth_enabled = (control0 & 16U) == 0 && (user & 0x600U) != 0;
    const bool depth_dma_read = (Reg(0x8000) & 8U) != 0;
    const bool depth_dma_write = (Reg(0x8000) & 4U) != 0;
    const bool depth_write = (user & 0x200U) != 0;
    const bool depth_test = (user & 0x400U) != 0;
    const int depth_x = Signed12(Reg(0x8048) >> 16U);
    const int depth_y = Signed12(Reg(0x8048));
    const u32 depth_width = (Reg(0x804c) >> 16U) & 2047U, depth_height = Reg(0x804c) & 2047U;
    const u32 depth_base = 0x40000000U | (Reg(0x8044) & 0x3fffffffU);
    const u32 depth_control = Reg(0x8040);
    const bool blend_enabled = (user & 0x40U) != 0 && (control0 & 8U) == 0;
    const bool flat_color =
        std::isfinite(a.r) && std::isfinite(a.g) && std::isfinite(a.b) && std::isfinite(a.a) &&
        a.r == b.r && a.r == c.r && a.g == b.g && a.g == c.g &&
        a.b == b.b && a.b == c.b && a.a == b.a && a.a == c.a;
    const auto raster_start_cycles = work_cycles_;
    const auto raster_start_time = raster_stats_enabled_
                                       ? std::chrono::steady_clock::now()
                                       : std::chrono::steady_clock::time_point{};
    const u32 alpha_clamp_ctl = Reg(0x8074);
    const u32 source_base = 0x40000000U | (Reg(0x8034) & 0x3fffffffU);
    const bool source_32bpp = (Reg(0x8030) & 1U) != 0;
    const u32 source_stride = Reg(0x8038) & 2047U;
    const int source_x = Signed12(Reg(0x803c) >> 16U);
    const int source_y = Signed12(Reg(0x803c));
    const bool source_dma_read = (Reg(0x8000) & 2U) != 0;
    const Color light_constant = Unpack(Reg(0x8054));
    const u32 ac_control = Reg(0x8058), bc_control = Reg(0x8064);
    const Color ac_constant = Unpack(Reg(0x805c)), ac_ssb_constant = Unpack(Reg(0x8060));
    const Color bc_constant = Unpack(Reg(0x8068)), bc_ssb_constant = Unpack(Reg(0x806c));
    const u32 blend_control = Reg(0x8070);
    // Decode triangle-constant blend controls before entering the pixel loop.
    const bool ac_ssb = ((ac_control >> 2U) & 3U) == 1;
    const bool bc_ssb = ((bc_control >> 2U) & 3U) == 1;
    const u32 op = (blend_control >> 3U) & 31U;
    // The blend truth table is triangle-constant. Bits 0..3 of a
    // bitwise op are the four select combinations, so the byte
    // blend can be applied with masks instead of a bit loop.
    const u32 truth0 = (op & 1U) != 0 ? 0xFFU : 0U;
    const u32 truth1 = (op & 2U) != 0 ? 0xFFU : 0U;
    const u32 truth2 = (op & 4U) != 0 ? 0xFFU : 0U;
    const u32 truth3 = (op & 8U) != 0 ? 0xFFU : 0U;
    const bool blend_wrap = (op & 2U) != 0;
    // The divisor is 1, 2 or 4, so multiplying by its exact
    // reciprocal is bit-identical to dividing.
    const float blend_scale =
        1.0F / static_cast<float>(1U << std::min(blend_control & 7U, 2U));
    const u32 ac_select = (ac_control >> 6U) & 3U, ac_coef = (ac_control >> 1U) & 0x19U;
    const u32 bc_select = (bc_control >> 6U) & 3U, bc_coef = (bc_control >> 1U) & 0x19U;
    // ALU 0x1a's truth table (1010) returns B's quantized byte regardless
    // of A. B control 0x20 selects source RGB times the constant selected by
    // fragment SSB; ALU control 0xd0 has no output scaling. Preserve the
    // multiply -> Byte -> unit conversion, even when the constant is 1.
    const bool source_copy_blend = raster_fast_path_enabled_ && blend_enabled &&
                                   bc_control == 0x20U && blend_control == 0xd0U;
    const u32 dsb_control = Reg(0x8050);
    const u32 alpha_select = Reg(0x8078) & 15U;
    const u32 alpha_constant = Reg(0x807c);
    u32 status_flags = 0, interrupt_flags = 0;
    // Finite, equal vertex colors have zero interpolation slopes. Bounding
    // the area keeps the reference weights finite, so those zero slopes
    // cannot turn into NaNs through infinity * zero. Texture coordinates and
    // depth still need their own interpolation; source reads/blending remain
    // per pixel even when the primitive RGBA is constant.
    const bool reuse_primitive = raster_fast_path_enabled_ && flat_color && area >= 1.0F;
    const Color constant_primitive{a.r, a.g, a.b, a.a};
    const bool needs_weights = !reuse_primitive || texture_enabled || depth_enabled;
    // A flat fragment with no texture, depth, source read or discard has the
    // same shader result at every sample (including constant-only blending).
    // Let the reference pipeline shade/pack the first surviving sample, then
    // reuse that value. Keep coverage, scissoring and memory accesses in
    // their original order. Requiring area >= 1 bounds the barycentric
    // weights away from overflow: an infinite weight times a zero slope would
    // otherwise make even a finite flat attribute NaN in the reference path.
    const bool flat_fill = reuse_primitive &&
                           !texture_enabled && !depth_enabled && (user & 0x20U) == 0 &&
                           (discard & 7U) == 0 && color_mask == 15U;
    bool flat_pixel_ready = false;
    u32 flat_pixel = 0;
    // Bulldog's depth cells use the 3DO TE block-fix representation described
    // in WO1996036011A1, tables II/III: 2 range bits and a 14-bit significand.
    // Setup selects one range for all three vertices, retaining up to nine
    // additional bits of precision for small reciprocal depths.
    const float max_w = std::max({Unit(a.w), Unit(b.w), Unit(c.w)});
    const u32 depth_range = !perspective || max_w >= 0.125F ? 0U
                            : max_w >= 0.015625F            ? 1U
                            : max_w >= 0.001953125F         ? 2U
                                                            : 3U;
    const float depth_scale = static_cast<float>(1U << (14U + depth_range * 3U));
    auto depth_value = [](u16 cell) {
        return static_cast<u32>(cell & 0x3fffU) << (9U - 3U * (cell >> 14U));
    };
    auto top = [](const Vertex& p, const Vertex& q) {
        return q.y < p.y || (q.y == p.y && q.x > p.x);
    };
    const bool fast_addresses = raster_fast_path_enabled_;
    const u32 color_bytes = color_32bpp ? 4U : 2U;
    const u32 source_bytes = source_32bpp ? 4U : 2U;
    const bool source_enabled = (user & 0x20U) != 0;
    const int source_first_x = std::max(x0, -source_x);
    const int depth_first_x = std::max(x0, -depth_x);
    const int depth_end_x = std::min(x1, static_cast<int>(depth_width) - depth_x);
    const bool depth_snoop_write = depth_write && depth_dma_write;
    constexpr u32 source_mirror = 0x01000000U;
    // A sample is covered when no edge rejects it. The test below is the
    // reference rule; spans only skip samples it would reject.
    const bool top_bc = top(b, c), top_ca = top(c, a), top_ab = top(a, b);
    auto passes = [&](const Vertex& p, const Vertex& q, bool top_pq, int x, float py) {
        const float e = edge(p, q, static_cast<float>(x), py);
        return !(e < 0) && !(e == 0 && !top_pq);
    };
    // Each edge value is (q.x-p.x)*(py-p.y) - (q.y-p.y)*(px-p.x). With
    // contraction disabled every operation is a correctly rounded, monotonic
    // function of px, so along a scanline an edge passes a prefix or a suffix
    // of the samples. Binary-search each boundary with the exact same test,
    // narrowing [lo, hi) to the samples all three edges accept.
    auto narrow = [&](int& lo, int& hi, const Vertex& p, const Vertex& q, bool top_pq,
                      float py) {
        if (lo >= hi) return;
        const bool first = passes(p, q, top_pq, lo, py);
        const bool last = passes(p, q, top_pq, hi - 1, py);
        if (first && last) return;
        if (!first && !last) {
            hi = lo;
            return;
        }
        int pass_x = first ? lo : hi - 1, fail_x = first ? hi - 1 : lo;
        while (pass_x - fail_x > 1 || fail_x - pass_x > 1) {
            const int mid = pass_x + (fail_x - pass_x) / 2;
            if (passes(p, q, top_pq, mid, py)) pass_x = mid;
            else fail_x = mid;
        }
        if (first) hi = fail_x;
        else lo = pass_x;
    };
    const bool coverage_spans = raster_fast_path_enabled_;
    // With a constant untextured fragment and every color channel written,
    // the packed pixel is a pure function of the raw source pixel: the
    // discard test, blend, DSB and alpha selection read only the fragment,
    // the source and triangle constants. Remember results per source value;
    // reads, DMA notifications and writes still happen at every sample.
    const bool memo_blend = raster_fast_path_enabled_ && reuse_primitive && !texture_enabled &&
                            source_enabled && color_mask == 15U;
    if (memo_blend) {
        if (blend_memo_.empty()) blend_memo_.resize(kBlendMemoEntries);
        if (++blend_memo_stamp_ == 0) {
            std::fill(blend_memo_.begin(), blend_memo_.end(), BlendMemoEntry{});
            blend_memo_stamp_ = 1;
        }
    }
    // Fast-path spans interpolate every attribute in separate loops with no
    // memory side effects or early exits, which compilers can vectorize. A
    // SIMD lane performs the same correctly rounded operations, in the same
    // order, as the per-sample reference (contraction and fast-math are off
    // project-wide), so the values are bit-identical. Samples the shading
    // loop later rejects merely have unused entries.
    const bool attribute_pass = coverage_spans && needs_weights;
    const bool perspective_divide = perspective && perspective_correct;
    float* span_wb = nullptr;
    if (attribute_pass) {
        if (span_attributes_.empty())
            span_attributes_.resize(kMaxSpanPixels * kSpanAttributeCount);
        span_wb = span_attributes_.data();
    }
    float* const span_wc = span_wb + (attribute_pass ? kMaxSpanPixels : 0U);
    float* const span_w = span_wc + (attribute_pass ? kMaxSpanPixels : 0U);
    float* const span_u = span_w + (attribute_pass ? kMaxSpanPixels : 0U);
    float* const span_v = span_u + (attribute_pass ? kMaxSpanPixels : 0U);
    float* const span_footprint = span_v + (attribute_pass ? kMaxSpanPixels : 0U);
    float* const span_r = span_footprint + (attribute_pass ? kMaxSpanPixels : 0U);
    float* const span_g = span_r + (attribute_pass ? kMaxSpanPixels : 0U);
    float* const span_b = span_g + (attribute_pass ? kMaxSpanPixels : 0U);
    float* const span_a = span_b + (attribute_pass ? kMaxSpanPixels : 0U);
    // The reference interpolation: differences from the first vertex.
    const auto lerp = [](float wb, float wc, float av, float bv, float cv) {
        return av + (wb * (bv - av) + wc * (cv - av));
    };
    for (int y = y0; y < y1; ++y) {
        int span_x0 = x0, span_x1 = x1;
        if (coverage_spans) {
            const float py = static_cast<float>(y);
            narrow(span_x0, span_x1, b, c, top_bc, py);
            narrow(span_x0, span_x1, c, a, top_ca, py);
            narrow(span_x0, span_x1, a, b, top_ab, py);
            if (span_x0 >= span_x1) continue;
        }
        if (attribute_pass) {
            const float py = static_cast<float>(y);
            const int count = span_x1 - span_x0;
            for (int i = 0; i < count; ++i) {
                const float px = static_cast<float>(span_x0 + i);
                const float wb = edge(c, a, px, py) / area, wc = edge(a, b, px, py) / area;
                span_wb[i] = wb;
                span_wc[i] = wc;
                span_w[i] = lerp(wb, wc, a.w, b.w, c.w);
            }
            if (texture_enabled && perspective_divide) {
                for (int i = 0; i < count; ++i) {
                    // The shading loop skips samples whose W is zero or not
                    // finite before reading these quotients.
                    const float wb = span_wb[i], wc = span_wc[i], w = span_w[i];
                    const float u = lerp(wb, wc, a.u, b.u, c.u) / w,
                                v = lerp(wb, wc, a.v, b.v, c.v) / w;
                    const float next_w = w + dw_dx;
                    const float next_u = lerp(wb, wc, a.u, b.u, c.u) + du_dx,
                                next_v = lerp(wb, wc, a.v, b.v, c.v) + dv_dx;
                    const float divisor = next_w != 0 ? next_w : 1.0F;
                    span_u[i] = u;
                    span_v[i] = v;
                    span_footprint[i] = std::max(std::abs(next_u / divisor - u),
                                                 std::abs(next_v / divisor - v));
                }
            } else if (texture_enabled) {
                for (int i = 0; i < count; ++i) {
                    const float wb = span_wb[i], wc = span_wc[i];
                    const float u = lerp(wb, wc, a.u, b.u, c.u), v = lerp(wb, wc, a.v, b.v, c.v);
                    span_u[i] = u;
                    span_v[i] = v;
                    span_footprint[i] =
                        std::max(std::abs(u + du_dx - u), std::abs(v + dv_dx - v));
                }
            }
            if (!reuse_primitive) {
                for (int i = 0; i < count; ++i) {
                    const float wb = span_wb[i], wc = span_wc[i];
                    span_r[i] = lerp(wb, wc, a.r, b.r, c.r);
                    span_g[i] = lerp(wb, wc, a.g, b.g, c.g);
                    span_b[i] = lerp(wb, wc, a.b, b.b, c.b);
                    span_a[i] = lerp(wb, wc, a.a, b.a, c.a);
                }
            }
        }
        // Unsigned arithmetic preserves the reference address wrap, including
        // negative source/depth offsets. Keep coordinate validity checks at
        // the access sites; these bases alone do not authorize a bus access.
        const u32 color_row = color_base + static_cast<u32>(y) * color_stride * color_bytes;
        const int zy = y + depth_y, sy = y + source_y;
        const u32 depth_row =
            depth_base + (static_cast<u32>(zy) * depth_width +
                          static_cast<u32>(depth_x)) * 2U;
        u32 source_row =
            source_base + (static_cast<u32>(sy) * source_stride +
                           static_cast<u32>(source_x)) * source_bytes;
        PixelSpan color_span, depth_span, source_span;
        if (fast_addresses) {
            color_span = ResolvePixelSpan(bus_, color_row, x0, x1, color_bytes);
            if (depth_enabled && static_cast<u32>(zy) < depth_height)
                depth_span = ResolvePixelSpan(bus_, depth_row, depth_first_x, depth_end_x, 2U);
            if (source_enabled && sy >= 0) {
                source_span = ResolvePixelSpan(bus_, source_row, source_first_x, x1, source_bytes);
                const u32 first = source_span.address;
                // Apply Portfolio's 16 MiB workaround to the entire span
                // only if the first pixel is outside RAM and the span stays
                // in the same bank. Otherwise resolve the mirror per pixel.
                if (!source_span.data && (first & source_mirror) != 0 &&
                    (first >> 24U) == ((first + source_span.size - 1U) >> 24U) &&
                    !bus_.SdramPointer(first, source_bytes)) {
                    if (u8* mirror = bus_.SdramPointer(first - source_mirror, source_span.size)) {
                        source_span = {mirror, first - source_mirror, source_span.size};
                        source_row -= source_mirror;
                    }
                }
            }
        }
        // A scanline can contain rejected fragments, and its buffers may
        // alias. Only bypass the bus when all accesses stay in RAM and no
        // snoop can alter memory or cache state. This keeps writebacks at
        // their original pixel when they can affect a later fragment.
        const bool direct = color_span.data != nullptr &&
                            color_span.CanAccessDirectly(bus_, color_dma_write, true) &&
                            depth_span.CanAccessDirectly(bus_, depth_dma_read || depth_snoop_write,
                                                        depth_snoop_write) &&
                            source_span.CanAccessDirectly(bus_, source_dma_read, false);
        u32 direct_writes = 0;
        const auto write_color = [&](u8* cell, u32 addr, u32 value) {
            if (cell) {
                if (color_32bpp) WriteBe32(cell, value);
                else WriteBe16(cell, static_cast<u16>(value));
                direct_writes += color_dma_write ? 2U : 1U;
            } else {
                if (color_32bpp) bus_.Write32(addr, value);
                else bus_.Write16(addr, static_cast<u16>(value));
            }
        };
        for (int x = span_x0; x < span_x1; ++x) {
            // CLT coordinates put integer positions at sample centers.
            // Frame2D emits a point as (x,y), (x+1,y), (x,y+1).
            const float px = static_cast<float>(x), py = static_cast<float>(y);
            const float ea = edge(b, c, px, py), eb = edge(c, a, px, py), ec = edge(a, b, px, py);
            if (!coverage_spans &&
                (ea < 0 || eb < 0 || ec < 0 || (ea == 0 && !top_bc) || (eb == 0 && !top_ca) ||
                 (ec == 0 && !top_ab)))
                continue;
            // One covered sample per Bulldog clock. Rendering remains an
            // atomic deterministic operation; its pipeline latency gates the
            // next CLT word and all subsequent completion interrupts.
            work_cycles_ += 2;
            const bool inside = x >= scissor_x0 && x < scissor_x1 && y >= scissor_y0 &&
                                y < scissor_y1;
            if (((user & 0x100U) != 0 && inside) || ((user & 0x80U) != 0 && !inside)) {
                status_flags |= 0x4000;
                interrupt_flags |= 0x800;
                continue;
            }
            const u32 color_offset = static_cast<u32>(x - x0) * color_bytes;
            u8* color_cell = direct ? color_span.data + color_offset : nullptr;
            const u32 addr = fast_addresses
                                 ? color_row + static_cast<u32>(x) * color_bytes
                                 : color_base + (static_cast<u32>(y) * color_stride +
                                                 static_cast<u32>(x)) * color_bytes;
            if (flat_pixel_ready) {
                if (!color_cell && color_dma_write) bus_.DmaWrite(addr, color_bytes);
                write_color(color_cell, addr, flat_pixel);
                status_flags |= 1;
                continue;
            }
            const std::size_t lane = static_cast<std::size_t>(x - span_x0);
            const float wb = attribute_pass ? 0.0F : needs_weights ? eb / area : 0.0F;
            const float wc = attribute_pass ? 0.0F : needs_weights ? ec / area : 0.0F;
            // Interpolate the differences from the first vertex. A flat
            // attribute then has zero slope and remains exact across a span.
            auto interp = [&](float av, float bv, float cv) { return lerp(wb, wc, av, bv, cv); };
            const Color prim = reuse_primitive ? constant_primitive
                               : attribute_pass
                                   ? Color{span_r[lane], span_g[lane], span_b[lane], span_a[lane]}
                                   : Color{interp(a.r, b.r, c.r), interp(a.g, b.g, c.g),
                                           interp(a.b, b.b, c.b), interp(a.a, b.a, c.a)};
            Color out = prim;
            const float w = attribute_pass ? span_w[lane] : interp(a.w, b.w, c.w);
            if (texture_enabled) {
                float u, v, footprint;
                if (perspective_divide && (!std::isfinite(w) || w == 0))
                    continue;
                if (attribute_pass) {
                    u = span_u[lane];
                    v = span_v[lane];
                    footprint = span_footprint[lane];
                } else {
                    u = interp(a.u, b.u, c.u);
                    v = interp(a.v, b.v, c.v);
                    float next_u = u + du_dx, next_v = v + dv_dx;
                    if (perspective_divide) {
                        u /= w;
                        v /= w;
                        const float next_w = w + dw_dx;
                        if (next_w != 0) {
                            next_u /= next_w;
                            next_v /= next_w;
                        }
                    }
                    footprint = std::max(std::abs(next_u - u), std::abs(next_v - v));
                }
                const Color tex = Texture(u, v, footprint, texture_state);
                const Color& constant = tex[4] != 0 ? texture_constant1 : texture_constant0;
                if (!raster_fast_path_enabled_) {
                    // Reference TAB combine, decoded per sample.
                    auto select = [&](u32 s, u32 ch) {
                        switch (s) {
                        case 0:
                            return prim[3];
                        case 1:
                            return prim[ch];
                        case 2:
                            return tex[3];
                        case 3:
                            return tex[ch];
                        case 4:
                            return constant[3];
                        default:
                            return constant[ch];
                        }
                    };
                    for (u32 ch = 0; ch < 3; ++ch) {
                        const u32 mode = (tab >> 9U) & 3U;
                        const float first = select(tab & 7U, ch),
                                    second = select((tab >> 3U) & 7U, ch),
                                    third = select((tab >> 6U) & 7U, ch);
                        out[ch] = mode == 0               ? prim[ch]
                                  : mode == 1             ? tex[ch]
                                  : (tab & 0x20000U) != 0 ? first * second
                                                          : first * (1 - third) + second * third;
                    }
                } else if (combine_mode == 1U) {
                    for (u32 ch = 0; ch < 3; ++ch) out[ch] = tex[ch];
                } else if (combine_mode >= 2U) {
                    const Color* const groups[3] = {&prim, &tex, &constant};
                    auto pick = [&](CombineOperand operand, u32 ch) {
                        return (*groups[operand.group])[operand.per_channel ? ch : 3U];
                    };
                    for (u32 ch = 0; ch < 3; ++ch) {
                        const float first = pick(combine_first, ch), second = pick(combine_second, ch);
                        if (combine_multiply) {
                            out[ch] = first * second;
                        } else {
                            const float third = pick(combine_third, ch);
                            out[ch] = first * (1 - third) + second * third;
                        }
                    }
                } // Mode 0 keeps the primitive color already in out.
                out[4] = tex[4];
                const u32 am = (tab >> 15U) & 3U;
                auto as = [&](u32 s) { return s == 0 ? prim[3] : s == 1 ? tex[3] : constant[3]; };
                out[3] = am == 0   ? prim[3]
                         : am == 1 ? tex[3]
                                   : as((tab >> 11U) & 3U) * as((tab >> 13U) & 3U);
            }
            if (((discard & 4U) != 0 && out[4] == 0) || ((discard & 1U) != 0 && out[3] <= 0) ||
                ((discard & 2U) != 0 && out[0] == 0 && out[1] == 0 && out[2] == 0))
                continue;
            if (depth_enabled) {
                const int zx = x + depth_x;
                if (zx < 0 || zy < 0 || static_cast<u32>(zx) >= depth_width ||
                    static_cast<u32>(zy) >= depth_height) {
                    if ((discard & 8U) != 0)
                        continue;
                } else {
                    const u32 za =
                        fast_addresses
                            ? depth_row + static_cast<u32>(x) * 2U
                            : depth_base + (static_cast<u32>(zy) * depth_width + static_cast<u32>(zx)) * 2U;
                    const u32 significand =
                        static_cast<u32>(std::min(Unit(w) * depth_scale, 16383.0F));
                    const u16 z = static_cast<u16>((depth_range << 14U) | significand);
                    u8* cell = direct ? depth_span.data + static_cast<u32>(x - depth_first_x) * 2U
                                      : nullptr;
                    if (!cell && depth_dma_read) bus_.DmaRead(za, 2);
                    const u32 incoming = depth_value(z);
                    const u32 stored = depth_value(cell ? ReadBe16(cell) : bus_.Read16(za));
                    // Compare represented reciprocal depths. A larger 1/W
                    // is closer, so it uses the DBZCNTL "smaller Z" bits.
                    const u32 shift = incoming > stored ? 0U : incoming == stored ? 2U : 4U;
                    if (depth_write && ((depth_control >> (shift + 1U)) & 1U) != 0) {
                        if (cell) {
                            WriteBe16(cell, z);
                            direct_writes += depth_dma_write ? 2U : 1U;
                        } else {
                            if (depth_dma_write) bus_.DmaWrite(za, 2);
                            bus_.Write16(za, z);
                        }
                    }
                    if (depth_test && ((depth_control >> shift) & 1U) == 0)
                        continue;
                }
            }
            Color src{};
            BlendMemoEntry* memo_entry = nullptr;
            if (source_enabled) {
                const int sx = x + source_x;
                if (sx >= 0 && sy >= 0) {
                    u32 raw;
                    if (direct) {
                        const u8* cell =
                            source_span.data + static_cast<u32>(x - source_first_x) * source_bytes;
                        raw = source_32bpp ? ReadBe32(cell) : ReadBe16(cell);
                    } else {
                        u32 sa = fast_addresses
                                     ? source_row + static_cast<u32>(x) * source_bytes
                                     : source_base + (static_cast<u32>(sy) * source_stride +
                                                      static_cast<u32>(sx)) * source_bytes;
                        if (!source_span.data && (sa & source_mirror) != 0 &&
                            !bus_.SdramPointer(sa, source_bytes) &&
                            bus_.SdramPointer(sa - source_mirror, source_bytes))
                            sa -= source_mirror;
                        if (source_dma_read) bus_.DmaRead(sa, source_bytes);
                        raw = source_32bpp ? bus_.Read32(sa) : bus_.Read16(sa);
                    }
                    if (memo_blend) {
                        memo_entry = &blend_memo_[BlendMemoSlot(raw)];
                        if (memo_entry->stamp == blend_memo_stamp_ && memo_entry->key == raw) {
                            if (!color_cell && color_dma_write) bus_.DmaWrite(addr, color_bytes);
                            write_color(color_cell, addr, memo_entry->value);
                            status_flags |= 1;
                            continue;
                        }
                        memo_entry->key = raw;
                        memo_entry->stamp = 0;
                    }
                    src = source_32bpp ? Unpack(raw) : Unpack16(static_cast<u16>(raw));
                }
            }
            // DBSRCALPHACNTL independently clamps zero, fractional and one
            // source-alpha values before they reach either multiplier.
            const u32 alpha_class = src[3] <= 0 ? 0U : src[3] >= 1 ? 4U : 2U;
            const u32 alpha_clamp = (alpha_clamp_ctl >> alpha_class) & 3U;
            if (alpha_clamp == 1U)
                src[3] = 1;
            else if (alpha_clamp == 2U)
                src[3] = 0;
            const float texture_alpha = out[3];
            if (source_copy_blend) {
                const Color& factor = out[4] != 0 ? bc_ssb_constant : bc_constant;
                for (u32 ch = 0; ch < 3; ++ch)
                    out[ch] = kUnit255[Byte(src[ch] * factor[ch])];
            } else if (blend_enabled) {
                const bool assb = ac_ssb ? src[4] != 0 : out[4] != 0;
                const bool bssb = bc_ssb ? src[4] != 0 : out[4] != 0;
                const Color& ac = assb ? ac_ssb_constant : ac_constant;
                const Color& bc = bssb ? bc_ssb_constant : bc_constant;
                for (u32 ch = 0; ch < 3; ++ch) {
                    auto mult = [&](u32 sel, u32 coef, bool side) {
                        float input = sel == 0   ? (side ? out[ch] : src[ch])
                                      : sel == 1 ? light_constant[ch]
                                      : sel == 2 ? 1 - (side ? src[ch] : out[ch])
                                      : side     ? out[3]
                                                 : src[3];
                        float factor = (coef & 0x18U) == 0    ? out[3]
                                       : (coef & 0x18U) == 8  ? src[3]
                                       : (coef & 0x18U) == 16 ? (side ? ac[ch] : bc[ch])
                                       : side                 ? src[ch]
                                                              : out[ch];
                        if ((coef & 1U) != 0)
                            factor = 1 - factor;
                        return input * factor;
                    };
                    const float av = mult(ac_select, ac_coef, true), bv = mult(bc_select, bc_coef, false);
                    out[ch] = op == 0x1c             ? av
                              : op == 0x1a           ? bv
                              : op == 0x10           ? 0
                              : op == 0x1f           ? 1
                              : op == 8 || op == 10  ? av - bv
                              : op == 12 || op == 14 ? bv - av
                                                     : av + bv;
                    if (op >= 16U) {
                        const u32 ai = Byte(av), bi = Byte(bv);
                        const u32 m00 = (~ai & ~bi) & 0xFFU;
                        const u32 m01 = (~ai & bi) & 0xFFU;
                        const u32 m10 = (ai & ~bi) & 0xFFU;
                        const u32 m11 = (ai & bi) & 0xFFU;
                        const u32 result = (m00 & truth0) | (m01 & truth1) |
                                           (m10 & truth2) | (m11 & truth3);
                        out[ch] = kUnit255[result];
                    } else if (blend_wrap) {
                        const int integer = static_cast<int>(
                            (std::isfinite(out[ch]) ? std::clamp(out[ch], -2.0F, 2.0F) : 0.0F) *
                            255.0F);
                        out[ch] = static_cast<float>(static_cast<u32>(integer) & 255U) / 255.0F;
                    }
                    out[ch] *= blend_scale;
                }
            }
            const bool dsb = (dsb_control & 3U) == 0   ? out[4] != 0
                             : (dsb_control & 3U) == 1 ? (dsb_control & 4U) != 0
                                                       : (dsb_control & 3U) == 2 && src[4] != 0;
            if (alpha_select == 1U || alpha_select == 9U) {
                const bool ssb = alpha_select == 9U ? src[4] != 0 : out[4] != 0;
                out[3] = kUnit255[(alpha_constant >> (ssb ? 0U : 16U)) & 255U];
            } else
                out[3] = alpha_select == 2U ? src[3] : alpha_select == 3U ? out[0] : texture_alpha;
            if (!color_cell && color_dma_write) bus_.DmaWrite(addr, color_bytes);
            if (color_32bpp) {
                u32 val;
                if (color_mask == 15U) {
                    val = (Byte(out[0]) << 16U) | (Byte(out[1]) << 8U) | Byte(out[2]) |
                          ((static_cast<u32>(Unit(out[3]) * 127.0F) | (dsb ? 128U : 0U)) << 24U);
                } else {
                    val = color_cell ? ReadBe32(color_cell) : bus_.Read32(addr);
                    for (u32 ch = 0; ch < 4; ++ch) {
                        const u32 bit = ch == 3 ? 8U : 4U >> ch,
                                  shift = ch == 3 ? 24U : 16U - ch * 8U;
                        if ((color_mask & bit) != 0)
                            val = (val & ~(255U << shift)) |
                                  ((ch == 3 ? (static_cast<u32>(Unit(out[ch]) * 127.0F) |
                                               (dsb ? 128U : 0U))
                                            : Byte(out[ch]))
                                   << shift);
                    }
                }
                write_color(color_cell, addr, val);
                if (memo_entry) {
                    memo_entry->value = val;
                    memo_entry->stamp = blend_memo_stamp_;
                }
                if (flat_fill) {
                    flat_pixel = val;
                    flat_pixel_ready = true;
                }
            } else {
                u32 val;
                if (color_mask == 15U) {
                    val = ((Byte(out[0]) >> 3U) << 10U) | ((Byte(out[1]) >> 3U) << 5U) |
                          (Byte(out[2]) >> 3U) | (dsb ? 0x8000U : 0U);
                } else {
                    val = color_cell ? ReadBe16(color_cell) : bus_.Read16(addr);
                    for (u32 ch = 0; ch < 3; ++ch)
                        if ((color_mask & (4U >> ch)) != 0) {
                            const u32 shift = 10U - ch * 5U;
                            val = (val & ~(31U << shift)) | ((Byte(out[ch]) >> 3U) << shift);
                        }
                    if ((color_mask & 8U) != 0) {
                        val = (val & 0x7fffU) | (dsb ? 0x8000U : 0U);
                    }
                }
                write_color(color_cell, addr, val);
                if (memo_entry) {
                    memo_entry->value = val;
                    memo_entry->stamp = blend_memo_stamp_;
                }
                if (flat_fill) {
                    flat_pixel = val;
                    flat_pixel_ready = true;
                }
            }
            status_flags |= 1;
        }
        bus_.RecordSdramWrites(direct_writes);
    }
    Reg(0x8010) |= status_flags;
    Reg(0x24) |= interrupt_flags;
    if (raster_stats_enabled_) {
        const u64 covered = (work_cycles_ - raster_start_cycles) / 2U;
        const auto host_ns = static_cast<u64>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - raster_start_time)
                .count());
        raster_stats_.host_ns += host_ns;
        const u32 mode = (texture_enabled ? kRasterTextured : 0U) |
                         (blend_enabled ? kRasterBlended : 0U) |
                         (depth_enabled ? kRasterDepth : 0U) |
                         ((user & 0x20U) != 0 ? kRasterSourceRead : 0U) |
                         (flat_color ? kRasterFlatColor : 0U);
        ++raster_stats_.triangles;
        raster_stats_.covered_pixels += covered;
        if (flat_fill) {
            ++raster_stats_.fast_path_triangles;
            raster_stats_.fast_path_pixels += covered;
        }
        raster_stats_.bounding_box_pixels +=
            static_cast<u64>(std::max(x1 - x0, 0)) * static_cast<u64>(std::max(y1 - y0, 0));
        ++raster_stats_.modes[mode].triangles;
        raster_stats_.modes[mode].covered_pixels += covered;
        raster_stats_.modes[mode].host_ns += host_ns;
        if (blend_enabled) {
            auto& blend = raster_stats_.blends[{ac_control, bc_control, blend_control}];
            ++blend.triangles;
            blend.covered_pixels += covered;
            blend.host_ns += host_ns;
            if (!flat_fill) blend.general_covered_pixels += covered;
            if (source_copy_blend && !flat_fill) blend.specialized_covered_pixels += covered;
        }
    }
}
} // namespace m2
