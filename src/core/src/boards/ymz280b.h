#pragma once

#include <array>
#include <span>
#include <vector>

#include "m2/common/types.h"

namespace m2 {

/// Yamaha PCMD8 with a 16.9344 MHz clock and 44.1 kHz stereo output.
class Ymz280b {
public:
    static constexpr u32 kAddressSpaceSize = 0x1000000;
    bool LoadRom(std::span<const u8> bytes);
    bool InstallRam(u32 size);
    void Reset();
    void SelectRegister(u8 reg) { selected_ = reg; }
    void WriteData(u8 value);
    u8 ReadMemory();
    u8 ReadStatus();
    [[nodiscard]] bool InterruptPending() const { return irq_enabled_ && (status_ & irq_mask_); }
    void Sample(i32& left, i32& right);

private:
    enum Address : unsigned { Start, LoopStart, LoopEnd, Stop };

    struct Voice {
        // Addresses and the playhead count nibbles so all formats share one address path.
        std::array<u32, 4> address{};
        u32 position = 0;
        u16 pitch = 0, phase = 0;
        u8 level = 0, pan = 0, mode = 0;
        bool loop = false, key = false, playing = false, primed = false, exhausted = false;
        i32 previous = 0, current = 0;
        i32 signal = 0, step = 127, loop_signal = 0, loop_step = 127;
    };

    void WriteVoice(u8 value);
    void AdvanceVoice(Voice& voice, unsigned index);
    [[nodiscard]] u8 MemoryByte(u32 address, u8 unmapped) const;

    std::vector<u8> rom_, ram_;
    std::array<Voice, 8> voices_{};
    u32 memory_address_ = 0;
    u16 memory_address_upper_ = 0;
    u8 selected_ = 0, status_ = 0, irq_mask_ = 0;
    bool irq_enabled_ = false, memory_enabled_ = false, key_enabled_ = false;
};

}  // namespace m2
