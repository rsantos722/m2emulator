#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace m2::cli {

/// Incremental 64-bit FNV-1a digest.
///
/// Multi-byte values are folded least-significant byte first so digests are
/// identical on little- and big-endian hosts.
class Fnv1a64 {
public:
    void UpdateByte(std::uint8_t byte) noexcept {
        hash_ ^= static_cast<std::uint64_t>(byte);
        hash_ *= kPrime;
    }

    void UpdateBytes(std::span<const std::uint8_t> bytes) noexcept {
        for (const std::uint8_t byte : bytes) UpdateByte(byte);
    }

    void UpdateU16(std::uint16_t value) noexcept {
        UpdateByte(static_cast<std::uint8_t>(value));
        UpdateByte(static_cast<std::uint8_t>(value >> 8U));
    }

    void UpdateU32(std::uint32_t value) noexcept {
        for (unsigned shift = 0; shift < 32U; shift += 8U)
            UpdateByte(static_cast<std::uint8_t>(value >> shift));
    }

    void UpdateU64(std::uint64_t value) noexcept {
        for (unsigned shift = 0; shift < 64U; shift += 8U)
            UpdateByte(static_cast<std::uint8_t>(value >> shift));
    }

    [[nodiscard]] std::uint64_t Value() const noexcept { return hash_; }

private:
    static constexpr std::uint64_t kOffsetBasis = 14695981039346656037ULL;
    static constexpr std::uint64_t kPrime = 1099511628211ULL;

    std::uint64_t hash_ = kOffsetBasis;
};

}  // namespace m2::cli
