#include "m2/cde/cde.h"
#include "m2/bus/address_bus.h"
#include "m2/bus/memory_map.h"
#include <algorithm>

namespace m2 {

namespace {

u32 BuildRawSysConf(HardwareProfile profile, VideoStandard video_standard, u32 board_straps) noexcept {
    // Boot ROM computes `temp = ~CDE_READ(CDE_BASE, CDE_SYSTEM_CONF)`.
    // Audio: BG_AUDIO_CONFIG_ASAHI (0 << 29), Language: US English (0), Encoder: 3DO DENC (0).
    u32 decoded = 0;
    switch (profile) {
        case HardwareProfile::ConsumerFZ35S:
            decoded |= (0U << 15U);  // SYSINFO_SYSTYPE_PLAYER
            break;
        case HardwareProfile::DevKit16MB:
            decoded |= (3U << 15U);  // SYSINFO_SYSTYPE_DEVCARD
            break;
        case HardwareProfile::KonamiArcade:
            return board_straps; // Konami coreboard presents the raw arcade straps.
        case HardwareProfile::KioskM2X:
            decoded |= (0U << 15U);  // Player / Kiosk
            break;
    }
    if (video_standard == VideoStandard::Pal) {
        decoded |= 0x00000001U;  // SC_VIDEO_MODE_3DO_PAL
    }
    return ~(decoded | board_straps);
}

}  // namespace

void Cde::Reset(HardwareProfile profile, VideoStandard video_standard,
                u32 board_straps, u32 device_detect, u32 media_block) {
    device_id_ = 0x00010000U;
    device_rev_ = 0x00000002U;
    sdbg_cntl_ = 0;
    sdbg_rd_ = 0;
    int_status_ = kIntSdbgWrtDone | (diag_port_connected_ ? kIntSdbgRdDone : 0U);
    int_enable_ = 0;
    reset_cntl_ = 0;
    rom_disable_ = 0;
    gpio1_ = 0;
    gpio2_ = 0;
    gpio1_input_ = false;

    batt_clock_.ResetInterface();
    storage_card_.ResetController();
    dev_detect_ = device_detect;
    bblock_ = media_block;
    bblock_en_ = 1U;  // Guaranteed 1 after hard reset
    bio_registers_ = {};
    bio_timing_ = {};
    bio_timing_[0] = 0x0800U;  // 16-bit boot ROM default width
    system_conf_ = BuildRawSysConf(profile, video_standard, board_straps);
    visa_dis_ = 0;
    general_dma_ = {};
    cd_dma_ = {}; cd_command_.clear(); cd_packets_.clear(); cd_status_index_ = 0;
    cd_state_ = disc_ ? 2U : 0U; cd_format_ = 0x78; cd_cip_report_ = 0; cd_q_report_ = 0;
    unique_id_cycles_ = 0;
    cd_status_cycles_ = 0;
    cd_sw_report_ = 0;
    cd_q_point_ = 0; cd_sector_ = 150; cd_cycles_ = 0;
    if (disc_) bblock_ |= 0x88U;
}

void Cde::SetDiagPortConnected(bool connected) noexcept {
    diag_port_connected_ = connected;
    if (connected) {
        int_status_ |= kIntSdbgRdDone;
    } else {
        int_status_ &= ~kIntSdbgRdDone;
    }
}

void Cde::SetGpio1Input(bool high) noexcept {
    if (high != gpio1_input_) {
        const u32 edge_enable = high ? 0x10U : 0x08U;
        if (gpio1_ & edge_enable) int_status_ |= 4U;
        gpio1_input_ = high;
    }
}

u32 Cde::Read32(PhysAddr offset, CpuId) {
    if (offset >= 0x0240U && offset <= 0x027cU) return bio_timing_[(offset - 0x0240U) / 4U];
    if (offset >= 0x1000U && offset <= 0x103cU)
        return general_dma_[(offset - 0x1000U) / 0x20U][(offset & 0x1fU) / 4U];
    if (offset >= 0x300U && offset <= 0x33cU) {
        const auto& dma = cd_dma_[(offset - 0x300U) / 0x20U];
        switch (offset & 0x1fU) {
            case 0: return dma.control; case 8: return dma.address; case 12: return dma.count;
            case 24: return dma.next_address; case 28: return dma.next_count; default: return 0;
        }
    }
    switch (offset) {
        case 0x002cU:
            if (cd_packets_.empty() || cd_status_index_ >= cd_packets_.front().size()) return 0;
            return 0x100U | cd_packets_.front()[cd_status_index_++];
        case 0x0000U: return device_id_;
        case 0x0004U: return device_rev_;
        case 0x000CU: return sdbg_cntl_;
        case 0x0010U: return sdbg_rd_;
        case 0x0018U: return int_status_;
        case 0x001CU: return int_enable_;
        case 0x0020U: return reset_cntl_;
        case 0x0024U: return rom_disable_;
        case 0x0030U: return gpio1_ | (gpio1_input_ ? 0x20U : 0U);
        case 0x0034U: return gpio2_;
        case 0x0224U: return 1U; // Dallas one-wire bus pulled high: no ID chip installed
        case 0x0200U: return dev_detect_;
        case 0x0204U: return bblock_;
        case 0x0208U: return bblock_en_;
        case 0x020cU: case 0x0214U: case 0x0218U: case 0x021cU:
        case 0x022cU: case 0x0230U: return bio_registers_[(offset - 0x020cU) / 4U];
        case 0x0280U: return system_conf_;
        case 0x0290U: return storage_card_.ReadByte();
        case 0x02A0U: return storage_card_.Status();
        case 0x0284U: return visa_dis_;
        default:      return 0;
    }
}

void Cde::Write32(PhysAddr offset, u32 value, CpuId) {
    const PhysAddr base = offset & ~0x400U;
    if (offset >= 0x0240U && offset <= 0x027cU) {
        bio_timing_[(offset - 0x0240U) / 4U] = value;
        return;
    }
    switch (base) {
        case 0x020cU: case 0x0214U: case 0x0218U: case 0x021cU:
        case 0x022cU: case 0x0230U: {
            auto& reg = bio_registers_[(base - 0x020cU) / 4U];
            if (offset & 0x400U) reg &= ~value;
            else reg |= value;
            return;
        }
        default: break;
    }
    if (base >= 0x1000U && base <= 0x103cU) {
        auto& dma = general_dma_[(base - 0x1000U) / 0x20U];
        const u32 reg = (base & 0x1fU) / 4U;
        if (reg == 0 && (value & 0x200U) && (offset & 0x400U) == 0) dma = {};
        else if (offset & 0x400U) dma[reg] &= ~value;
        else if (reg == 0) dma[reg] |= value;
        else dma[reg] = value;
        return;
    }
    if (base >= 0x300U && base <= 0x33cU) {
        auto& dma = cd_dma_[(base - 0x300U) / 0x20U];
        switch (base & 0x1fU) {
            case 0:
                if (offset & 0x400U) dma.control &= ~value;
                else if (value & 0x200U) dma = {};
                else dma.control |= value;
                break;
            case 8: dma.address = value; break; case 12: dma.count = value; break;
            case 24: dma.next_address = value; break; case 28: dma.next_count = value; break;
            default: break;
        }
        return;
    }
    switch (offset) {
        case 0x0028U: CdCommand(value); break;
        case 0x000CU: sdbg_cntl_ = value; break;
        case 0x0014U: {
            const char ch = static_cast<char>(value & 0xFFU);
            if (on_console_) {
                on_console_(std::string_view(&ch, 1));
            }
            int_status_ |= kIntSdbgWrtDone;
            break;
        }
        case 0x0018U: int_status_ |= value; break;   // CDE_INT_STS (set)
        case 0x0418U: int_status_ &= ~value; break;  // CDE_INT_STC (clear, +0x400)
        case 0x001CU: int_enable_ |= value; break;   // CDE_INT_ENABLE (set)
        case 0x041CU: int_enable_ &= ~value; break;  // CDE_INT_MASKC (clear, +0x400)
        case 0x0020U:
            reset_cntl_ = value;
            if ((value & 0x2U) != 0 && on_hard_reset_) {
                on_hard_reset_();
            } else if ((value & 0x1U) != 0 && on_soft_reset_) {
                on_soft_reset_();
            }
            break;
        case 0x0024U: rom_disable_ |= value; break;
        case 0x0424U: rom_disable_ &= ~value; break;
        case 0x0030U: gpio1_ = value & 0x1fU; break;
        case 0x0034U: gpio2_ = value; break;
        case 0x0220U:
            // Command completion is asynchronous: kernel clears ID_READY
            // immediately after writing as a workaround for a CDE silicon bug.
            unique_id_cycles_ = 512U;
            break;
        case 0x0204U: bblock_ |= value; break;
        case 0x0604U: bblock_ &= ~value; break;
        case 0x0208U: bblock_en_ |= value; break;
        case 0x0608U: bblock_en_ &= ~value; break;
        case 0x0284U: visa_dis_ |= value; break;
        case 0x0684U: visa_dis_ &= ~value; break;
        case 0x0290U: case 0x0294U: case 0x0298U: case 0x029cU:
            storage_card_.Send(((offset - 0x0290U) << 6U) | (value & 0xffU));
            break;
        case 0x02a0U: storage_card_.WriteStatus(value); break;
        default:      break;
    }
}

void Cde::AdvanceDma(CycleCount cycles) {
    if (!bus_) return;
    for (std::size_t channel = 0; channel < general_dma_.size(); ++channel) {
        auto& dma = general_dma_[channel];
        if ((dma[0] & 0x80U) == 0) continue;
        u32 setup = 0;
        if (dma[1] >= mem::kBootRomBase && dma[1] <= mem::kBioBusExpansionEnd) {
            const u32 slot = (dma[1] - mem::kBootRomBase) >> 26U;
            setup = bio_timing_[slot * 2U];
        }
        const bool write_to_biobus = (dma[0] & 0x400U) != 0;
        const bool increment_biobus = write_to_biobus || (setup & 0x0000e000U) == 0;
        const u32 count = static_cast<u32>(std::min<CycleCount>(dma[3], cycles * 4U));
        if ((dma[0] & 0x100U) != 0) { // CDE_DMA_GLOBAL
            if (write_to_biobus) bus_->DmaRead(dma[2], count);
            else bus_->DmaWrite(dma[2], count);
        }
        for (u32 done = 0; done < count;) {
            const bool word = (setup & 0x1800U) == 0x0800U && count - done >= 2U;
            if (word) {
                if (write_to_biobus) bus_->Write16(dma[1], bus_->Read16(dma[2]));
                else bus_->Write16(dma[2], bus_->Read16(dma[1]));
            } else {
                if (write_to_biobus) bus_->Write8(dma[1], bus_->Read8(dma[2]));
                else bus_->Write8(dma[2], bus_->Read8(dma[1]));
            }
            const u32 width = word ? 2U : 1U;
            if (increment_biobus) dma[1] += width;
            dma[2] += width;
            done += width;
        }
        dma[3] -= count;
        if (dma[3] != 0) continue;
        int_status_ |= 0x80U << channel;
        if (dma[0] & 0x40U) {
            dma[1] = dma[5]; dma[2] = dma[6]; dma[3] = dma[7];
            if ((dma[0] & 0x20U) == 0) dma[0] &= ~0x40U;
        } else dma[0] &= ~0x80U;
    }
}

}  // namespace m2
