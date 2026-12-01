// YMZ280B register and decoder behavior cross-checked against the Yamaha
// LSI-4MZ280B3 datasheet and MAME's BSD-3-Clause YMZ280B device (Aaron Giles).
#include "ymz280b.h"

#include <algorithm>

namespace m2 {
namespace {
constexpr i32 kPhaseOne = 256;
constexpr std::array<i32, 8> kAdpcmStepScale{230, 230, 230, 230, 307, 409, 512, 614};
}

bool Ymz280b::LoadRom(std::span<const u8> bytes) {
    if (bytes.size() > kAddressSpaceSize) return false;
    rom_.assign(bytes.begin(), bytes.end());
    ram_.clear();
    Reset();
    return true;
}

bool Ymz280b::InstallRam(u32 size) {
    if (size > kAddressSpaceSize) return false;
    ram_.assign(size, 0);
    rom_.clear();
    Reset();
    return true;
}

void Ymz280b::Reset() {
    voices_ = {};
    memory_address_ = 0;
    memory_address_upper_ = 0;
    selected_ = status_ = irq_mask_ = 0;
    irq_enabled_ = memory_enabled_ = key_enabled_ = false;
}

u8 Ymz280b::MemoryByte(u32 address, u8 unmapped) const {
    address &= kAddressSpaceSize - 1;
    if (address < rom_.size()) return rom_[address];
    if (address < ram_.size()) return ram_[address];
    return unmapped;
}

u8 Ymz280b::ReadMemory() {
    if (!memory_enabled_) return 0xff;
    const u8 value = MemoryByte(memory_address_, 0xff);
    memory_address_ = (memory_address_ + 1) & (kAddressSpaceSize - 1);
    return value;
}

u8 Ymz280b::ReadStatus() {
    const u8 status = status_;
    status_ = 0;
    return status;
}

void Ymz280b::WriteVoice(u8 value) {
    auto& voice = voices_[(selected_ >> 2U) & 7U];
    const unsigned bank = selected_ >> 5U;
    const unsigned field = selected_ & 3U;
    if (bank != 0) {
        const unsigned shift = 25U - bank * 8U;
        auto& address = voice.address[field];
        address = (address & ~(0xffU << shift)) | (u32{value} << shift);
        return;
    }

    switch (field) {
        case 0: voice.pitch = static_cast<u16>((voice.pitch & 0x100U) | value); break;
        case 1: {
            voice.pitch = static_cast<u16>((voice.pitch & 0xffU) | ((value & 1U) << 8U));
            voice.loop = (value & 0x10U) != 0;
            const auto mode = static_cast<u8>((value >> 5U) & 3U);
            if (mode != 0) voice.mode = mode;
            const bool key = mode != 0 && (value & 0x80U);
            if (key && !voice.key && key_enabled_) {
                voice.position = voice.address[Start];
                voice.signal = voice.loop_signal = voice.previous = voice.current = 0;
                voice.step = voice.loop_step = 127;
                voice.phase = 0;
                voice.primed = voice.exhausted = false;
                voice.playing = true;
            } else if (!key) {
                voice.playing = false;
            }
            voice.key = key;
            break;
        }
        case 2: voice.level = value; break;
        case 3: voice.pan = value & 15U; break;
        default: break;
    }
}

void Ymz280b::WriteData(u8 value) {
    if (selected_ < 0x80U) {
        WriteVoice(value);
        return;
    }
    switch (selected_) {
        case 0x84:
            memory_address_upper_ = static_cast<u16>((memory_address_upper_ & 0xffU) | (u32{value} << 8U));
            break;
        case 0x85:
            memory_address_upper_ = static_cast<u16>((memory_address_upper_ & 0xff00U) | value);
            break;
        case 0x86:
            memory_address_ = (u32{memory_address_upper_} << 8U) | value;
            break;
        case 0x87:
            if (memory_enabled_) {
                if (memory_address_ < ram_.size()) ram_[memory_address_] = value;
                memory_address_ = (memory_address_ + 1) & (kAddressSpaceSize - 1);
            }
            break;
        case 0xfe: irq_mask_ = value; break;
        case 0xff: {
            memory_enabled_ = (value & 0x40U) != 0;
            irq_enabled_ = (value & 0x10U) != 0;
            const bool enable = (value & 0x80U) != 0;
            if (enable != key_enabled_) {
                for (auto& voice : voices_) voice.playing = enable && voice.key && voice.loop;
                key_enabled_ = enable;
            }
            break;
        }
        default: break;
    }
}

void Ymz280b::AdvanceVoice(Voice& voice, unsigned index) {
    voice.previous = voice.current;
    if (voice.position >= voice.address[Stop]) {
        if (!voice.exhausted) status_ |= static_cast<u8>(1U << index);
        voice.playing = voice.primed && !voice.exhausted;
        voice.exhausted = true;
        voice.current = 0;
        return;
    }

    const u32 byte_address = voice.position / 2U;
    const u8 low = MemoryByte(byte_address, 0);
    switch (voice.mode) {
        case 1: {
            const unsigned nibble = (low >> ((voice.position & 1U) ? 0U : 4U)) & 15U;
            const i32 magnitude = static_cast<i32>((nibble & 7U) * 2U + 1U);
            const i32 delta = voice.step * magnitude / 8;
            voice.signal = std::clamp(voice.signal + ((nibble & 8U) ? -delta : delta), -32768, 32767);
            voice.step = std::clamp(voice.step * kAdpcmStepScale[nibble & 7U] / 256, 127, 24576);
            voice.current = voice.signal;
            ++voice.position;
            break;
        }
        case 2: voice.current = static_cast<i8>(low) * 256; voice.position += 2; break;
        case 3: {
            const u8 high = MemoryByte(byte_address + 1, 0);
            voice.current = static_cast<i16>(low | (u32{high} << 8U));
            voice.position += 4;
            break;
        }
        default: break;
    }

    if (!voice.loop) return;
    if (voice.position == voice.address[LoopStart]) {
        voice.loop_signal = voice.signal;
        voice.loop_step = voice.step;
    }
    if (voice.position >= voice.address[LoopEnd] && voice.key &&
        voice.address[LoopStart] < voice.address[LoopEnd]) {
        voice.position = voice.address[LoopStart];
        voice.signal = voice.loop_signal;
        voice.step = voice.loop_step;
    }
}

void Ymz280b::Sample(i32& left, i32& right) {
    i32 mix_left = 0, mix_right = 0;
    for (unsigned i = 0; i < voices_.size(); ++i) {
        auto& voice = voices_[i];
        if (!voice.playing) continue;
        if (!voice.primed) {
            AdvanceVoice(voice, i);
            voice.primed = true;
            if (!voice.playing) continue;
        }
        const i32 sample = voice.previous + (voice.current - voice.previous) * voice.phase / kPhaseOne;
        const i32 left_level = voice.pan <= 8 ? voice.level : voice.level * (15 - voice.pan) / 7;
        const i32 right_level = voice.pan >= 8 ? voice.level : voice.level * std::max(0, voice.pan - 1) / 7;
        mix_left += sample * left_level;
        mix_right += sample * right_level;

        const unsigned pitch = (voice.pitch & (voice.mode == 1 ? 0xffU : 0x1ffU)) + 1U;
        unsigned phase = voice.phase + pitch;
        while (phase >= kPhaseOne && voice.playing) {
            phase -= kPhaseOne;
            AdvanceVoice(voice, i);
        }
        voice.phase = static_cast<u16>(phase % kPhaseOne);
    }

    // An empty sample socket clocks the voices and status, but has no audio.
    if (!rom_.empty() || !ram_.empty()) {
        left += mix_left / 256;
        right += mix_right / 256;
    }
}

}  // namespace m2
