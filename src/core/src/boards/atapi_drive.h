#pragma once

#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>

#include "m2/common/types.h"
#include "m2/media/disc_image.h"

namespace m2 {

/// ATAPI device with 16-bit PIO data and an 8-bit task file.
class AtapiDrive {
public:
    enum class Kind { Optical, ArcadeOptical, SuperDisk };
    explicit AtapiDrive(Kind kind = Kind::Optical) : kind_(kind) {}
    void Reset();
    void MountDisc(std::shared_ptr<const DiscImage> disc);
    void EjectDisc();
    void InsertDisc(std::shared_ptr<const DiscImage> disc);
    bool LoadFloppy(const std::filesystem::path& path, std::string& error);
    [[nodiscard]] bool HasFloppyDrive() const noexcept { return floppy_.is_open(); }
    [[nodiscard]] bool HasMedia() const noexcept { return (disc_ || HasFloppyDrive()) && !tray_open_; }
    [[nodiscard]] bool InterruptPending() const noexcept { return interrupt_ && !(control_ & 2U); }
    u8 ReadRegister(PhysAddr offset);
    void WriteRegister(PhysAddr offset, u8 value);
    u16 ReadData();
    void WriteData(u16 value);
    void MixAudio(i32& left, i32& right);

private:
    void Finish(u8 sense = 0, u8 additional_sense = 0, u8 qualifier = 0);
    void Identify();
    void ExecutePacket();
    void SelectMode();
    void SenseMode();
    void ReadToc();
    void ReadSubchannel();
    void PlayAudio(u32 start, u32 end);
    enum class AudioStatus : u8 { None = 0x15, Playing = 0x11, Paused = 0x12,
                                  Completed = 0x13, Error = 0x14 };
    void StopAudio(AudioStatus status = AudioStatus::None);
    void BeginData(std::size_t size);
    void NextDataPhase();
    void ReadNextSector();
    void ReadFloppyParameters();
    void WriteFloppySector();
    [[nodiscard]] bool IsSuperDisk() const noexcept { return kind_ == Kind::SuperDisk; }
    [[nodiscard]] bool Selected() const noexcept { return ((device_ & 0x10U) != 0) == IsSuperDisk(); }
    [[nodiscard]] bool IsDvd() const noexcept;

    std::shared_ptr<const DiscImage> disc_;
    std::fstream floppy_;
    static constexpr u32 kFloppySectorSize = 512, kFloppySectors = 2880;
    std::array<u8, 12> packet_{};
    std::array<u8, DiscImage::kRawSectorSize> data_{};
    static constexpr std::array<u8, 8> kDefaultCdParameters{0x0d, 6, 0, 0, 0, 60, 0, 75};
    std::array<u8, 8> cd_parameters_ = kDefaultCdParameters;
    static constexpr std::array<u8, 16> kDefaultAudioControl{
        0x0e, 14, 4, 0, 0, 0, 0, 0, 1, 255, 2, 255, 0, 0, 0, 0};
    std::array<u8, 16> audio_control_ = kDefaultAudioControl;
    std::array<i16, DiscImage::kAudioFramesPerSector * 2> audio_sector_{};
    u32 audio_lba_ = 0, audio_end_ = 0;
    std::size_t audio_cursor_ = 0;
    AudioStatus audio_status_ = AudioStatus::None;
    bool raw_read_ = false;
    const Kind kind_;
    std::size_t packet_bytes_ = 0;
    std::size_t data_position_ = 0, data_size_ = 0, phase_end_ = 0;
    u32 read_lba_ = 0, read_remaining_ = 0;
    u16 byte_count_ = 0, host_limit_ = 0;
    u8 status_ = 0, error_ = 0, interrupt_reason_ = 0, sector_number_ = 0;
    u8 device_ = 0, control_ = 0, features_ = 0;
    u8 sense_ = 0, additional_sense_ = 0, sense_qualifier_ = 0;
    bool accepting_packet_ = false, data_out_ = false, interrupt_ = false;
    bool tray_open_ = false, media_locked_ = false, unit_attention_ = false;
};

}  // namespace m2
