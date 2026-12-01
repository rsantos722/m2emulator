#pragma once

#include <array>
#include <span>

#include "m2/common/types.h"

namespace m2 {

class Eeprom93C46 {
public:
    Eeprom93C46();
    bool Load(std::span<const u8> image);
    [[nodiscard]] std::span<const u8> Image() const { return bytes_; }
    void ResetInterface();
    void WritePins(u8 pins);
    [[nodiscard]] bool ReadData() const { return output_; }

private:
    enum class Phase { Start, Command, Read, Write, WriteAll, Done };
    void Clock(bool input);
    void DecodeCommand();
    void StoreWord(u8 address, u16 value);

    std::array<u8, 128> bytes_;
    Phase phase_ = Phase::Start;
    u16 shift_ = 0;
    u8 pins_ = 0, bits_ = 0, address_ = 0;
    bool output_ = true, write_enabled_ = false;
};

class M48T58 {
public:
    M48T58();
    bool Load(std::span<const u8> image);
    [[nodiscard]] std::span<const u8> Image() const { return bytes_; }
    [[nodiscard]] u8 Read(u32 address) const { return bytes_[address]; }
    void Write(u32 address, u8 value);
    void AdvanceCycles(CycleCount cycles, u32 clock_hz);

private:
    void Tick();
    void PublishClock();

    static constexpr u32 kControl = 0x1ff8U;
    std::array<u8, 8192> bytes_{};
    std::array<u8, 7> clock_{};
    CycleCount remainder_ = 0;
};

}  // namespace m2
