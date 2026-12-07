#include "m2/boards/board.h"

#include <array>
#include <vector>

#include "atapi_drive.h"
#include "ata_disk.h"
#include "ns16550.h"
#include "konami_arcade_board.h"

namespace m2 {

namespace {

class SimpleBoard final : public BoardExpansion {
public:
    explicit SimpleBoard(HardwareProfile profile) : profile_(profile) {}

    void Reset() override {}
    [[nodiscard]] HardwareProfile Profile() const noexcept override { return profile_; }
    [[nodiscard]] std::string_view Name() const noexcept override {
        return (profile_ == HardwareProfile::DevKit16MB) ? "Board::DevKit" : "Board::FZ35S";
    }
    u32 Read32(PhysAddr, CpuId) override { return 0; }
    void Write32(PhysAddr, u32, CpuId) override {}

private:
    HardwareProfile profile_;
};

/// Panasonic retail expansion board. M2X routes the optical drive through
/// BioBus device 5 and exposes its interrupt at the board interrupt register.
class PanasonicBoard final : public BoardExpansion {
public:
    explicit PanasonicBoard(HardwareProfile profile) : profile_(profile) { RefreshGpio1(); }

    void Reset() override {
        status_reg_ = 0;
        drive_.Reset();
        disk_.Reset();
        floppy_.Reset();
        select_slave_ = false;
        gpio_direction_ = 0;
        gpio_output_ = 0;
        sram_gpio_ = {};
        interrupt_registers_ = {};
        serial_ = {};
        RefreshGpio1();
    }
    [[nodiscard]] HardwareProfile Profile() const noexcept override { return profile_; }
    [[nodiscard]] std::string_view Name() const noexcept override {
        return HasAtapi() ? "Board::FZ35S" : "Board::KioskM2X";
    }
    [[nodiscard]] u32 SystemConfigStraps() const noexcept override {
        if (!HasAtapi()) return 0;
        return (8U << 15U) | (1U << 26U) | ((disk_.Present() || floppy_.HasFloppyDrive()) ? 1U << 25U : 0U);
    }
    [[nodiscard]] u32 BioBusDeviceDetect() const noexcept override {
        return HasAtapi() ? 0x80U : 0; // CDE_DEV5_PRESENT
    }
    [[nodiscard]] u32 BioBusMediaBlock() const noexcept override {
        return HasAtapi() && drive_.HasMedia() ? 0x104U : 0; // DEV5_BLOCK | DEV5_DIPIR
    }
    bool MountDisc(const std::shared_ptr<const DiscImage>& disc) override {
        if (!HasAtapi()) return false;
        drive_.MountDisc(disc);
        RefreshGpio1();
        return true;
    }
    bool ChangeDisc(const std::shared_ptr<const DiscImage>& disc) override {
        if (!HasAtapi()) return false;
        if (disc) drive_.InsertDisc(disc); else drive_.EjectDisc();
        RefreshGpio1();
        return true;
    }
    bool LoadHardDisk(const std::filesystem::path& path, std::string& error) override {
        if (!HasAtapi()) return BoardExpansion::LoadHardDisk(path, error);
        if (floppy_.HasFloppyDrive()) {
            error = "The SuperDisk drive occupies the secondary IDE position";
            return false;
        }
        const bool loaded = disk_.Load(path, error);
        RefreshGpio1();
        return loaded;
    }
    bool LoadFloppy(const std::filesystem::path& path, std::string& error) override {
        if (!HasAtapi()) return BoardExpansion::LoadFloppy(path, error);
        if (disk_.Present()) {
            error = "The hard disk occupies the secondary IDE position";
            return false;
        }
        const bool loaded = floppy_.LoadFloppy(path, error);
        RefreshGpio1();
        return loaded;
    }
    bool LoadSramDisk(std::span<const u8> image) override {
        if (!HasAtapi() || image.size() != kSramDiskSize) return false;
        sram_ = std::vector<u8>(image.begin(), image.end());
        return true;
    }
    [[nodiscard]] std::span<const u8> SramDiskImage() const override { return sram_; }

    u8 Read8(PhysAddr offset, CpuId cpu) override {
        const u8 value = Read8Impl(offset, cpu);
        RefreshGpio1();
        return value;
    }
    void Write8(PhysAddr offset, u8 value, CpuId cpu) override {
        Write8Impl(offset, value, cpu);
        RefreshGpio1();
    }
    u16 Read16(PhysAddr offset, CpuId cpu) override {
        const u16 value = Read16Impl(offset, cpu);
        RefreshGpio1();
        return value;
    }
    void Write16(PhysAddr offset, u16 value, CpuId cpu) override {
        Write16Impl(offset, value, cpu);
        RefreshGpio1();
    }

    u32 Read32(PhysAddr offset, CpuId) override {
        if (MapsSram(offset, 4))
            return (sram_gpio_[0] & kSramReadDisable) ? 0 : ReadBe32(sram_.data() + (offset - kSramBase));
        if (!HasAtapi() && offset == 0x00000000U) {
            return status_reg_;
        }
        return 0;
    }

    void Write32(PhysAddr offset, u32 value, CpuId) override {
        if (MapsSram(offset, 4)) {
            if ((sram_gpio_[1] & kSramWriteProtect) == 0)
                WriteBe32(sram_.data() + (offset - kSramBase), value);
            return;
        }
        if (!HasAtapi() && offset == 0x00000000U) {
            status_reg_ = value;
        }
    }

private:
    u8 Read8Impl(PhysAddr offset, CpuId cpu) {
        if (HasAtapi()) {
            if (!sram_.empty()) {
                if (MapsSram(offset, 1))
                    return (sram_gpio_[0] & kSramReadDisable) ? 0 : sram_[offset - kSramBase];
                if (offset == kGpioBase + 1U || offset == kGpioBase + 5U) return sram_gpio_[0];
                if (offset == kGpioBase + 3U || offset == kGpioBase + 7U) return sram_gpio_[1];
            }
            if (offset >= kIdeBase && offset < kIdeBase + 0x20U) {
                const auto reg = offset - kIdeBase;
                if (select_slave_ && floppy_.HasFloppyDrive()) return floppy_.ReadRegister(reg);
                if (select_slave_ && disk_.Present()) return disk_.ReadRegister(reg);
                return drive_.ReadRegister(reg);
            }
            if (offset >= kSerialA && offset <= kSerialA + 0x10U) return serial_[0].Read(offset - kSerialA);
            if (offset >= kSerialB && offset <= kSerialB + 0x10U) return serial_[1].Read(offset - kSerialB);
            if (offset == kGpioBase + 2U) {
                // The emulator's NTSC output corresponds to the composite/S-video switch setting.
                constexpr u8 composite_select = 0x40;
                return static_cast<u8>((composite_select & ~gpio_direction_) | (gpio_output_ & gpio_direction_));
            }
            if (offset == kGpioBase + 6U) return gpio_direction_;
            // SYSINFO_TAG_BATT checks this strap before exposing the Splitter Jr.
            if (offset == kBoardOptions)
                return kSplitterJrPresent | (sram_.empty() ? 0 : kSramPresent);
            if (offset >= kInterruptBase && offset < kInterruptBase + interrupt_registers_.size()) {
                if (offset == kInterruptBase) return IdeInterruptPending() ? 0x40U : 0;
                return interrupt_registers_[offset - kInterruptBase];
            }
        }
        return MmioDevice::Read8(offset, cpu);
    }
    void Write8Impl(PhysAddr offset, u8 value, CpuId cpu) {
        if (HasAtapi()) {
            if (!sram_.empty()) {
                if (MapsSram(offset, 1)) {
                    if ((sram_gpio_[1] & kSramWriteProtect) == 0) sram_[offset - kSramBase] = value;
                    return;
                }
                if (offset == kGpioBase + 5U) { sram_gpio_[0] = value; return; }
                if (offset == kGpioBase + 7U) { sram_gpio_[1] = value; return; }
            }
            if (offset >= kIdeBase && offset < kIdeBase + 0x20U) {
                const auto reg = offset - kIdeBase;
                if (reg == 0x0cU) select_slave_ = (value & 0x10U) != 0;
                if (reg == 0x0cU || reg == 0x1cU || !select_slave_) drive_.WriteRegister(reg, value);
                if (disk_.Present() && (reg == 0x0cU || reg == 0x1cU || select_slave_)) disk_.WriteRegister(reg, value);
                if (floppy_.HasFloppyDrive() && (reg == 0x0cU || reg == 0x1cU || select_slave_))
                    floppy_.WriteRegister(reg, value);
                return;
            }
            if (offset >= kSerialA && offset <= kSerialA + 0x10U) {
                serial_[0].Write(offset - kSerialA, value);
                return;
            }
            if (offset >= kSerialB && offset <= kSerialB + 0x10U) {
                serial_[1].Write(offset - kSerialB, value);
                return;
            }
            switch (offset) {
                case kGpioBase + 2U: gpio_output_ = value; return;
                case kGpioBase + 6U: gpio_direction_ = value; return;
                case kGpioBase + 10U: gpio_output_ |= value; return;
                case kGpioBase + 14U: gpio_output_ &= static_cast<u8>(~value); return;
                default: break;
            }
            if (offset > kInterruptBase && offset < kInterruptBase + interrupt_registers_.size()) {
                interrupt_registers_[offset - kInterruptBase] = value;
                return;
            }
        }
        MmioDevice::Write8(offset, value, cpu);
    }
    u16 Read16Impl(PhysAddr offset, CpuId cpu) {
        if (MapsSram(offset, 2))
            return (sram_gpio_[0] & kSramReadDisable) ? 0 : ReadBe16(sram_.data() + (offset - kSramBase));
        if (HasAtapi() && (offset == kIdeBase || (offset >= kIdeFifo && offset < kIdeFifoEnd))) {
            if (!select_slave_) return drive_.ReadData();
            if (floppy_.HasFloppyDrive()) return floppy_.ReadData();
            return disk_.Present() ? disk_.ReadData() : 0;
        }
        return MmioDevice::Read16(offset, cpu);
    }
    void Write16Impl(PhysAddr offset, u16 value, CpuId cpu) {
        if (MapsSram(offset, 2)) {
            if ((sram_gpio_[1] & kSramWriteProtect) == 0)
                WriteBe16(sram_.data() + (offset - kSramBase), value);
            return;
        }
        if (HasAtapi() && (offset == kIdeBase || (offset >= kIdeFifo && offset < kIdeFifoEnd))) {
            if (!select_slave_) drive_.WriteData(value);
            else if (floppy_.HasFloppyDrive()) floppy_.WriteData(value);
            else if (disk_.Present()) disk_.WriteData(value);
        } else {
            MmioDevice::Write16(offset, value, cpu);
        }
    }

    [[nodiscard]] bool MapsSram(PhysAddr offset, u32 width) const noexcept {
        return offset >= kSramBase && offset - kSramBase + width <= sram_.size();
    }
    [[nodiscard]] bool HasAtapi() const noexcept { return profile_ == HardwareProfile::FZ35S; }
    // CDE GPIO1 reads low while the IDE interrupt is pending and enabled.
    void RefreshGpio1() noexcept {
        SetCdeGpio1Input(HasAtapi() &&
                         !(IdeInterruptPending() && (interrupt_registers_[2] & 0x40U)));
    }
    [[nodiscard]] bool IdeInterruptPending() const noexcept {
        return drive_.InterruptPending() || (disk_.Present() && disk_.InterruptPending()) ||
               (floppy_.HasFloppyDrive() && floppy_.InterruptPending());
    }
    static constexpr PhysAddr kIdeBase = 0x05000000U;
    static constexpr PhysAddr kIdeFifo = 0x05c00000U;
    static constexpr PhysAddr kIdeFifoEnd = 0x06000000U;
    static constexpr PhysAddr kSerialA = 0x0e000000U;
    static constexpr PhysAddr kSerialB = 0x0e400000U;
    static constexpr PhysAddr kGpioBase = 0x0e800000U;
    static constexpr PhysAddr kInterruptBase = 0x0f800000U;
    static constexpr PhysAddr kBoardOptions = kInterruptBase + 9U;
    static constexpr u8 kSplitterJrPresent = 0x20U;
    // ROM board option 0x40 publishes M2XSRAM. GPIO pins 8 and 27 gate its
    // reads and writes, respectively, through the board's control bytes.
    static constexpr PhysAddr kSramBase = 0x0fc00000U;
    static constexpr u8 kSramPresent = 0x40U, kSramReadDisable = 0x80U, kSramWriteProtect = 0x10U;
    HardwareProfile profile_;
    AtapiDrive drive_;
    AtapiDrive floppy_{AtapiDrive::Kind::SuperDisk};
    AtaDisk disk_;
    bool select_slave_ = false;
    u8 gpio_direction_ = 0, gpio_output_ = 0;
    std::array<Ns16550, 2> serial_;
    std::array<u8, 9> interrupt_registers_{};
    std::vector<u8> sram_;
    std::array<u8, 2> sram_gpio_{};
    u32 status_reg_ = 0;
};

}  // namespace

std::unique_ptr<BoardExpansion> CreateBoardExpansion(HardwareProfile profile) {
    switch (profile) {
        case HardwareProfile::DevKit16MB:
            return std::make_unique<SimpleBoard>(profile);
        case HardwareProfile::KonamiArcade:
            return std::make_unique<KonamiArcadeBoard>();
        case HardwareProfile::FZ35S:
        case HardwareProfile::KioskM2X:
            return std::make_unique<PanasonicBoard>(profile);
    }
    return std::make_unique<PanasonicBoard>(HardwareProfile::FZ35S);
}

}  // namespace m2
