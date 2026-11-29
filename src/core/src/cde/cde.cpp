#include "m2/cde/cde.h"

namespace m2 {

void Cde::Reset() {
    device_id_ = 0x00010000U;
    device_rev_ = 0x00000002U;
    int_status_ = 0;
    int_enable_ = 0;
    reset_cntl_ = 0;
    gpio1_ = 0;
    gpio2_ = 0;
}

u32 Cde::Read32(PhysAddr offset, CpuId) {
    switch (offset) {
        case 0x0000U: return device_id_;
        case 0x0004U: return device_rev_;
        case 0x0018U: return int_status_;
        case 0x001CU: return int_enable_;
        case 0x0020U: return reset_cntl_;
        case 0x0030U: return gpio1_;
        case 0x0034U: return gpio2_;
        default:      return 0;
    }
}

void Cde::Write32(PhysAddr offset, u32 value, CpuId) {
    switch (offset) {
        case 0x0018U: int_status_ |= value; break;   // CDE_INT_STS (set)
        case 0x0418U: int_status_ &= ~value; break;  // CDE_INT_STC (clear, +0x400)
        case 0x001CU: int_enable_ |= value; break;   // CDE_INT_ENABLE (set)
        case 0x041CU: int_enable_ &= ~value; break;  // CDE_INT_MASKC (clear, +0x400)
        case 0x0020U: reset_cntl_ = value; break;
        case 0x0030U: gpio1_ = value; break;
        case 0x0034U: gpio2_ = value; break;
        default:      break;
    }
}

}  // namespace m2
