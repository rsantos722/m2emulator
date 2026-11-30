#pragma once
#include "m2/bus/mmio_device.h"

#include <array>
#include <functional>
#include <utility>
#include <vector>
namespace m2 {
class AddressBus;
// BDA MPEG slice processor. Portfolio supplies picture configuration after its
// software header parser. The guest driver supplies reference and formatter addresses, including
// display-order scheduling for MPEG-1 I/P/B pictures.
class MpegUnit final : public MmioDevice {
  public:
    explicit MpegUnit(AddressBus& bus);
    void Reset();
    void AdvanceCycles(CycleCount cycles);
    void SetInterruptCallback(std::function<void(u32, u32)> callback) {
        interrupt_ = std::move(callback);
    }
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;
    [[nodiscard]] std::string_view Name() const noexcept override { return "MPEG"; }

  private:
    void UpdateInterrupts();
    void CompletePicture();
    bool OutputPicture();
    bool DecodePicture(u32 width, u32 height, std::vector<u8>& planes) const;
    AddressBus& bus_;
    std::array<u32, 256> registers_{};
    std::function<void(u32, u32)> interrupt_;
    u32 prefix_ = 0xffffffffU;
    bool slice_ = false, stopped_ = false;
    u32 boundary_ = 0, lookahead_count_ = 0, recovery_index_ = 0;
    std::array<u8, 3> lookahead_{};
    std::vector<u8> picture_bytes_;
    std::array<u8, 4> header_{};
    u32 header_kind_ = 0, header_count_ = 0;
};
} // namespace m2
