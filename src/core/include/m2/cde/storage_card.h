#pragma once

#include <array>
#include <span>
#include <vector>

#include "m2/common/types.h"

namespace m2 {

/// CDE Microslot controller with a storage card in slot zero.
class StorageCard {
public:
    static constexpr std::size_t kCapacity = 128U * 1024U;
    static constexpr std::size_t kConfigRomSize = 256U;
    enum class MemoryType : u8 { Flash = 0, Sram = 2 };

    void Insert(std::span<const u8> config_rom, MemoryType type = MemoryType::Flash);
    [[nodiscard]] std::span<u8> Media() noexcept { return media_; }
    [[nodiscard]] bool Dirty() const noexcept { return dirty_; }
    void ResetController() noexcept;

    [[nodiscard]] u32 Status() const noexcept;
    [[nodiscard]] u8 ReadByte() noexcept;
    void WriteStatus(u32 value) noexcept;
    void Send(u32 packet) noexcept;

private:
    static constexpr u32 kPageSize = 128U;
    enum class Transfer { Idle, Config, Read, Write };

    void EndTransfer() noexcept;
    void WriteByte(u8 byte) noexcept;
    [[nodiscard]] bool Selected() const noexcept { return slot_ == 0 && !media_.empty(); }

    std::vector<u8> media_;
    std::array<u8, kConfigRomSize> rom_{};
    std::array<u8, kPageSize> page_{};
    std::array<u8, 5> header_{};
    MemoryType type_ = MemoryType::Flash;
    Transfer transfer_ = Transfer::Idle;
    u32 controller_ = 0;
    u32 header_bytes_ = 0;
    u32 address_ = 0;
    u32 remaining_ = 0;
    u32 slot_ = 4;
    u8 response_ = 0;
    u8 attention_ = 0;
    bool response_pending_ = false;
    bool dirty_ = false;
};

}  // namespace m2
