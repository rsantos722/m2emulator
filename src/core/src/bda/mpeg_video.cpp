#include "m2/bda/mpeg.h"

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
        u32 result = 0;
        for (u32 n = 0; n < count; ++n) {
            const auto bit = position_ + n;
            result <<= 1U;
            if (bit / 8U < bytes_.size())
                result |= (bytes_[bit / 8U] >> (7U - bit % 8U)) & 1U;
        }
        return result;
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
// Table B.1: macroblock address increments 1..33, escape, stuffing.
constexpr std::array<u16, 35> kAddressCode{1,  3,  2,  3,  2,  3,  2,  7,  6,  11, 10, 9,
                                           8,  7,  6,  23, 22, 21, 20, 19, 18, 35, 34, 33,
                                           32, 31, 30, 29, 28, 27, 26, 25, 24, 8,  15};
constexpr std::array<u8, 35> kAddressBits{1,  3,  3,  4,  4,  5,  5,  7,  7,  8,  8,  8,
                                          8,  8,  8,  10, 10, 10, 10, 10, 10, 11, 11, 11,
                                          11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11};
int AddressIncrement(Bits& bits) {
    int increment = 0;
    // Limit stuffing/escape chains as well as their resulting address.
    for (unsigned tries = 0; tries < 128; ++tries) {
        u32 code = 0;
        bool found = false;
        for (u32 count = 1; count <= 11 && bits.Valid(); ++count) {
            code = (code << 1U) | bits.Read(1);
            for (std::size_t i = 0; i < kAddressCode.size(); ++i) {
                if (kAddressBits[i] != count || kAddressCode[i] != code)
                    continue;
                if (i < 33)
                    return increment + static_cast<int>(i) + 1;
                if (i == 33)
                    increment += 33;
                found = true;
                break;
            }
            if (found)
                break;
        }
        if (!found)
            return -1;
    }
    return -1;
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
           std::array<u8, 64>& pixels) {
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
    std::array<int, 64> coefficients{};
    coefficients[0] = dc * 8;
    u32 scan = 0;
    bool ended = false;
    for (u32 coefficient = 0; coefficient < 64 && bits.Valid(); ++coefficient) {
        if (bits.Peek(2) == 2U) {
            bits.Read(2);
            ended = true;
            break;
        }
        u32 run = 0;
        int level = 0;
        if (bits.Peek(6) == 1U) {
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
            for (const auto& entry : kCoefficients) {
                if (bits.Peek(entry.bits) != entry.code)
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
        scan += run + 1U;
        if (scan >= 64)
            return false;
        const int magnitude =
            static_cast<int>((static_cast<u32>(std::abs(level)) * quantizer * matrix[scan]) / 8U);
        // MPEG-1 inverse quantization oddifies each nonzero AC coefficient.
        const int odd = magnitude == 0 ? 0 : (magnitude - 1) | 1;
        coefficients[kScan[scan]] = std::clamp(level < 0 ? -odd : odd, -2048, 2047);
    }
    if (!ended || !bits.Valid())
        return false;
    // A fixed integer basis avoids libm variation and floating-point contraction
    // in the separable inverse DCT. Intermediate products fit signed 64 bits.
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
            value = (value + (std::int64_t{1} << 27U)) >> 28U;
            pixels[y * 8U + x] = static_cast<u8>(std::clamp<std::int64_t>(value, 0, 255));
        }
    return true;
}
} // namespace
bool MpegUnit::DecodeIntraPicture(u32 width, u32 height, std::vector<u8>& planes) const {
    planes.assign(static_cast<std::size_t>(width) * height * 3U / 2U, u8{128});
    std::array<u32, 64> matrix{};
    for (u32 i = 0; i < 64; ++i)
        matrix[i] = registers_[0x200U / 4U + i] & 255U;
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
            while (bits.Valid() && bits.Remaining() > 1 && bits.Peek(23) != 0) {
                const int increment = AddressIncrement(bits);
                if (increment <= 0)
                    return false;
                address += increment;
                if (address < 0 || static_cast<u32>(address) >= mb_width * mb_height)
                    return false;
                if (bits.Read(1) == 0) {
                    if (bits.Read(1) != 1)
                        return false;
                    quantizer = bits.Read(5);
                }
                if (quantizer == 0)
                    return false;
                for (u32 block = 0; block < 6; ++block) {
                    std::array<u8, 64> pixels{};
                    if (!Block(bits, dc[block < 4 ? 0U : block - 3U], block >= 4, quantizer, matrix,
                               pixels))
                        return false;
                    const u32 mx = static_cast<u32>(address) % mb_width,
                              my = static_cast<u32>(address) / mb_width;
                    const u32 stride = block < 4 ? width : width / 2U;
                    const u32 x = block < 4 ? mx * 16U + (block & 1U) * 8U : mx * 8U;
                    const u32 y = block < 4 ? my * 16U + (block >> 1U) * 8U : my * 8U;
                    const u32 base =
                        block < 4 ? 0U : width * height + (block - 4U) * width * height / 4U;
                    for (u32 row = 0; row < 8; ++row)
                        std::copy_n(pixels.data() + row * 8U, 8,
                                    planes.data() + base + (y + row) * stride + x);
                }
                written[static_cast<std::size_t>(address)] = true;
            }
        }
        start = end;
    }
    return std::all_of(written.begin(), written.end(), [](bool value) { return value; });
}
} // namespace m2
