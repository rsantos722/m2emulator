#include "m2/cde/cde.h"
#include "m2/bus/address_bus.h"
#include <algorithm>
#include <cstring>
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
void Cde::EjectDisc() {
    const bool was_closed = cd_state_ != 0;
    disc_.reset();
    cd_state_ = 0; // DRV_OPEN
    cd_cycles_ = cd_status_cycles_ = 0;
    cd_q_report_ = 0;
    cd_command_.clear();
    cd_packets_.clear(); cd_status_index_ = 0;
    for (auto& dma : cd_dma_) dma = {};
    int_status_ &= ~0x6c18U; // CD DMA/status only; preserve ARM_ABORT.
    bblock_ |= 0x88U;
    // Once SWREPORTEN is enabled, the driver owns drawer-open handling.
    // Its close-limit falling edge takes the drive offline before Jump2Dipir.
    // Raising MC first sets CD_DIPIRING and prevents the daemon from handling
    // that edge, deadlocking the operator's duck callback against the daemon.
    if (!cd_sw_report_) int_status_ |= 0x04000000U;
    if (cd_cip_report_) CdPacket({0x1b, cd_state_});
    if (cd_sw_report_ && was_closed) {
        // Leave the close limit switch before reaching the open limit.
        // HandleSwReport uses the close-switch falling edge to take the
        // device offline and enter Jump2Dipir.
        CdPacket({0x1d, 0, 2});
        CdPacket({0x1d, 1, 1});
    }
}
void Cde::InsertDisc(std::shared_ptr<const DiscImage> disc) {
    if (!disc) { EjectDisc(); return; }
    EjectDisc();
    disc_ = std::move(disc);
    cd_state_ = 2; // DRV_PAUSE
    SignalMediaChange(0x88U);
    cd_sector_ = 150; cd_q_point_ = 0;
    if (cd_cip_report_) CdPacket({0x1b, cd_state_});
    if (cd_sw_report_) {
        CdPacket({0x1d, 0, 1});
        CdPacket({0x1d, 2, 2});
    }
}
void Cde::CdPacket(std::vector<u8> packet) {
    const bool empty = cd_packets_.empty();
    cd_packets_.push_back(std::move(packet));
    if (empty) int_status_ |= 0x18U;
}
void Cde::CdQReport() {
    std::vector<u8> q(11, 0); q[0] = 0x1c; q[1] = 0x41;
    const auto tracks = disc_ ? disc_->Tracks() : std::span<const DiscImage::Track>{};
    const auto point = cd_q_point_++ % (3 + std::max<std::size_t>(tracks.size(), 1));
    if (point < 2) {
        q[3] = static_cast<u8>(0xa0 + point);
        q[8] = tracks.empty() ? 1 : Bcd(point == 0 ? tracks.front().number : tracks.back().number);
    } else {
        u32 lba = disc_ ? disc_->SectorCount() : 0;
        q[3] = 0xa2;
        if (point >= 3) {
            const DiscImage::Track track = tracks.empty() ? DiscImage::Track{1, false, 0, 0} :
                tracks[point - 3];
            q[1] = track.audio ? 0x01 : 0x41;
            q[3] = Bcd(track.number);
            lba = track.index_lba;
        }
        const u32 msf = Msf(150 + lba);
        q[8] = static_cast<u8>(msf >> 16U);
        q[9] = static_cast<u8>(msf >> 8U);
        q[10] = static_cast<u8>(msf);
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
                if (arg == 0) {
                    // CDROMCMD_OPEN_DRAWER / EjectDisk uses PPSO OPEN.
                    EjectDisc();
                    if (on_disc_eject_) on_disc_eject_();
                    // Command acknowledgment precedes unsolicited reports.
                    cd_packets_.push_front({cmd});
                    int_status_ |= 0x18U;
                    break;
                }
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
            case 0x0d:
                cd_sw_report_ = arg >= 2 ? arg : 0;
                if (arg) CdPacket({0x1d, static_cast<u8>(cd_state_ ? 2 : 1), 0});
                break;
            default: break;
        }
    }
    cd_command_.clear();
}
void Cde::CdTransfer() {
    if (!disc_ || !bus_ || cd_sector_ < 150U) return;
    const u32 lba = cd_sector_ - 150U;
    const auto* track = disc_->TrackAt(lba);
    const bool audio = cd_format_ == 0 && track && track->audio;
    std::array<u8, DiscImage::kRawSectorSize> sector{};
    if (audio) {
        std::array<i16, DiscImage::kAudioFramesPerSector * 2> samples{};
        if (!disc_->ReadAudioSector(lba, samples)) return;
        for (std::size_t i = 0; i < samples.size(); ++i)
            WriteBe16(sector.data() + i * 2, static_cast<u16>(samples[i]));
    } else {
        const u32 header = (Msf(cd_sector_) << 8U) | 1U;
        if (disc_->HasRawSectors()) {
            if (!track || track->audio || !disc_->ReadRawSector(lba, sector)) return;
            // Strip the 12 sync bytes. Bob appends a four-byte completion word.
            std::memmove(sector.data(), sector.data() + 12, 2340);
        } else {
            WriteBe32(sector.data(), header);
            if (!disc_->ReadSector(lba, std::span<u8>(sector).subspan(4, DiscImage::kSectorSize))) return;
        }
        WriteBe32(sector.data() + 2340, header);
    }
    const std::size_t start = audio || (cd_format_ & 0x10U) ? 0U : 4U;
    const std::size_t available = audio ? sector.size() :
        (cd_format_ & 8U) ? 2344U - start : DiscImage::kSectorSize;
    bool transferred = false;
    for (std::size_t i = 0; i < cd_dma_.size(); ++i) {
        auto& dma = cd_dma_[i];
        if ((dma.control & 0x80U) == 0) continue;
        // The second DMA channel carries physical subcode timing.
        if (dma.count > available || i != 0) { int_status_ |= i == 0 ? 0x2000U : 0x4000U; continue; }
        if (u8* dst = bus_->SdramPointer(dma.address, dma.count)) {
            // dipir's dev.lccd.c leaves CDE_DMA_GLOBAL=0 on CD_DMA1 and reads
            // DiscBlock headers/completion without invalidating its data cache.
            bus_->DmaWrite(dma.address, dma.count);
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
