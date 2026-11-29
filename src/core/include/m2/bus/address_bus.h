#pragma once

#include <span>
#include <vector>

#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

namespace m2 {

/// Physical 32-bit big-endian PowerBus address router for the M2 architecture.
class AddressBus {
public:
    void ConfigureRam(u32 ram_size_bytes);
    void SetDualCpu(bool dual_cpu) noexcept { dual_cpu_ = dual_cpu; }
    void SetBootRom(std::span<const u8> rom_bytes);

    void AttachBda(MmioDevice* bda) noexcept { bda_ = bda; }
    void AttachCde(MmioDevice* cde) noexcept { cde_ = cde; }
    void AttachBoardExpansion(MmioDevice* board) noexcept { board_expansion_ = board; }

    u8 Read8(PhysAddr addr, CpuId requester = CpuId::Master);
    u16 Read16(PhysAddr addr, CpuId requester = CpuId::Master);
    u32 Read32(PhysAddr addr, CpuId requester = CpuId::Master);
    u64 Read64(PhysAddr addr, CpuId requester = CpuId::Master);

    void Write8(PhysAddr addr, u8 value, CpuId requester = CpuId::Master);
    void Write16(PhysAddr addr, u16 value, CpuId requester = CpuId::Master);
    void Write32(PhysAddr addr, u32 value, CpuId requester = CpuId::Master);
    void Write64(PhysAddr addr, u64 value, CpuId requester = CpuId::Master);

    /// Direct pointer access to unified SDRAM (used by TE DMA, VDU scanout, DSPP FDMA).
    [[nodiscard]] std::span<u8> Sdram() noexcept { return sdram_; }
    [[nodiscard]] std::span<const u8> Sdram() const noexcept { return sdram_; }
    [[nodiscard]] std::span<const u8> BootRom() const noexcept { return boot_rom_; }

    /// Translate a physical SDRAM address to a direct byte pointer, or nullptr if out of range.
    [[nodiscard]] u8* SdramPointer(PhysAddr addr, std::size_t length = 1) noexcept;
    [[nodiscard]] const u8* SdramPointer(PhysAddr addr, std::size_t length = 1) const noexcept;

private:
    bool TryResolveRomOffset(PhysAddr addr, std::size_t width, std::size_t& out_offset) const noexcept;

    std::vector<u8> sdram_;
    std::vector<u8> boot_rom_;
    bool dual_cpu_ = true;

    MmioDevice* bda_ = nullptr;
    MmioDevice* cde_ = nullptr;
    MmioDevice* board_expansion_ = nullptr;
};

}  // namespace m2
