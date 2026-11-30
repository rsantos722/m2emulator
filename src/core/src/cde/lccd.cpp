#include "m2/cde/cde.h"
#include "m2/bus/address_bus.h"
#include <algorithm>
namespace m2 {
namespace {
u8 Bcd(u32 n) { return static_cast<u8>(((n / 10U) << 4U) | (n % 10U)); }
u32 Msf(u32 sector) { return (static_cast<u32>(Bcd(sector / 4500U)) << 16U) | (static_cast<u32>(Bcd((sector / 75U) % 60U)) << 8U) | Bcd(sector % 75U); }
}
void Cde::MountDisc(std::shared_ptr<const DiscImage> disc) {
    disc_ = std::move(disc); cd_state_ = disc_ ? 2U : 0U;
    if (disc_) bblock_ |= 0x88U;
    else bblock_ &= ~0x88U;
}
void Cde::CdPacket(std::vector<u8> packet) {
    const bool empty = cd_packets_.empty();
    cd_packets_.push_back(std::move(packet));
    if (empty) int_status_ |= 0x18U;
}
void Cde::CdQReport() {
    std::vector<u8> q(11, 0); q[0] = 0x1c; q[1] = 0x41;
    const std::array<u8, 4> points{0xa0, 0xa1, 0xa2, 1};
    q[3] = points[cd_q_point_++ % 4U];
    if (q[3] == 0xa0 || q[3] == 0xa1) q[8] = 1;
    else {
        const u32 msf = Msf(q[3] == 1 ? 150U : 150U + (disc_ ? disc_->SectorCount() : 0U));
        q[8] = static_cast<u8>(msf >> 16U); q[9] = static_cast<u8>(msf >> 8U); q[10] = static_cast<u8>(msf);
    }
    CdPacket(std::move(q));
}
void Cde::CdCommand(u32 value) {
    int_status_ |= 0x20U;
    if (value == 0x180U) {
        if (!cd_packets_.empty() && cd_status_index_ >= cd_packets_.front().size()) { cd_packets_.pop_front(); cd_status_index_ = 0; }
        // The next packet follows the serial FIFO-empty handshake. Delay its
        // flush edge until the host has acknowledged the preceding interrupt.
        if (!cd_packets_.empty()) cd_status_cycles_ = 512U;
        return;
    }
    cd_command_.push_back(static_cast<u8>(value));
    const u8 cmd = cd_command_[0];
    std::size_t length = 2;
    switch (cmd) {
        case 0x83: length = 7; break;
        case 4: case 6: length = 3; break;
        case 9: case 0x21: case 0x24: length = 4; break;
        default: break;
    }
    if (cd_command_.size() < length) return;
    if (cmd == 0x83) {
        CdPacket({0x83, 0, 0, 0, 0, 0x30, 1, 0, 0, 0, 0, 0});
    } else if (cmd == 0x21) {
        CdPacket({0x21, 0, 0, 0, 0, 0, 0, 0});
    } else if (cmd == 0x24) {
        // Cooked sector images do not contain the physical W channel used
        // by pressed-disc authentication. Report unsupported, never invent it.
        CdPacket({0xa4, 0, 0, 0, 0, 0, 0, 0});
    } else if (cmd == 0x0b && cd_command_[1] >= 2) {
        // Enabling drive-state reports returns the current state with the
        // command acknowledgment. The driver uses it as soon as the command completes.
        cd_cip_report_ = cd_command_[1];
        CdPacket({cmd, 0x1b, cd_state_});
    } else {
        CdPacket({cmd});
        const u8 arg = cd_command_[1];
        switch (cmd) {
            case 6: cd_format_ = arg; break;
            case 8:
                cd_state_ = disc_ ? arg : 0U;
                if (cd_cip_report_) CdPacket({0x1b, cd_state_});
                break;
            case 9:
                cd_sector_ = (static_cast<u32>(arg) << 16U) | (static_cast<u32>(cd_command_[2]) << 8U) | cd_command_[3];
                cd_state_ = disc_ ? 2U : 0U; cd_cycles_ = 0;
                if (cd_cip_report_) CdPacket({0x1b, cd_state_});
                break;
            case 0x0b:
                cd_cip_report_ = 0;
                if (arg) CdPacket({0x1b, cd_state_});
                break;
            case 0x0c:
                cd_q_report_ = arg >= 2 ? arg : 0U;
                if (arg) CdQReport();
                break;
            case 0x0d: if (arg) CdPacket({0x1d, static_cast<u8>(cd_state_ ? 2 : 1), 0}); break;
            default: break;
        }
    }
    cd_command_.clear();
}
void Cde::CdTransfer() {
    if (!disc_ || !bus_ || cd_sector_ < 150U) return;
    std::array<u8, 2344> sector{};
    const u32 header = (Msf(cd_sector_) << 8U) | 1U;
    WriteBe32(sector.data(), header); WriteBe32(sector.data() + 2340, header);
    if (!disc_->ReadSector(cd_sector_ - 150U, std::span<u8>(sector).subspan(4, 2048))) return;
    bool transferred = false;
    for (std::size_t i = 0; i < cd_dma_.size(); ++i) {
        auto& dma = cd_dma_[i];
        if ((dma.control & 0x80U) == 0) continue;
        // ISO-2048 has no auxiliary/audio data for channel two.
        const std::size_t start = (cd_format_ & 0x10U) ? 0U : 4U;
        const std::size_t available = (cd_format_ & 8U) ? sector.size() - start : 2048U;
        if (dma.count > available || i != 0) { int_status_ |= i == 0 ? 0x2000U : 0x4000U; continue; }
        if (u8* dst = bus_->SdramPointer(dma.address, dma.count)) {
            std::copy_n(sector.data() + start, dma.count, dst);
            dma.address += dma.count; dma.count = 0;
            int_status_ |= i == 0 ? 0x400U : 0x800U;
            transferred = true;
            if ((dma.control & 0x40U) != 0) {
                dma.address = dma.next_address; dma.count = dma.next_count;
                if ((dma.control & 0x20U) == 0) dma.control &= ~0x40U;
            } else dma.control &= ~0x80U;
        }
    }
    if (transferred) ++cd_sector_;
}
void Cde::AdvanceCycles(CycleCount cycles) {
    AdvanceDma(cycles);
    if (cd_status_cycles_ != 0) {
        if (cycles >= cd_status_cycles_) { cd_status_cycles_ = 0; int_status_ |= 0x18U; }
        else cd_status_cycles_ -= cycles;
    }
    if (unique_id_cycles_ != 0) {
        if (cycles >= unique_id_cycles_) { unique_id_cycles_ = 0; int_status_ |= 0x00100000U; }
        else unique_id_cycles_ -= cycles;
    }
    cd_cycles_ += cycles;
    constexpr CycleCount period = 444444U; // 2x data rate at 66.667 MHz
    while (cd_cycles_ >= period) {
        cd_cycles_ -= period;
        if (cd_state_ == 3) CdTransfer();
        if (cd_q_report_ && cd_packets_.size() < 2U) CdQReport();
    }
}
}
