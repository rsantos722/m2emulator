#pragma once

#include <array>
#include <cassert>
#include <functional>
#include <span>
#include <vector>

#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

namespace m2 {

class AddressBus;

/// Bulldog DSPP Audio Processor at physical base 0x00060000.
/// Runs at 44,100 Hz sample frame rate with 1,024 x 16-bit instruction memory (NMEM),
/// 736 x 16-bit data memory (DMEM), 20-bit ALU accumulator, and 32 FIFO DMA channels
/// supporting 8/16-bit PCM, SQS2, and CBD2 hardware decompression.
class Dspp final : public MmioDevice {
public:
    static constexpr u32 kSampleRateHz = 44100U;
    static constexpr std::size_t kNmemWords = 1024U;
    static constexpr std::size_t kDmemWords = 736U;
    static constexpr std::size_t kFdmaChannels = 32U;

    explicit Dspp(AddressBus& bus);

    void Reset();

    /// Step one 44.1 kHz audio frame and output a stereo S16 sample pair (L, R).
    void StepSampleFrame(i16& out_left, i16& out_right);

    /// Fill an interleaved stereo S16 buffer (`frames * 2` samples).
    void RenderStereoFrames(std::span<i16> interleaved_out);

    void SetOutputMixer(std::function<void(i16&, i16&)> mixer) { output_mixer_ = std::move(mixer); }
    /// CPU writes at cycle N precede the sample edge at the end of cycle N.
    void AdvanceCycles(CycleCount cycles, u32 cpu_clock_hz);
    /// Hot path for Machine's single architectural CPU tick. Most ticks do
    /// only an integer addition; the sample interpreter runs at the edge.
    void AdvanceCpuCycle(u32 cpu_clock_hz) {
        if (cpu_clock_hz == 0) return;
        cycle_remainder_ += kSampleRateHz;
        if (cycle_remainder_ >= cpu_clock_hz) AdvanceCycles(0, cpu_clock_hz);
    }
    /// AdvanceCpuCycle() calls that only accumulate, before the one that
    /// reaches the next sample edge.
    [[nodiscard]] CycleCount CpuCyclesBeforeSample(u32 cpu_clock_hz) const noexcept {
        if (cpu_clock_hz == 0) return ~CycleCount{0};
        if (cycle_remainder_ >= cpu_clock_hz) return 0;
        const CycleCount needed = cpu_clock_hz - cycle_remainder_;
        return (needed + kSampleRateHz - 1U) / kSampleRateHz - 1U;
    }
    /// Equivalent to `cycles` AdvanceCpuCycle() calls, `cycles` being at most
    /// CpuCyclesBeforeSample().
    void SkipCpuCycles(CycleCount cycles, u32 cpu_clock_hz) noexcept {
        if (cpu_clock_hz != 0) cycle_remainder_ += cycles * kSampleRateHz;
    }
    std::vector<i16> DrainStereoSamples();
    /// Replace the destination's contents with pending samples, returning its
    /// cleared storage to the producer for reuse on subsequent frames.
    void DrainStereoSamples(std::vector<i16>& destination);
    void SetInterruptCallback(std::function<void(bool)> callback) { interrupt_callback_ = std::move(callback); }

    [[nodiscard]] std::string_view Name() const noexcept override { return "BDA::DSPP"; }
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;

private:
    AddressBus& bus_;
    std::array<u16, kNmemWords> nmem_{};
    std::array<i16, kDmemWords> dmem_{};
    /// Hardware FIFOs hold at most eight entries. Callers retain the hardware
    /// full/empty rules; the storage itself never allocates or drops samples.
    template <typename T>
    struct SampleFifo {
        std::array<T, 8> values{};
        unsigned head = 0, count = 0;
        [[nodiscard]] bool empty() const noexcept { return count == 0; }
        [[nodiscard]] unsigned size() const noexcept { return count; }
        [[nodiscard]] const T& operator[](std::size_t index) const noexcept {
            assert(index < count);
            return values[(head + index) & 7U];
        }
        [[nodiscard]] const T& front() const noexcept { return (*this)[0]; }
        void push_back(const T& value) noexcept {
            assert(count < values.size());
            values[(head + count) & 7U] = value;
            ++count;
        }
        void pop_front() noexcept {
            assert(count != 0);
            head = (head + 1U) & 7U;
            --count;
        }
        void clear() noexcept { head = count = 0; }
    };
    struct Channel {
        std::array<u32, 4> dma{};
        u32 flags = 0;
        SampleFifo<i16> fifo;
        i16 previous = 0;
        i16 current = 0;
    };
    struct Operand { int address = -1; u16 value = 0; };
    /// One decoded operand. A word yields an immediate, a direct address or
    /// up to three register operands; the first operand of each word carries
    /// kOperandFetch, marking where the word's fetch happens.
    enum : u8 { kOperandImmediate, kOperandDirect, kOperandRegister };
    enum : u8 { kOperandFetch = 1, kOperandIndirect = 2, kOperandWriteback = 4 };
    struct OperandPlan {
        u16 value = 0; // Immediate value, direct address or register number.
        u8 kind = kOperandImmediate;
        u8 flags = 0;
    };
    /// Decoded operand words that start at an NMEM slot. The instruction at
    /// the previous slot fixes the count, which is still checked. NMEM only
    /// changes through Write32 and Reset, which advance nmem_generation_;
    /// an entry from an older generation is decoded again.
    struct OperandCacheEntry {
        u64 generation = 0;
        u8 count = 0, size = 0;
        std::array<OperandPlan, 8> plan{};
    };
    /// Processor state that decides what a pass through a loop does.
    struct LoopState {
        u32 pc;
        u32 stack_pointer;
        i32 accumulator;
        std::array<u32, 4> rbase;
        std::array<u16, 4> stack;
        bool negative, zero, carry, overflow, exact;
        bool operator==(const LoopState&) const = default;
    };
    static constexpr u32 kTicksPerSampleFrame = 1512U;
    void SkipIdleLoop();
    [[nodiscard]] LoopState CaptureLoopState() const noexcept;
    u16 ReadData(u32 address);
    void WriteData(u32 address, u16 value);
    u16 Fetch();
    void Execute();
    void ParseOperands(u32 count);
    void DecodeOperands(OperandCacheEntry& entry, u32 start, u32 count) const;
    u16 NextOperand();
    u32 RegisterAddress(u32 reg) const;
    void ServiceDma(std::size_t channel);
    i16 PopFifo(std::size_t channel);
    void UpdateInterrupt();
    void ResetProcessor();
    std::array<Channel, kFdmaChannels> channels_{};
    std::array<u32, 4> dma_shadow_{};
    std::array<u16, 1024> io_{};
    std::array<u32, 4> rbase_{};
    std::array<u16, 4> stack_{};
    std::array<Operand, 8> operands_{};
    std::array<OperandCacheEntry, kNmemWords> operand_cache_{};
    u64 nmem_generation_ = 1;
    u32 operand_count_ = 0;
    u32 operand_index_ = 0;
    int writeback_ = -1;
    u32 pc_ = 0, stack_pointer_ = 0;
    i32 accumulator_ = 0;
    bool negative_ = false, zero_ = false, carry_ = false, overflow_ = false, exact_ = false;
    bool sleeping_ = false;
    bool loop_closed_ = false;
    bool loop_volatile_ = false;
    u32 enabled_ = 0, direction_ = 0, eight_bit_ = 0, sqxd_ = 0;
    std::array<u32, 4> interrupt_status_{};
    std::array<u32, 4> interrupt_enable_{};
    u32 down_counter_ = 0xffffU;
    u32 phase_ = 0, frequency_ = 0, oscillator_count_ = 0;
    u32 noise_ = 1;
    u32 clock_ = 0, frame_ticks_ = 0;
    std::array<u32, 3> audio_config_{};
    bool input_ready_ = false;
    SampleFifo<std::array<i16, 2>> output_fifo_;
    std::vector<i16> samples_;
    std::function<void(i16&, i16&)> output_mixer_;
    u64 cycle_remainder_ = 0;
    std::function<void(bool)> interrupt_callback_;
    u32 control_ = 0;
    u32 frame_count_ = 0;
};

}  // namespace m2
