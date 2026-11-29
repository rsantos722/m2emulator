#pragma once

#include <array>
#include <span>

#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

namespace m2 {

class AddressBus;

/// Bulldog DSPP Audio Processor at physical base 0x00060000.
/// Runs at 44,100 Hz sample frame rate with 1,024 x 16-bit instruction memory (NMEM),
/// 736 x 16-bit data memory (DMEM), 20-bit ALU accumulator, and 32 FIFO DMA channels
/// supporting 8/16-bit PCM, SQS2, and CBD2 hardware decompression.
class Dspp final : public MmioDevice {
public:
    static constexpr u32 kSampleRateHz = 44100U;
    static constexpr std::size_t kNmemWords = 1024U;
    static constexpr std::size_t kDmemWords = 736U;
    static constexpr std::size_t kFdmaChannels = 32U;

    explicit Dspp(AddressBus& bus);

    void Reset();

    /// Step one 44.1 kHz audio frame and output a stereo S16 sample pair (L, R).
    void StepSampleFrame(i16& out_left, i16& out_right);

    /// Fill an interleaved stereo S16 buffer (`frames * 2` samples).
    void RenderStereoFrames(std::span<i16> interleaved_out);

    [[nodiscard]] std::string_view Name() const noexcept override { return "BDA::DSPP"; }
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;

private:
    AddressBus& bus_;
    std::array<u16, kNmemWords> nmem_{};
    std::array<i16, kDmemWords> dmem_{};
    u32 control_ = 0;
    u32 frame_count_ = 0;
};

}  // namespace m2
