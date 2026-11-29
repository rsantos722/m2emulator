#pragma once

#include <array>

#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

namespace m2 {

class AddressBus;

/// Bulldog Triangle Engine (TE) at physical base 0x00040000.
/// Houses the Setup Engine (SE), Edge Walker (EW), Texture Mapper (TX) with 16 KiB TRAM
/// and 256-entry PIP palette RAM, Destination Blender (DB), and CLT command-list DMA.
class TriangleEngine final : public MmioDevice {
public:
    static constexpr std::size_t kTramSizeBytes = 16U * 1024U;
    static constexpr std::size_t kPipEntries = 256U;

    explicit TriangleEngine(AddressBus& bus);

    void Reset();

    [[nodiscard]] std::string_view Name() const noexcept override { return "BDA::TriangleEngine"; }
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;

    [[nodiscard]] u32 InstructionReadPointer() const noexcept { return irp_; }
    [[nodiscard]] u32 InstructionWritePointer() const noexcept { return iwp_; }

private:
    AddressBus& bus_;
    u32 irp_ = 0;
    u32 iwp_ = 0;
    u32 status_ = 0;
    std::array<u8, kTramSizeBytes> tram_{};
    std::array<u32, kPipEntries> pip_ram_{};
};

}  // namespace m2
