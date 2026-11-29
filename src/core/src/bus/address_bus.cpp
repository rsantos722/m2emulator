#include "m2/bus/address_bus.h"

#include <algorithm>

#include "m2/bus/memory_map.h"
#include "m2/common/log.h"

namespace m2 {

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

    // Mirror smaller ROMs (e.g., 1 MiB) cleanly across the 2 MiB window.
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
    if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        return bda_->Read8(addr - mem::kBdaBase, requester);
    }
    if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) && cde_ != nullptr) {
        return cde_->Read8(addr - mem::kCdeBase, requester);
    }
    if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
        board_expansion_ != nullptr) {
        return board_expansion_->Read8(addr - mem::kBioBusExpansionBase, requester);
    }
    if ((addr & ~3U) == mem::kWhoAmIBase) {
        const u32 whoami = Read32(mem::kWhoAmIBase, requester);
        const u32 shift = (3U - (addr & 3U)) * 8U;
        return static_cast<u8>((whoami >> shift) & 0xFFU);
    }
    return 0;
}

u16 AddressBus::Read16(PhysAddr addr, CpuId requester) {
    if (const u8* ram = SdramPointer(addr, 2)) {
        return ReadBe16(ram);
    }
    std::size_t rom_offset = 0;
    if (TryResolveRomOffset(addr, 2, rom_offset)) {
        return ReadBe16(boot_rom_.data() + rom_offset);
    }
    if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        return bda_->Read16(addr - mem::kBdaBase, requester);
    }
    if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) && cde_ != nullptr) {
        return cde_->Read16(addr - mem::kCdeBase, requester);
    }
    if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
        board_expansion_ != nullptr) {
        return board_expansion_->Read16(addr - mem::kBioBusExpansionBase, requester);
    }
    if ((addr & ~3U) == mem::kWhoAmIBase) {
        const u32 whoami = Read32(mem::kWhoAmIBase, requester);
        const u32 shift = (addr & 2U) ? 0U : 16U;
        return static_cast<u16>((whoami >> shift) & 0xFFFFU);
    }
    return 0;
}

u32 AddressBus::Read32(PhysAddr addr, CpuId requester) {
    if (const u8* ram = SdramPointer(addr, 4)) {
        return ReadBe32(ram);
    }
    std::size_t rom_offset = 0;
    if (TryResolveRomOffset(addr, 4, rom_offset)) {
        return ReadBe32(boot_rom_.data() + rom_offset);
    }
    if (addr == mem::kWhoAmIBase) {
        if (!dual_cpu_) {
            return mem::kWhoAmISingleCpu;
        }
        return (requester == CpuId::Master) ? mem::kWhoAmIMaster : mem::kWhoAmISlave;
    }
    if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        return bda_->Read32(addr - mem::kBdaBase, requester);
    }
    if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) && cde_ != nullptr) {
        return cde_->Read32(addr - mem::kCdeBase, requester);
    }
    if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
        board_expansion_ != nullptr) {
        return board_expansion_->Read32(addr - mem::kBioBusExpansionBase, requester);
    }
    return 0;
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
    if (u8* ram = SdramPointer(addr, 1)) {
        *ram = value;
        return;
    }
    if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        bda_->Write8(addr - mem::kBdaBase, value, requester);
        return;
    }
    if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) && cde_ != nullptr) {
        cde_->Write8(addr - mem::kCdeBase, value, requester);
        return;
    }
    if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
        board_expansion_ != nullptr) {
        board_expansion_->Write8(addr - mem::kBioBusExpansionBase, value, requester);
        return;
    }
}

void AddressBus::Write16(PhysAddr addr, u16 value, CpuId requester) {
    if (u8* ram = SdramPointer(addr, 2)) {
        WriteBe16(ram, value);
        return;
    }
    if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        bda_->Write16(addr - mem::kBdaBase, value, requester);
        return;
    }
    if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) && cde_ != nullptr) {
        cde_->Write16(addr - mem::kCdeBase, value, requester);
        return;
    }
    if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
        board_expansion_ != nullptr) {
        board_expansion_->Write16(addr - mem::kBioBusExpansionBase, value, requester);
        return;
    }
}

void AddressBus::Write32(PhysAddr addr, u32 value, CpuId requester) {
    if (u8* ram = SdramPointer(addr, 4)) {
        WriteBe32(ram, value);
        return;
    }
    if (addr <= mem::kBdaEnd && bda_ != nullptr) {
        bda_->Write32(addr - mem::kBdaBase, value, requester);
        return;
    }
    if (addr >= mem::kCdeBase && addr < (mem::kCdeBase + mem::kCdeSize) && cde_ != nullptr) {
        cde_->Write32(addr - mem::kCdeBase, value, requester);
        return;
    }
    if (addr >= mem::kBioBusExpansionBase && addr <= mem::kBioBusExpansionEnd &&
        board_expansion_ != nullptr) {
        board_expansion_->Write32(addr - mem::kBioBusExpansionBase, value, requester);
        return;
    }
}

void AddressBus::Write64(PhysAddr addr, u64 value, CpuId requester) {
    if (u8* ram = SdramPointer(addr, 8)) {
        WriteBe64(ram, value);
        return;
    }
    Write32(addr, static_cast<u32>(value >> 32U), requester);
    Write32(addr + 4U, static_cast<u32>(value & 0xFFFFFFFFU), requester);
}

}  // namespace m2
