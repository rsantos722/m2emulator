#include "m2/bda/bda.h"

#include "m2/bus/memory_map.h"

namespace m2 {

Bda::Bda(AddressBus& bus) : vdu_(bus), te_(bus), dspp_(bus) {
    Reset(mem::kSdram8MiB);
}

void Bda::Reset(u32 ram_size_bytes) {
    pb_device_id_ = 0x00010000U;
    pb_control_ = 0;
    pb_int_en_ = 0;
    pb_int_stat_ = 0;

    // Encode nominal bank size fields in MConfig based on configured SDRAM size.
    mconfig_ = (ram_size_bytes >= mem::kSdram16MiB) ? 0x0000A800U : 0x00005400U;
    mref_ = 0;
    mcntl_ = 0;

    vdu_.Reset();
    te_.Reset();
    dspp_.Reset();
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
                case 0x0050U: return pb_int_stat_;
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
                case 0x0040U: pb_int_en_ |= value; break;   // PBINTENSET
                case 0x0440U: pb_int_en_ &= ~value; break;  // PBINTENCLR (+0x400)
                case 0x0050U: pb_int_stat_ |= value; break;
                case 0x0450U: pb_int_stat_ &= ~value; break;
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
        default:
            break;
    }
}

}  // namespace m2
