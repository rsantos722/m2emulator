#pragma once

#include <array>
#include <memory>
#include <span>

#include "m2/common/types.h"
#include "m2/media/disc_image.h"

namespace m2 {

/// Read-only ATAPI optical drive, with 16-bit PIO data and an 8-bit task file.
class AtapiDrive {
public:
    void Reset();
    void MountDisc(std::shared_ptr<const DiscImage> disc);
    [[nodiscard]] bool HasMedia() const noexcept { return disc_ && !tray_open_; }
    [[nodiscard]] bool InterruptPending() const noexcept { return interrupt_ && !(control_ & 2U); }
    u8 ReadRegister(PhysAddr offset);
    void WriteRegister(PhysAddr offset, u8 value);
    u16 ReadData();
    void WriteData(u16 value);

private:
    void Finish(u8 sense = 0, u8 additional_sense = 0, u8 qualifier = 0);
    void Identify();
    void ExecutePacket();
    void SelectMode();
    void BeginData(std::size_t size);
    void NextDataPhase();
    void ReadNextSector();
    [[nodiscard]] bool IsDvd() const noexcept;

    std::shared_ptr<const DiscImage> disc_;
    std::array<u8, 12> packet_{};
    std::array<u8, DiscImage::kSectorSize + 4> data_{};
    static constexpr std::array<u8, 8> kDefaultCdParameters{0x0d, 6, 0, 0, 0, 60, 0, 75};
    std::array<u8, 8> cd_parameters_ = kDefaultCdParameters;
    std::size_t packet_bytes_ = 0;
    std::size_t data_position_ = 0, data_size_ = 0, phase_end_ = 0;
    u32 read_lba_ = 0, read_remaining_ = 0;
    u16 byte_count_ = 0, host_limit_ = 0;
    u8 status_ = 0, error_ = 0, interrupt_reason_ = 0, sector_number_ = 0;
    u8 device_ = 0, control_ = 0, features_ = 0;
    u8 sense_ = 0, additional_sense_ = 0, sense_qualifier_ = 0;
    bool accepting_packet_ = false, data_out_ = false, interrupt_ = false;
    bool tray_open_ = false, media_locked_ = false;
};

}  // namespace m2
