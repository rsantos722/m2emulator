#pragma once

#include <functional>
#include <span>
#include <vector>

#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

namespace m2 {

/// Physical 32-bit big-endian PowerBus address router for the M2 architecture.
class AddressBus {
public:
    using MmioTraceCallback =
        std::function<void(CpuId requester, PhysAddr addr, u32 value, u8 width_bytes, bool is_write)>;

    [[nodiscard]] u64 WriteGeneration() const noexcept { return write_generation_; }
    void ConfigureRam(u32 ram_size_bytes);
    void SetDualCpu(bool dual_cpu) noexcept { dual_cpu_ = dual_cpu; }
    void SetCpuIdStraps(u32 straps) noexcept { cpu_id_straps_ = straps; }
    void SetBootRom(std::span<const u8> rom_bytes);
    void SetMmioTraceCallback(MmioTraceCallback callback) { mmio_trace_ = std::move(callback); }

    void AttachBda(MmioDevice* bda) noexcept { bda_ = bda; }
    void AttachBridgit(MmioDevice* bridgit) noexcept { bridgit_ = bridgit; }
    void AttachCde(MmioDevice* cde) noexcept { cde_ = cde; }
    void AttachBattClock(MmioDevice* clock) noexcept { batt_clock_ = clock; }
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
    u64 write_generation_ = 0;
    u32 cpu_id_straps_ = 0;
    bool dual_cpu_ = true;

    MmioDevice* bda_ = nullptr;
    MmioDevice* bridgit_ = nullptr;
    MmioDevice* cde_ = nullptr;
    MmioDevice* batt_clock_ = nullptr;
    MmioDevice* board_expansion_ = nullptr;
    MmioTraceCallback mmio_trace_;
};

}  // namespace m2
