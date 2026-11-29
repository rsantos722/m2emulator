#include "m2/bda/dspp.h"

namespace m2 {

Dspp::Dspp(AddressBus& bus) : bus_(bus) {
    Reset();
}

void Dspp::Reset() {
    nmem_.fill(0);
    dmem_.fill(0);
    control_ = 0;
    frame_count_ = 0;
}

void Dspp::StepSampleFrame(i16& out_left, i16& out_right) {
    (void)bus_;
    ++frame_count_;
    // Scaffold outputs silence until DSPP microcode & FDMA channels are wired up.
    out_left = 0;
    out_right = 0;
}

void Dspp::RenderStereoFrames(std::span<i16> interleaved_out) {
    const std::size_t frame_pairs = interleaved_out.size() / 2U;
    for (std::size_t i = 0; i < frame_pairs; ++i) {
        i16 left = 0;
        i16 right = 0;
        StepSampleFrame(left, right);
        interleaved_out[i * 2U] = left;
        interleaved_out[i * 2U + 1U] = right;
    }
}

u32 Dspp::Read32(PhysAddr offset, CpuId) {
    switch (offset) {
        case 0x0000U: return control_;
        case 0x0004U: return frame_count_;
        default:      return 0;
    }
}

void Dspp::Write32(PhysAddr offset, u32 value, CpuId) {
    switch (offset) {
        case 0x0000U: control_ = value; break;
        default:      break;
    }
}

}  // namespace m2
