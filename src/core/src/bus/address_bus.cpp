#include "m2/bus/address_bus.h"

#include <algorithm>
#include <cstring>

#include "m2/bus/memory_map.h"

namespace m2 {

void AddressBus::AttachCacheSnooper(CpuId id, CacheSnooper* snooper) noexcept {
    snoopers_[static_cast<unsigned>(id)] = snooper;
}

void AddressBus::DetachCacheSnooper(CpuId id) noexcept {
    snoopers_[static_cast<unsigned>(id)] = nullptr;
}

void AddressBus::SnoopCoherentInvalidate(PhysAddr address, u32 size, CpuId requester, bool modify) {
    // A global (GBL) transaction is visible to every other processor, even when
    // it never reaches memory (write-back store or dcbz ownership acquisition).
    // A global store must also cancel PowerPC reservations held elsewhere.
    if (modify) {
        ++write_generation_;
    }
    const unsigned self = static_cast<unsigned>(requester);
    for (unsigned i = 0; i < snoopers_.size(); ++i) {
        if (i == self || snoopers_[i] == nullptr) {
            continue;
        }
        snoopers_[i]->SnoopInvalidate(address, size);
    }
}

void AddressBus::SnoopCoherentRead(PhysAddr address, u32 size, CpuId requester) {
    for (unsigned i = 0; i < snoopers_.size(); ++i) {
        if (i != static_cast<unsigned>(requester) && snoopers_[i] != nullptr)
            snoopers_[i]->SnoopDmaRead(address, size);
    }
}

void AddressBus::WriteCacheBlock(PhysAddr address, const u8* bytes, u32 size, CpuId requester) {
    ++write_generation_;
    if (u8* ram = SdramPointer(address, size)) {
        std::memcpy(ram, bytes, size);
        return;
    }
    for (u32 offset = 0; offset + 4U <= size; offset += 4U) {
        Write32(address + offset, ReadBe32(bytes + offset), requester);
    }
}

void AddressBus::DmaWrite(PhysAddr address, u32 size) {
    // DMA writes are visible to every processor: cancel reservations and let
    // each data cache push/clean any overlapping block before the device data
    // is stored into SDRAM.
    if (size == 0) return;
    ++write_generation_;
    for (CacheSnooper* snooper : snoopers_) {
        if (snooper != nullptr) {
            snooper->SnoopDmaWrite(address, size);
        }
    }
}

void AddressBus::DmaRead(PhysAddr address, u32 size) {
    // A DMA read must observe the latest CPU stores. The writebacks performed
    // by the snoopers bump the write generation themselves.
    for (CacheSnooper* snooper : snoopers_) {
        if (snooper != nullptr) {
            snooper->SnoopDmaRead(address, size);
        }
    }
}

bool AddressBus::DmaSnoopNeeded(PhysAddr address, u32 size, bool write) const {
    for (const CacheSnooper* snooper : snoopers_) {
        if (snooper != nullptr && snooper->DmaSnoopNeeded(address, size, write))
            return true;
    }
    return false;
}

void AddressBus::ConfigureRam(u32 ram_size_bytes) {
    sdram_.assign(ram_size_bytes, 0);
}

void AddressBus::SetBootRom(std::span<const u8> rom_bytes) {
    const std::size_t clamped = std::min<std::size_t>(rom_bytes.size(), mem::kBootRomMaxSize);
    boot_rom_.assign(rom_bytes.begin(), rom_bytes.begin() + static_cast<std::ptrdiff_t>(clamped));
}

u8* AddressBus::SdramPointer(PhysAddr addr, std::size_t length) noexcept {
    if (addr < mem::kSdramBase) {
        return nullptr;
    }
    const std::size_t offset = static_cast<std::size_t>(addr - mem::kSdramBase);
    if (offset > sdram_.size() || length > (sdram_.size() - offset)) {
        return nullptr;
    }
    return sdram_.data() + offset;
}

const u8* AddressBus::SdramPointer(PhysAddr addr, std::size_t length) const noexcept {
    if (addr < mem::kSdramBase) {
        return nullptr;
    }
    const std::size_t offset = static_cast<std::size_t>(addr - mem::kSdramBase);
    if (offset > sdram_.size() || length > (sdram_.size() - offset)) {
        return nullptr;
    }
    return sdram_.data() + offset;
}

bool AddressBus::TryResolveRomOffset(PhysAddr addr, std::size_t width,
                                     std::size_t& out_offset) const noexcept {
    if (boot_rom_.empty()) {
        return false;
    }
    std::size_t raw_offset = 0;
    if (addr >= mem::kBootRomBase && addr < (mem::kBootRomBase + mem::kBootRomMaxSize)) {
        raw_offset = static_cast<std::size_t>(addr - mem::kBootRomBase);
    } else if (addr >= mem::kResetVectorMirrorBase) {
        raw_offset = static_cast<std::size_t>(addr - mem::kResetVectorMirrorBase);
    } else {
        return false;
    }

    if (raw_offset >= boot_rom_.size()) {
        raw_offset %= boot_rom_.size();
    }
    if (width > boot_rom_.size() || raw_offset > (boot_rom_.size() - width)) {
        return false;
    }
    out_offset = raw_offset;
    return true;
}

u8 AddressBus::Read8(PhysAddr addr, CpuId requester) {
    if (const u8* ram = SdramPointer(addr, 1)) {
        return *ram;
    }
    std::size_t rom_offset = 0;
    if (TryResolveRomOffset(addr, 1, rom_offset)) {
        return boot_rom_[rom_offset];
    }
    NotifyDeviceAccess();
    u8 val = 0;
    if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        val = bda_->Read8(addr - mem::kBdaBase, requester);
    } else if (addr >= mem::kBridgitBase && addr < (mem::kBridgitBase + mem::kBridgitSize) &&
               bridgit_ != nullptr) {
        val = bridgit_->Read8(addr - mem::kBridgitBase, requester);
    } else if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) &&
               cde_ != nullptr) {
        val = cde_->Read8(addr - mem::kCdeBase, requester);
    } else if (addr >= mem::kBattClockBase && addr < mem::kBattClockBase + mem::kBattClockSize &&
               batt_clock_ != nullptr) {
        val = batt_clock_->Read8(addr - mem::kBattClockBase, requester);
    } else if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
               board_expansion_ != nullptr) {
        val = board_expansion_->Read8(addr - mem::kBioBusExpansionBase, requester);
    } else if ((addr & ~3U) == mem::kWhoAmIBase) {
        const u32 whoami = dual_cpu_ ? ((requester == CpuId::Master) ? mem::kWhoAmIMaster
                                                                     : mem::kWhoAmISlave)
                                     : mem::kWhoAmISingleCpu;
        const u32 shift = (3U - (addr & 3U)) * 8U;
        val = static_cast<u8>(((whoami | cpu_id_straps_) >> shift) & 0xFFU);
    }
    if (mmio_trace_) {
        mmio_trace_(requester, addr, val, 1, false);
    }
    return val;
}

u16 AddressBus::Read16(PhysAddr addr, CpuId requester) {
    if (const u8* ram = SdramPointer(addr, 2)) {
        return ReadBe16(ram);
    }
    std::size_t rom_offset = 0;
    if (TryResolveRomOffset(addr, 2, rom_offset)) {
        return ReadBe16(boot_rom_.data() + rom_offset);
    }
    NotifyDeviceAccess();
    u16 val = 0;
    if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        val = bda_->Read16(addr - mem::kBdaBase, requester);
    } else if (addr >= mem::kBridgitBase && addr < (mem::kBridgitBase + mem::kBridgitSize) &&
               bridgit_ != nullptr) {
        val = bridgit_->Read16(addr - mem::kBridgitBase, requester);
    } else if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) &&
               cde_ != nullptr) {
        val = cde_->Read16(addr - mem::kCdeBase, requester);
    } else if (addr >= mem::kBattClockBase && addr < mem::kBattClockBase + mem::kBattClockSize &&
               batt_clock_ != nullptr) {
        val = batt_clock_->Read16(addr - mem::kBattClockBase, requester);
    } else if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
               board_expansion_ != nullptr) {
        val = board_expansion_->Read16(addr - mem::kBioBusExpansionBase, requester);
    } else if ((addr & ~3U) == mem::kWhoAmIBase) {
        const u32 whoami = dual_cpu_ ? ((requester == CpuId::Master) ? mem::kWhoAmIMaster
                                                                     : mem::kWhoAmISlave)
                                     : mem::kWhoAmISingleCpu;
        const u32 shift = (addr & 2U) ? 0U : 16U;
        val = static_cast<u16>(((whoami | cpu_id_straps_) >> shift) & 0xFFFFU);
    }
    if (mmio_trace_) {
        mmio_trace_(requester, addr, val, 2, false);
    }
    return val;
}

u32 AddressBus::Read32(PhysAddr addr, CpuId requester) {
    if (const u8* ram = SdramPointer(addr, 4)) {
        return ReadBe32(ram);
    }
    std::size_t rom_offset = 0;
    if (TryResolveRomOffset(addr, 4, rom_offset)) {
        return ReadBe32(boot_rom_.data() + rom_offset);
    }
    NotifyDeviceAccess();
    u32 val = 0;
    if (addr == mem::kWhoAmIBase) {
        if (!dual_cpu_) {
            val = mem::kWhoAmISingleCpu;
        } else {
            val = cpu_id_straps_ | ((requester == CpuId::Master) ? mem::kWhoAmIMaster : mem::kWhoAmISlave);
        }
    } else if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        val = bda_->Read32(addr - mem::kBdaBase, requester);
    } else if (addr >= mem::kBridgitBase && addr < (mem::kBridgitBase + mem::kBridgitSize) &&
               bridgit_ != nullptr) {
        val = bridgit_->Read32(addr - mem::kBridgitBase, requester);
    } else if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) &&
               cde_ != nullptr) {
        val = cde_->Read32(addr - mem::kCdeBase, requester);
    } else if (addr >= mem::kBattClockBase && addr < mem::kBattClockBase + mem::kBattClockSize &&
               batt_clock_ != nullptr) {
        val = batt_clock_->Read32(addr - mem::kBattClockBase, requester);
    } else if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
               board_expansion_ != nullptr) {
        val = board_expansion_->Read32(addr - mem::kBioBusExpansionBase, requester);
    }
    if (mmio_trace_) {
        mmio_trace_(requester, addr, val, 4, false);
    }
    return val;
}

u64 AddressBus::Read64(PhysAddr addr, CpuId requester) {
    if (const u8* ram = SdramPointer(addr, 8)) {
        return ReadBe64(ram);
    }
    const u64 hi = Read32(addr, requester);
    const u64 lo = Read32(addr + 4U, requester);
    return (hi << 32U) | lo;
}

void AddressBus::Write8(PhysAddr addr, u8 value, CpuId requester) {
    ++write_generation_;
    if (u8* ram = SdramPointer(addr, 1)) {
        *ram = value;
        return;
    }
    NotifyDeviceAccess();
    if (mmio_trace_) {
        mmio_trace_(requester, addr, value, 1, true);
    }
    if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        bda_->Write8(addr - mem::kBdaBase, value, requester);
    } else if (addr >= mem::kBridgitBase && addr < (mem::kBridgitBase + mem::kBridgitSize) &&
               bridgit_ != nullptr) {
        bridgit_->Write8(addr - mem::kBridgitBase, value, requester);
    } else if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) &&
               cde_ != nullptr) {
        cde_->Write8(addr - mem::kCdeBase, value, requester);
    } else if (addr >= mem::kBattClockBase && addr < mem::kBattClockBase + mem::kBattClockSize &&
               batt_clock_ != nullptr) {
        batt_clock_->Write8(addr - mem::kBattClockBase, value, requester);
    } else if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
               board_expansion_ != nullptr) {
        board_expansion_->Write8(addr - mem::kBioBusExpansionBase, value, requester);
    }
}

void AddressBus::Write16(PhysAddr addr, u16 value, CpuId requester) {
    ++write_generation_;
    if (u8* ram = SdramPointer(addr, 2)) {
        WriteBe16(ram, value);
        return;
    }
    NotifyDeviceAccess();
    if (mmio_trace_) {
        mmio_trace_(requester, addr, value, 2, true);
    }
    if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        bda_->Write16(addr - mem::kBdaBase, value, requester);
    } else if (addr >= mem::kBridgitBase && addr < (mem::kBridgitBase + mem::kBridgitSize) &&
               bridgit_ != nullptr) {
        bridgit_->Write16(addr - mem::kBridgitBase, value, requester);
    } else if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) &&
               cde_ != nullptr) {
        cde_->Write16(addr - mem::kCdeBase, value, requester);
    } else if (addr >= mem::kBattClockBase && addr < mem::kBattClockBase + mem::kBattClockSize &&
               batt_clock_ != nullptr) {
        batt_clock_->Write16(addr - mem::kBattClockBase, value, requester);
    } else if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
               board_expansion_ != nullptr) {
        board_expansion_->Write16(addr - mem::kBioBusExpansionBase, value, requester);
    }
}

void AddressBus::Write32(PhysAddr addr, u32 value, CpuId requester) {
    ++write_generation_;
    if (u8* ram = SdramPointer(addr, 4)) {
        WriteBe32(ram, value);
        return;
    }
    NotifyDeviceAccess();
    if (mmio_trace_) {
        mmio_trace_(requester, addr, value, 4, true);
    }
    if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        bda_->Write32(addr - mem::kBdaBase, value, requester);
    } else if (addr >= mem::kBridgitBase && addr < (mem::kBridgitBase + mem::kBridgitSize) &&
               bridgit_ != nullptr) {
        bridgit_->Write32(addr - mem::kBridgitBase, value, requester);
    } else if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) &&
               cde_ != nullptr) {
        cde_->Write32(addr - mem::kCdeBase, value, requester);
    } else if (addr >= mem::kBattClockBase && addr < mem::kBattClockBase + mem::kBattClockSize &&
               batt_clock_ != nullptr) {
        batt_clock_->Write32(addr - mem::kBattClockBase, value, requester);
    } else if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
               board_expansion_ != nullptr) {
        board_expansion_->Write32(addr - mem::kBioBusExpansionBase, value, requester);
    }
}

void AddressBus::Write64(PhysAddr addr, u64 value, CpuId requester) {
    ++write_generation_;
    if (u8* ram = SdramPointer(addr, 8)) {
        WriteBe64(ram, value);
        return;
    }
    Write32(addr, static_cast<u32>(value >> 32U), requester);
    Write32(addr + 4U, static_cast<u32>(value & 0xFFFFFFFFU), requester);
}

}  // namespace m2
