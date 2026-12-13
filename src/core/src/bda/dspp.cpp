#include "m2/bda/dspp.h"

#include <algorithm>
#include <bit>
#include "m2/bus/address_bus.h"

namespace m2 {
namespace {
i16 Signed16(u16 value) { return std::bit_cast<i16>(value); }
i32 Signed20(u32 value) {
    value &= 0xfffffU;
    return static_cast<i32>(value) - ((value & 0x80000U) != 0 ? 0x100000 : 0);
}
}
Dspp::Dspp(AddressBus& bus) : bus_(bus) { Reset(); }
void Dspp::ResetProcessor() {
    pc_ = 0; stack_pointer_ = 0; accumulator_ = 0; sleeping_ = false;
    negative_ = zero_ = carry_ = overflow_ = exact_ = false;
    rbase_ = {0, 4, 8, 12}; stack_.fill(0);
}
void Dspp::Reset() {
    nmem_.fill(0); ++nmem_generation_; dmem_.fill(0); io_.fill(0);
    channels_ = {}; dma_shadow_ = {}; interrupt_status_ = {}; interrupt_enable_ = {};
    enabled_ = direction_ = eight_bit_ = sqxd_ = control_ = frame_count_ = 0;
    down_counter_ = 0xffffU; phase_ = frequency_ = oscillator_count_ = 0;
    noise_ = 1; clock_ = frame_ticks_ = 0; audio_config_ = {}; cycle_remainder_ = 0; input_ready_ = false;
    output_fifo_.clear(); samples_.clear(); ResetProcessor(); UpdateInterrupt();
}
void Dspp::UpdateInterrupt() {
    u32 status = interrupt_status_[0] & ~0xbU;
    constexpr std::array<u32, 4> masks{0, 1, 2, 8};
    for (std::size_t i = 1; i < 4; ++i)
        if ((interrupt_status_[i] & interrupt_enable_[i]) != 0) status |= masks[i];
    interrupt_status_[0] = status;
    if (interrupt_callback_) interrupt_callback_((status & interrupt_enable_[0]) != 0);
}
void Dspp::AdvanceCycles(CycleCount cycles, u32 cpu_clock_hz) {
    if (cpu_clock_hz == 0) return;
    // Reduce in bounded chunks so the rational accumulator never overflows.
    do {
        const auto chunk = std::min<CycleCount>(cycles, 1000000U);
        cycle_remainder_ += chunk * kSampleRateHz;
        cycles -= chunk;
        while (cycle_remainder_ >= cpu_clock_hz) {
            cycle_remainder_ -= cpu_clock_hz;
            i16 left{}, right{}; StepSampleFrame(left, right);
            if (output_mixer_) output_mixer_(left, right);
            samples_.push_back(left); samples_.push_back(right);
        }
    } while (cycles != 0);
}
std::vector<i16> Dspp::DrainStereoSamples() {
    std::vector<i16> result; DrainStereoSamples(result); return result;
}
void Dspp::DrainStereoSamples(std::vector<i16>& destination) {
    destination.clear();
    destination.swap(samples_);
}
void Dspp::StepSampleFrame(i16& left, i16& right) {
    ++frame_count_;
    down_counter_ = (down_counter_ - 1U) & 0xffffU;
    if (down_counter_ == 0xffffU) interrupt_status_[0] |= 0x100U;
    left = right = 0;
    if (!output_fifo_.empty()) {
        left = output_fifo_.front()[0]; right = output_fifo_.front()[1]; output_fifo_.pop_front();
    }
    input_ready_ = true;
    sleeping_ = false;
    for (std::size_t i = 0; i < channels_.size(); ++i) ServiceDma(i);
    if ((control_ & 1U) != 0 && !sleeping_) {
        // One DSP tick per CPU clock, including operand fetches. The bound also
        // prevents malformed guest microcode from hanging the host.
        frame_ticks_ = 0;
        while (frame_ticks_ < kTicksPerSampleFrame && !sleeping_) {
            Execute();
            if (loop_closed_) SkipIdleLoop();
        }
    }
    UpdateInterrupt();
}
void Dspp::RenderStereoFrames(std::span<i16> out) {
    for (std::size_t i = 0; i + 1 < out.size(); i += 2) StepSampleFrame(out[i], out[i + 1]);
}
void Dspp::SkipIdleLoop() {
    // A taken backward branch just closed a loop at pc_. Run one more pass
    // exactly as the caller would. If it returns to the same state without
    // writing anything or reading a register that changes on its own (clock,
    // noise, FIFOs), every later pass is identical until the sample frame
    // ends: guest code cannot change while the frame's microcode runs. Skip
    // whole passes, leaving the final partial ones to the interpreter so the
    // tick bound cuts execution at the same instruction.
    loop_closed_ = false;
    const LoopState start = CaptureLoopState();
    const u32 start_ticks = frame_ticks_;
    loop_volatile_ = false;
    while (frame_ticks_ < kTicksPerSampleFrame && !sleeping_) {
        Execute();
        if (loop_volatile_ || pc_ == start.pc) break;
    }
    loop_closed_ = false;
    if (loop_volatile_ || sleeping_ || frame_ticks_ >= kTicksPerSampleFrame ||
        !(CaptureLoopState() == start))
        return;
    const u32 pass = frame_ticks_ - start_ticks;
    const u32 passes = (kTicksPerSampleFrame - frame_ticks_) / pass;
    if (passes < 2) return;
    const u32 skipped = (passes - 1U) * pass;
    frame_ticks_ += skipped;
    clock_ -= skipped;
}
Dspp::LoopState Dspp::CaptureLoopState() const noexcept {
    return {pc_, stack_pointer_, accumulator_, rbase_, stack_,
            negative_, zero_, carry_, overflow_, exact_};
}
u16 Dspp::Fetch() { ++frame_ticks_; --clock_; const u16 word = nmem_[pc_ & 1023U]; pc_ = (pc_ + 1U) & 1023U; return word; }
u32 Dspp::RegisterAddress(u32 reg) const { return (rbase_[reg / 4U] + reg % 4U) & 1023U; }
void Dspp::DecodeOperands(OperandCacheEntry& entry, u32 start, u32 count) const {
    // The pure part of operand parsing: what each word encodes. Register
    // addresses and indirect reads depend on live state and stay in
    // ParseOperands.
    entry = {};
    entry.generation = nmem_generation_;
    entry.count = static_cast<u8>(count);
    u32 index = 0, slot = start;
    while (index < count) {
        const u32 word = nmem_[slot & 1023U];
        slot = (slot + 1U) & 1023U;
        if ((word & 0xc000U) == 0xc000U) {
            u32 value = word & 0x1fffU;
            if ((word & 0x2000U) != 0) value *= 8U;
            else if ((value & 0x1000U) != 0) value |= 0xe000U;
            entry.plan[index++] = {static_cast<u16>(value), kOperandImmediate, kOperandFetch};
        } else if ((word & 0xe000U) == 0x8000U) {
            const u8 flags = static_cast<u8>(kOperandFetch |
                                             ((word & 0x400U) != 0 ? kOperandIndirect : 0) |
                                             ((word & 0x800U) != 0 ? kOperandWriteback : 0));
            entry.plan[index++] = {static_cast<u16>(word & 1023U), kOperandDirect, flags};
        } else {
            const u32 regs = (word & 0x8000U) == 0 ? 3U : ((word & 0x400U) != 0 ? 2U : 1U);
            for (u32 i = 0; i < regs && index < entry.plan.size(); ++i) {
                const u32 spec = (word >> ((regs - i - 1U) * 5U)) & 31U;
                // Packed operands are read R2 then R1, but the writeback
                // bits are numbered by register slot (R1=bit 11, R2=bit 12).
                const bool writeback = regs < 3 && (word & (0x800U << (regs - i - 1U))) != 0;
                const u8 flags = static_cast<u8>((i == 0 ? kOperandFetch : 0) |
                                                 ((spec & 16U) != 0 ? kOperandIndirect : 0) |
                                                 (writeback ? kOperandWriteback : 0));
                entry.plan[index++] = {static_cast<u16>(spec & 15U), kOperandRegister, flags};
            }
        }
    }
    entry.size = static_cast<u8>(index);
}
void Dspp::ParseOperands(u32 count) {
    // Decode once per NMEM generation, then replay the reference parse: each
    // word's fetch (PC, clock and tick count) happens before that word's
    // register lookups and indirect reads, in the original order, so reads
    // of PC, the clock or FIFOs observe exactly the same state.
    auto& entry = operand_cache_[pc_ & 1023U];
    if (entry.generation != nmem_generation_ || entry.count != count)
        DecodeOperands(entry, pc_, count);
    operand_index_ = 0; writeback_ = -1;
    operand_count_ = entry.size;
    for (u32 i = 0; i < entry.size; ++i) {
        const OperandPlan plan = entry.plan[i];
        if ((plan.flags & kOperandFetch) != 0) {
            ++frame_ticks_; --clock_; pc_ = (pc_ + 1U) & 1023U;
        }
        if (plan.kind == kOperandImmediate) {
            operands_[i] = {-1, plan.value};
            continue;
        }
        u32 addr = plan.kind == kOperandDirect ? plan.value : RegisterAddress(plan.value);
        if ((plan.flags & kOperandIndirect) != 0) addr = ReadData(addr) & 1023U;
        if ((plan.flags & kOperandWriteback) != 0) writeback_ = static_cast<int>(addr);
        operands_[i] = {static_cast<int>(addr), 0};
    }
}
u16 Dspp::NextOperand() {
    // Operands past those parsed read as immediate zero.
    if (operand_index_ >= operand_count_) return 0;
    const auto op = operands_[operand_index_++];
    return op.address < 0 ? op.value : ReadData(static_cast<u32>(op.address));
}
void Dspp::Execute() {
    const u32 op = Fetch();
    if ((op & 0x8000U) != 0) {
        const u32 target = op & 1023U, mode = (op >> 13U) & 3U;
        if (mode == 0) {
            switch ((op >> 10U) & 7U) {
            case 0:
                switch ((op >> 7U) & 7U) {
                case 1: pc_ = static_cast<u32>(accumulator_ >> 4) & 1023U; break;
                // OP_MASK remains unsupported; no verified sample uses it.
                case 4: stack_pointer_ = (stack_pointer_ - 1U) & 3U; pc_ = stack_[stack_pointer_]; break;
                case 7: pc_ = (pc_ - 1U) & 1023U; sleeping_ = true; break;
                default: break;
                } break;
            case 1: loop_closed_ = target < pc_; pc_ = target; break;
            case 2: stack_[stack_pointer_] = static_cast<u16>(pc_); stack_pointer_ = (stack_pointer_ + 1U) & 3U; pc_ = target; break;
            // BFM remains unsupported; ordinary condition branches are decoded below.
            case 4: {
                u32 addr = RegisterAddress(op & 15U);
                if ((op & 16U) != 0) addr = ReadData(addr) & 1023U;
                ParseOperands(1); WriteData(addr, NextOperand()); break;
            }
            case 5: {
                const u32 start = op & 3U, base = op & 0x3fcU;
                const u32 end = start == 1 ? 2U : 4U;
                for (u32 i = start; i < end; ++i) rbase_[i] = base + (i - start) * 4U;
                break;
            }
            case 6: case 7: {
                const u32 addr = (op & 0x400U) != 0 ? ReadData(target) & 1023U : target;
                ParseOperands(1); WriteData(addr, NextOperand()); break;
            }
            default: break;
            }
        } else {
            bool take = false;
            if (mode < 3) {
                const bool select = (op & 0x1000U) != 0;
                const bool a = select ? carry_ : negative_, b = select ? zero_ : overflow_;
                take = (a || (op & 0x800U) == 0) && (b || (op & 0x400U) == 0);
                if (mode == 2) take = !take;
            } else {
                const std::array<bool, 8> tests{negative_ != overflow_, negative_ != overflow_ || zero_,
                    negative_ == overflow_, negative_ == overflow_ && !zero_, carry_ && !zero_, !carry_ || zero_, exact_, !exact_};
                take = tests[(op >> 10U) & 7U];
            }
            if (take) { loop_closed_ = target < pc_; pc_ = target; }
        }
        return;
    }
    const u32 mux_a = (op >> 10U) & 3U, mux_b = (op >> 8U) & 3U, alu = (op >> 4U) & 15U;
    u32 barrel = op & 15U, count = (op >> 13U) & 3U;
    if (count == 0 && (mux_a == 1 || mux_a == 2 || mux_b == 1 || mux_b == 2)) count = 4;
    if (barrel == 8) ++count;
    ParseOperands(count);
    i32 product = 0;
    if (mux_a == 3 || mux_b == 3) {
        const i32 a = Signed16(NextOperand());
        const i32 b = (op & 0x1000U) != 0 ? Signed16(NextOperand()) : Signed16(static_cast<u16>(accumulator_ >> 4));
        product = (a * b) >> 11;
    }
    auto mux = [&](u32 select) -> u32 {
        if (select == 0) return static_cast<u32>(accumulator_) & 0xfffffU;
        if (select == 3) return static_cast<u32>(product) & 0xfffffU;
        return static_cast<u32>(NextOperand()) * 16U;
    };
    const u32 a = mux(mux_a), b = mux(mux_b);
    u32 value = 0; const bool old_carry = carry_; carry_ = overflow_ = false;
    switch (alu) {
    case 0: case 8: value = a; break;
    case 1: value = 0U - b; break;
    case 2: value = a + b; overflow_ = ((~(a ^ b) & (a ^ value)) & 0x80000U) != 0; break;
    case 3: value = a + (old_carry ? 16U : 0U); break;
    case 4: value = a - b; overflow_ = (((a ^ b) & (a ^ value)) & 0x80000U) != 0; break;
    case 5: value = a - (old_carry ? 16U : 0U); break;
    case 6: value = a + 1U; overflow_ = (a & 0x80000U) == 0 && (value & 0x80000U) != 0; break;
    case 7: value = a - 1U; overflow_ = (a & 0x80000U) != 0 && (value & 0x80000U) == 0; break;
    case 9: value = ~a; break;
    case 10: value = a & b; break;
    case 11: value = ~(a & b); break;
    case 12: value = a | b; break;
    case 13: value = ~(a | b); break;
    case 14: value = a ^ b; break;
    case 15: value = ~(a ^ b); break;
    default: break;
    }
    if (alu >= 2 && alu <= 5) carry_ = (value & 0x100000U) != 0;
    negative_ = (value & 0x80000U) != 0; zero_ = (value & 0xffff0U) == 0; exact_ = (value & 15U) == 0;
    if (barrel == 8) barrel = NextOperand() & 15U;
    constexpr std::array<u32, 8> shifts{0, 1, 2, 3, 4, 5, 8, 16};
    if (barrel == 7) accumulator_ = overflow_ ? (negative_ ? 0x7ffff : -0x80000) : Signed20(value);
    else if ((barrel & 8U) != 0) {
        const u32 shift = shifts[(16U - barrel) & 7U];
        accumulator_ = alu < 8 ? Signed20(value) >> shift : static_cast<i32>((value & 0xfffffU) >> shift);
    } else accumulator_ = Signed20((value & 0xfffffU) << shifts[barrel]);
    int destination = writeback_;
    if (destination < 0 && operand_index_ < count) destination = operands_[operand_index_].address;
    if (destination >= 0) WriteData(static_cast<u32>(destination), static_cast<u16>(accumulator_ >> 4));
}
void Dspp::ServiceDma(std::size_t index) {
    // Portfolio disables DSPX_F_SNOOP; honor it when explicitly enabled.
    auto& ch = channels_[index]; const u32 bit = 1U << index;
    if ((enabled_ & bit) == 0) return;
    const bool output = (direction_ & bit) != 0;
    while (output ? !ch.fifo.empty() : ch.fifo.size() < 8U) {
        if (ch.dma[1] == 0) {
            if ((ch.flags & 1U) == 0 || ch.dma[3] == 0) { enabled_ &= ~bit; break; }
            ch.dma[0] = ch.dma[2]; ch.dma[1] = ch.dma[3];
            if ((ch.flags & 2U) == 0) ch.flags &= ~1U;
            interrupt_status_[1] |= bit;
        }
        const u32 bytes = (eight_bit_ & bit) != 0 ? 1U : 2U;
        // DMA is restricted to guest SDRAM; invalid descriptors cannot recurse into MMIO.
        auto* data = bus_.SdramPointer(ch.dma[0], bytes);
        if (!data) { enabled_ &= ~bit; interrupt_status_[3] |= bit; break; }
        if ((control_ & 8U) != 0) {
            if (output) bus_.DmaWrite(ch.dma[0], bytes);
            else bus_.DmaRead(ch.dma[0], bytes);
        }
        if (output) {
            const auto value = static_cast<u16>(ch.fifo.front()); ch.fifo.pop_front();
            if (bytes == 1) data[0] = static_cast<u8>(value >> 8U);
            else { data[0] = static_cast<u8>(value >> 8U); data[1] = static_cast<u8>(value); }
        } else {
            i32 value = 0;
            if (bytes == 2) value = Signed16(static_cast<u16>((static_cast<u32>(data[0]) << 8U) | data[1]));
            else if ((sqxd_ & bit) != 0) {
                const i32 code = std::bit_cast<i8>(static_cast<u8>(data[0] & 0xfeU));
                value = code * (code < 0 ? -code : code) * 2;
                if ((data[0] & 1U) != 0) value = (value >> 2) + ch.previous;
            } else value = static_cast<i32>(std::bit_cast<i8>(data[0])) * 256;
            ch.previous = Signed16(static_cast<u16>(value)); ch.fifo.push_back(ch.previous);
        }
        ch.dma[0] += bytes; --ch.dma[1];
    }
}
i16 Dspp::PopFifo(std::size_t index) {
    auto& ch = channels_[index];
    ServiceDma(index);
    if (!ch.fifo.empty()) { ch.current = ch.fifo.front(); ch.fifo.pop_front(); }
    if (ch.fifo.empty() && ch.dma[1] == 0 && (ch.flags & 1U) == 0) interrupt_status_[2] |= 1U << index;
    ServiceDma(index); UpdateInterrupt(); return ch.current;
}
u16 Dspp::ReadData(u32 address) {
    address &= 1023U;
    if (address < kDmemWords) return static_cast<u16>(dmem_[address]);
    // Input-ready and output-FIFO depth change only at sample-frame edges or
    // through DSP writes; the other registers above 0x300 change by themselves
    // or on read.
    if (address >= 0x300U && address != 0x3deU && address != 0x3dfU) loop_volatile_ = true;
    switch (address) {
    case 0x3de: return input_ready_ ? 2 : 0;
    case 0x3df: return static_cast<u16>(output_fifo_.size());
    case 0x3ee: return static_cast<u16>(pc_);
    case 0x3f7: return static_cast<u16>(clock_);
    case 0x3ff: noise_ ^= noise_ << 13U; noise_ ^= noise_ >> 17U; noise_ ^= noise_ << 5U; return static_cast<u16>(noise_);
    default: break;
    }
    if (address >= 0x300U && address < 0x400U) {
        const auto index = (address - 0x300U) / 8U;
        auto& ch = channels_[index]; ServiceDma(index);
        switch (address & 7U) {
        case 0: return static_cast<u16>(ch.fifo.empty() ? ch.current : ch.fifo.front());
        case 1: return static_cast<u16>(ch.fifo.empty() ? ch.current : ch.fifo[std::min<std::size_t>(1, ch.fifo.size() - 1)]);
        case 2: return static_cast<u16>(oscillator_count_);
        case 3: return static_cast<u16>(phase_);
        case 4: return static_cast<u16>(PopFifo(index));
        case 5: return static_cast<u16>(ch.fifo.size());
        default: break;
        }
    }
    return io_[address];
}
void Dspp::WriteData(u32 address, u16 value) {
    address &= 1023U;
    loop_volatile_ = true;
    if (address < kDmemWords) { dmem_[address] = Signed16(value); return; }
    io_[address] = value;
    switch (address) {
    case 0x3d6: if ((value & 1U) != 0) input_ready_ = false; return;
    case 0x3d7:
        if ((value & 1U) != 0 && output_fifo_.size() < 8U)
            output_fifo_.push_back({Signed16(io_[0x2e0]), Signed16(io_[0x2e1])});
        return;
    case 0x3e6: interrupt_status_[0] |= static_cast<u32>(value) << 16U; UpdateInterrupt(); return;
    case 0x3f7: clock_ = value; return;
    default: break;
    }
    if (address >= 0x300U) {
        const auto index = (address - 0x300U) / 8U; auto& ch = channels_[index];
        switch (address & 7U) {
        case 2:
            frequency_ = value; phase_ += frequency_;
            // The hardware reports samples actually advanced, bounded by FIFO
            // occupancy, rather than the requested advance when starved.
            ServiceDma(index);
            oscillator_count_ = std::min((phase_ >> 15U) & 3U, static_cast<u32>(ch.fifo.size()));
            phase_ &= 0x7fffU;
            for (u32 i = 0; i < oscillator_count_; ++i) PopFifo(index);
            break;
        case 3: phase_ = value; break;
        case 4: if (ch.fifo.size() < 8) ch.fifo.push_back(Signed16(value)); ServiceDma(index); break;
        default: break;
        }
    }
}
u32 Dspp::Read32(PhysAddr offset, CpuId) {
    if (offset < 0x1000U) return nmem_[(offset / 4U) & 1023U];
    if (offset < 0x2000U) return ReadData((offset - 0x1000U) / 4U);
    if (offset >= 0x4000U && offset < 0x4040U) {
        UpdateInterrupt(); const auto group = (offset - 0x4000U) / 16U;
        return (offset & 8U) != 0 ? interrupt_enable_[group] : interrupt_status_[group];
    }
    if (offset >= 0x5000U && offset < 0x5200U) return channels_[(offset - 0x5000U) / 16U].dma[(offset / 4U) & 3U];
    if (offset >= 0x5200U && offset < 0x5400U) return channels_[(offset - 0x5200U) / 16U].flags;
    switch (offset) {
    case 0x6000: case 0x6004: case 0x603c: return enabled_;
    case 0x6008: case 0x600c: return direction_;
    case 0x6010: case 0x6014: return eight_bit_;
    case 0x6018: case 0x601c: return sqxd_;
    case 0x6040: return down_counter_;
    case 0x6044: return frame_count_;
    case 0x6050: return audio_config_[0];
    case 0x6060: return audio_config_[1];
    case 0x6068: return audio_config_[2];
    case 0x6070: return control_;
    case 0x7000: return nmem_[pc_];
    case 0x7018: return rbase_[0];
    case 0x701c: return (static_cast<u32>(accumulator_) & 0xfffffU) | (sleeping_ ? 0x40000000U : 0U);
    default: return 0;
    }
}
void Dspp::Write32(PhysAddr offset, u32 value, CpuId) {
    if (offset < 0x1000U) {
        nmem_[(offset / 4U) & 1023U] = static_cast<u16>(value);
        ++nmem_generation_; // Invalidates every decoded operand plan.
        return;
    }
    if (offset < 0x2000U) { WriteData((offset - 0x1000U) / 4U, static_cast<u16>(value)); return; }
    if (offset >= 0x4000U && offset < 0x4040U) {
        const auto group = (offset - 0x4000U) / 16U;
        switch (offset & 12U) {
        case 0: interrupt_status_[group] |= value; break;
        case 4: interrupt_status_[group] &= ~value; break;
        case 8: interrupt_enable_[group] |= value; break;
        case 12: interrupt_enable_[group] &= ~value; break;
        default: break;
        }
        UpdateInterrupt(); return;
    }
    if (offset >= 0x5000U && offset < 0x5200U) { dma_shadow_[(offset / 4U) & 3U] = value; return; }
    if (offset >= 0x5200U && offset < 0x5400U) {
        const auto index = (offset - 0x5200U) / 16U; auto& ch = channels_[index];
        for (u32 bit = 0; bit < 2; ++bit)
            if ((value & (0x10000U << bit)) != 0) ch.flags = (ch.flags & ~(1U << bit)) | (value & (1U << bit));
        if ((value & 0x40000U) != 0) {
            const u32 mask = 1U << index;
            interrupt_enable_[1] = (interrupt_enable_[1] & ~mask) | ((value & 4U) != 0 ? mask : 0U);
        }
        if ((value & 0x80000000U) != 0) {
            const u32 first = (offset & 8U) != 0 ? 2U : 0U;
            ch.dma[first] = dma_shadow_[first]; ch.dma[first + 1] = dma_shadow_[first + 1];
        }
        UpdateInterrupt(); return;
    }
    switch (offset) {
    case 0x6000: enabled_ |= value; break;
    case 0x6004: enabled_ &= ~value; break;
    case 0x6008: direction_ |= value; break;
    case 0x600c: direction_ &= ~value; break;
    case 0x6010: eight_bit_ |= value; break;
    case 0x6014: eight_bit_ &= ~value; break;
    case 0x6018: sqxd_ |= value; break;
    case 0x601c: sqxd_ &= ~value; break;
    case 0x6030:
        for (std::size_t i = 0; i < channels_.size(); ++i) if ((value & (1U << i)) != 0) {
            channels_[i].fifo.clear(); channels_[i].current = channels_[i].previous = 0;
        }
        break;
    case 0x6040: down_counter_ = value & 0xffffU; break;
    case 0x6044: frame_count_ = value; break;
    case 0x6050: audio_config_[0] = value; break;
    case 0x6060: audio_config_[1] = value; break;
    case 0x6068: audio_config_[2] = value; break;
    case 0x6070: control_ = value; break;
    case 0x6074:
        if ((value & 1U) != 0) ResetProcessor();
        if ((value & 2U) != 0) input_ready_ = false;
        if ((value & 4U) != 0) output_fifo_.clear();
        break;
    default: break;
    }
    UpdateInterrupt();
}
} // namespace m2
