#include "konami_arcade_board.h"

#include <algorithm>

namespace m2 {
namespace {
constexpr PhysAddr kTimekeeper = 0x06c00000, kEeprom = 0x07400000, kAtapiControl = 0x07600000;
constexpr PhysAddr kIo0 = 0x07a00020, kSio = 0x07c00010, kIo1 = 0x07e00000;
constexpr PhysAddr kYmz = 0x0e800000, kIde = 0x0f000000;

constexpr bool IsYmzWindow(PhysAddr offset) { return offset >= kYmz && offset < kYmz + 16U; }
}

void KonamiArcadeBoard::Reset() {
    drive_.Reset();
    ymz_.Reset();
    eeprom_.ResetInterface();
    sio_ = 0;
    atapi_control_ = 0x8000;
}

bool KonamiArcadeBoard::ChangeDisc(const std::shared_ptr<const DiscImage>& disc) {
    if (disc) drive_.InsertDisc(disc); else drive_.EjectDisc();
    return true;
}

bool KonamiArcadeBoard::MountDisc(const std::shared_ptr<const DiscImage>& disc) {
    drive_.MountDisc(disc);
    return true;
}

bool KonamiArcadeBoard::LoadArcadeMemory(ArcadeMemory type, std::span<const u8> bytes) {
    if (type == ArcadeMemory::Eeprom) return eeprom_.Load(bytes);
    if (!timekeeper_.Load(bytes)) return false;
    timekeeper_installed_ = true;
    return true;
}

std::span<const u8> KonamiArcadeBoard::ArcadeMemoryImage(ArcadeMemory type) const {
    return type == ArcadeMemory::Eeprom ? eeprom_.Image() : timekeeper_.Image();
}

void KonamiArcadeBoard::SetArcadePlayer(u32 port, u8 buttons) {
    if (port >= 2) return;
    const u32 shift = port * 8U;
    players_ = static_cast<u16>((players_ & ~(0xffU << shift)) | (u32{buttons} << shift));
}

void KonamiArcadeBoard::SetArcadeGun(u32 port, ArcadeGun gun) {
    if (port < guns_.size()) guns_[port] = gun;
}

u16 KonamiArcadeBoard::GunCoordinate(unsigned port, bool vertical) const {
    const auto& gun = guns_[port];
    const i32 max_x = low_res_ ? 639 : 511;
    const i32 max_y = low_res_ ? 239 : 383;
    if (gun.reload || gun.x <= 0 || gun.x >= max_x || gun.y < 0 || gun.y > max_y) return 0;
    const auto coordinate = static_cast<u16>(vertical ? gun.y : gun.x);
    return static_cast<u16>((coordinate << 8U) | (coordinate >> 8U));
}

u16 KonamiArcadeBoard::GunSwitches() const {
    u16 pressed = 0;
    for (unsigned i = 0; i < guns_.size(); ++i) {
        const auto& gun = guns_[i];
        const bool shotgun = !low_res_ && i == 1;
        if (gun.trigger || (gun.reload && !shotgun)) pressed |= static_cast<u16>(0x0100U << i);
        // Hell Night's P1 aim-up switch charges a power shot. The handgun
        // reloads by firing off screen; P2's shotgun has a separate slide switch.
        const bool gun_switch = shotgun ? gun.reload : !low_res_ && gun.y == 0 && !gun.reload;
        if (gun_switch)
            pressed |= static_cast<u16>(0x1000U << i);
    }
    return static_cast<u16>(~pressed);
}

void KonamiArcadeBoard::AdvanceCycles(CycleCount cycles, u32 clock_hz) {
    if (timekeeper_installed_) timekeeper_.AdvanceCycles(cycles, clock_hz);
}

void KonamiArcadeBoard::MixAudio(i16& left, i16& right) {
    i32 mixed_left = left, mixed_right = right;
    drive_.MixAudio(mixed_left, mixed_right);
    i32 ymz_left = 0, ymz_right = 0;
    ymz_.Sample(ymz_left, ymz_right);
    // The sub-board drives the gun speakers. Mix both outputs at half gain.
    left = static_cast<i16>(std::clamp(mixed_left + ymz_left / 2, -32768, 32767));
    right = static_cast<i16>(std::clamp(mixed_right + ymz_right / 2, -32768, 32767));
}

u8 KonamiArcadeBoard::Read8(PhysAddr offset, CpuId cpu) {
    if (offset >= kIde && (offset == kIde || (offset & 1U))) return 0xff;
    if (IsYmzWindow(offset) && (offset & 1U)) return 0xff;
    const auto word = Read16(offset & ~1U, cpu);
    return static_cast<u8>(word >> ((offset & 1U) ? 0U : 8U));
}

u16 KonamiArcadeBoard::Read16(PhysAddr offset, CpuId) {
    if (IsYmzWindow(offset)) {
        const auto lane = offset & 7U;
        if (lane != 0 && lane != 2) return 0xffff;
        const u8 value = lane == 0 ? ymz_.ReadMemory() : ymz_.ReadStatus();
        return static_cast<u16>((u32{value} << 8U) | 0xffU);
    }
    if (offset >= kIde) {
        const auto reg = offset - kIde;
        if (!(atapi_control_ & 0x8000U)) return 0xffff;
        if (reg == 0) return drive_.ReadData();
        if (reg <= 14 || reg == 0x1cU)
            return static_cast<u16>((u32{drive_.ReadRegister(reg)} << 8U) | 0xffU);
        return 0xffff;
    }
    if (offset >= kTimekeeper && offset < kTimekeeper + 0x4000U && timekeeper_installed_) {
        return static_cast<u16>(u32{timekeeper_.Read((offset - kTimekeeper) / 2U)} << 8U);
    }
    switch (offset) {
        case kIo0: case kIo0 + 2: return GunCoordinate((offset - kIo0) / 2U, false);
        case kIo0 + 8: case kIo0 + 10: return GunCoordinate((offset - kIo0 - 8U) / 2U, true);
        case kIo0 + 6: return 0xffff;
        case kIo0 + 16: return GunSwitches();
        case kSio + 14: return sio_;
        case kIo1: case kIo1 + 2: case kIo1 + 10: case kIo1 + 14: return 0xffff;
        case kIo1 + 4: return dips_;
        case kIo1 + 6: {
            const u32 pressed = (inputs_.coin1 ? 1U : 0U) | (inputs_.coin2 ? 2U : 0U) |
                                (inputs_.service ? 0x10U : 0U);
            // ATAPI INTRQ and EEPROM DO share the coin and service input word.
            return static_cast<u16>(0x1c00U | (0xffU & ~pressed) |
                (eeprom_.ReadData() ? 0x100U : 0U) | (drive_.InterruptPending() ? 0x2000U : 0U));
        }
        case kIo1 + 8: return static_cast<u16>(~players_);
        case kIo1 + 12: return inputs_.test ? 0xfffb : 0xffff;
        default: return 0;
    }
}

u32 KonamiArcadeBoard::Read32(PhysAddr offset, CpuId cpu) {
    const u32 high = Read16(offset, cpu);
    return (high << 16U) | Read16(offset + 2U, cpu);
}

void KonamiArcadeBoard::Write8(PhysAddr offset, u8 value, CpuId) {
    const u32 shift = (offset & 1U) ? 0U : 8U;
    WriteMasked(offset & ~1U, static_cast<u16>(u32{value} << shift), static_cast<u16>(0xffU << shift));
}

void KonamiArcadeBoard::Write16(PhysAddr offset, u16 value, CpuId) {
    WriteMasked(offset, value, 0xffff);
}

void KonamiArcadeBoard::Write32(PhysAddr offset, u32 value, CpuId cpu) {
    Write16(offset, static_cast<u16>(value >> 16U), cpu);
    Write16(offset + 2U, static_cast<u16>(value), cpu);
}

void KonamiArcadeBoard::WriteMasked(PhysAddr offset, u16 value, u16 mask) {
    if (IsYmzWindow(offset)) {
        // The YMZ280B is wired to byte lanes 0 and 2 of each 64-bit bus word.
        if (!(mask & 0xff00U)) return;
        const auto lane = offset & 7U;
        if (lane == 0) ymz_.SelectRegister(static_cast<u8>(value >> 8U));
        if (lane == 2) ymz_.WriteData(static_cast<u8>(value >> 8U));
    } else if (offset >= kIde) {
        if (!(atapi_control_ & 0x8000U)) return;
        const auto reg = offset - kIde;
        if (reg == 0 && mask == 0xffff) drive_.WriteData(value);
        else if ((reg <= 14 || reg == 0x1cU) && (mask & 0xff00U))
            drive_.WriteRegister(reg, static_cast<u8>(value >> 8U));
    } else if (offset >= kTimekeeper && offset < kTimekeeper + 0x4000U && timekeeper_installed_) {
        if (mask & 0xff00U) timekeeper_.Write((offset - kTimekeeper) / 2U, static_cast<u8>(value >> 8U));
    } else if (offset == kEeprom && (mask & 0x00ffU)) {
        eeprom_.WritePins(static_cast<u8>(value));
    } else if (offset == kAtapiControl || offset == kAtapiControl + 8U) {
        const u16 next = static_cast<u16>((atapi_control_ & ~mask) | (value & mask));
        if ((atapi_control_ & 0x8000U) && !(next & 0x8000U)) drive_.Reset();
        atapi_control_ = next;
    } else if (offset == kSio + 14U) {
        // MAME documents only register 7 (0x37C0001E) as a data latch.
        // Preserve its partial-write semantics and offer a peer exchange
        // without inventing status/control bits for undocumented registers.
        const auto tx = static_cast<u16>((sio_ & ~mask) | (value & mask));
        sio_ = sio_peer_ ? sio_peer_(tx) : tx;
    }
}

}  // namespace m2
