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
    if (offset == 0x18) {
        iwp_ = Physical(value);
        if (running_ && !executing_)
            Execute();
    }
    if (offset == 0x0c) {
        if ((value & 0x20U) != 0) {
            irp_ = Physical(Reg(8));
            retained_count_ = 0;
            paused_ = false;
        }
        if ((value & 0x10U) != 0 && paused_) {
            irp_ = resume_;
            paused_ = false;
        }
        if ((value & 0x30U) != 0) {
            running_ = true;
            if (!executing_)
                Execute();
        }
        if ((value & 8U) != 0)
            running_ = false;
    }
    if (offset == 0x14)
        Control(value);
    UpdateInterrupts();
}
void TriangleEngine::Control(u32 value) {
    if ((value & 1U) != 0)
        LoadTexture();
    if ((value & 2U) != 0)
        irp_ = Physical(Reg(0x10));
    if ((value & 4U) != 0)
        irp_ = Physical(packet_ + Reg(0x10));
    if ((value & 8U) != 0)
        Reg(0x24) = (Reg(0x24) & ~255U) | 0x100U | (Reg(0x10) & 255U);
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
void TriangleEngine::AdvanceCycles(CycleCount cycles) {
    if (cycles != 0 && running_ && !executing_ && irp_ != iwp_)
        Execute();
}
void TriangleEngine::Execute() {
    executing_ = true;
    // Yield looping lists so the CPU can patch Mercury low-latency jump slots.
    u32 budget = 4096;
    while (running_ && irp_ != iwp_ && budget != 0) {
        --budget;
        packet_ = irp_;
        if ((irp_ & 3U) != 0 || !bus_.SdramPointer(irp_, 4)) {
            Reg(0x24) |= 0x2000;
            running_ = false;
            break;
        }
        const u32 header = bus_.Read32(irp_);
        irp_ += 4;
        if ((header >> 28U) == 1) {
            const u32 count = ((header >> 16U) & 255U) + 1U;
            if (!bus_.SdramPointer(irp_, count * 4U)) {
                Reg(0x24) |= 0x2000;
                running_ = false;
                break;
            }
            const u32 data = irp_;
            irp_ += count * 4U;
            for (u32 i = 0; i < count; ++i)
                Write32((header & 0xffffU) + i * 4U, bus_.Read32(data + i * 4U));
        } else if ((header >> 28U) == 2) {
            const bool shade = (header & 0x10000U) != 0, texture = (header & 0x20000U) != 0;
            const bool perspective = (header & 0x40000U) != 0, fan = (header & 0x100000U) != 0;
            if ((header & 0x80000U) != 0)
                retained_count_ = 0;
            const u32 count = (header & 65535U) + 1U;
            const u32 words =
                2U + (shade ? 4U : 0U) + (perspective ? 1U : 0U) + (texture ? 2U : 0U);
            if (!bus_.SdramPointer(irp_, count * words * 4U)) {
                LogMessage(LogLevel::Warn, "TE",
                           "Vertex packet outside RAM: header " + std::to_string(header) +
                               " pointer " + std::to_string(irp_));
                Reg(0x24) |= 0x2000;
                running_ = false;
                break;
            }
            auto next = [&]() {
                float f = std::bit_cast<float>(bus_.Read32(irp_));
                irp_ += 4;
                return f;
            };
            for (u32 i = 0; i < count; ++i) {
                Vertex v;
                v.x = next();
                v.y = next();
                if (shade) {
                    v.r = next();
                    v.g = next();
                    v.b = next();
                    v.a = next();
                }
                if (perspective)
                    v.w = next();
                if (texture) {
                    v.u = next();
                    v.v = next();
                }
                if (retained_count_ < 2)
                    retained_[retained_count_++] = v;
                else {
                    DrawTriangle(retained_[0], retained_[1], v, texture, perspective);
                    if (!fan)
                        retained_[0] = retained_[1];
                    retained_[1] = v;
                }
            }
        } else {
            LogMessage(LogLevel::Warn, "TE",
                       "Invalid command " + std::to_string(header) + " at " +
                           std::to_string(packet_));
            Reg(0x24) |= 0x2000;
            running_ = false;
        }
        if (running_ && irp_ == packet_)
            break;
        if ((Reg(0xc) & 2U) != 0) {
            running_ = false;
            if ((Reg(0xc) & 1U) != 0)
                Reg(0x24) |= 0x200;
        }
    }
    if (running_ && irp_ == iwp_) {
        Reg(0x24) |= 0x400;
        if ((Reg(0xc) & 1U) != 0)
            Reg(0x24) |= 0x200;
    }
    executing_ = false;
    UpdateInterrupts();
}
void TriangleEngine::LoadTexture() {
    const u32 mode = (Reg(0x6404) >> 8U) & 3U;
    const u32 dst = Reg(0x6414), src = Physical(Reg(0x6424)), count = Reg(0x6428) & 0xffffffU;
    if (mode == 2) {
        for (u32 i = 0; i < std::min(count, 1024U); i += 4)
            Reg(0x6000 + ((dst + i) & 1023U)) = bus_.Read32(src + i);
    } else if (mode == 1) {
        for (u32 i = 0; i < std::min(count, 16384U); ++i)
            tram_[(dst + i) & 16383U] = bus_.Read8(src + i);
    } else if ((Reg(0x6404) & 0x400U) == 0) {
        const u32 rowbits = Reg(0x642c) >> 16U, stride = Reg(0x642c) & 65535U;
        for (u32 y = 0; y < std::min(count, 1024U); ++y)
            for (u32 x = 0; x < std::min(rowbits, 131072U); ++x) {
                const u32 from = y * stride + x + (Reg(0x6404) & 7U),
                          to = dst * 8U + y * rowbits + x;
                const u8 bit =
                    static_cast<u8>((bus_.Read8(src + from / 8U) >> (7U - from % 8U)) & 1U);
                auto& out = tram_[(to / 8U) & 16383U];
                const u32 shift = 7U - to % 8U;
                out = static_cast<u8>((out & ~(1U << shift)) | (static_cast<u32>(bit) << shift));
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
            for (u32 b = 0; b < bits; ++b, ++source_bit)
                result = (result << 1U) |
                         ((bus_.Read8(src + source_bit / 8U) >> (7U - source_bit % 8U)) & 1U);
            return result;
        };
        auto put = [&](u32 value, u32 bits) {
            for (u32 b = bits; b > 0; --b, ++output_bit) {
                auto& byte = tram_[(output_bit / 8U) & 16383U];
                const u32 shift = 7U - output_bit % 8U;
                byte = static_cast<u8>((byte & ~(1U << shift)) |
                                       (((value >> (b - 1U)) & 1U) << shift));
            }
        };
        auto convert = [](u32 value, u32 from, u32 to) {
            return from == 0 || to == 0 ? 0U : (value * ((1U << to) - 1U)) / ((1U << from) - 1U);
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
                                         : value;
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
