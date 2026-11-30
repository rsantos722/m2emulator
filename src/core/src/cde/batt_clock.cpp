#include "m2/cde/batt_clock.h"

#include <algorithm>
#include <chrono>

namespace m2 {
namespace {
constexpr u8 kSeconds = 0, kMinutes = 2, kHours = 4, kWeekday = 6;
constexpr u8 kDay = 7, kMonth = 9, kYear = 11;
constexpr u8 kControl1 = 13, kControl2 = 14, kControl3 = 15;
constexpr u8 kCounterReset = 2;
}

void BattClock::ResetInterface() noexcept {
    selected_ = write_enabled_ = clock_pin_ = input_pin_ = false;
    shift_ = bits_ = output_ = mode_ = 0;
}

void BattClock::AdvanceCycles(CycleCount cycles, u32 clock_hz) noexcept {
    if (clock_hz == 0 || (clock_[kControl1] & kCounterReset) != 0) return;
    cycle_remainder_ += cycles;
    while (cycle_remainder_ >= clock_hz) {
        cycle_remainder_ -= clock_hz;
        Increment(kSeconds);
    }
}

u8 BattClock::Read8(PhysAddr offset, CpuId) {
    return offset == 3 && selected_ && !write_enabled_ ? output_ : 0;
}

void BattClock::Write8(PhysAddr offset, u8 value, CpuId) {
    const bool high = (value & 1U) != 0;
    switch (offset) {
    case 0:
        selected_ = !high;
        shift_ = bits_ = output_ = 0;
        break;
    case 1: write_enabled_ = !high; break;
    case 2:
        if (selected_ && high && !clock_pin_) RisingEdge();
        clock_pin_ = high;
        break;
    case 3: input_pin_ = high; break;
    default: break;
    }
}

u32 BattClock::Read32(PhysAddr offset, CpuId requester) {
    u32 value = 0;
    for (u32 i = 0; i < 4; ++i) value = (value << 8U) | Read8(offset + i, requester);
    return value;
}

void BattClock::Write32(PhysAddr offset, u32 value, CpuId requester) {
    for (u32 i = 0; i < 4; ++i)
        Write8(offset + i, static_cast<u8>(value >> (24U - i * 8U)), requester);
}

void BattClock::RisingEdge() noexcept {
    if (bits_ < 8U) {
        shift_ = static_cast<u8>(shift_ | (static_cast<u32>(input_pin_) << bits_));
        if (++bits_ != 8U) return;
        if (write_enabled_) {
            WriteRegister(shift_ & 15U, shift_ >> 4U);
            bits_ = shift_ = 0;
        } else {
            shift_ = static_cast<u8>(ReadRegister(shift_ & 15U) << 4U);
        }
    } else {
        output_ = shift_ & 1U;
        shift_ >>= 1U;
    }
}

u8 BattClock::ReadRegister(u8 reg) const noexcept {
    if (reg == kControl3) return mode_;
    if (mode_ == 2) return ram_[reg] >> 4U;
    if (mode_ == 3) return ram_[reg] & 15U;
    return clock_[reg];
}

void BattClock::WriteRegister(u8 reg, u8 value) noexcept {
    if (reg == kControl3) {
        mode_ = value & 3U;
        if (value & 8U) clock_[kControl2] = 0;
    } else if (mode_ == 2) {
        ram_[reg] = static_cast<u8>((ram_[reg] & 15U) | (static_cast<u32>(value) << 4U));
    } else if (mode_ == 3) {
        ram_[reg] = static_cast<u8>((ram_[reg] & 0xf0U) | value);
    } else if (reg == kControl1) {
        if ((clock_[reg] & kCounterReset) != 0 && (value & kCounterReset) == 0) {
            if ((clock_[kDay] | clock_[kDay + 1]) == 0) clock_[kDay] = 1;
            if ((clock_[kMonth] | clock_[kMonth + 1]) == 0) clock_[kMonth] = 1;
        }
        clock_[reg] = value;
        if (value & kCounterReset) cycle_remainder_ = 0;
    } else if (reg < kControl1) {
        // The folio writes digits directly with CNTR held, then sends
        // zero-valued commands to increment each selected counter.
        if ((clock_[kControl1] & kCounterReset) != 0) clock_[reg] = value;
        else Increment(reg);
    }
}

void BattClock::Increment(u8 reg) noexcept {
    if (reg == kWeekday) {
        clock_[reg] = static_cast<u8>((clock_[reg] + 1U) % 7U);
        return;
    }
    const bool tens = reg == kSeconds + 1 || reg == kMinutes + 1 || reg == kHours + 1 ||
                      reg == kDay + 1 || reg == kMonth + 1 || reg == kYear + 1;
    if (tens) --reg;
    const auto pair = [this](u8 n) { return clock_[n] + 10 * clock_[n + 1]; };
    const auto set_pair = [this](u8 n, int value) {
        clock_[n] = static_cast<u8>(value % 10);
        clock_[n + 1] = static_cast<u8>(value / 10);
    };

    using namespace std::chrono;
    const int full_year = (pair(kYear) < 93 ? 2000 : 1900) + pair(kYear);
    const auto mon = month{static_cast<unsigned>(std::clamp(pair(kMonth), 1, 12))};
    const int days = static_cast<int>(static_cast<unsigned>((year{full_year}/mon/last).day()));
    const int maximum = reg == kYear ? 99 : reg == kMonth ? 12 : reg == kDay ? days
                        : reg == kHours ? 23 : 59;
    const int minimum = reg == kMonth || reg == kDay ? 1 : 0;
    const int next = pair(reg) + (tens ? 10 : 1);
    if (next <= maximum) {
        set_pair(reg, next);
        return;
    }
    set_pair(reg, minimum + (next - maximum - 1) % (maximum - minimum + 1));
    switch (reg) {
    case kSeconds: Increment(kMinutes); break;
    case kMinutes: Increment(kHours); break;
    case kHours: Increment(kWeekday); Increment(kDay); break;
    case kDay: Increment(kMonth); break;
    case kMonth: Increment(kYear); break;
    default: break;
    }
}

}  // namespace m2
