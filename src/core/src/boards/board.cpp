#include "m2/boards/board.h"

#include <array>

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

/// Panasonic M2 / M2X Kiosk board (FZ-21S / FZ-55 family).
/// Supports kiosk-specific BioBus peripherals (RS-232 serial / touchscreen / PCMCIA / MPEG card).
class KioskBoard final : public BoardExpansion {
public:
    void Reset() override { status_reg_ = 0; }

    [[nodiscard]] HardwareProfile Profile() const noexcept override {
        return HardwareProfile::KioskM2X;
    }

    [[nodiscard]] std::string_view Name() const noexcept override { return "Board::KioskM2X"; }

    u32 Read32(PhysAddr offset, CpuId) override {
        if (offset == 0x00000000U) {
            return status_reg_;
        }
        return 0;
    }

    void Write32(PhysAddr offset, u32 value, CpuId) override {
        if (offset == 0x00000000U) {
            status_reg_ = value;
        }
    }

private:
    u32 status_reg_ = 0;
};

}  // namespace

std::unique_ptr<BoardExpansion> CreateBoardExpansion(HardwareProfile profile) {
    switch (profile) {
        case HardwareProfile::ConsumerFZ35S:
        case HardwareProfile::DevKit16MB:
            return std::make_unique<ConsumerBoard>(profile);
        case HardwareProfile::KonamiArcade:
            return std::make_unique<KonamiArcadeBoard>();
        case HardwareProfile::KioskM2X:
            return std::make_unique<KioskBoard>();
    }
    return std::make_unique<ConsumerBoard>(HardwareProfile::ConsumerFZ35S);
}

}  // namespace m2
