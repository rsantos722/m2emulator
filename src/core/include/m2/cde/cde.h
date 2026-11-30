#pragma once

#include <functional>
#include <array>
#include <deque>
#include <memory>
#include <vector>
#include "m2/media/disc_image.h"
#include <string_view>

#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"
#include "m2/cde/batt_clock.h"
#include "m2/cde/storage_card.h"
#include "m2/machine/machine_profile.h"

namespace m2 {

/// Custom Device Engine (CDE / CDE2) mapped at PowerBus slot 4 (0x04000000).
/// Provides system/peripheral interrupts, reset & BioBus block control,
/// system configuration straps, MicroCard/Visa/CD-ROM bridges, and serial debug UART.
class Cde final : public MmioDevice {
public:
    using ConsoleCallback = std::function<void(std::string_view text)>;
    using ResetCallback = std::function<void()>;

    void AttachBus(class AddressBus* bus) noexcept { bus_ = bus; }
    void MountDisc(std::shared_ptr<const DiscImage> disc);
    void AdvanceCycles(CycleCount cycles);

    void Reset(HardwareProfile profile = HardwareProfile::ConsumerFZ35S,
               VideoStandard video_standard = VideoStandard::Ntsc);
    void ClearBlockEnableForSoftReset() noexcept { bblock_en_ &= ~1U; }

    void SetConsoleCallback(ConsoleCallback cb) { on_console_ = std::move(cb); }
    void SetResetCallbacks(ResetCallback on_soft_reset, ResetCallback on_hard_reset) {
        on_soft_reset_ = std::move(on_soft_reset);
        on_hard_reset_ = std::move(on_hard_reset);
    }
    [[nodiscard]] BattClock& BatteryClock() noexcept { return batt_clock_; }
    [[nodiscard]] StorageCard& Microslot() noexcept { return storage_card_; }
    void SetDiagPortConnected(bool connected) noexcept;

    [[nodiscard]] std::string_view Name() const noexcept override { return "CDE"; }
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;

    [[nodiscard]] bool HasPendingInterrupt() const noexcept {
        return (int_status_ & int_enable_) != 0;
    }

private:
    struct CdDma { u32 control = 0, address = 0, count = 0, next_address = 0, next_count = 0; };
    std::array<std::array<u32, 8>, 2> general_dma_{};
    void AdvanceDma(CycleCount cycles);
    BattClock batt_clock_;
    StorageCard storage_card_;
    AddressBus* bus_ = nullptr;
    std::shared_ptr<const DiscImage> disc_;
    std::array<CdDma, 2> cd_dma_{};
    std::vector<u8> cd_command_;
    std::deque<std::vector<u8>> cd_packets_;
    std::size_t cd_status_index_ = 0;
    u8 cd_state_ = 0, cd_format_ = 0x78, cd_cip_report_ = 0, cd_q_report_ = 0, cd_q_point_ = 0;
    u32 cd_sector_ = 150;
    CycleCount cd_cycles_ = 0;
    CycleCount cd_status_cycles_ = 0;
    CycleCount unique_id_cycles_ = 0;
    void CdCommand(u32 value);
    void CdPacket(std::vector<u8> packet);
    void CdQReport();
    void CdTransfer();
    static constexpr u32 kIntSdbgWrtDone = 0x10000000U;
    static constexpr u32 kIntSdbgRdDone = 0x08000000U;

    u32 device_id_ = 0x00010000U;  // CDE_DEVICE_ID_TYPE = 1
    u32 device_rev_ = 0x00000002U; // CDE2 nominal revision
    u32 sdbg_cntl_ = 0;
    u32 sdbg_rd_ = 0;
    u32 int_status_ = kIntSdbgWrtDone;
    u32 int_enable_ = 0;
    u32 reset_cntl_ = 0;
    u32 rom_disable_ = 0;
    u32 gpio1_ = 0;
    u32 gpio2_ = 0;

    // BioBus & system configuration registers
    u32 dev_detect_ = 0;
    u32 bblock_ = 0;
    u32 bblock_en_ = 1U;  // CDE_BLOCK_CLEAR = 1 on hard reset, 0 on soft reset
    u32 dev0_setup_ = 0x0800U;  // 16-bit boot ROM default width
    u32 dev0_cycle_time_ = 0;
    u32 system_conf_ = 0;  // Stored as raw register value (active-low / inverted)
    u32 visa_dis_ = 0;
    bool diag_port_connected_ = false;

    ConsoleCallback on_console_;
    ResetCallback on_soft_reset_;
    ResetCallback on_hard_reset_;
};

}  // namespace m2
