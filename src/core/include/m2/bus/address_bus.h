#pragma once

#include <array>
#include <functional>
#include <span>
#include <vector>

#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

namespace m2 {

/// Snooping endpoint used by the PowerBus memory-coherency (MEI) protocol.
/// A data cache registers itself with the bus and implements this interface so
/// that a global access performed by the other processor can invalidate (and,
/// when the remote copy is modified, write back) a matching cache block.
class CacheSnooper {
public:
    virtual ~CacheSnooper() = default;

    /// Invalidate every cache block that overlaps `[address, address + size)`.
    /// Modified blocks must be written back to memory before they are
    /// invalidated, mirroring a 602 cache-push snoop response.
    virtual void SnoopInvalidate(PhysAddr address, u32 size) = 0;

    /// A PowerBus DMA master (CDE/LCCD, ATAPI, host bridge) is writing system
    /// memory. The M2 snoops these writes regardless of the WIMG attributes
    /// used for the block: push modified data back and invalidate the block
    /// before the device data lands.
    virtual void SnoopDmaWrite(PhysAddr address, u32 size) = 0;

    /// A DMA master is about to read system memory. Push modified data back so
    /// the device observes the latest CPU stores; the block may stay resident
    /// and clean.
    virtual void SnoopDmaRead(PhysAddr address, u32 size) = 0;

    /// Whether a DMA snoop can write back or invalidate a cache block.
    /// Snoopers without a side-effect-free probe retain the normal DMA path.
    [[nodiscard]] virtual bool DmaSnoopNeeded(PhysAddr, u32, bool) const { return true; }
};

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

    /// Called before any access that misses SDRAM and boot ROM reaches a
    /// device, so a scheduler running a CPU ahead of the other per-cycle
    /// devices can bring them up to date first.
    using DeviceAccessHook = void (*)(void* context);
    void SetDeviceAccessHook(DeviceAccessHook hook, void* context) noexcept {
        device_hook_ = hook;
        device_hook_context_ = context;
    }

    void AttachBda(MmioDevice* bda) noexcept { bda_ = bda; }
    void AttachBridgit(MmioDevice* bridgit) noexcept { bridgit_ = bridgit; }
    void AttachCde(MmioDevice* cde) noexcept { cde_ = cde; }
    void AttachBattClock(MmioDevice* clock) noexcept { batt_clock_ = clock; }
    void AttachBoardExpansion(MmioDevice* board) noexcept { board_expansion_ = board; }

    /// Register a processor data cache for PowerBus snooping (one slot per CPU).
    void AttachCacheSnooper(CpuId id, CacheSnooper* snooper) noexcept;
    void DetachCacheSnooper(CpuId id) noexcept;

    /// Broadcast a global (M = 1) ownership request to the other processors.
    /// The requesting cache is skipped: it already owns or is about to own the
    /// block. Snoopers push modified data back before invalidating.
    /// `modify` distinguishes a global store (which must also cancel remote
    /// reservations) from a global read-with-intent-to-modify cache fill.
    void SnoopCoherentInvalidate(PhysAddr address, u32 size, CpuId requester, bool modify);

    /// Global cache-inhibited read: push remote modified blocks without invalidating.
    void SnoopCoherentRead(PhysAddr address, u32 size, CpuId requester);

    /// Write a complete cache block back to memory (cast-out transaction).
    /// Does not broadcast: a cast-out is a local, non-global bus operation.
    void WriteCacheBlock(PhysAddr address, const u8* bytes, u32 size, CpuId requester);

    /// A DMA master is about to write `size` bytes to system memory. Snoop the
    /// transfer so every processor cache pushes modified data back and
    /// invalidates any overlapping block.
    void DmaWrite(PhysAddr address, u32 size);

    /// A DMA master is about to read `size` bytes from system memory. Snoop the
    /// transfer so every processor cache writes modified data back first.
    void DmaRead(PhysAddr address, u32 size);

    /// Probe a range without flushing or invalidating anything. An atomic
    /// SDRAM transfer can omit per-access snoops if every cache returns false.
    [[nodiscard]] bool DmaSnoopNeeded(PhysAddr address, u32 size, bool write) const;

    /// Account for direct SDRAM writes and their DMA notifications. The
    /// reservation generation must be current before the next CPU access.
    void RecordSdramWrites(u32 count) noexcept { write_generation_ += count; }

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
    void NotifyDeviceAccess() {
        if (device_hook_ != nullptr) device_hook_(device_hook_context_);
    }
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
    DeviceAccessHook device_hook_ = nullptr;
    void* device_hook_context_ = nullptr;
    std::array<CacheSnooper*, 2> snoopers_{};
};

}  // namespace m2
