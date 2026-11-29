#include "m2/bda/triangle_engine.h"

namespace m2 {

TriangleEngine::TriangleEngine(AddressBus& bus) : bus_(bus) {
    Reset();
}

void TriangleEngine::Reset() {
    irp_ = 0;
    iwp_ = 0;
    status_ = 0;
    tram_.fill(0);
    pip_ram_.fill(0);
}

u32 TriangleEngine::Read32(PhysAddr offset, CpuId) {
    // PIP palette aperture at TE offset 0x6000..0x63FC (BDA 0x00046000..0x000463FC)
    if (offset >= 0x6000U && offset < 0x6400U) {
        const std::size_t index = static_cast<std::size_t>((offset - 0x6000U) >> 2U);
        return pip_ram_[index];
    }
    switch (offset) {
        case 0x0000U: return irp_;
        case 0x0004U: return iwp_;
        case 0x0008U: return status_;
        default:      return 0;
    }
}

void TriangleEngine::Write32(PhysAddr offset, u32 value, CpuId) {
    (void)bus_;
    if (offset >= 0x6000U && offset < 0x6400U) {
        const std::size_t index = static_cast<std::size_t>((offset - 0x6000U) >> 2U);
        pip_ram_[index] = value;
        return;
    }
    switch (offset) {
        case 0x0000U: irp_ = value; break;
        case 0x0004U: iwp_ = value; break;
        case 0x0008U: status_ = value; break;
        default:      break;
    }
}

}  // namespace m2
