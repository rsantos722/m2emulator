#pragma once

#include <filesystem>
#include <functional>
#include <span>
#include <memory>
#include <string>
#include <string_view>

#include "m2/bus/mmio_device.h"
#include "m2/machine/machine_profile.h"

namespace m2 {

class DiscImage;

enum class ArcadeMemory : u8 { Eeprom, Timekeeper };

struct ArcadeInputs {
    bool coin1 = false, coin2 = false, service = false, test = false;
};

struct ArcadeGun {
    // Beam coordinates in pixels. Negative coordinates are off screen.
    i32 x = -1, y = -1;
    bool trigger = false, reload = false;
};

/// Board-specific hardware expansion attached to BioBus (0x30000000..0x3FFFFFFF)
/// and platform I/O hooks. Isolates Konami M2 arcade hardware (JAMMA, 93C46 EEPROM,
/// ATAPI CR-583 CD-ROM, lightguns) and Panasonic M2/M2X kiosk hardware (touchscreen,
/// serial/PCMCIA, MPEG cards) from the shared BDA + PPC602 + CDE core.
class BoardExpansion : public MmioDevice {
public:
    static constexpr std::size_t kSramDiskSize = 128U * 1024U;
    virtual void Reset() = 0;
    [[nodiscard]] virtual HardwareProfile Profile() const noexcept = 0;
    virtual bool MountDisc(const std::shared_ptr<const DiscImage>&) { return false; }
    virtual bool ChangeDisc(const std::shared_ptr<const DiscImage>&) { return false; }
    virtual bool LoadHardDisk(const std::filesystem::path&, std::string& error) {
        error = "IDE hard disks require the Panasonic FZ-35S board";
        return false;
    }
    virtual bool LoadFloppy(const std::filesystem::path&, std::string& error) {
        error = "SuperDisk drives require the Panasonic FZ-35S board";
        return false;
    }
    virtual bool LoadSramDisk(std::span<const u8>) { return false; }
    [[nodiscard]] virtual std::span<const u8> SramDiskImage() const { return {}; }
    virtual void AdvanceCycles(CycleCount, u32) {}
    virtual void MixAudio(i16&, i16&) {}
    // Synchronous link endpoint for the Konami SIO data latch. Returns the
    // received word; without a peer the board retains its local latch behavior.
    virtual void SetArcadeSioPeer(std::function<u16(u16)>) {}
    virtual void SetArcadeInputs(ArcadeInputs) {}
    virtual void SetArcadePlayer(u32, u8) {}
    virtual void SetArcadeGun(u32, ArcadeGun) {}
    virtual bool LoadYmzRom(std::span<const u8>) { return false; }
    virtual void SetArcadeDips(u8, bool) {}
    [[nodiscard]] virtual u32 CpuIdStraps() const noexcept { return 0; }
    virtual bool LoadArcadeMemory(ArcadeMemory, std::span<const u8>) { return false; }
    [[nodiscard]] virtual std::span<const u8> ArcadeMemoryImage(ArcadeMemory) const { return {}; }
    [[nodiscard]] virtual u32 SystemConfigStraps() const noexcept { return 0; }
    [[nodiscard]] virtual u32 BioBusDeviceDetect() const noexcept { return 0; }
    [[nodiscard]] virtual u32 BioBusMediaBlock() const noexcept { return 0; }
    /// CDE GPIO1 input level. The machine samples this every CPU cycle, so
    /// boards publish changes through SetCdeGpio1Input() from the calls that
    /// can change the line instead of recomputing it on every read.
    [[nodiscard]] bool CdeGpio1Input() const noexcept { return cde_gpio1_input_; }

protected:
    void SetCdeGpio1Input(bool high) noexcept { cde_gpio1_input_ = high; }

private:
    bool cde_gpio1_input_ = false;
};

std::unique_ptr<BoardExpansion> CreateBoardExpansion(HardwareProfile profile);

}  // namespace m2
