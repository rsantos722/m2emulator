#include "konami_nvram.h"

#include <algorithm>
#include <chrono>

namespace m2 {

Eeprom93C46::Eeprom93C46() { bytes_.fill(0xff); }

bool Eeprom93C46::Load(std::span<const u8> image) {
    if (image.size() != bytes_.size()) return false;
    std::copy(image.begin(), image.end(), bytes_.begin());
    ResetInterface();
    return true;
}

void Eeprom93C46::ResetInterface() {
    pins_ = bits_ = address_ = 0;
    shift_ = 0;
    output_ = true;
    write_enabled_ = false;
    phase_ = Phase::Start;
}

void Eeprom93C46::WritePins(u8 pins) {
    if (!(pins & 0x80U)) {
        phase_ = Phase::Start;
        bits_ = 0;
        shift_ = 0;
        output_ = true;
    } else if ((pins & 0x40U) && !(pins_ & 0x40U)) {
        Clock((pins & 0x20U) != 0);
    }
    pins_ = pins;
}

void Eeprom93C46::StoreWord(u8 address, u16 value) {
    if (write_enabled_) WriteBe16(bytes_.data() + address * 2U, value);
}

void Eeprom93C46::DecodeCommand() {
    address_ = static_cast<u8>(shift_ & 63U);
    const auto opcode = shift_ >> 6U;
    shift_ = 0;
    bits_ = 0;
    phase_ = Phase::Done;
    switch (opcode) {
        case 0:
            switch (address_ >> 4U) {
                case 0: write_enabled_ = false; break; // EWDS
                case 1: phase_ = Phase::WriteAll; break;
                case 2: if (write_enabled_) bytes_.fill(0xff); break;
                case 3: write_enabled_ = true; break; // EWEN
            }
            break;
        case 1: phase_ = Phase::Write; break;
        case 2: phase_ = Phase::Read; output_ = false; break; // Dummy bit
        case 3: StoreWord(address_, 0xffff); break;
    }
}

void Eeprom93C46::Clock(bool input) {
    switch (phase_) {
        case Phase::Start:
            if (input) phase_ = Phase::Command;
            break;
        case Phase::Command:
            shift_ = static_cast<u16>((u32{shift_} << 1U) | u32{input});
            if (++bits_ == 8) DecodeCommand();
            break;
        case Phase::Read:
            output_ = ((ReadBe16(bytes_.data() + address_ * 2U) >> (15U - bits_)) & 1) != 0;
            if (++bits_ == 16) {
                bits_ = 0;
                address_ = static_cast<u8>((address_ + 1U) & 63U);
            }
            break;
        case Phase::Write: case Phase::WriteAll:
            shift_ = static_cast<u16>((u32{shift_} << 1U) | u32{input});
            if (++bits_ == 16) {
                if (phase_ == Phase::Write) StoreWord(address_, shift_);
                else for (u8 address = 0; address < 64; ++address) StoreWord(address, shift_);
                phase_ = Phase::Done;
            }
            break;
        case Phase::Done:
            break;
    }
}

namespace {
unsigned FromBcd(u8 value) { return (value >> 4U) * 10U + (value & 15U); }
u8 ToBcd(unsigned value) { return static_cast<u8>((value / 10U) * 16U + value % 10U); }
constexpr std::array<u8, 7> kClockMasks{0x7f, 0x7f, 0x3f, 0x07, 0x3f, 0x1f, 0xff};
}

M48T58::M48T58() : clock_{0, 0, 0, 1, 1, 1, 0} { PublishClock(); }

bool M48T58::Load(std::span<const u8> image) {
    if (image.size() != bytes_.size()) return false;
    std::copy(image.begin(), image.end(), bytes_.begin());
    std::copy_n(bytes_.begin() + kControl + 1U, clock_.size(), clock_.begin());
    remainder_ = 0;
    return true;
}

void M48T58::PublishClock() {
    std::copy(clock_.begin(), clock_.end(), bytes_.begin() + kControl + 1U);
}

void M48T58::Write(u32 address, u8 value) {
    constexpr u8 write = 0x80U, read = 0x40U;
    const u8 control = bytes_[kControl];
    if (address < kControl || (control & write) || address == kControl) bytes_[address] = value;
    if (address != kControl) return;
    if ((control & write) && !(value & write)) {
        std::copy_n(bytes_.begin() + kControl + 1U, clock_.size(), clock_.begin());
        remainder_ = 0;
    }
    if (!(value & write) && (!(control & read) || !(value & read))) PublishClock();
}

void M48T58::AdvanceCycles(CycleCount cycles, u32 clock_hz) {
    if (clock_hz == 0 || (clock_[0] & 0x80U) || (bytes_[kControl] & 0x80U)) return;
    remainder_ += cycles;
    while (remainder_ >= clock_hz) {
        remainder_ -= clock_hz;
        Tick();
    }
}

void M48T58::Tick() {
    const auto get = [this](std::size_t i) { return FromBcd(clock_[i] & kClockMasks[i]); };
    const auto set = [this](std::size_t i, unsigned value) {
        clock_[i] = static_cast<u8>((clock_[i] & ~kClockMasks[i]) | ToBcd(value));
    };
    unsigned seconds = get(0) + 1, minutes = get(1), hours = get(2);
    if (seconds >= 60) { seconds = 0; ++minutes; }
    if (minutes >= 60) { minutes = 0; ++hours; }
    if (hours >= 24) {
        using namespace std::chrono;
        hours = 0;
        auto date = year{2000 + static_cast<int>(get(6))} / month{get(5)} / day{get(4)};
        if (!date.ok()) date = year{2000} / January / 1;
        const auto tomorrow = year_month_day{sys_days{date} + days{1}};
        set(3, (get(3) % 7) + 1);
        set(4, static_cast<unsigned>(tomorrow.day()));
        set(5, static_cast<unsigned>(tomorrow.month()));
        set(6, static_cast<unsigned>(static_cast<int>(tomorrow.year()) % 100));
    }
    set(0, seconds);
    set(1, minutes);
    set(2, hours);
    if (!(bytes_[kControl] & 0x40U)) PublishClock();
}

}  // namespace m2
