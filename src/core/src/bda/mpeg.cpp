#include "m2/bda/mpeg.h"

#include "m2/bus/address_bus.h"

#include <algorithm>
namespace m2 {
namespace {
constexpr u32 kMpegInterrupt = 0x04000000U, kVbdInterrupt = 0x00100000U;
u32 Physical(u32 address) {
    return 0x40000000U | (address & 0x01ffffffU);
}
} // namespace
MpegUnit::MpegUnit(AddressBus& bus) : bus_(bus) {
    Reset();
}
void MpegUnit::Reset() {
    picture_bytes_.clear();
    registers_.fill(0);
    prefix_ = 0xffffffffU;
    slice_ = stopped_ = false;
    boundary_ = lookahead_count_ = recovery_index_ = 0;
    lookahead_.fill(0);
    header_kind_ = header_count_ = 0;
    header_.fill(0);
    UpdateInterrupts();
}
void MpegUnit::UpdateInterrupts() {
    const u32 pending = registers_[3] & registers_[2];
    // MPG and MPG VBD have separate PowerBus sources.
    const u32 mask =
        ((pending & 0x7eU) ? kMpegInterrupt : 0U) | ((pending & 1U) ? kVbdInterrupt : 0U);
    if (interrupt_)
        interrupt_(mask, (kMpegInterrupt | kVbdInterrupt) & ~mask);
}
u32 MpegUnit::Read32(PhysAddr offset, CpuId) {
    if ((offset & 3U) != 0 || offset >= registers_.size() * 4U)
        return 0;
    if (offset == 0)
        return 0; // pass-1 silicon, including its lookahead count convention
    if (offset == 0x28 && stopped_)
        return static_cast<u32>(lookahead_[std::min(recovery_index_, 2U)]) << 8U;
    return registers_[offset / 4U];
}
void MpegUnit::Write32(PhysAddr offset, u32 value, CpuId) {
    if ((offset & 3U) != 0 || offset >= registers_.size() * 4U || offset == 0)
        return;
    if (offset == 0xc)
        registers_[3] &= ~(value & 0x7fU); // write-one-to-clear
    else if (offset == 4) {
        const u32 previous = registers_[1];
        registers_[1] = value & 0x1fffU;
        if ((value & 4U) == 0) {
            picture_bytes_.clear();
            prefix_ = 0xffffffffU;
            slice_ = stopped_ = false;
            boundary_ = lookahead_count_ = recovery_index_ = 0;
            header_kind_ = header_count_ = 0;
            registers_[0x28 / 4] = registers_[0x5c / 4] = 0;
        } else if (stopped_ && (value & 0x10U) != 0)
            ++recovery_index_;
        if ((value & 1U) == 0 && (previous & 1U) != 0)
            registers_[0x14 / 4] = registers_[0x1c / 4] = 0;
    } else if (offset == 0x10 || offset == 0x18)
        registers_[offset / 4U] = value & 0x01ffffffU;
    else if (offset == 0x14 || offset == 0x1c)
        registers_[offset / 4U] = value & 0x1ffffU;
    else
        registers_[offset / 4U] = value;
    UpdateInterrupts();
}
void MpegUnit::AdvanceCycles(CycleCount cycles) {
    if (stopped_ || (registers_[1] & 0xfU) != 0xfU)
        return;
    // Bounded asynchronous byte consumption lets the guest install its wait state
    // before completion and naturally handles start codes split across DMA buffers.
    const auto budget = std::min<CycleCount>(cycles, 4096U);
    for (CycleCount n = 0; n < budget && !stopped_; ++n) {
        bool changed_buffer = false;
        if (registers_[0x14 / 4] == 0) {
            if (registers_[0x1c / 4] == 0)
                break;
            registers_[0x10 / 4] = registers_[0x18 / 4];
            registers_[0x14 / 4] = registers_[0x1c / 4];
            registers_[0x1c / 4] = 0;
            changed_buffer = true;
        }
        auto& address = registers_[0x10 / 4];
        auto& length = registers_[0x14 / 4];
        // Snoop a line at a time when VBS snooping is enabled, including an
        // unaligned first byte in each execution batch.
        if ((registers_[0x20 / 4] & 0x10000U) != 0 &&
            (n == 0 || changed_buffer || (address & 31U) == 0))
            bus_.DmaRead(Physical(address), std::min(length, 32U - (address & 31U)));
        const auto* data = bus_.SdramPointer(Physical(address), 1);
        if (!data) {
            registers_[3] |= 4U;
            stopped_ = true;
            break;
        }
        const u8 byte = *data;
        ++address;
        --length;
        if (boundary_ != 0) {
            lookahead_[lookahead_count_++] = byte;
            if (lookahead_count_ == lookahead_.size())
                CompletePicture();
        } else {
            if (picture_bytes_.size() == 4U * 1024U * 1024U) {
                registers_[3] |= 4U;
                stopped_ = true;
                break;
            }
            picture_bytes_.push_back(byte);
            if (header_kind_ != 0) {
                header_[header_count_++] = byte;
                if (header_count_ == header_.size()) {
                    if (header_kind_ == 1U) {
                        const u32 width = (static_cast<u32>(header_[0]) << 4U) | (header_[1] >> 4U);
                        const u32 height =
                            ((static_cast<u32>(header_[1]) & 15U) << 8U) | header_[2];
                        registers_[0x2c / 4] =
                            (((height + 15U) / 16U) << 8U) | ((width + 15U) / 16U);
                    } else {
                        registers_[0x24 / 4] =
                            (registers_[0x24 / 4] & ~7U) | ((header_[1] >> 3U) & 7U);
                    }
                    header_kind_ = 0;
                }
            }
            prefix_ = (prefix_ << 8U) | byte;
            if ((prefix_ & 0xffffff00U) == 0x100U) {
                const u32 code = prefix_ & 255U;
                if (code >= 1U && code <= 0xafU) {
                    slice_ = true;
                    registers_[0x28 / 4] = (code - 1U) << 24U;
                } else if (slice_)
                    boundary_ = 0x100U | code;
                else if (code == 0xb3U || code == 0U) {
                    header_kind_ = code == 0xb3U ? 1U : 2U;
                    header_count_ = 0;
                }
            }
        }
        if (length == 0 && !stopped_)
            registers_[3] |= 1U;
    }
    UpdateInterrupts();
}
void MpegUnit::CompletePicture() {
    stopped_ = true;
    recovery_index_ = 0;
    // Pass 1: (numBitsValid+1)/8 + FIFO bytes + 6 gives seven recovered
    // bytes: the four-byte start code plus the three eval bytes consumed here.
    registers_[0x5c / 4] = (7U << 16U) | ((boundary_ & 255U) << 8U);
    registers_[0x20 / 4] &= 0xffff0000U;
    registers_[3] &= ~1U;
    if (OutputPicture())
        registers_[3] |= 0x3aU;
    else
        registers_[3] |= 4U;
}
bool MpegUnit::OutputPicture() {
    const u32 size = registers_[0x2c / 4];
    const u32 width = (size & 255U) * 16U, height = ((size >> 8U) & 255U) * 16U;
    if (width == 0 || height == 0 || width > 2048U || height > 2048U)
        return false;
    std::vector<u8> decoded;
    if (!DecodePicture(width, height, decoded))
        return false;
    const u32 raw_address = registers_[0x34 / 4] & 0x01fff000U;
    const u32 raw_bytes = width * height * 3U / 2U;
    const bool strip = (registers_[0x34 / 4] & 4U) != 0;
    const u32 capacity = strip ? 16384U << (registers_[0x34 / 4] & 3U) : raw_bytes;
    if (auto* raw = bus_.SdramPointer(Physical(raw_address), std::min(raw_bytes, capacity))) {
        std::copy_n(decoded.data(), std::min(raw_bytes, capacity), raw);
    } else
        return false;
    // Portfolio alternates reference buffers for I/P output, displaying the
    // previous reference while decoding the next; B pictures format the strip.
    const u32 input = registers_[0x3c / 4] & 0x01fff000U;
    if (input != 0 && input != raw_address) {
        const auto* source = bus_.SdramPointer(Physical(input), raw_bytes);
        if (!source)
            return false;
        if ((registers_[0x38 / 4] & 0x10000000U) != 0)
            bus_.DmaRead(Physical(input), raw_bytes);
        decoded.assign(source, source + raw_bytes);
    }
    const u32 crop = registers_[0x40 / 4];
    const u32 x0 = ((crop >> 24U) & 127U) * 16U, y0 = ((crop >> 16U) & 127U) * 16U;
    const u32 x1 = std::min(width, (((crop >> 8U) & 127U) + 1U) * 16U);
    const u32 y1 = std::min(height, ((crop & 127U) + 1U) * 16U);
    if (x1 <= x0 || y1 <= y0)
        return false;
    const u32 format = registers_[0x38 / 4], bytes = (format & 0x100000U) != 0 ? 2U : 4U;
    const u32 stride = (format & 511U) * 32U;
    if (stride < (x1 - x0) * bytes)
        return false;
    const u32 out_address = Physical(registers_[0x44 / 4]);
    const u32 out_size = (y1 - y0 - 1U) * stride + (x1 - x0) * bytes;
    auto* output = bus_.SdramPointer(out_address, out_size);
    if (!output)
        return false;
    if ((registers_[0x38 / 4] & 0x10000000U) != 0)
        bus_.DmaWrite(out_address, out_size);
    const bool rgb = (format & 0x1000U) != 0;
    const u32 alpha = registers_[0x60 / 4] & 255U;
    for (u32 y = 0; y < y1 - y0; ++y)
        for (u32 x = 0; x < x1 - x0; ++x) {
            auto* p = output + y * stride + x * bytes;
            const u32 sx = x + x0, sy = y + y0;
            const u32 chroma = (sy / 2U) * (width / 2U) + sx / 2U;
            const int luma = decoded[sy * width + sx];
            const int cb = decoded[width * height + chroma];
            const int cr = decoded[width * height * 5U / 4U + chroma];
            int red = luma, green = cb, blue = cr;
            if (rgb) {
                // ITU-R BT.601 studio-range YCbCr to full-range RGB.
                const int yscale = 298 * (luma - 16);
                red = (yscale + 409 * (cr - 128) + 128) >> 8;
                green = (yscale - 100 * (cb - 128) - 208 * (cr - 128) + 128) >> 8;
                blue = (yscale + 516 * (cb - 128) + 128) >> 8;
            }
            const u32 r = static_cast<u32>(std::clamp(red, 0, 255));
            const u32 g = static_cast<u32>(std::clamp(green, 0, 255));
            const u32 b = static_cast<u32>(std::clamp(blue, 0, 255));
            if (bytes == 2)
                WriteBe16(p, static_cast<u16>(rgb ? ((alpha & 128U) << 8U) | ((r >> 3U) << 10U) |
                                                        ((g >> 3U) << 5U) | (b >> 3U)
                                                  : (r << 8U) | g));
            else
                WriteBe32(p, (alpha << 24U) | (r << 16U) | (g << 8U) | b);
        }
    return true;
}
} // namespace m2
