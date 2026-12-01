#pragma once

#include <vector>
#include <functional>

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
/// tracks scanline/field timing in VLOC, and scans out RGB555 or RGB888 frames.
class Vdu final : public MmioDevice {
public:
    static constexpr u32 kDefaultWidth = 640U;
    static constexpr u32 kDefaultHeight = 480U;

    explicit Vdu(AddressBus& bus);

    void SetInterruptCallback(std::function<void(u32)> cb) { on_interrupt_ = std::move(cb); }
    void SetInterruptClearCallback(std::function<void(u32)> cb) { on_interrupt_clear_ = std::move(cb); }
    void Reset(bool pal = false);
    void SetArcadeHighResolution(bool enabled) noexcept { arcade_high_resolution_ = enabled; }
    [[nodiscard]] static constexpr CycleCount ArcadeHighResolutionCyclesPerFrame() noexcept {
        return kArcadeCyclesPerLine * kArcadeLinesPerFrame;
    }

    /// Advance the video raster by `cpu_cycles` (updates VLOC scanline & field bit).
    void AdvanceCycles(CycleCount cpu_cycles) noexcept;

    /// Scan out the current VDL/framebuffer into the RGBA8888 output buffer.
    void RenderFrame();

    [[nodiscard]] FramebufferView Framebuffer() const noexcept {
        return FramebufferView{width_, height_, framebuffer_.data()};
    }
    [[nodiscard]] u32 CurrentLine() const noexcept { return current_line_; }
    [[nodiscard]] u32 FieldParity() const noexcept { return field_parity_; }

    [[nodiscard]] std::string_view Name() const noexcept override { return "BDA::VDU"; }
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;

private:
    static constexpr u32 kArcadeLinesPerFrame = 416U;
    // 66.67 MHz CPU, 684 dots per scanline, 16.9345 MHz dot clock.
    static constexpr CycleCount kArcadeCyclesPerLine = 2693U;
    static constexpr u32 kNtscLinesPerField = 263U;
    static constexpr u32 kPalLinesPerField = 313U;
    // 66.666667 MHz / (59.94 Hz * 262.5 lines) ~= 4237 CPU cycles per NTSC scanline.
    static constexpr CycleCount kNtscCyclesPerLine = 4237U;
    static constexpr CycleCount kPalCyclesPerLine = 4260U;

    std::function<void(u32)> on_interrupt_;
    std::function<void(u32)> on_interrupt_clear_;
    AddressBus& bus_;
    bool pal_ = false;
    bool arcade_high_resolution_ = false;
    u32 width_ = kDefaultWidth;
    u32 height_ = kDefaultHeight;
    u32 current_line_ = 0;
    u32 field_parity_ = 0;
    CycleCount line_cycle_accum_ = 0;

    u32 vint_ = 0;
    u32 vdc0_ = 0;
    u32 vdc1_ = 0;
    u32 fv0a_ = 0;
    u32 fv1a_ = 0;
    u32 avdi_ = 0;
    u32 vdli_ = 0;
    u32 vcfg_ = 0;
    u32 dmt0_ = 0;
    u32 dmt1_ = 0;
    u32 lfsr_ = 0;
    u32 vrst_ = 3U;  // VDU + DVE start in reset on power-up
    std::vector<u32> framebuffer_;
};

}  // namespace m2
