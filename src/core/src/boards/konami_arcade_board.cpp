#include "konami_arcade_board.h"

namespace m2 {
namespace {
constexpr PhysAddr kTimekeeper = 0x06c00000, kEeprom = 0x07400000, kAtapiControl = 0x07600000;
constexpr PhysAddr kIo0 = 0x07a00020, kSio = 0x07c00010, kIo1 = 0x07e00000, kIde = 0x0f000000;
}

void KonamiArcadeBoard::Reset() {
    drive_.Reset();
    eeprom_.ResetInterface();
    sio_ = 0;
    atapi_control_ = 0x8000;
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

void KonamiArcadeBoard::AdvanceCycles(CycleCount cycles, u32 clock_hz) {
    if (timekeeper_installed_) timekeeper_.AdvanceCycles(cycles, clock_hz);
}

void KonamiArcadeBoard::MixAudio(i16& left, i16& right) { drive_.MixAudio(left, right); }

u8 KonamiArcadeBoard::Read8(PhysAddr offset, CpuId cpu) {
    if (offset >= kIde && (offset == kIde || (offset & 1U))) return 0xff;
    const auto word = Read16(offset & ~1U, cpu);
    return static_cast<u8>(word >> ((offset & 1U) ? 0U : 8U));
}

u16 KonamiArcadeBoard::Read16(PhysAddr offset, CpuId) {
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
        case kIo0 + 6: case kIo0 + 16: return 0xffff;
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
    if (offset >= kIde) {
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
        sio_ = static_cast<u16>((sio_ & ~mask) | (value & mask));
    }
}

}  // namespace m2
