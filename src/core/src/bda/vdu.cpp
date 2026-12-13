#include "m2/bda/vdu.h"

#include <algorithm>

#include "m2/bus/address_bus.h"

namespace m2 {

Vdu::Vdu(AddressBus& bus) : bus_(bus) {
    Reset(false);
}

void Vdu::Reset(bool pal) {
    pal_ = pal;
    width_ = arcade_high_resolution_ ? 512U : kDefaultWidth;
    height_ = arcade_high_resolution_ ? 384U : kDefaultHeight;
    current_line_ = 0;
    field_parity_ = 0;
    line_cycle_accum_ = 0;
    vint_ = 0;
    vdc0_ = 0;
    vdc1_ = 0;
    fv0a_ = 0;
    fv1a_ = 0;
    avdi_ = 0;
    vdli_ = 0;
    vcfg_ = 0;
    dmt0_ = 0;
    dmt1_ = 0;
    lfsr_ = 0;
    vrst_ = 3U;
    framebuffer_.assign(static_cast<std::size_t>(width_) * height_, 0xFF000000U);
}

void Vdu::AdvanceCycles(CycleCount cpu_cycles) noexcept {
    if ((vrst_ & 1U) != 0) {
        return;
    }
    const CycleCount cycles_per_line = arcade_high_resolution_ ? kArcadeCyclesPerLine :
        (pal_ ? kPalCyclesPerLine : kNtscCyclesPerLine);
    const u32 lines_per_field = arcade_high_resolution_ ? kArcadeLinesPerFrame :
        (pal_ ? kPalLinesPerField : kNtscLinesPerField);

    line_cycle_accum_ += cpu_cycles;
    while (line_cycle_accum_ >= cycles_per_line) {
        line_cycle_accum_ -= cycles_per_line;
        ++current_line_;
        if (current_line_ >= lines_per_field) {
            current_line_ = 0;
            if (!arcade_high_resolution_) field_parity_ ^= 1U;
        }
        // VINT bits are latched status, not comparator enables. The OS clears
        // them after each field and expects the next comparison to reassert.
        if (current_line_ == ((vint_ >> 20U) & 0x7ffU)) {
            vint_ |= 0x80000000U;
            if (on_interrupt_) on_interrupt_(0x01000000U);
        }
        if (current_line_ == ((vint_ >> 4U) & 0x7ffU)) {
            vint_ |= 0x8000U;
            if (on_interrupt_) on_interrupt_(0x00800000U);
        }
    }
}

void Vdu::RenderFrame() {
    // Present both interlaced fields or a single progressive arcade frame.
    // The guest lists include the encoder's horizontal and vertical porches.
    width_ = arcade_high_resolution_ ? 512U : kDefaultWidth;
    height_ = arcade_high_resolution_ ? 384U : (pal_ ? 576U : kDefaultHeight);
    const u32 porch = arcade_high_resolution_ ? 26U : 15U;
    const u32 fields = arcade_high_resolution_ ? 1U : 2U;
    const int horizontal_start = arcade_high_resolution_ ? 104 : 112;
    framebuffer_.assign(static_cast<std::size_t>(width_) * height_, 0xFF000000U);
    if (vrst_ != 0) return;
    for (u32 field = 0; field < fields; ++field) {
        u32 list = field == 0 ? fv0a_ : fv1a_;
        u32 lower = 0, upper = 0;
        u32 av = avdi_, lc = vdli_;
        u32 dc[2]{vdc0_, vdc1_};
        u32 line = 0;
        const u32 limit = arcade_high_resolution_ ? kArcadeLinesPerFrame :
            (pal_ ? kPalLinesPerField : kNtscLinesPerField);
        // The VDU is a display reader, not a snooping PowerBus DMA master:
        // the video drivers write back the display list and bitmap data before
        // the field starts, and the CPU treats the framebuffer as write-only.
        // Bound even malformed, circular zero-line lists to one field.
        for (u32 entry = 0; entry < limit && line < limit; ++entry) {
            const u8* header = bus_.SdramPointer(list, 16);
            if (!header || (list & 3U) != 0) break;
            const u32 dma = ReadBe32(header);
            if ((dma & 0x10000U) != 0) lower = ReadBe32(header + 4);
            if ((dma & 0x8000U) != 0) upper = ReadBe32(header + 8);
            const u32 next = ReadBe32(header + 12);
            const u32 words = (dma >> 9U) & 63U;
            if (words < 4U) break;
            const u8* control = bus_.SdramPointer(list, static_cast<std::size_t>(words) * 4U);
            if (!control) break;
            for (u32 w = 4; w < words; ++w) {
                const u32 cmd = ReadBe32(control + w * 4U);
                switch (cmd & 0xE0000000U) {
                    case 0x80000000U: {
                        auto& dest = dc[(cmd >> 28U) & 1U];
                        for (const auto shift : {17U, 15U, 11U, 9U}) {
                            const u32 ctl = (cmd >> shift) & 3U;
                            const u32 bit = shift == 17U ? 25U : shift == 15U ? 24U : shift == 11U ? 22U : 21U;
                            if (ctl < 2U) dest = (dest & ~(1U << bit)) | (ctl << bit);
                        }
                        break;
                    }
                    case 0xA0000000U:
                        if (cmd & 0x20000U) av = (av & ~0xFFE00000U) | (((cmd >> 18U) & 0x7FFU) << 21U);
                        if (cmd & 0x20U) av = (av & ~0x3FF80U) | (((cmd >> 6U) & 0x7FFU) << 7U);
                        if (cmd & 4U) av = (av & ~8U) | ((cmd & 16U) >> 1U);
                        if (cmd & 2U) av = (av & ~4U) | ((cmd & 8U) >> 1U);
                        break;
                    case 0xC0000000U:
                        if (cmd & 0x1000U) lc = (lc & ~0x04000000U) | ((cmd & 0x800000U) << 3U);
                        if (cmd & 0x2000U) lc = (lc & ~0x10000000U) | ((cmd & 0x02000000U) << 3U);
                        break;
                    default: break;
                }
            }
            const u32 count = dma & 511U;
            // NLINES=0 holds this entry until the next field (null VDL).
            const u32 end = count == 0 ? limit : std::min(limit, line + count);
            const u32 stride = (dma >> 24U) * 32U;
            const u32 pixels = (av >> 7U) & 0x7FFU;
            const u32 pixel_bytes = (lc & 0x04000000U) ? 4U : 2U;
            const u32 scale = (av & 8U) ? 2U : 1U;
            const int left = static_cast<int>(av >> 21U) - horizontal_start;
            // Keep a partially visible doubled pixel at either edge.
            const u32 first = static_cast<u32>(std::max(0, -left)) / scale;
            const u32 visible_end = static_cast<u32>(std::max(0, static_cast<int>(width_) - left));
            const u32 last = std::min(pixels, (visible_end + scale - 1U) / scale);
            const u32 dsb_shift = (lc & 0x10000000U) != 0 ? 0U : pixel_bytes * 8U - 1U;
            const u32 row_bytes = pixels * pixel_bytes;
            const bool vertical = (av & 4U) != 0 && ((dc[0] | dc[1]) & 0x01000000U) != 0;
            const auto unpack = [&](const u8* src) -> u32 {
                const u32 packed = pixel_bytes == 4U ? ReadBe32(src) : ReadBe16(src);
                const u32 dsb = ((packed >> dsb_shift) & 1U) << 24U;
                if (pixel_bytes == 4U) return dsb | (packed & 0xFFFFFFU);
                const auto expand = [](u32 v) { return (v << 3U) | (v >> 2U); };
                return dsb | (expand((packed >> 10U) & 31U) << 16U) |
                       (expand((packed >> 5U) & 31U) << 8U) | expand(packed & 31U);
            };
            const auto average = [](u32 a, u32 b) {
                return (a & b) + (((a ^ b) & 0xFEFEFEU) >> 1U);
            };
            for (; line < end; ++line) {
                if (first < last && line >= porch && (line - porch) * fields < height_ &&
                    (dma & 0x200000U)) {
                    const u32 y = (line - porch) * fields + (fields == 2U ? field ^ 1U : 0U);
                    // Resolve contiguous rows once. A row crossing the SDRAM boundary
                    // can still contain valid pixels, so retain individual reads there.
                    const u8* bottom = bus_.SdramPointer(lower, row_bytes);
                    const u8* top = vertical ? bus_.SdramPointer(upper, row_bytes) : nullptr;
                    u32* output = framebuffer_.data() + static_cast<std::size_t>(y) * width_;
                    const auto pixel = [&](const u8* row, u32 address, u32 x) -> u32 {
                        const u32 offset = x * pixel_bytes;
                        const u8* src = row ? row + offset : bus_.SdramPointer(address + offset, pixel_bytes);
                        return src ? unpack(src) : 0U;
                    };
                    const auto line_pixel = [&](u32 x) -> u32 {
                        const u32 raw = pixel(bottom, lower, x);
                        const u32 color = raw & 0xffffffU;
                        // The display control bank is selected by the pixel's
                        // DSB. A scanline can contain pixels from both banks.
                        if (vertical && (dc[raw >> 24U] & 0x01000000U) != 0)
                            return (raw & 0x01000000U) | average(color, pixel(top, upper, x) & 0xffffffU);
                        return raw;
                    };
                    if (scale == 1U) {
                        if (bottom && !vertical) {
                            for (u32 x = first; x < last; ++x)
                                output[left + static_cast<int>(x)] = 0xff000000U | unpack(bottom + x * pixel_bytes);
                        } else {
                            for (u32 x = first; x < last; ++x)
                                output[left + static_cast<int>(x)] = 0xff000000U | line_pixel(x);
                        }
                    } else {
                        // The next source pixel also supplies the interpolation
                        // sample, even when its own output is clipped.
                        u32 raw = line_pixel(first);
                        for (u32 x = first; x < last; ++x) {
                            const u32 next_raw = x + 1U < pixels ? line_pixel(x + 1U) : raw;
                            const int out = left + static_cast<int>(x * 2U);
                            if (out >= 0)
                                output[out] = 0xff000000U | raw;
                            if (out + 1 < static_cast<int>(width_)) {
                                const bool blend = (dc[raw >> 24U] & 0x02000000U) != 0;
                                output[out + 1] = 0xff000000U | (blend ? average(raw, next_raw) : raw);
                            }
                            raw = next_raw;
                        }
                    }
                }
                if (dma & 0x200000U) {
                    if ((dma & 0x20000U) == 0) upper = lower;
                    lower += stride;
                }
            }
            if (count == 0) break;
            list = next;
        }
    }
}

u32 Vdu::Read32(PhysAddr offset, CpuId) {
    switch (offset) {
        case 0x0000U:
            return (field_parity_ << 14U) | ((current_line_ & 0x7FFU) << 3U);
        case 0x0004U: return vint_;
        case 0x0008U: return vdc0_;
        case 0x000CU: return vdc1_;
        case 0x0010U: return fv0a_;
        case 0x0014U: return fv1a_;
        case 0x001CU: return avdi_;
        case 0x0020U: return vdli_;
        case 0x0024U: return vcfg_;
        case 0x0028U: return dmt0_;
        case 0x002CU: return dmt1_;
        case 0x0030U: return lfsr_;
        case 0x0034U: return vrst_;
        default:      return 0;
    }
}

void Vdu::Write32(PhysAddr offset, u32 value, CpuId) {
    switch (offset) {
        case 0x0004U: vint_ = value; break;
        case 0x0404U:
            vint_ &= ~value;
            if (on_interrupt_clear_) {
                if (value & 0x80000000U) on_interrupt_clear_(0x01000000U);
                if (value & 0x8000U) on_interrupt_clear_(0x00800000U);
            }
            break;
        case 0x0008U: vdc0_ = value; break;
        case 0x000CU: vdc1_ = value; break;
        case 0x0010U: fv0a_ = value; break;
        case 0x0014U: fv1a_ = value; break;
        case 0x001CU: avdi_ = value; break;
        case 0x0020U: vdli_ = value; break;
        case 0x0024U: vcfg_ = value; break;
        case 0x0028U: dmt0_ = value; break;
        case 0x002CU: dmt1_ = value; break;
        case 0x0030U: lfsr_ = value; break;
        case 0x0034U:
            vrst_ = value & 3U;
            if ((vrst_ & 1U) != 0) {
                current_line_ = 0;
                field_parity_ = 0;
                line_cycle_accum_ = 0;
            }
            break;
        default: break;
    }
}

}  // namespace m2
