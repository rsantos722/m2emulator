#pragma once

#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

namespace m2 {

/// Custom Device Engine (CDE / CDE2) mapped at PowerBus slot 4 (0x04000000).
/// Provides system/peripheral interrupts, BioBus device detection & setup,
/// MicroCard/Visa/PCMCIA bridges, CD-ROM interface, and serial debug UART.
class Cde final : public MmioDevice {
public:
    void Reset();

    [[nodiscard]] std::string_view Name() const noexcept override { return "CDE"; }
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;

    [[nodiscard]] bool HasPendingInterrupt() const noexcept {
        return (int_status_ & int_enable_) != 0;
    }

private:
    u32 device_id_ = 0x00010000U;  // CDE_DEVICE_ID_TYPE = 1
    u32 device_rev_ = 0x00000002U; // CDE2 nominal revision
    u32 int_status_ = 0;
    u32 int_enable_ = 0;
    u32 reset_cntl_ = 0;
    u32 gpio1_ = 0;
    u32 gpio2_ = 0;
};

}  // namespace m2
