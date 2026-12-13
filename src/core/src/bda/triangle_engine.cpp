#include "m2/bda/triangle_engine.h"

#include "m2/bus/address_bus.h"
#include "m2/common/log.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <string>
namespace m2 {
namespace {
u32 Physical(u32 address) {
    return 0x40000000U | (address & 0x3fffffffU);
}
} // namespace
TriangleEngine::TriangleEngine(AddressBus& bus) : bus_(bus) {
    Reset();
}
void TriangleEngine::Reset() {
    irp_ = iwp_ = packet_ = resume_ = retained_count_ = 0;
    running_ = executing_ = paused_ = false;
    work_cycles_ = 0;
    pending_control_ = pending_control_data_ = 0;
    fetch_cycles_ = kFetchCycles;
    active_header_ = remaining_ = register_offset_ = vertex_words_ = buffered_words_ = 0;
    vertex_buffer_.fill(0);
    registers_.fill(0);
    tram_.fill(0);
    retained_.fill(Vertex{});
    UpdateInterrupts();
}
u32 TriangleEngine::ReadTram(u32 offset) const {
    u32 value = 0;
    for (u32 i = 0; i < 4; ++i)
        value = (value << 8U) | tram_[(offset + i) & 0x3fffU];
    return value;
}
void TriangleEngine::WriteTram(u32 offset, u32 value) {
    for (u32 i = 0; i < 4; ++i)
        tram_[(offset + i) & 0x3fffU] = static_cast<u8>(value >> ((3U - i) * 8U));
}
u32 TriangleEngine::Read32(PhysAddr offset, CpuId) {
    if (offset == 0x18)
        return iwp_ & 0x3fffffffU;
    if (offset == 0x1c)
        return irp_ & 0x3fffffffU;
    return Reg(offset);
}
void TriangleEngine::UpdateInterrupts() {
    const u32 status = Reg(0x24);
    u32 mask = (status & 0xf00U) << 20U;
    if ((status & Reg(0x20) & 0xff000U) != 0)
        mask |= 0x08000000U;
    if (interrupt_)
        interrupt_(mask, 0xf8000000U & ~mask);
}
void TriangleEngine::Write32(PhysAddr offset, u32 value, CpuId) {
    const u32 alias = offset & 0x1800U;
    offset &= ~0x1800U;
    auto& reg = Reg(offset);
    if (alias == 0x1000)
        reg |= value;
    else if (alias == 0x1800)
        reg &= ~value;
    else
        reg = value;
    if (offset == 0 && (reg & 1U) != 0) {
        Reset();
        Reg(0) = value;
        return;
    }
    if (offset == 0x1c) {
        // SetTEReadPointer writes the live instruction pointer directly. A
        // paused list must resume from the replacement rather than its old tail.
        irp_ = Physical(reg);
        resume_ = irp_;
        remaining_ = buffered_words_ = 0;
        work_cycles_ = 0;
        pending_control_ = 0;
        fetch_cycles_ = kFetchCycles;
    }
    if (offset == 0x18) {
        iwp_ = Physical(value);
        if (running_ && irp_ != iwp_)
            Reg(0x24) &= ~0x400U;
    }
    if (offset == 0x0c) {
        if ((value & 0x20U) != 0) {
            irp_ = Physical(Reg(8));
            retained_count_ = 0;
            remaining_ = buffered_words_ = 0;
            paused_ = false;
            work_cycles_ = 0;
            pending_control_ = 0;
            fetch_cycles_ = kFetchCycles;
        }
        if ((value & 0x10U) != 0 && paused_) {
            irp_ = resume_;
            paused_ = false;
        }
        if ((value & 0x30U) != 0) {
            running_ = true;
            Reg(0x24) &= ~0x400U;
        }
        if ((value & 8U) != 0)
            running_ = false;
    }
    if (offset == 0x14)
        Control(value, Reg(0x10));
    UpdateInterrupts();
}
void TriangleEngine::Control(u32 value, u32 data) {
    if ((value & 1U) != 0) {
        LoadTexture();
        if (executing_ && work_cycles_ != 0) {
            // A combined TLOD/SYNC/INT/PAUSE waits for the transfer too.
            pending_control_ = value & ~1U;
            pending_control_data_ = data;
            return;
        }
    }
    if ((value & 2U) != 0)
        irp_ = Physical(data);
    if ((value & 4U) != 0)
        irp_ = Physical(packet_ + data);
    if ((value & 8U) != 0)
        Reg(0x24) = (Reg(0x24) & ~255U) | 0x100U | (data & 255U);
    if ((value & 16U) != 0) {
        resume_ = irp_;
        irp_ = packet_;
        paused_ = true;
        running_ = false;
        Reg(0x24) |= 0x400U;
        if ((Reg(0xc) & 1U) != 0)
            Reg(0x24) |= 0x200U;
    }
    UpdateInterrupts();
}
void TriangleEngine::AdvanceCyclesSlow(CycleCount cycles) {
    while (cycles != 0) {
        // Drain the pipeline before fetching another word, so SYNC, INT and
        // PAUSE cannot overtake texture/raster work. No idle credit is banked.
        if (work_cycles_ != 0) {
            const auto elapsed = std::min(cycles, work_cycles_);
            work_cycles_ -= elapsed;
            cycles -= elapsed;
            if (work_cycles_ != 0) return;
            const u32 control = pending_control_;
            pending_control_ = 0;
            if (control != 0) Control(control, pending_control_data_);
            FinishInstruction();
        }
        if (!running_ || irp_ == iwp_) {
            FinishInstruction();
            return;
        }
        const auto elapsed = std::min(cycles, fetch_cycles_);
        fetch_cycles_ -= elapsed;
        cycles -= elapsed;
        if (fetch_cycles_ != 0) return;
        fetch_cycles_ = kFetchCycles;
        Execute();
        if (work_cycles_ == 0) FinishInstruction();
    }
}
void TriangleEngine::FinishInstruction() {
    if (running_ && remaining_ == 0 && (Reg(0xc) & 2U) != 0) {
        running_ = false;
        if ((Reg(0xc) & 1U) != 0) Reg(0x24) |= 0x200U;
    }
    if (running_ && irp_ == iwp_) {
        Reg(0x24) |= 0x400U;
        // Producer backpressure does not complete an IOReq without STOP_LISTEND.
        if ((Reg(0xc) & 4U) != 0) {
            running_ = false;
            if ((Reg(0xc) & 1U) != 0) Reg(0x24) |= 0x200U;
        }
    }
    UpdateInterrupts();
}
void TriangleEngine::Execute() {
    executing_ = true;
    // Fetch words only as far as IWP. A low-latency producer may stop inside
    // a vertex or register packet, so retain parser state across DMA stalls.
    u32 budget = 1;
    while (running_ && irp_ != iwp_ && budget-- != 0) {
        if ((irp_ & 3U) != 0 || !bus_.SdramPointer(irp_, 4)) {
            Reg(0x24) |= 0x2000U;
            running_ = false;
            break;
        }
        if ((Reg(0x28) & 1U) != 0)
            bus_.DmaRead(irp_, 4);
        const u32 word = bus_.Read32(irp_);
        irp_ += 4;
        if (remaining_ == 0) {
            packet_ = irp_ - 4U;
            active_header_ = word;
            const u32 kind = word >> 28U;
            if (kind == 1U) {
                remaining_ = ((word >> 16U) & 255U) + 1U;
                register_offset_ = word & 65535U;
            } else if (kind == 2U) {
                if ((word & 0x80000U) != 0)
                    retained_count_ = 0;
                remaining_ = (word & 65535U) + 1U;
                vertex_words_ = 2U + ((word & 0x10000U) != 0 ? 4U : 0U) +
                                ((word & 0x40000U) != 0 ? 1U : 0U) +
                                ((word & 0x20000U) != 0 ? 2U : 0U);
                buffered_words_ = 0;
            } else {
                LogMessage(LogLevel::Warn, "TE",
                           "Invalid command " + std::to_string(word) + " at " +
                               std::to_string(packet_));
                Reg(0x24) |= 0x2000U;
                running_ = false;
            }
            continue;
        }
        if ((active_header_ >> 28U) == 1U) {
            const u32 offset = register_offset_;
            register_offset_ += 4U;
            --remaining_;
            Write32(offset, word);
        } else {
            vertex_buffer_[buffered_words_++] = word;
            if (buffered_words_ < vertex_words_)
                continue;
            // Vertex setup: 8 Bulldog clocks, independent of host raster cost.
            work_cycles_ += 16;
            u32 index = 0;
            auto next = [&]() { return std::bit_cast<float>(vertex_buffer_[index++]); };
            Vertex v;
            v.x = next();
            v.y = next();
            if ((active_header_ & 0x10000U) != 0) {
                v.r = next();
                v.g = next();
                v.b = next();
                v.a = next();
            }
            if ((active_header_ & 0x40000U) != 0)
                v.w = next();
            if ((active_header_ & 0x20000U) != 0) {
                v.u = next();
                v.v = next();
            }
            // Retain the complete old/middle/new triangle. A continuation
            // packet may change replacement mode without NEW: strip replaces
            // the oldest slot, fan replaces the middle slot. Keeping only the
            // previous edge loses the required vertex at either mode switch.
            if (retained_count_ < 3U) {
                retained_[retained_count_++] = v;
            } else {
                if ((active_header_ & 0x100000U) == 0)
                    retained_[0] = retained_[1];
                retained_[1] = retained_[2];
                retained_[2] = v;
            }
            if (retained_count_ == 3U)
                DrawTriangle(retained_[0], retained_[1], retained_[2],
                             (active_header_ & 0x20000U) != 0, (active_header_ & 0x40000U) != 0);
            buffered_words_ = 0;
            --remaining_;
        }
        if (running_ && remaining_ == 0 && irp_ == packet_)
            break;
    }
    executing_ = false;
    UpdateInterrupts();
}
void TriangleEngine::LoadTexture() {
    const u32 mode = (Reg(0x6404) >> 8U) & 3U;
    const u32 dst = Reg(0x6414), src = Physical(Reg(0x6424)), count = Reg(0x6428) & 0xffffffU;
    if (executing_) work_cycles_ += 16; // Eight bus clocks of texture-loader setup.
    u64 timed_word = u64{1} << 32U;
    u64 snooped_line = u64{1} << 32U;
    const auto snoop = [&](u32 address) {
        // Count coalesced source-word fetches, including compressed DCI and
        // strided bitmaps, rather than charging each reference-renderer bit read.
        const u32 word = address & ~3U;
        if (executing_ && word != timed_word) {
            work_cycles_ += 2;
            timed_word = word;
        }
        const u32 line = address & ~31U;
        if ((Reg(0x6400) & 0x20U) != 0 && line != snooped_line) {
            bus_.DmaRead(line, 32);
            snooped_line = line;
        }
    };
    // Source bytes come from the 32-byte SDRAM line containing them. SDRAM is
    // a whole number of lines, so a line is entirely RAM or entirely not;
    // anything outside RAM still goes through the bus one access at a time.
    u32 resolved_line = 1U; // Never a line address.
    const u8* resolved_data = nullptr;
    const auto resolve = [&](u32 address) {
        const u32 line = address & ~31U;
        if (line != resolved_line) {
            resolved_line = line;
            resolved_data = bus_.SdramPointer(line, 32);
        }
        return resolved_data;
    };
    // Bit readers visit each source byte once per run of bits instead of
    // once per bit. Repeating snoop() for an address already snooped changes
    // nothing, and RAM reads have no side effects. Outside RAM the runs are
    // a single bit, so device reads happen exactly as often as before.
    const auto read_bits = [&](u32 address, u32 first_bit, u32 wanted, u32& taken) {
        snoop(address);
        const u8* line = resolve(address);
        taken = line ? std::min(wanted, 8U - first_bit) : 1U;
        const u32 byte = line ? line[address & 31U] : bus_.Read8(address);
        return (byte >> (8U - first_bit - taken)) & ((1U << taken) - 1U);
    };
    if (mode == 2) {
        for (u32 i = 0; i < std::min(count, 1024U); i += 4) {
            snoop(src + i);
            snoop(src + i + 3U);
            Reg(0x6000 + ((dst + i) & 1023U)) = bus_.Read32(src + i);
        }
    } else if (mode == 1) {
        const u32 total = std::min(count, 16384U);
        for (u32 i = 0; i < total;) {
            // Copy up to the end of the source line. Snoop the first byte and
            // each later word start: the other bytes repeat a snooped word and
            // line. Snooping a line before reading it matches per-byte order.
            const u32 address = src + i;
            const u32 run = std::min(total - i, 32U - (address & 31U));
            for (u32 k = 0; k < run; ++k)
                if (k == 0 || ((address + k) & 3U) == 0) snoop(address + k);
            if (const u8* line = resolve(address)) {
                for (u32 k = 0; k < run; ++k)
                    tram_[(dst + i + k) & 16383U] = line[(address & 31U) + k];
            } else {
                for (u32 k = 0; k < run; ++k)
                    tram_[(dst + i + k) & 16383U] = bus_.Read8(address + k);
            }
            i += run;
        }
    } else if ((Reg(0x6404) & 0x400U) == 0) {
        const u32 rowbits = Reg(0x642c) >> 16U, stride = Reg(0x642c) & 65535U;
        const u32 rows = std::min(count, 1024U), columns = std::min(rowbits, 131072U);
        const u32 skew = Reg(0x6404) & 7U;
        for (u32 y = 0; y < rows; ++y)
            for (u32 x = 0; x < columns;) {
                // Move a run of bits that stays inside one source byte and one
                // TRAM byte; neither index can wrap inside such a run.
                const u32 from = y * stride + x + skew, to = dst * 8U + y * rowbits + x;
                u32 taken = 0;
                const u32 bits = read_bits(src + from / 8U, from % 8U,
                                           std::min(columns - x, 8U - to % 8U), taken);
                auto& out = tram_[(to / 8U) & 16383U];
                const u32 shift = 8U - to % 8U - taken;
                out = static_cast<u8>((out & ~(((1U << taken) - 1U) << shift)) | (bits << shift));
                x += taken;
            }
    } else {
        // DCI: an 8-bit run header selects one of four source formats.
        // Transparent runs carry no samples; other runs repeat one sample or
        // supply a string. Expand channels into the packed TXTEXPTYPE layout.
        u32 source_bit = 0, output_bit = dst * 8U, emitted = 0;
        const u32 target = Reg(0x643c);
        auto depth = [](u32 f) {
            return ((f & 0x400U) != 0 ? (f & 15U) * ((f & 0x1000U) != 0 ? 3U : 1U) : 0U) +
                   ((f & 0x800U) != 0 ? ((f >> 4U) & 15U) : 0U) + ((f & 0x200U) != 0 ? 1U : 0U);
        };
        const u32 target_bits = depth(target);
        if (target_bits == 0)
            return;
        const u32 pixels = std::min(count, static_cast<u32>(kTramSizeBytes * 8U) / target_bits);
        auto read = [&](u32 bits) {
            u32 result = 0;
            while (bits != 0) {
                u32 taken = 0;
                const u32 chunk = read_bits(src + source_bit / 8U, source_bit % 8U, bits, taken);
                result = (result << taken) | chunk;
                source_bit += taken;
                bits -= taken;
            }
            return result;
        };
        auto put = [&](u32 value, u32 bits) {
            // Write MSB-first runs that stay inside one TRAM byte.
            while (bits != 0) {
                const u32 used = output_bit % 8U;
                const u32 taken = std::min(bits, 8U - used);
                const u32 shift = 8U - used - taken, mask = (1U << taken) - 1U;
                auto& byte = tram_[(output_bit / 8U) & 16383U];
                byte = static_cast<u8>((byte & ~(mask << shift)) |
                                       (((value >> (bits - taken)) & mask) << shift));
                output_bit += taken;
                bits -= taken;
            }
        };
        auto convert = [](u32 value, u32 from, u32 to) {
            if (from == 0 || to == 0)
                return 0U;
            if (to <= from)
                return value >> (from - to);
            // Channel widening replicates the most significant source bits;
            // narrowing takes the high bits (CLT toolkit, Texel Expansion).
            u32 result = value;
            for (u32 filled = from; filled < to;) {
                const u32 take = std::min(from, to - filled);
                result = (result << take) | (value >> (from - take));
                filled += take;
            }
            return result;
        };
        while (emitted < pixels) {
            const u32 control = read(8), type = control >> 6U;
            const u32 format = (Reg(type < 2 ? 0x6434 : 0x6438) >> ((type & 1U) * 16U)) & 65535U;
            const u32 constant = Reg(0x6440 + type * 4U);
            const bool transparent = (format & 0x100U) != 0,
                       string = !transparent && (control & 32U) != 0;
            const u32 length = (control & (transparent ? 63U : 31U)) + 1U;
            std::array<u32, 5> sample{};
            for (u32 n = 0; n < length && emitted < pixels; ++n, ++emitted) {
                if (n == 0 || string) {
                    const u32 cd = format & 15U, ad = (format >> 4U) & 15U;
                    sample[4] =
                        !transparent && (format & 0x200U) != 0 ? read(1) : (constant >> 31U);
                    const u32 alpha = !transparent && (format & 0x800U) != 0
                                          ? read(ad)
                                          : (constant >> 24U) & 127U;
                    sample[3] = convert(alpha, !transparent && (format & 0x800U) != 0 ? ad : 7U,
                                        (target >> 4U) & 15U);
                    const bool has_color = !transparent && (format & 0x400U) != 0;
                    for (u32 ch = 0; ch < ((target & 0x1000U) != 0 ? 3U : 1U); ++ch) {
                        const u32 value =
                            has_color
                                ? read(cd)
                                : (constant >> ((target & 0x1000U) != 0 ? 16U - ch * 8U : 0U)) &
                                      255U;
                        sample[ch] = (target & 0x1000U) != 0
                                         ? convert(value, has_color ? cd : 8U, target & 15U)
                                         : (value + (has_color ? constant & 255U : 0U)) &
                                               ((1U << (target & 15U)) - 1U);
                    }
                }
                if ((target & 0x200U) != 0)
                    put(sample[4], 1);
                if ((target & 0x800U) != 0)
                    put(sample[3], (target >> 4U) & 15U);
                if ((target & 0x400U) != 0)
                    for (u32 ch = 0; ch < ((target & 0x1000U) != 0 ? 3U : 1U); ++ch)
                        put(sample[ch], target & 15U);
            }
        }
    }
}
} // namespace m2
