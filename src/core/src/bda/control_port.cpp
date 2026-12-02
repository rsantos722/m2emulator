#include "m2/bda/control_port.h"
#include "m2/bus/address_bus.h"
#include <algorithm>

namespace m2 {
void ControlPort::Reset(bool pal) {
    line_cycles_ = pal ? 4260U : 4237U;
    normal_divider_ = pal ? 88U : 74U;
    regs_.fill(0); output_.fill(0); remaining_ = 0; waiting_ = false;
    mouse_motion_ = {};
    UpdateInterrupt();
}
void ControlPort::SetControlPadState(u32 port, ControlPadButtons buttons) {
    if (port < buttons_.size()) buttons_[port] = buttons;
}
void ControlPort::SetControlPadConnected(u32 port, bool connected) {
    if (port < connected_.size()) connected_[port] = connected;
}
void ControlPort::SetMouseConnected(bool connected) noexcept {
    mouse_connected_ = connected;
    if (!connected) {
        mouse_motion_ = {};
        mouse_buttons_ = 0;
    }
}
void ControlPort::UpdateMouse(i32 dx, i32 dy, u8 buttons) noexcept {
    if (!mouse_connected_) return;
    mouse_motion_[0] += dx;
    mouse_motion_[1] += dy;
    mouse_buttons_ = buttons & 15U;
}
void ControlPort::SetFlightstickState(u16 x, u16 y, u16 z, u32 buttons) noexcept {
    stick_axes_ = {std::min<u16>(x, 1023), std::min<u16>(y, 1023), std::min<u16>(z, 1023)};
    stick_buttons_ = buttons;
}
void ControlPort::SetLightgunState(u32 beam_clock, u8 hit_count, u32 buttons) noexcept {
    gun_clock_ = beam_clock & 0xfffffU;
    gun_hits_ = hit_count & 31U;
    gun_buttons_ = buttons & 0xf8000000U;
}
void ControlPort::UpdateInterrupt() {
    if (interrupt_) interrupt_((regs_[0] & regs_[1] & 7U) != 0);
}
u32 ControlPort::Read32(PhysAddr offset, CpuId) {
    return offset < 32 && (offset & 3U) == 0 ? regs_[offset / 4] : 0;
}
void ControlPort::Write32(PhysAddr offset, u32 value, CpuId) {
    const bool clear = (offset & 0x400U) != 0;
    offset &= ~0x400U;
    if (offset >= 32 || (offset & 3U) != 0) return;
    auto& reg = regs_[offset / 4];
    if (clear) reg &= ~value; else reg = value;
    if (offset == 28) {
        waiting_ = (reg & 0x80000000U) != 0;
        remaining_ = 0;
    }
    UpdateInterrupt();
}
void ControlPort::AdvanceCycles(CycleCount cycles, u32 scanline) {
    if (waiting_ && scanline == (regs_[4] & 0x1ffU)) {
        waiting_ = false;
        // Long latch pulse plus serial clocks. Normal clock transfers one byte
        // per scanline; CPCFG1's short-clock divider also supports fast pods.
        remaining_ = 2U * ((regs_[2] >> 16U) + 1U) * line_cycles_ +
            static_cast<CycleCount>(regs_[7] & 0xffffU) * line_cycles_ *
                ((regs_[2] & 0xffffU) + 1U) / normal_divider_;
    }
    if (remaining_ == 0) return;
    if (cycles < remaining_) { remaining_ -= cycles; return; }
    remaining_ = 0;
    Transfer();
}
void ControlPort::Transfer() {
    const u32 count = regs_[7] & 0xffffU;
    auto* in = bus_.SdramPointer(regs_[5], count);
    const auto* out = bus_.SdramPointer(regs_[6], count);
    regs_[7] &= ~0x80000000U;
    if (!in || count == 0) regs_[0] |= 4U;
    if (!out || count == 0) regs_[0] |= 2U;
    if (in && out && count != 0) {
        // Portfolio uses CPCFG2 = 0 (snooping disabled) and maintains its buffers.
        std::fill_n(in, count, static_cast<u8>(0xff));
        u32 index = 0;
        for (u32 port = 0; port < connected_.size(); ++port) {
            if (!connected_[port]) continue;
            const u32 b = static_cast<u32>(buttons_[port]);
            // ControlPadDriver.c: 101 DURLABC DEF SXRL, then capability bits,
            // four analog bytes and one reserved byte. No analog/audio fitted.
            const u32 wire = 0xa00000U | ((b >> 11U) & 0x1fc000U) | ((b >> 14U) & 0x780U);
            const std::array<u8, 8> pod{static_cast<u8>(wire >> 16U),
                static_cast<u8>(wire >> 8U), static_cast<u8>(wire), 0, 0, 0, 0, 0};
            for (u8 byte : pod) { if (index < count) in[index] = byte; ++index; }
            // EventBroker PackControlBits packs the first pod at the low end
            // of the last big-endian word, then works backwards through DMA.
            const u32 ordinal = index / 8U;
            output_[port] = ordinal <= count ? out[count - ordinal] : 0;
        }
        const auto append = [&](auto pod) {
            for (u8 byte : pod) { if (index < count) in[index] = byte; ++index; }
        };
        if (stick_connected_) {
            const auto [x, y, z] = stick_axes_;
            // Extended ID 0x01: 9 input bytes (extended length), 8 output bits.
            append(std::array<u8, 9>{1, 0x73, 8, static_cast<u8>(x >> 2U),
                static_cast<u8>((x << 6U) | (y >> 4U)),
                static_cast<u8>((y << 4U) | (z >> 6U)),
                static_cast<u8>((z << 2U) | ((stick_buttons_ >> 18U) & 3U)),
                static_cast<u8>(stick_buttons_ >> 24U), static_cast<u8>(stick_buttons_ >> 16U & 0xf0U)});
        }
        if (gun_connected_) {
            append(std::array<u8, 5>{0x4d,
                static_cast<u8>((gun_buttons_ >> 24U) | (gun_clock_ >> 19U)),
                static_cast<u8>(gun_clock_ >> 11U), static_cast<u8>(gun_clock_ >> 3U),
                static_cast<u8>((gun_clock_ << 5U) | gun_hits_)});
        }
        if (mouse_connected_ && index < count) {
            // MouseDriver.c decodes the pod as four button bits and signed
            // 10-bit Y and X increments. Retain motion for the next full poll.
            const auto x = std::clamp<i64>(mouse_motion_[0], -512, 511);
            const auto y = std::clamp<i64>(mouse_motion_[1], -512, 511);
            const u32 wire = 0x49000000U | (u32{mouse_buttons_} << 20U) |
                             ((static_cast<u32>(y) & 1023U) << 10U) | (static_cast<u32>(x) & 1023U);
            for (u32 byte = 0; byte < 4 && index + byte < count; ++byte)
                in[index + byte] = static_cast<u8>(wire >> (24U - byte * 8U));
            if (count - index >= 4) {
                mouse_motion_[0] -= x;
                mouse_motion_[1] -= y;
            }
        }
        regs_[0] |= 1U;
    }
    UpdateInterrupt();
}
} // namespace m2
