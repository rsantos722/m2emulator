#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace m2 {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;

using f32 = float;
using f64 = double;

using PhysAddr = u32;
using VirtAddr = u32;
using CycleCount = u64;

enum class CpuId : u8 {
    Master = 0,
    Slave = 1,
};

constexpr u16 ByteSwap16(u16 value) noexcept {
    return static_cast<u16>((value >> 8U) | (value << 8U));
}

constexpr u32 ByteSwap32(u32 value) noexcept {
    return ((value & 0x000000FFU) << 24U) | ((value & 0x0000FF00U) << 8U) |
           ((value & 0x00FF0000U) >> 8U) | ((value & 0xFF000000U) >> 24U);
}

constexpr u64 ByteSwap64(u64 value) noexcept {
    return ((value & 0x00000000000000FFULL) << 56U) |
           ((value & 0x000000000000FF00ULL) << 40U) |
           ((value & 0x0000000000FF0000ULL) << 24U) |
           ((value & 0x00000000FF000000ULL) << 8U) |
           ((value & 0x000000FF00000000ULL) >> 8U) |
           ((value & 0x0000FF0000000000ULL) >> 24U) |
           ((value & 0x00FF000000000000ULL) >> 40U) |
           ((value & 0xFF00000000000000ULL) >> 56U);
}

inline u16 ReadBe16(const u8* ptr) noexcept {
    u16 raw = 0;
    std::memcpy(&raw, ptr, sizeof(raw));
    if constexpr (std::endian::native == std::endian::little) {
        return ByteSwap16(raw);
    }
    return raw;
}

inline u32 ReadBe32(const u8* ptr) noexcept {
    u32 raw = 0;
    std::memcpy(&raw, ptr, sizeof(raw));
    if constexpr (std::endian::native == std::endian::little) {
        return ByteSwap32(raw);
    }
    return raw;
}

inline u64 ReadBe64(const u8* ptr) noexcept {
    u64 raw = 0;
    std::memcpy(&raw, ptr, sizeof(raw));
    if constexpr (std::endian::native == std::endian::little) {
        return ByteSwap64(raw);
    }
    return raw;
}

inline void WriteBe16(u8* ptr, u16 value) noexcept {
    if constexpr (std::endian::native == std::endian::little) {
        value = ByteSwap16(value);
    }
    std::memcpy(ptr, &value, sizeof(value));
}

inline void WriteBe32(u8* ptr, u32 value) noexcept {
    if constexpr (std::endian::native == std::endian::little) {
        value = ByteSwap32(value);
    }
    std::memcpy(ptr, &value, sizeof(value));
}

inline void WriteBe64(u8* ptr, u64 value) noexcept {
    if constexpr (std::endian::native == std::endian::little) {
        value = ByteSwap64(value);
    }
    std::memcpy(ptr, &value, sizeof(value));
}

}  // namespace m2
