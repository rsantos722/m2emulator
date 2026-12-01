#pragma once

#include "m2/bda/dspp.h"
#include "m2/bda/mpeg.h"
#include "m2/bda/control_port.h"
#include "m2/bda/triangle_engine.h"
#include "m2/bda/vdu.h"
#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

namespace m2 {

class AddressBus;

/// Bulldog ASIC (BDA) top-level MMIO container mapped at 0x00000000..0x000FFFFF.
/// Routes register accesses to:
///   - 0x00010000: PowerBus Controller (interrupts, bus errors)
///   - 0x00020000: Memory Controller (MConfig, MRef/GPIO, refresh)
///   - 0x00030000: Video Display Unit (VDU / VDL)
///   - 0x00040000: Triangle Engine (TE)
///   - 0x00050000: Legacy Cel Engine
///   - 0x00060000: DSPP Audio Processor
///   - 0x00070000: Control Port (serial gamepad/peripheral DMA)
///   - 0x00080000: Hardware MPEG-1 Unit
class Bda final : public MmioDevice {
public:
    explicit Bda(AddressBus& bus);

    void Reset(u32 ram_size_bytes, bool pal = false, bool paired_ram = false);

    void RaiseInterrupt(u32 mask) noexcept;
    void ClearInterrupt(u32 mask) noexcept;
    [[nodiscard]] bool HasPendingInterrupt() const noexcept {
        return ((pb_int_stat_ | pb_err_stat_) & pb_int_en_) != 0;
    }

    [[nodiscard]] bool SlaveInterruptAsserted() const noexcept {
        // GPIO3 drives the slave's active-low external interrupt input.
        return (mref_ & 0x00e00000U) == 0x00c00000U;
    }

    [[nodiscard]] Vdu& VideoUnit() noexcept { return vdu_; }
    [[nodiscard]] const Vdu& VideoUnit() const noexcept { return vdu_; }
    [[nodiscard]] TriangleEngine& GraphicsEngine() noexcept { return te_; }
    [[nodiscard]] ControlPort& ControllerPort() noexcept { return control_port_; }
    [[nodiscard]] MpegUnit& Mpeg() noexcept { return mpeg_; }
    [[nodiscard]] Dspp& AudioDsp() noexcept { return dspp_; }

    [[nodiscard]] std::string_view Name() const noexcept override { return "BDA"; }
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;

private:
    // PowerBus Controller (0x00010000)
    u32 pb_device_id_ = 0x00010000U;
    u32 pb_control_ = 0;
    u32 pb_int_en_ = 0;
    u32 pb_int_stat_ = 0;
    u32 pb_err_stat_ = 0;
    u32 pb_err_addr_ = 0;

    // Memory Controller (0x00020000)
    u32 mconfig_ = 0;
    u32 mref_ = 0;
    u32 mcntl_ = 0;

    // Sub-units
    Vdu vdu_;
    TriangleEngine te_;
    Dspp dspp_;
    ControlPort control_port_;
    MpegUnit mpeg_;
};

}  // namespace m2
