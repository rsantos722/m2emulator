#pragma once

#include <array>
#include <filesystem>
#include <fstream>
#include <string>

#include "m2/common/types.h"

namespace m2 {

/// The fixed disk on the secondary position of the Panasonic IDE cable.
class AtaDisk {
public:
    bool Load(const std::filesystem::path& path, std::string& error);
    void Reset();
    [[nodiscard]] bool Present() const noexcept { return image_.is_open(); }
    [[nodiscard]] bool InterruptPending() const noexcept { return interrupt_ && !(control_ & 2U); }
    u8 ReadRegister(PhysAddr offset);
    void WriteRegister(PhysAddr offset, u8 value);
    u16 ReadData();
    void WriteData(u16 value);

private:
    void Execute(u8 command);
    void Identify();
    void TransmitSector(bool interrupt);
    void CompleteSector();
    [[nodiscard]] bool StartNextBlock() noexcept;
    void Finish(u8 error = 0);
    [[nodiscard]] u32 LogicalSector() const noexcept;

    static constexpr u32 kSectorSize = 512;
    static constexpr u8 kMaxMultiple = 16;
    static constexpr u8 kHeads = 16, kTrackSectors = 63;
    std::fstream image_;
    std::array<u8, kSectorSize> data_{};
    std::size_t data_position_ = 0;
    u32 sectors_ = 0, lba_ = 0, remaining_ = 0;
    u32 block_sectors_ = 1, block_remaining_ = 0;
    u16 cylinders_ = 0;
    u8 error_ = 1, features_ = 0, count_ = 1, sector_ = 1, cylinder_low_ = 0, cylinder_high_ = 0;
    u8 device_ = 0, control_ = 0, status_ = 0;
    u8 multiple_sectors_ = 0;
    bool writing_ = false, interrupt_ = false;
};

}  // namespace m2
