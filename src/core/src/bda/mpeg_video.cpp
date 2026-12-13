#include "m2/bda/mpeg.h"
#include "m2/bus/address_bus.h"

#include <algorithm>
#include <cstdlib>
#include <span>

namespace m2 {
namespace {
// Bounded, MSB-first MPEG elementary-stream reader. Failed reads never advance
// outside the supplied slice, including malformed escape and extra-info data.
class Bits {
  public:
    explicit Bits(std::span<const u8> bytes) : bytes_(bytes) {}
    u32 Peek(u32 count) const {
        // The longest lookahead is 23 bits, so even an unaligned field
        // fits in one big-endian word. Zero-pad only at the slice boundary.
        if (count == 0)
            return 0;
        const auto offset = position_ / 8U;
        const auto remaining = bytes_.size() - offset;
        u32 window = 0;
        if (remaining >= 4) {
            window = ReadBe32(bytes_.data() + offset);
        } else {
            for (std::size_t i = 0; i < remaining; ++i)
                window |= static_cast<u32>(bytes_[offset + i]) << (24U - 8U * i);
        }
        return (window << (position_ % 8U)) >> (32U - count);
    }
    u32 Read(u32 count) {
        const u32 value = Peek(count);
        if (position_ + count > bytes_.size() * 8U)
            valid_ = false;
        else
            position_ += count;
        return value;
    }
    bool Valid() const { return valid_; }
    std::size_t Remaining() const { return bytes_.size() * 8U - position_; }

  private:
    std::span<const u8> bytes_;
    std::size_t position_ = 0;
    bool valid_ = true;
};
constexpr std::array<u8, 64> kScan{0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
                                   12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
                                   35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
                                   58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
// ISO/IEC 11172-2 DCT coefficient VLC (table B.14), excluding sign bits.
struct CoefficientCode {
    u16 code;
    u8 bits, run, level;
};
constexpr std::array<CoefficientCode, 111> kCoefficients{{
    {0x3, 2, 0, 1},    {0x4, 4, 0, 2},    {0x5, 5, 0, 3},    {0x6, 7, 0, 4},    {0x26, 8, 0, 5},
    {0x21, 8, 0, 6},   {0xa, 10, 0, 7},   {0x1d, 12, 0, 8},  {0x18, 12, 0, 9},  {0x13, 12, 0, 10},
    {0x10, 12, 0, 11}, {0x1a, 13, 0, 12}, {0x19, 13, 0, 13}, {0x18, 13, 0, 14}, {0x17, 13, 0, 15},
    {0x1f, 14, 0, 16}, {0x1e, 14, 0, 17}, {0x1d, 14, 0, 18}, {0x1c, 14, 0, 19}, {0x1b, 14, 0, 20},
    {0x1a, 14, 0, 21}, {0x19, 14, 0, 22}, {0x18, 14, 0, 23}, {0x17, 14, 0, 24}, {0x16, 14, 0, 25},
    {0x15, 14, 0, 26}, {0x14, 14, 0, 27}, {0x13, 14, 0, 28}, {0x12, 14, 0, 29}, {0x11, 14, 0, 30},
    {0x10, 14, 0, 31}, {0x18, 15, 0, 32}, {0x17, 15, 0, 33}, {0x16, 15, 0, 34}, {0x15, 15, 0, 35},
    {0x14, 15, 0, 36}, {0x13, 15, 0, 37}, {0x12, 15, 0, 38}, {0x11, 15, 0, 39}, {0x10, 15, 0, 40},
    {0x3, 3, 1, 1},    {0x6, 6, 1, 2},    {0x25, 8, 1, 3},   {0xc, 10, 1, 4},   {0x1b, 12, 1, 5},
    {0x16, 13, 1, 6},  {0x15, 13, 1, 7},  {0x1f, 15, 1, 8},  {0x1e, 15, 1, 9},  {0x1d, 15, 1, 10},
    {0x1c, 15, 1, 11}, {0x1b, 15, 1, 12}, {0x1a, 15, 1, 13}, {0x19, 15, 1, 14}, {0x13, 16, 1, 15},
    {0x12, 16, 1, 16}, {0x11, 16, 1, 17}, {0x10, 16, 1, 18}, {0x5, 4, 2, 1},    {0x4, 7, 2, 2},
    {0xb, 10, 2, 3},   {0x14, 12, 2, 4},  {0x14, 13, 2, 5},  {0x7, 5, 3, 1},    {0x24, 8, 3, 2},
    {0x1c, 12, 3, 3},  {0x13, 13, 3, 4},  {0x6, 5, 4, 1},    {0xf, 10, 4, 2},   {0x12, 12, 4, 3},
    {0x7, 6, 5, 1},    {0x9, 10, 5, 2},   {0x12, 13, 5, 3},  {0x5, 6, 6, 1},    {0x1e, 12, 6, 2},
    {0x14, 16, 6, 3},  {0x4, 6, 7, 1},    {0x15, 12, 7, 2},  {0x7, 7, 8, 1},    {0x11, 12, 8, 2},
    {0x5, 7, 9, 1},    {0x11, 13, 9, 2},  {0x27, 8, 10, 1},  {0x10, 13, 10, 2}, {0x23, 8, 11, 1},
    {0x1a, 16, 11, 2}, {0x22, 8, 12, 1},  {0x19, 16, 12, 2}, {0x20, 8, 13, 1},  {0x18, 16, 13, 2},
    {0xe, 10, 14, 1},  {0x17, 16, 14, 2}, {0xd, 10, 15, 1},  {0x16, 16, 15, 2}, {0x8, 10, 16, 1},
    {0x15, 16, 16, 2}, {0x1f, 12, 17, 1}, {0x1a, 12, 18, 1}, {0x19, 12, 19, 1}, {0x17, 12, 20, 1},
    {0x16, 12, 21, 1}, {0x1f, 13, 22, 1}, {0x1e, 13, 23, 1}, {0x1d, 13, 24, 1}, {0x1c, 13, 25, 1},
    {0x1b, 13, 26, 1}, {0x1f, 16, 27, 1}, {0x1e, 16, 28, 1}, {0x1d, 16, 29, 1}, {0x1c, 16, 30, 1},
    {0x1b, 16, 31, 1},

}};
constexpr std::array<std::array<int, 8>, 8> kInverseCosine{{
    {5793, 8035, 7568, 6811, 5793, 4551, 3135, 1598},
    {5793, 6811, 3135, -1598, -5793, -8035, -7568, -4551},
    {5793, 4551, -3135, -8035, -5793, 1598, 7568, 6811},
    {5793, 1598, -7568, -4551, 5793, 6811, -3135, -8035},
    {5793, -1598, -7568, 4551, 5793, -6811, -3135, 8035},
    {5793, -4551, -3135, 8035, -5793, -1598, 7568, -6811},
    {5793, -6811, 3135, 1598, -5793, 8035, -7568, 4551},
    {5793, -8035, 7568, -6811, 5793, -4551, 3135, -1598},
}};
// Table B.1: macroblock address increments 1..33.
constexpr std::array<u16, 33> kAddressCode{1,  3,  2,  3,  2,  3,  2,  7,  6,  11, 10, 9,
                                           8,  7,  6,  23, 22, 21, 20, 19, 18, 35, 34, 33,
                                           32, 31, 30, 29, 28, 27, 26, 25, 24};
constexpr std::array<u8, 33> kAddressBits{1,  3,  3,  4,  4,  5,  5,  7,  7,  8,  8,  8,
                                          8,  8,  8,  10, 10, 10, 10, 10, 10, 11, 11, 11,
                                          11, 11, 11, 11, 11, 11, 11, 11, 11};
int AddressIncrement(Bits& bits) {
    constexpr u32 kAddressVlcBits = 11, kAddressEscape = 8, kMacroblockStuffing = 15;
    int increment = 0;
    while (bits.Valid()) {
        const u32 prefix = bits.Peek(kAddressVlcBits);
        if (prefix == kMacroblockStuffing) {
            bits.Read(kAddressVlcBits);
            continue;
        }
        if (prefix == kAddressEscape) {
            bits.Read(kAddressVlcBits);
            increment += 33;
            continue;
        }
        // A slice can end with macroblock stuffing followed by zero padding.
        // An outstanding address escape still requires a coded macroblock.
        if (prefix == 0 && bits.Peek(23) == 0)
            return increment == 0 ? 0 : -1;
        for (std::size_t i = 0; i < kAddressCode.size(); ++i) {
            const u32 length = kAddressBits[i];
            if ((prefix >> (kAddressVlcBits - length)) != kAddressCode[i])
                continue;
            bits.Read(length);
            return bits.Valid() ? increment + static_cast<int>(i) + 1 : -1;
        }
        return -1;
    }
    return -1;
}
struct Vlc {
    u16 code;
    u8 bits;
    int value;
};
constexpr std::array<Vlc, 7> kPType{{
    {1, 6, 17},
    {1, 5, 18},
    {2, 5, 26},
    {3, 5, 1},
    {1, 3, 8},
    {1, 2, 2},
    {1, 1, 10},
}};
constexpr std::array<Vlc, 11> kBType{{
    {1, 6, 17},
    {2, 6, 22},
    {3, 6, 26},
    {2, 5, 30},
    {3, 5, 1},
    {2, 4, 8},
    {3, 4, 10},
    {2, 3, 4},
    {3, 3, 6},
    {2, 2, 12},
    {3, 2, 14},
}};
constexpr std::array<Vlc, 63> kPattern{{
    {2, 9, 39},  {3, 9, 27},  {4, 9, 59},  {5, 9, 55},  {6, 9, 47},  {7, 9, 31},  {4, 8, 58},
    {5, 8, 54},  {6, 8, 46},  {7, 8, 30},  {8, 8, 57},  {9, 8, 53},  {10, 8, 45}, {11, 8, 29},
    {12, 8, 38}, {13, 8, 26}, {14, 8, 37}, {15, 8, 25}, {16, 8, 43}, {17, 8, 23}, {18, 8, 51},
    {19, 8, 15}, {20, 8, 42}, {21, 8, 22}, {22, 8, 50}, {23, 8, 14}, {24, 8, 41}, {25, 8, 21},
    {26, 8, 49}, {27, 8, 13}, {28, 8, 35}, {29, 8, 19}, {30, 8, 11}, {31, 8, 7},  {16, 7, 34},
    {17, 7, 18}, {18, 7, 10}, {19, 7, 6},  {20, 7, 33}, {21, 7, 17}, {22, 7, 9},  {23, 7, 5},
    {12, 6, 63}, {13, 6, 3},  {14, 6, 36}, {15, 6, 24}, {8, 5, 62},  {9, 5, 2},   {10, 5, 61},
    {11, 5, 1},  {12, 5, 56}, {13, 5, 52}, {14, 5, 44}, {15, 5, 28}, {16, 5, 40}, {17, 5, 20},
    {18, 5, 48}, {19, 5, 12}, {10, 4, 32}, {11, 4, 16}, {12, 4, 8},  {13, 4, 4},  {7, 3, 60},
}};
constexpr std::array<Vlc, 33> kMotion{{
    {24, 11, 16}, {25, 11, -16}, {26, 11, 15}, {27, 11, -15}, {28, 11, 14}, {29, 11, -14},
    {30, 11, 13}, {31, 11, -13}, {32, 11, 12}, {33, 11, -12}, {34, 11, 11}, {35, 11, -11},
    {18, 10, 10}, {19, 10, -10}, {20, 10, 9},  {21, 10, -9},  {22, 10, 8},  {23, 10, -8},
    {6, 8, 7},    {7, 8, -7},    {8, 8, 6},    {9, 8, -6},    {10, 8, 5},   {11, 8, -5},
    {6, 7, 4},    {7, 7, -4},    {2, 5, 3},    {3, 5, -3},    {2, 4, 2},    {3, 4, -2},
    {2, 3, 1},    {3, 3, -1},    {1, 1, 0},
}};
template <std::size_t N> int ReadVlc(Bits& bits, const std::array<Vlc, N>& table) {
    const u32 prefix = bits.Peek(16);
    for (const auto& entry : table) {
        if (bits.Remaining() >= entry.bits && (prefix >> (16U - entry.bits)) == entry.code) {
            bits.Read(entry.bits);
            return entry.value;
        }
    }
    return -999;
}
bool Motion(Bits& bits, int& predictor, u32 rsize) {
    const int code = ReadVlc(bits, kMotion);
    if (code == -999)
        return false;
    const int scale = 1 << rsize;
    if (code != 0) {
        const int delta = (std::abs(code) - 1) * scale + static_cast<int>(bits.Read(rsize)) + 1;
        predictor += code < 0 ? -delta : delta;
        if (predictor < -16 * scale)
            predictor += 32 * scale;
        if (predictor >= 16 * scale)
            predictor -= 32 * scale;
    }
    return bits.Valid();
}
int DcSize(Bits& bits, bool chroma) {
    constexpr std::array<u16, 12> luma_code{4, 0, 1, 5, 6, 14, 30, 62, 126, 254, 510, 511};
    constexpr std::array<u8, 12> luma_bits{3, 2, 2, 3, 3, 4, 5, 6, 7, 8, 9, 9};
    constexpr std::array<u16, 12> chroma_code{0, 1, 2, 6, 14, 30, 62, 126, 254, 510, 1022, 1023};
    constexpr std::array<u8, 12> chroma_bits{2, 2, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10};
    u32 code = 0;
    for (u32 count = 1; count <= 10 && bits.Valid(); ++count) {
        code = (code << 1U) | bits.Read(1);
        for (std::size_t size = 0; size < luma_code.size(); ++size)
            if ((chroma ? chroma_bits[size] : luma_bits[size]) == count &&
                (chroma ? chroma_code[size] : luma_code[size]) == code)
                return static_cast<int>(size);
    }
    return -1;
}
bool Block(Bits& bits, int& dc, bool chroma, u32 quantizer, const std::array<u32, 64>& matrix,
           std::array<int, 64>& pixels, bool intra) {
    std::array<int, 64> coefficients{};
    if (intra) {
        const int size = DcSize(bits, chroma);
        if (size < 0)
            return false;
        if (size != 0) {
            const auto count = static_cast<u32>(size);
            const int value = static_cast<int>(bits.Read(count));
            dc += value < (1 << (size - 1)) ? value - ((1 << size) - 1) : value;
        }
        if (!bits.Valid() || dc < -256 || dc > 255)
            return false;
        coefficients[0] = dc * 8;
    }
    int scan = intra ? 0 : -1;
    bool ended = false;
    for (u32 coefficient = 0; coefficient <= 64 && bits.Valid(); ++coefficient) {
        if (scan >= 0 && bits.Peek(2) == 2U) {
            bits.Read(2);
            ended = true;
            break;
        }
        u32 run = 0;
        int level = 0;
        if (scan == -1 && bits.Peek(1) == 1U) {
            bits.Read(1);
            level = bits.Read(1) ? -1 : 1;
        } else if (bits.Peek(6) == 1U) {
            bits.Read(6);
            run = bits.Read(6);
            const u32 raw = bits.Read(8);
            if (raw == 0)
                level = static_cast<int>(bits.Read(8));
            else if (raw == 128)
                level = static_cast<int>(bits.Read(8)) - 256;
            else
                level = raw >= 128 ? static_cast<int>(raw) - 256 : static_cast<int>(raw);
            if (level == 0)
                return false;
        } else {
            bool found = false;
            const u32 prefix = bits.Peek(16);
            for (const auto& entry : kCoefficients) {
                if ((prefix >> (16U - entry.bits)) != entry.code)
                    continue;
                bits.Read(entry.bits);
                run = entry.run;
                level = bits.Read(1) != 0 ? -static_cast<int>(entry.level) : entry.level;
                found = true;
                break;
            }
            if (!found)
                return false;
        }
        scan += static_cast<int>(run) + 1;
        if (scan >= 64)
            return false;
        const auto index = static_cast<std::size_t>(scan);
        const u32 scaled = static_cast<u32>(std::abs(level)) * 2U + (intra ? 0U : 1U);
        const int magnitude = static_cast<int>(scaled * quantizer * matrix[index] / 16U);
        // MPEG-1 inverse quantization oddifies each nonzero AC coefficient.
        const int odd = magnitude == 0 ? 0 : (magnitude - 1) | 1;
        coefficients[kScan[index]] = std::clamp(level < 0 ? -odd : odd, -2048, 2047);
    }
    if (!ended || !bits.Valid())
        return false;
    // A fixed integer basis avoids libm variation and floating-point contraction
    // in the separable inverse DCT. Intermediate products fit signed 64 bits.
    const auto round_pixel = [](std::int64_t value) {
        return static_cast<int>((value + (std::int64_t{1} << 27U)) >> 28U);
    };
    if (scan == 0) {
        // Only coefficient zero is present. Both passes use the same
        // constant basis column, including for non-intra residual blocks.
        constexpr std::int64_t basis = kInverseCosine[0][0];
        pixels.fill(round_pixel(coefficients[0] * basis * basis));
        return true;
    }
    std::array<std::array<std::int64_t, 8>, 8> rows{};
    for (u32 v = 0; v < 8; ++v)
        for (u32 x = 0; x < 8; ++x)
            for (u32 u = 0; u < 8; ++u)
                rows[v][x] +=
                    static_cast<std::int64_t>(coefficients[v * 8U + u]) * kInverseCosine[x][u];
    for (u32 y = 0; y < 8; ++y)
        for (u32 x = 0; x < 8; ++x) {
            std::int64_t value = 0;
            for (u32 v = 0; v < 8; ++v)
                value += rows[v][x] * kInverseCosine[y][v];
            pixels[y * 8U + x] = round_pixel(value);
        }
    return true;
}
} // namespace
bool MpegUnit::DecodePicture(u32 width, u32 height, std::vector<u8>& planes) const {
    planes.assign(static_cast<std::size_t>(width) * height * 3U / 2U, u8{128});
    u32 config = registers_[0x24U / 4U];
    // DMA normally begins at a slice because Portfolio parses the headers in
    // software. Also accept elementary streams carrying a picture header.
    for (std::size_t i = 0; i + 4 < picture_bytes_.size(); ++i) {
        if (picture_bytes_[i] || picture_bytes_[i + 1] || picture_bytes_[i + 2] != 1 ||
            picture_bytes_[i + 3])
            continue;
        Bits header(std::span<const u8>(picture_bytes_).subspan(i + 4));
        header.Read(10);
        const u32 picture_type = header.Read(3);
        header.Read(16);
        config = (config & ~7U) | picture_type;
        if (picture_type == 2 || picture_type == 3) {
            const u32 full = header.Read(1), code = header.Read(3);
            if (code == 0)
                return false;
            config = (config & ~0x170000U) | (full << 20U) | ((code - 1U) << 16U);
        }
        if (picture_type == 3) {
            const u32 full = header.Read(1), code = header.Read(3);
            if (code == 0)
                return false;
            config = (config & ~0x17000000U) | (full << 28U) | ((code - 1U) << 24U);
        }
        if (!header.Valid())
            return false;
        break;
    }
    const u32 type = config & 7U;
    if (type < 1 || type > 3)
        return false;
    const u32 length = width * height * 3U / 2U;
    const auto physical = [](u32 addr) { return 0x40000000U | (addr & 0x01fff000U); };
    const u8* forward =
        type > 1 ? bus_.SdramPointer(physical(registers_[0x30U / 4U]), length) : nullptr;
    const u8* backward =
        type == 3 ? bus_.SdramPointer(physical(registers_[0x54U / 4U]), length) : nullptr;
    if (type > 1 && !forward)
        return false;
    if (type == 3 && !backward)
        return false;
    std::array<u32, 64> matrix{}, nonintra{};
    for (u32 i = 0; i < 64; ++i) {
        matrix[i] = registers_[0x200U / 4U + i] & 255U;
        nonintra[i] = registers_[0x300U / 4U + i] & 255U;
    }
    const u32 mb_width = width / 16U, mb_height = height / 16U;
    std::vector<bool> written(static_cast<std::size_t>(mb_width) * mb_height);
    std::size_t start = 0;
    while (start + 4 <= picture_bytes_.size()) {
        if (picture_bytes_[start] != 0 || picture_bytes_[start + 1] != 0 ||
            picture_bytes_[start + 2] != 1) {
            ++start;
            continue;
        }
        const u32 code = picture_bytes_[start + 3];
        std::size_t end = start + 4;
        while (end + 3 < picture_bytes_.size() &&
               !(picture_bytes_[end] == 0 && picture_bytes_[end + 1] == 0 &&
                 picture_bytes_[end + 2] == 1))
            ++end;
        if (end + 3 >= picture_bytes_.size())
            end = picture_bytes_.size();
        if (code >= 1 && code <= mb_height) {
            Bits bits(std::span<const u8>(picture_bytes_).subspan(start + 4, end - start - 4));
            u32 quantizer = bits.Read(5);
            while (bits.Valid() && bits.Read(1) != 0)
                bits.Read(8);
            int address = static_cast<int>((code - 1U) * mb_width) - 1;
            std::array<int, 3> dc{128, 128, 128};
            std::array<int, 2> mvf{}, mvb{};
            int previous_type = 0;
            bool first_macroblock = true;
            const auto predict = [&](int addr, int flags) {
                if ((flags & 12) == 0)
                    return false;
                for (u32 plane = 0; plane < 3; ++plane) {
                    const int divisor = plane == 0 ? 1 : 2;
                    const int stride = static_cast<int>(width) / divisor;
                    const int rows = static_cast<int>(height) / divisor;
                    const int side = 16 / divisor;
                    const int x0 = (addr % static_cast<int>(mb_width)) * side;
                    const int y0 = (addr / static_cast<int>(mb_width)) * side;
                    const u32 base =
                        plane == 0 ? 0 : width * height + (plane - 1U) * width * height / 4U;
                    const auto sample = [&](const u8* ref, const std::array<int, 2>& mv, bool full,
                                            int x, int y) {
                        const int dx = (mv[0] * (full ? 2 : 1)) / divisor;
                        const int dy = (mv[1] * (full ? 2 : 1)) / divisor;
                        const int ix = dx >> 1, iy = dy >> 1;
                        const int fx = dx & 1, fy = dy & 1;
                        const auto at = [&](int sx, int sy) {
                            return ref[base +
                                       static_cast<u32>(std::clamp(sy, 0, rows - 1) * stride +
                                                        std::clamp(sx, 0, stride - 1))];
                        };
                        const int sx = x + ix, sy = y + iy;
                        if (fx && fy)
                            return (at(sx, sy) + at(sx + 1, sy) + at(sx, sy + 1) +
                                    at(sx + 1, sy + 1) + 2) /
                                   4;
                        if (fx)
                            return (at(sx, sy) + at(sx + 1, sy) + 1) / 2;
                        if (fy)
                            return (at(sx, sy) + at(sx, sy + 1) + 1) / 2;
                        return static_cast<int>(at(sx, sy));
                    };
                    for (int y = y0; y < y0 + side; ++y)
                        for (int x = x0; x < x0 + side; ++x) {
                            int value = 0;
                            if (flags & 8)
                                value = sample(forward, mvf, (config & 0x100000U) != 0, x, y);
                            if (flags & 4) {
                                const int back =
                                    sample(backward, mvb, (config & 0x10000000U) != 0, x, y);
                                value = (flags & 8) ? (value + back + 1) / 2 : back;
                            }
                            planes[base + static_cast<u32>(y * stride + x)] =
                                static_cast<u8>(value);
                        }
                }
                return true;
            };
            while (bits.Valid()) {
                const int increment = AddressIncrement(bits);
                if (increment == 0)
                    break;
                if (increment < 0 || address + increment >= static_cast<int>(mb_width * mb_height))
                    return false;
                if (first_macroblock) {
                    // The first increment is an absolute column offset within
                    // this slice row, not a run of skipped macroblocks. Several
                    // slices can cover different portions of the same row.
                    address += increment - 1;
                }
                if (increment > 1)
                    dc = {128, 128, 128};
                for (int skipped = 1; !first_macroblock && skipped < increment; ++skipped) {
                    ++address;
                    if (type == 1)
                        return false;
                    if (type == 2)
                        mvf = {};
                    if (!predict(address, type == 2 ? 8 : previous_type))
                        return false;
                    written[static_cast<std::size_t>(address)] = true;
                }
                ++address;
                first_macroblock = false;
                int flags = 0;
                if (type == 1) {
                    flags = bits.Read(1) ? 1 : (bits.Read(1) ? 17 : -999);
                } else
                    flags = type == 2 ? ReadVlc(bits, kPType) : ReadVlc(bits, kBType);
                if (flags < 0)
                    return false;
                if (flags & 16)
                    quantizer = bits.Read(5);
                if (quantizer == 0)
                    return false;
                const bool intra = (flags & 1) != 0;
                if (intra) {
                    mvf = {};
                    mvb = {};
                } else {
                    dc = {128, 128, 128};
                    if (flags & 8) {
                        if (!Motion(bits, mvf[0], (config >> 16U) & 7U) ||
                            !Motion(bits, mvf[1], (config >> 16U) & 7U))
                            return false;
                    } else if (type == 2)
                        mvf = {};
                    if (flags & 4) {
                        if (!Motion(bits, mvb[0], (config >> 24U) & 7U) ||
                            !Motion(bits, mvb[1], (config >> 24U) & 7U))
                            return false;
                    }
                    if (!predict(address, type == 2 ? flags | 8 : flags))
                        return false;
                }
                previous_type = flags;
                const int pattern = (flags & 2) ? ReadVlc(bits, kPattern) : (intra ? 63 : 0);
                if (pattern < 0)
                    return false;
                for (u32 block = 0; block < 6; ++block) {
                    if ((pattern & (32 >> block)) == 0)
                        continue;
                    std::array<int, 64> pixels{};
                    if (!Block(bits, dc[block < 4 ? 0U : block - 3U], block >= 4, quantizer,
                               intra ? matrix : nonintra, pixels, intra))
                        return false;
                    const u32 mx = static_cast<u32>(address) % mb_width,
                              my = static_cast<u32>(address) / mb_width;
                    const u32 stride = block < 4 ? width : width / 2U;
                    const u32 x = block < 4 ? mx * 16U + (block & 1U) * 8U : mx * 8U;
                    const u32 y = block < 4 ? my * 16U + (block >> 1U) * 8U : my * 8U;
                    const u32 base =
                        block < 4 ? 0U : width * height + (block - 4U) * width * height / 4U;
                    for (u32 row = 0; row < 8; ++row)
                        for (u32 col = 0; col < 8; ++col) {
                            auto& pixel = planes[base + (y + row) * stride + x + col];
                            pixel = static_cast<u8>(
                                std::clamp(pixels[row * 8U + col] + (intra ? 0 : pixel), 0, 255));
                        }
                }
                written[static_cast<std::size_t>(address)] = true;
            }
        }
        start = end;
    }
    return std::all_of(written.begin(), written.end(), [](bool value) { return value; });
}
} // namespace m2
