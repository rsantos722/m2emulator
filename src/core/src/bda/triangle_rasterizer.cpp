#include "m2/bda/triangle_engine.h"
#include "m2/bus/address_bus.h"

#include <algorithm>
#include <cmath>
namespace m2 {
namespace {
float Unit(float f) {
    return std::isfinite(f) ? std::clamp(f, 0.0F, 1.0F) : 0.0F;
}
u32 Byte(float f) {
    return static_cast<u32>(Unit(f) * 255.0F + 0.5F);
}
std::array<float, 5> Unpack(u32 v) {
    return {static_cast<float>((v >> 16U) & 255U) / 255.0F,
            static_cast<float>((v >> 8U) & 255U) / 255.0F, static_cast<float>(v & 255U) / 255.0F,
            static_cast<float>((v >> 24U) & 127U) / 127.0F, static_cast<float>(v >> 31U)};
}
std::array<float, 5> Unpack16(u16 v) {
    return {static_cast<float>((v >> 10U) & 31U) / 31.0F,
            static_cast<float>((v >> 5U) & 31U) / 31.0F, static_cast<float>(v & 31U) / 31.0F, 1.0F,
            static_cast<float>(v >> 15U)};
}
int Signed12(u32 v) {
    const int n = static_cast<int>(v & 4095U);
    return n >= 2048 ? n - 4096 : n;
}
} // namespace
TriangleEngine::Color TriangleEngine::Texture(float u, float v, float footprint) const {
    auto reg = [&](u32 r) { return registers_[r / 4U]; };
    const u32 format = reg(0x643c), cd = format & 15U, ad = (format >> 4U) & 15U;
    const bool literal = (format & 0x1000U) != 0, color = (format & 0x400U) != 0,
               alpha = (format & 0x800U) != 0, ssb = (format & 0x200U) != 0;
    const u32 bits = (color ? cd * (literal ? 3U : 1U) : 0U) + (alpha ? ad : 0U) + (ssb ? 1U : 0U);
    const u32 umax = (reg(0x642c) >> 16U) & 1023U, vmax = reg(0x642c) & 1023U;
    const u32 umask = (reg(0x6430) >> 16U) & 1023U, vmask = reg(0x6430) & 1023U;
    const u32 lod = std::min(reg(0x6408) & 15U, 3U);
    // UVMAX describes the coarsest level, while a wrap mask describes the
    // finest level's period (CLT_CreateTxLoadCommandListMMDMA). Scale the
    // clamping bound before intersecting it with the mask.
    const u32 width = std::min((umax + 1U) << lod, umask + 1U);
    const u32 height = std::min((vmax + 1U) << lod, vmask + 1U);
    auto sample = [&](int x, int y, u32 level) {
        const u32 level_width = std::max(width >> level, 1U);
        const u32 level_height = std::max(height >> level, 1U);
        const u32 tx = std::min(static_cast<u32>(x) & (umask >> level), level_width - 1U);
        const u32 ty = std::min(static_cast<u32>(y) & (vmask >> level), level_height - 1U);
        u32 at = (reg(0x6414 + level * 4U) * 8U) + (ty * level_width + tx) * bits;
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
        const u32 sb = ssb ? read(1) : 0, av = alpha ? read(ad) : 0;
        Color tex{1, 1, 1, 1, 0};
        u32 index = 0;
        auto scale = [](u32 val, u32 n) {
            return n == 0 ? 0.0F : static_cast<float>(val) / static_cast<float>((1U << n) - 1U);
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
        const Color pip = Unpack(reg(0x6000U + (((index + (reg(0x640c) & 255U)) & 255U) * 4U)));
        const Color constant = Unpack(reg(sb ? 0x6444 : 0x6440));
        const u32 pc = (reg(0x640c) >> 8U) & 7U, pa = (reg(0x640c) >> 11U) & 7U;
        for (u32 c = 0; c < 3; ++c)
            tex[c] = pc == 0 ? constant[c] : pc == 2 ? pip[c] : tex[c];
        tex[3] = pa == 0 ? constant[3] : pa == 2 ? pip[3] : tex[3];
        const u32 ps = (reg(0x640c) >> 14U) & 7U;
        tex[4] = ps == 0 ? constant[4] : ps == 2 ? pip[4] : tex[4];
        return tex;
    };
    if (!std::isfinite(u) || !std::isfinite(v) || std::abs(u) > 1048576.0F ||
        std::abs(v) > 1048576.0F)
        return Color{};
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
    const u32 filter = (reg(0x6408) >> filter_shift) & 7U;
    auto filtered = [&](u32 mip, bool bilinear) {
        const float scale = static_cast<float>(1U << mip);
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
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            // CLT coordinates put integer positions at sample centers.
            // Frame2D emits a point as (x,y), (x+1,y), (x,y+1).
            const float px = static_cast<float>(x), py = static_cast<float>(y);
            const float ea = edge(b, c, px, py), eb = edge(c, a, px, py), ec = edge(a, b, px, py);
            if (ea < 0 || eb < 0 || ec < 0 || (ea == 0 && !top(b, c)) || (eb == 0 && !top(c, a)) ||
                (ec == 0 && !top(a, b)))
                continue;
            // One covered sample per Bulldog clock. Rendering remains an
            // atomic deterministic operation; its pipeline latency gates the
            // next CLT word and all subsequent completion interrupts.
            work_cycles_ += 2;
            const bool inside = x >= static_cast<int>((Reg(0x801c) >> 16U) & 2047U) &&
                                x < static_cast<int>(Reg(0x801c) & 2047U) &&
                                y >= static_cast<int>((Reg(0x8020) >> 16U) & 2047U) &&
                                y < static_cast<int>(Reg(0x8020) & 2047U);
            if (((user & 0x100U) != 0 && inside) || ((user & 0x80U) != 0 && !inside)) {
                Reg(0x8010) |= 0x4000;
                Reg(0x24) |= 0x800;
                continue;
            }
            const float wb = eb / area, wc = ec / area;
            // Interpolate the differences from the first vertex. A flat
            // attribute then has zero slope and remains exact across a span.
            auto interp = [&](float av, float bv, float cv) {
                return av + (wb * (bv - av) + wc * (cv - av));
            };
            Color prim{interp(a.r, b.r, c.r), interp(a.g, b.g, c.g), interp(a.b, b.b, c.b),
                       interp(a.a, b.a, c.a)},
                out = prim;
            const float w = interp(a.w, b.w, c.w);
            if (textured && (Reg(0) & 2U) == 0 && (Reg(0x6408) & 0x2000U) != 0) {
                float u = interp(a.u, b.u, c.u), v = interp(a.v, b.v, c.v);
                float next_u = u + du_dx, next_v = v + dv_dx;
                if (perspective && (Reg(0x4000) & 4U) == 0) {
                    if (!std::isfinite(w) || w == 0)
                        continue;
                    u /= w;
                    v /= w;
                    const float next_w = w + dw_dx;
                    if (next_w != 0) {
                        next_u /= next_w;
                        next_v /= next_w;
                    }
                }
                const float footprint = std::max(std::abs(next_u - u), std::abs(next_v - v));
                const Color tex = Texture(u, v, footprint),
                            constant = Unpack(Reg(tex[4] != 0 ? 0x644c : 0x6448));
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
                    const float first = select(tab & 7U, ch), second = select((tab >> 3U) & 7U, ch),
                                third = select((tab >> 6U) & 7U, ch);
                    out[ch] = mode == 0               ? prim[ch]
                              : mode == 1             ? tex[ch]
                              : (tab & 0x20000U) != 0 ? first * second
                                                      : first * (1 - third) + second * third;
                }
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
            if ((Reg(0) & 16U) == 0 && (user & 0x600U) != 0) {
                const int zx = x + Signed12(Reg(0x8048) >> 16U), zy = y + Signed12(Reg(0x8048));
                const u32 zw = (Reg(0x804c) >> 16U) & 2047U, zh = Reg(0x804c) & 2047U;
                if (zx < 0 || zy < 0 || static_cast<u32>(zx) >= zw || static_cast<u32>(zy) >= zh) {
                    if ((discard & 8U) != 0)
                        continue;
                } else {
                    const u32 za = 0x40000000U | (Reg(0x8044) & 0x3fffffffU);
                    const u32 addr = za + (static_cast<u32>(zy) * zw + static_cast<u32>(zx)) * 2U;
                    const u32 significand =
                        static_cast<u32>(std::min(Unit(w) * depth_scale, 16383.0F));
                    const u16 z = static_cast<u16>((depth_range << 14U) | significand);
                    if ((Reg(0x8000) & 8U) != 0) bus_.DmaRead(addr, 2);
                    const u32 incoming = depth_value(z), stored = depth_value(bus_.Read16(addr));
                    // Compare represented reciprocal depths. A larger 1/W
                    // is closer, so it uses the DBZCNTL "smaller Z" bits.
                    const u32 shift = incoming > stored ? 0U : incoming == stored ? 2U : 4U;
                    if ((user & 0x200U) != 0 && ((Reg(0x8040) >> (shift + 1U)) & 1U) != 0) {
                        if ((Reg(0x8000) & 4U) != 0) bus_.DmaWrite(addr, 2);
                        bus_.Write16(addr, z);
                    }
                    if ((user & 0x400U) != 0 && ((Reg(0x8040) >> shift) & 1U) == 0)
                        continue;
                }
            }
            const u32 pixel = static_cast<u32>(y) * (Reg(0x802c) & 2047U) + static_cast<u32>(x);
            const bool bpp32 = (Reg(0x8024) & 1U) != 0;
            const u32 addr =
                (0x40000000U | (Reg(0x8028) & 0x3fffffffU)) + pixel * (bpp32 ? 4U : 2U);
            Color src{};
            if ((user & 0x20U) != 0) {
                const int sx = x + Signed12(Reg(0x803c) >> 16U), sy = y + Signed12(Reg(0x803c));
                if (sx >= 0 && sy >= 0) {
                    const u32 sp =
                        static_cast<u32>(sy) * (Reg(0x8038) & 2047U) + static_cast<u32>(sx);
                    const bool s32 = (Reg(0x8030) & 1U) != 0;
                    u32 sa = (0x40000000U | (Reg(0x8034) & 0x3fffffffU)) + sp * (s32 ? 4U : 2U);
                    // Portfolio's first-silicon workaround adds 16 MiB to DB source DMA
                    // addresses.
                    if (!bus_.SdramPointer(sa, s32 ? 4U : 2U) && (sa & 0x01000000U) != 0 &&
                        bus_.SdramPointer(sa & ~0x01000000U, s32 ? 4U : 2U))
                        sa &= ~0x01000000U;
                    if ((Reg(0x8000) & 2U) != 0) bus_.DmaRead(sa, s32 ? 4U : 2U);
                    src = s32 ? Unpack(bus_.Read32(sa)) : Unpack16(bus_.Read16(sa));
                }
            }
            // DBSRCALPHACNTL independently clamps zero, fractional and one
            // source-alpha values before they reach either multiplier.
            const u32 alpha_class = src[3] <= 0 ? 0U : src[3] >= 1 ? 4U : 2U;
            const u32 alpha_clamp = (Reg(0x8074) >> alpha_class) & 3U;
            if (alpha_clamp == 1U)
                src[3] = 1;
            else if (alpha_clamp == 2U)
                src[3] = 0;
            const float texture_alpha = out[3];
            if ((user & 0x40U) != 0 && (Reg(0) & 8U) == 0) {
                const Color constant = Unpack(Reg(0x8054));
                const bool assb = ((Reg(0x8058) >> 2U) & 3U) == 1 ? src[4] != 0 : out[4] != 0;
                const bool bssb = ((Reg(0x8064) >> 2U) & 3U) == 1 ? src[4] != 0 : out[4] != 0;
                const Color ac = Unpack(Reg(assb ? 0x8060 : 0x805c)),
                            bc = Unpack(Reg(bssb ? 0x806c : 0x8068));
                for (u32 ch = 0; ch < 3; ++ch) {
                    auto mult = [&](u32 ctl, bool side) {
                        const u32 sel = (ctl >> 6U) & 3U, coef = (ctl >> 1U) & 0x19U;
                        float input = sel == 0   ? (side ? out[ch] : src[ch])
                                      : sel == 1 ? constant[ch]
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
                    const float av = mult(Reg(0x8058), true), bv = mult(Reg(0x8064), false);
                    const u32 op = (Reg(0x8070) >> 3U) & 31U;
                    out[ch] = op == 0x1c             ? av
                              : op == 0x1a           ? bv
                              : op == 0x10           ? 0
                              : op == 0x1f           ? 1
                              : op == 8 || op == 10  ? av - bv
                              : op == 12 || op == 14 ? bv - av
                                                     : av + bv;
                    if (op >= 16U) {
                        const u32 ai = Byte(av), bi = Byte(bv);
                        u32 result = 0;
                        for (u32 bit = 0; bit < 8U; ++bit) {
                            const u32 select = (((ai >> bit) & 1U) << 1U) | ((bi >> bit) & 1U);
                            result |= ((op >> select) & 1U) << bit;
                        }
                        out[ch] = static_cast<float>(result) / 255.0F;
                    } else if ((op & 2U) != 0) {
                        const int integer = static_cast<int>(
                            (std::isfinite(out[ch]) ? std::clamp(out[ch], -2.0F, 2.0F) : 0.0F) *
                            255.0F);
                        out[ch] = static_cast<float>(static_cast<u32>(integer) & 255U) / 255.0F;
                    }
                    out[ch] /= static_cast<float>(1U << std::min(Reg(0x8070) & 7U, 2U));
                }
            }
            const u32 dsb_control = Reg(0x8050);
            const bool dsb = (dsb_control & 3U) == 0   ? out[4] != 0
                             : (dsb_control & 3U) == 1 ? (dsb_control & 4U) != 0
                                                       : (dsb_control & 3U) == 2 && src[4] != 0;
            const u32 alpha_select = Reg(0x8078) & 15U;
            if (alpha_select == 1U || alpha_select == 9U) {
                const bool ssb = alpha_select == 9U ? src[4] != 0 : out[4] != 0;
                out[3] = static_cast<float>((Reg(0x807c) >> (ssb ? 0U : 16U)) & 255U) / 255.0F;
            } else
                out[3] = alpha_select == 2U ? src[3] : alpha_select == 3U ? out[0] : texture_alpha;
            const u32 mask = user & 15U;
            if ((Reg(0x8000) & 1U) != 0) bus_.DmaWrite(addr, bpp32 ? 4U : 2U);
            if (bpp32) {
                u32 val = bus_.Read32(addr);
                for (u32 ch = 0; ch < 4; ++ch) {
                    const u32 bit = ch == 3 ? 8U : 4U >> ch, shift = ch == 3 ? 24U : 16U - ch * 8U;
                    if ((mask & bit) != 0)
                        val = (val & ~(255U << shift)) |
                              ((ch == 3
                                    ? (static_cast<u32>(Unit(out[ch]) * 127.0F) | (dsb ? 128U : 0U))
                                    : Byte(out[ch]))
                               << shift);
                }
                bus_.Write32(addr, val);
            } else {
                u32 val = bus_.Read16(addr);
                for (u32 ch = 0; ch < 3; ++ch)
                    if ((mask & (4U >> ch)) != 0) {
                        const u32 shift = 10U - ch * 5U;
                        val = (val & ~(31U << shift)) | ((Byte(out[ch]) >> 3U) << shift);
                    }
                if ((mask & 8U) != 0) {
                    val = (val & 0x7fffU) | (dsb ? 0x8000U : 0U);
                }
                bus_.Write16(addr, static_cast<u16>(val));
            }
            Reg(0x8010) |= 1;
        }
}
} // namespace m2
