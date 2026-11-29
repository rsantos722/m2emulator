#pragma once

#include <vector>

#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

namespace m2 {

class AddressBus;

/// Host-agnostic RGBA8888 presentation framebuffer produced by the VDU scanout.
struct FramebufferView {
    u32 width = 0;
    u32 height = 0;
    const u32* rgba8888 = nullptr;
};

/// Bulldog Video Display Unit (VDU) at physical base 0x00030000.
/// Interprets Video Display Lists (VDLs) from SDRAM, generates VINT0/VINT1 interrupts,
/// and scans out 16-bit RGB555 or 32-bit RGB888 frames.
class Vdu final : public MmioDevice {
public:
    static constexpr u32 kDefaultWidth = 640U;
    static constexpr u32 kDefaultHeight = 480U;

    explicit Vdu(AddressBus& bus);

    void Reset();

    /// Scan out the current VDL/framebuffer into the RGBA8888 output buffer.
    void RenderFrame();

    [[nodiscard]] FramebufferView Framebuffer() const noexcept {
        return FramebufferView{width_, height_, framebuffer_.data()};
    }

    [[nodiscard]] std::string_view Name() const noexcept override { return "BDA::VDU"; }
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;

private:
    AddressBus& bus_;
    u32 width_ = kDefaultWidth;
    u32 height_ = kDefaultHeight;
    u32 vloc_ = 0;
    u32 vint_ = 0;
    u32 vdc0_ = 0;
    u32 vdc1_ = 0;
    u32 fv0a_ = 0;
    u32 fv1a_ = 0;
    u32 vcfg_ = 0;
    std::vector<u32> framebuffer_;
};

}  // namespace m2
