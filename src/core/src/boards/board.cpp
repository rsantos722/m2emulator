#include "m2/boards/board.h"

#include <array>

#include "atapi_drive.h"
#include "ata_disk.h"
#include "ns16550.h"

namespace m2 {

namespace {

class ConsumerBoard final : public BoardExpansion {
public:
    explicit ConsumerBoard(HardwareProfile profile) : profile_(profile) {}

    void Reset() override {}
    [[nodiscard]] HardwareProfile Profile() const noexcept override { return profile_; }
    [[nodiscard]] std::string_view Name() const noexcept override {
        return (profile_ == HardwareProfile::DevKit16MB) ? "Board::DevKit" : "Board::ConsumerFZ35S";
    }
    u32 Read32(PhysAddr, CpuId) override { return 0; }
    void Write32(PhysAddr, u32, CpuId) override {}

private:
    HardwareProfile profile_;
};

/// Konami M2 Arcade bottom board (PWB403045B) paired with FZ-20B1AK top board.
/// BioBus offsets relative to 0x30000000:
///   - 0x07400000: 93C46 Serial EEPROM control
///   - 0x07600000: ATAPI / CD-DA control
///   - 0x07A00020: JAMMA I/O 0 (coins, P1/P2, lightgun)
///   - 0x07C00010: Konami SIO
///   - 0x07E00000: JAMMA I/O 1 (DIP switches, service/test)
///   - 0x0F000000: ATAPI IDE CD-ROM (Panasonic CR-583)
class KonamiArcadeBoard final : public BoardExpansion {
public:
    void Reset() override {
        dip_switches_ = 0xFFU;
        io0_ = 0xFFFFFFFFU;  // Active-low JAMMA inputs default unpressed
        io1_ = 0xFFFFFFFFU;
        eeprom_ctrl_ = 0;
    }

    [[nodiscard]] HardwareProfile Profile() const noexcept override {
        return HardwareProfile::KonamiArcade;
    }

    [[nodiscard]] std::string_view Name() const noexcept override { return "Board::KonamiM2Arcade"; }

    u32 Read32(PhysAddr offset, CpuId) override {
        if (offset >= 0x07A00020U && offset < 0x07A00040U) {
            return io0_;
        }
        if (offset >= 0x07E00000U && offset < 0x07E00010U) {
            return io1_;
        }
        return 0;
    }

    void Write32(PhysAddr offset, u32 value, CpuId) override {
        if (offset >= 0x07400000U && offset < 0x07400008U) {
            eeprom_ctrl_ = value;
        }
    }

private:
    u32 dip_switches_ = 0xFFU;
    u32 io0_ = 0xFFFFFFFFU;
    u32 io1_ = 0xFFFFFFFFU;
    u32 eeprom_ctrl_ = 0;
};

/// Panasonic retail expansion board. M2X routes the optical drive through
/// BioBus device 5 and exposes its interrupt at the board interrupt register.
class PanasonicBoard final : public BoardExpansion {
public:
    explicit PanasonicBoard(HardwareProfile profile) : profile_(profile) {}

    void Reset() override {
        status_reg_ = 0;
        drive_.Reset();
        disk_.Reset();
        select_slave_ = false;
        gpio_direction_ = 0;
        gpio_output_ = 0;
        interrupt_registers_ = {};
        serial_ = {};
    }
    [[nodiscard]] HardwareProfile Profile() const noexcept override { return profile_; }
    [[nodiscard]] std::string_view Name() const noexcept override {
        return HasAtapi() ? "Board::ConsumerFZ35S" : "Board::KioskM2X";
    }
    [[nodiscard]] u32 SystemConfigStraps() const noexcept override {
        if (!HasAtapi()) return 0;
        return (8U << 15U) | (1U << 26U) | (disk_.Present() ? 1U << 25U : 0U);
    }
    [[nodiscard]] u32 BioBusDeviceDetect() const noexcept override {
        return HasAtapi() ? 0x80U : 0; // CDE_DEV5_PRESENT
    }
    [[nodiscard]] u32 BioBusMediaBlock() const noexcept override {
        return HasAtapi() && drive_.HasMedia() ? 0x104U : 0; // DEV5_BLOCK | DEV5_DIPIR
    }
    [[nodiscard]] bool CdeGpio1Input() const noexcept override {
        return HasAtapi() && !(IdeInterruptPending() && (interrupt_registers_[2] & 0x40U));
    }
    bool MountDisc(const std::shared_ptr<const DiscImage>& disc) override {
        if (!HasAtapi()) return false;
        drive_.MountDisc(disc);
        return true;
    }
    bool LoadHardDisk(const std::filesystem::path& path, std::string& error) override {
        if (!HasAtapi()) return BoardExpansion::LoadHardDisk(path, error);
        return disk_.Load(path, error);
    }

    u8 Read8(PhysAddr offset, CpuId cpu) override {
        if (HasAtapi()) {
            if (offset >= kIdeBase && offset < kIdeBase + 0x20U) {
                const auto reg = offset - kIdeBase;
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
            if (offset == kBoardOptions) return kSplitterJrPresent;
            if (offset >= kInterruptBase && offset < kInterruptBase + interrupt_registers_.size()) {
                if (offset == kInterruptBase) return IdeInterruptPending() ? 0x40U : 0;
                return interrupt_registers_[offset - kInterruptBase];
            }
        }
        return MmioDevice::Read8(offset, cpu);
    }
    void Write8(PhysAddr offset, u8 value, CpuId cpu) override {
        if (HasAtapi()) {
            if (offset >= kIdeBase && offset < kIdeBase + 0x20U) {
                const auto reg = offset - kIdeBase;
                if (reg == 0x0cU) select_slave_ = (value & 0x10U) != 0;
                if (reg == 0x0cU || reg == 0x1cU || !select_slave_) drive_.WriteRegister(reg, value);
                if (disk_.Present() && (reg == 0x0cU || reg == 0x1cU || select_slave_)) disk_.WriteRegister(reg, value);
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
    u16 Read16(PhysAddr offset, CpuId cpu) override {
        if (HasAtapi() && (offset == kIdeBase || (offset >= kIdeFifo && offset < kIdeFifoEnd))) {
            return select_slave_ ? (disk_.Present() ? disk_.ReadData() : 0) : drive_.ReadData();
        }
        return MmioDevice::Read16(offset, cpu);
    }
    void Write16(PhysAddr offset, u16 value, CpuId cpu) override {
        if (HasAtapi() && (offset == kIdeBase || (offset >= kIdeFifo && offset < kIdeFifoEnd))) {
            if (!select_slave_) drive_.WriteData(value);
            else if (disk_.Present()) disk_.WriteData(value);
        } else {
            MmioDevice::Write16(offset, value, cpu);
        }
    }

    u32 Read32(PhysAddr offset, CpuId) override {
        if (!HasAtapi() && offset == 0x00000000U) {
            return status_reg_;
        }
        return 0;
    }

    void Write32(PhysAddr offset, u32 value, CpuId) override {
        if (!HasAtapi() && offset == 0x00000000U) {
            status_reg_ = value;
        }
    }

private:
    [[nodiscard]] bool HasAtapi() const noexcept { return profile_ == HardwareProfile::ConsumerFZ35S; }
    [[nodiscard]] bool IdeInterruptPending() const noexcept {
        return drive_.InterruptPending() || (disk_.Present() && disk_.InterruptPending());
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
    HardwareProfile profile_;
    AtapiDrive drive_;
    AtaDisk disk_;
    bool select_slave_ = false;
    u8 gpio_direction_ = 0, gpio_output_ = 0;
    std::array<Ns16550, 2> serial_;
    std::array<u8, 9> interrupt_registers_{};
    u32 status_reg_ = 0;
};

}  // namespace

std::unique_ptr<BoardExpansion> CreateBoardExpansion(HardwareProfile profile) {
    switch (profile) {
        case HardwareProfile::DevKit16MB:
            return std::make_unique<ConsumerBoard>(profile);
        case HardwareProfile::KonamiArcade:
            return std::make_unique<KonamiArcadeBoard>();
        case HardwareProfile::ConsumerFZ35S:
        case HardwareProfile::KioskM2X:
            return std::make_unique<PanasonicBoard>(profile);
    }
    return std::make_unique<PanasonicBoard>(HardwareProfile::ConsumerFZ35S);
}

}  // namespace m2
