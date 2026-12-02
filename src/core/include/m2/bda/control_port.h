#pragma once
#include <array>
#include <functional>
#include <utility>
#include "m2/bus/mmio_device.h"

namespace m2 {
class AddressBus;
// Matches Portfolio event.h; pressed buttons are active high.
enum class ControlPadButtons : u32 {
    None = 0, Down = 0x80000000U, Up = 0x40000000U,
    Right = 0x20000000U, Left = 0x10000000U, A = 0x08000000U,
    B = 0x04000000U, C = 0x02000000U, Start = 0x01000000U,
    Stop = 0x00800000U, R = 0x00400000U, L = 0x00200000U
};
constexpr ControlPadButtons operator|(ControlPadButtons a, ControlPadButtons b) noexcept {
    return static_cast<ControlPadButtons>(static_cast<u32>(a) | static_cast<u32>(b));
}
class ControlPort final : public MmioDevice {
public:
    explicit ControlPort(AddressBus& bus) : bus_(bus) {}
    void Reset(bool pal = false);
    void SetInterruptCallback(std::function<void(bool)> cb) { interrupt_ = std::move(cb); }
    void SetControlPadState(u32 port, ControlPadButtons buttons);
    void SetControlPadConnected(u32 port, bool connected);
    void SetMouseConnected(bool connected) noexcept;
    // Buttons use the low nibble in left, middle, right, shift order (MSB first).
    void UpdateMouse(i32 dx, i32 dy, u8 buttons) noexcept;
    // Last eight output bits shifted into each M2 pod (audio configuration).
    [[nodiscard]] u8 PadOutput(u32 port) const { return port < output_.size() ? output_[port] : 0; }
    // Additional pods follow the pad chain and precede the mouse.
    void SetFlightstickConnected(bool connected) noexcept { stick_connected_ = connected; }
    void SetFlightstickState(u16 x, u16 y, u16 z, u32 buttons) noexcept;
    void SetLightgunConnected(bool connected) noexcept { gun_connected_ = connected; }
    // Native lightgun reports beam clocks, not Cartesian coordinates. Hosts
    // convert X/Y to the active video mode's beam timing before calling this.
    void SetLightgunState(u32 beam_clock, u8 hit_count, u32 buttons) noexcept;
    void AdvanceCycles(CycleCount cycles, u32 scanline);
    [[nodiscard]] std::string_view Name() const noexcept override { return "BDA::ControlPort"; }
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;
private:
    void UpdateInterrupt();
    void Transfer();
    AddressBus& bus_;
    std::function<void(bool)> interrupt_;
    std::array<u32, 8> regs_{};
    std::array<bool, 8> connected_{true, false};
    std::array<ControlPadButtons, 8> buttons_{};
    std::array<u8, 8> output_{};
    std::array<i64, 2> mouse_motion_{};
    u8 mouse_buttons_ = 0;
    bool mouse_connected_ = false, stick_connected_ = false, gun_connected_ = false;
    std::array<u16, 3> stick_axes_{512, 512, 512};
    u32 stick_buttons_ = 0, gun_clock_ = 0, gun_buttons_ = 0;
    u8 gun_hits_ = 0;
    CycleCount line_cycles_ = 4237;
    u32 normal_divider_ = 74;
    CycleCount remaining_ = 0;
    bool waiting_ = false;
};
} // namespace m2
