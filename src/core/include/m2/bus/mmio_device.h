#pragma once

#include <string_view>

#include "m2/common/types.h"

namespace m2 {

/// Interface implemented by memory-mapped hardware devices (BDA subblocks, CDE, board I/O).
/// All offsets are relative to the device's mapped base address.
class MmioDevice {
public:
    virtual ~MmioDevice() = default;

    [[nodiscard]] virtual std::string_view Name() const noexcept = 0;

    virtual u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) = 0;
    virtual void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) = 0;

    virtual u16 Read16(PhysAddr offset, CpuId requester = CpuId::Master) {
        const u32 word = Read32(offset & ~3U, requester);
        const u32 shift = (offset & 2U) ? 0U : 16U;
        return static_cast<u16>((word >> shift) & 0xFFFFU);
    }

    virtual void Write16(PhysAddr offset, u16 value, CpuId requester = CpuId::Master) {
        const PhysAddr aligned = offset & ~3U;
        const u32 shift = (offset & 2U) ? 0U : 16U;
        const u32 mask = ~(0xFFFFU << shift);
        const u32 current = Read32(aligned, requester);
        Write32(aligned, (current & mask) | (static_cast<u32>(value) << shift), requester);
    }

    virtual u8 Read8(PhysAddr offset, CpuId requester = CpuId::Master) {
        const u32 word = Read32(offset & ~3U, requester);
        const u32 shift = (3U - (offset & 3U)) * 8U;
        return static_cast<u8>((word >> shift) & 0xFFU);
    }

    virtual void Write8(PhysAddr offset, u8 value, CpuId requester = CpuId::Master) {
        const PhysAddr aligned = offset & ~3U;
        const u32 shift = (3U - (offset & 3U)) * 8U;
        const u32 mask = ~(0xFFU << shift);
        const u32 current = Read32(aligned, requester);
        Write32(aligned, (current & mask) | (static_cast<u32>(value) << shift), requester);
    }
};

}  // namespace m2
