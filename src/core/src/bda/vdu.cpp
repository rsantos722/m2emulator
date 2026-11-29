#include "m2/bda/vdu.h"

#include <algorithm>

namespace m2 {

Vdu::Vdu(AddressBus& bus) : bus_(bus) {
    Reset();
}

void Vdu::Reset() {
    width_ = kDefaultWidth;
    height_ = kDefaultHeight;
    vloc_ = 0;
    vint_ = 0;
    vdc0_ = 0;
    vdc1_ = 0;
    fv0a_ = 0;
    fv1a_ = 0;
    vcfg_ = 0;
    framebuffer_.assign(static_cast<std::size_t>(width_) * height_, 0xFF10141CU);
}

void Vdu::RenderFrame() {
    (void)bus_;
    // Scaffold placeholder: solid dark slate background until VDL scanout is implemented.
    std::fill(framebuffer_.begin(), framebuffer_.end(), 0xFF10141CU);
}

u32 Vdu::Read32(PhysAddr offset, CpuId) {
    switch (offset) {
        case 0x0000U: return vloc_;
        case 0x0004U: return vint_;
        case 0x0008U: return vdc0_;
        case 0x000CU: return vdc1_;
        case 0x0010U: return fv0a_;
        case 0x0014U: return fv1a_;
        case 0x0024U: return vcfg_;
        default:      return 0;
    }
}

void Vdu::Write32(PhysAddr offset, u32 value, CpuId) {
    switch (offset) {
        case 0x0000U: vloc_ = value; break;
        case 0x0004U: vint_ = value; break;
        case 0x0008U: vdc0_ = value; break;
        case 0x000CU: vdc1_ = value; break;
        case 0x0010U: fv0a_ = value; break;
        case 0x0014U: fv1a_ = value; break;
        case 0x0024U: vcfg_ = value; break;
        default:      break;
    }
}

}  // namespace m2
