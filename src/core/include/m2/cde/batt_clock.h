#pragma once

#include <array>

#include "m2/bus/mmio_device.h"

namespace m2 {

/// Splitter Jr. battery-backed clock and 15 bytes of nibble-addressed RAM.
class BattClock final : public MmioDevice {
public:
    static constexpr std::size_t kRamSize = 15;
    using Ram = std::array<u8, kRamSize>;

    [[nodiscard]] std::string_view Name() const noexcept override { return "BattClock"; }
    [[nodiscard]] const Ram& BatteryRam() const noexcept { return ram_; }
    void SetBatteryRam(const Ram& ram) noexcept { ram_ = ram; }
    void ResetInterface() noexcept;
    void AdvanceCycles(CycleCount cycles, u32 clock_hz) noexcept;

    u8 Read8(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write8(PhysAddr offset, u8 value, CpuId requester = CpuId::Master) override;
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;

private:
    [[nodiscard]] u8 ReadRegister(u8 reg) const noexcept;
    void WriteRegister(u8 reg, u8 value) noexcept;
    void Increment(u8 reg) noexcept;
    void RisingEdge() noexcept;

    Ram ram_{};
    std::array<u8, 15> clock_{0, 0, 0, 0, 0, 0, 6, 1, 0, 1, 0, 0, 0, 1, 0}; // 2000-01-01
    CycleCount cycle_remainder_ = 0;
    u8 mode_ = 0;
    u8 shift_ = 0;
    u8 bits_ = 0;
    u8 output_ = 0;
    bool selected_ = false;
    bool write_enabled_ = false;
    bool clock_pin_ = false;
    bool input_pin_ = false;
};

}  // namespace m2
