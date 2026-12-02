#pragma once

#include <utility>

#include "atapi_drive.h"
#include "konami_nvram.h"
#include "ymz280b.h"
#include "m2/boards/board.h"

namespace m2 {

class KonamiArcadeBoard final : public BoardExpansion {
public:
    void Reset() override;
    [[nodiscard]] HardwareProfile Profile() const noexcept override { return HardwareProfile::KonamiArcade; }
    [[nodiscard]] std::string_view Name() const noexcept override { return "Board::KonamiM2Arcade"; }
    [[nodiscard]] u32 SystemConfigStraps() const noexcept override { return 0x63659000U; }
    [[nodiscard]] u32 BioBusMediaBlock() const noexcept override { return 0x80; }
    [[nodiscard]] u32 CpuIdStraps() const noexcept override { return low_res_ ? 0x40000000U : 0; }
    bool ChangeDisc(const std::shared_ptr<const DiscImage>& disc) override;
    bool MountDisc(const std::shared_ptr<const DiscImage>& disc) override;
    bool LoadArcadeMemory(ArcadeMemory type, std::span<const u8> bytes) override;
    [[nodiscard]] std::span<const u8> ArcadeMemoryImage(ArcadeMemory type) const override;
    void SetArcadeSioPeer(std::function<u16(u16)> peer) override { sio_peer_ = std::move(peer); }
    void SetArcadeInputs(ArcadeInputs inputs) override { inputs_ = inputs; }
    void SetArcadePlayer(u32 port, u8 buttons) override;
    void SetArcadeGun(u32 port, ArcadeGun gun) override;
    bool LoadYmzRom(std::span<const u8> bytes) override { return ymz_.LoadRom(bytes); }
    void SetArcadeDips(u8 switches, bool low_res) override { dips_ = switches; low_res_ = low_res; }
    void AdvanceCycles(CycleCount cycles, u32 clock_hz) override;
    void MixAudio(i16& left, i16& right) override;

    u8 Read8(PhysAddr offset, CpuId cpu) override;
    u16 Read16(PhysAddr offset, CpuId cpu) override;
    u32 Read32(PhysAddr offset, CpuId cpu) override;
    void Write8(PhysAddr offset, u8 value, CpuId cpu) override;
    void Write16(PhysAddr offset, u16 value, CpuId cpu) override;
    void Write32(PhysAddr offset, u32 value, CpuId cpu) override;

private:
    void WriteMasked(PhysAddr offset, u16 value, u16 mask);
    [[nodiscard]] u16 GunCoordinate(unsigned port, bool vertical) const;
    [[nodiscard]] u16 GunSwitches() const;

    std::function<u16(u16)> sio_peer_;
    AtapiDrive drive_{AtapiDrive::Kind::ArcadeOptical};
    Ymz280b ymz_;
    Eeprom93C46 eeprom_;
    M48T58 timekeeper_;
    ArcadeInputs inputs_;
    std::array<ArcadeGun, 2> guns_{};
    u16 players_ = 0, sio_ = 0, atapi_control_ = 0x8000;
    u8 dips_ = 0xff;
    bool low_res_ = true, timekeeper_installed_ = false;
};

}  // namespace m2
