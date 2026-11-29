#include "m2/bda/vdu.h"

#include <algorithm>

namespace m2 {

Vdu::Vdu(AddressBus& bus) : bus_(bus) {
    Reset(false);
}

void Vdu::Reset(bool pal) {
    pal_ = pal;
    width_ = kDefaultWidth;
    height_ = kDefaultHeight;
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
    framebuffer_.assign(static_cast<std::size_t>(width_) * height_, 0xFF10141CU);
}

void Vdu::AdvanceCycles(CycleCount cpu_cycles) noexcept {
    if ((vrst_ & 1U) != 0) {
        return;
    }
    const CycleCount cycles_per_line = pal_ ? kPalCyclesPerLine : kNtscCyclesPerLine;
    const u32 lines_per_field = pal_ ? kPalLinesPerField : kNtscLinesPerField;

    line_cycle_accum_ += cpu_cycles;
    while (line_cycle_accum_ >= cycles_per_line) {
        line_cycle_accum_ -= cycles_per_line;
        ++current_line_;
        if (current_line_ >= lines_per_field) {
            current_line_ = 0;
            field_parity_ ^= 1U;
        }
        if (on_interrupt_) {
            if ((vint_ & 0x80000000U) && current_line_ == ((vint_ >> 20U) & 0x7ffU)) on_interrupt_(0x01000000U);
            if ((vint_ & 0x8000U) && current_line_ == ((vint_ >> 4U) & 0x7ffU)) on_interrupt_(0x00800000U);
        }
    }
}

void Vdu::RenderFrame() {
    (void)bus_;
    std::fill(framebuffer_.begin(), framebuffer_.end(), 0xFF10141CU);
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
