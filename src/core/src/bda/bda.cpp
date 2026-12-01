#include "m2/bda/bda.h"

#include "m2/bus/memory_map.h"

namespace m2 {

Bda::Bda(AddressBus& bus) : vdu_(bus), te_(bus), dspp_(bus), control_port_(bus), mpeg_(bus) {
    mpeg_.SetInterruptCallback([this](u32 set, u32 clear) { ClearInterrupt(clear); RaiseInterrupt(set); });
    control_port_.SetInterruptCallback([this](bool pending) {
        if (pending) RaiseInterrupt(0x200U); else ClearInterrupt(0x200U);
    });
    dspp_.SetInterruptCallback([this](bool pending) {
        if (pending) RaiseInterrupt(0x02000000U); else ClearInterrupt(0x02000000U);
    });
    te_.SetInterruptCallback([this](u32 set, u32 clear) { ClearInterrupt(clear); RaiseInterrupt(set); });
    vdu_.SetInterruptClearCallback([this](u32 mask) { ClearInterrupt(mask); });
    vdu_.SetInterruptCallback([this](u32 mask) { RaiseInterrupt(mask); });
    Reset(mem::kSdram8MiB, false);
}

void Bda::Reset(u32 ram_size_bytes, bool pal, bool paired_ram) {
    pb_device_id_ = 0x00010000U;
    pb_control_ = 0;
    pb_int_en_ = 0;
    pb_int_stat_ = 0;
    pb_err_stat_ = 0;
    pb_err_addr_ = 0;

    // Encode SS0 (bits 12..10) and SS1 (bits 15..13) using M2 SSTable {0,2,4,4,4,8,16,0}:
    //   8 MiB  => SS0=5 (8 MiB), SS1=0 (0 MiB) => 0x00001400
    //   8 MiB arcade => SS0=2 (4 MiB), SS1=2 (4 MiB) => 0x00004800
    //   16 MiB => SS0=5 (8 MiB), SS1=5 (8 MiB) => 0x0000B400
    mconfig_ = ram_size_bytes >= mem::kSdram16MiB ? 0x0000B400U :
        (paired_ram ? 0x00004800U : 0x00001400U);
    mref_ = 0;
    mcntl_ = 0;

    vdu_.Reset(pal);
    te_.Reset();
    dspp_.Reset();
    control_port_.Reset(pal);
    mpeg_.Reset();
}

void Bda::RaiseInterrupt(u32 mask) noexcept {
    pb_int_stat_ |= mask;
}

void Bda::ClearInterrupt(u32 mask) noexcept {
    pb_int_stat_ &= ~mask;
}

u32 Bda::Read32(PhysAddr offset, CpuId requester) {
    const PhysAddr block = offset & 0x000F0000U;
    const PhysAddr local = offset & 0x0000FFFFU;

    switch (block) {
        case mem::kBdaPctlBase:
            switch (local) {
                case 0x0000U: return pb_device_id_;
                case 0x0010U: return pb_control_;
                case 0x0040U: return pb_int_en_;
                case 0x0050U: return pb_int_stat_ | pb_err_stat_;
                case 0x0060U: return pb_err_stat_;
                case 0x0070U: return pb_err_addr_;
                default:      return 0;
            }
        case mem::kBdaMctlBase:
            switch (local) {
                case 0x0000U: return mconfig_;
                case 0x0004U: return mref_;
                case 0x0008U: return mcntl_;
                default:      return 0;
            }
        case mem::kBdaVduBase:
            return vdu_.Read32(local, requester);
        case mem::kBdaTeBase:
            return te_.Read32(local, requester);
        case mem::kBdaDsppBase:
            return dspp_.Read32(local, requester);
        case 0x00070000U: return control_port_.Read32(local, requester);
        case mem::kBdaMpegBase: return mpeg_.Read32(local, requester);
        case 0x000c0000U: return te_.ReadTram(local);
        default:
            return 0;
    }
}

void Bda::Write32(PhysAddr offset, u32 value, CpuId requester) {
    const PhysAddr block = offset & 0x000F0000U;
    const PhysAddr local = offset & 0x0000FFFFU;

    switch (block) {
        case mem::kBdaPctlBase:
            switch (local) {
                case 0x0010U: pb_control_ = value; break;
                case 0x0040U: pb_int_en_ |= value; break;    // PBINTENSET
                case 0x0440U: pb_int_en_ &= ~value; break;   // PBINTENCLR (+0x400)
                case 0x0050U: pb_int_stat_ |= value; break;
                case 0x0450U: pb_int_stat_ &= ~value; break;
                // The slave's doorbell is a write of 1 (mp_slave.c), whereas
                // bootvectors.s acknowledges errors with an all-ones write.
                // Only the observed doorbell command injects a software source.
                case 0x0060U:
                    if (value == 1U) pb_err_stat_ |= 1U;
                    else pb_err_stat_ &= ~value;
                    break;
                case 0x0460U: pb_err_stat_ &= ~value; break;
                case 0x0070U: pb_err_addr_ = value; break;
                default:      break;
            }
            break;
        case mem::kBdaMctlBase:
            switch (local) {
                case 0x0000U: mconfig_ = value; break;
                case 0x0004U: mref_ = value; break;
                case 0x0008U: mcntl_ = value; break;
                default:      break;
            }
            break;
        case mem::kBdaVduBase:
            vdu_.Write32(local, value, requester);
            break;
        case mem::kBdaTeBase:
            te_.Write32(local, value, requester);
            break;
        case mem::kBdaDsppBase:
            dspp_.Write32(local, value, requester);
            break;
        case 0x00070000U: control_port_.Write32(local, value, requester); break;
        case mem::kBdaMpegBase: mpeg_.Write32(local, value, requester); break;
        case 0x000c0000U: te_.WriteTram(local, value); break;
        default:
            break;
    }
}

}  // namespace m2
