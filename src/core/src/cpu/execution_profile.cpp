#include "m2/cpu/execution_profile.h"

#include "m2/bus/memory_map.h"

#include <algorithm>
#include <bit>

namespace m2 {
namespace {
// Only classify known integer encodings. Extended operations also contain
// synchronization, cache control, SPR accesses and indexed loads/stores.
bool IsInteger(u32 p, u32 xo) noexcept {
    if (p != 31)
        return p == 7 || p == 8 || (p >= 10 && p <= 15) || p == 20 ||
               p == 21 || (p >= 23 && p <= 29);
    switch (xo & 511U) {
    case 8: case 10: case 40: case 104: case 136: case 138: case 200:
    case 202: case 232: case 234: case 235: case 266: case 459: case 491:
        return true;
    }
    switch (xo) {
    case 0: case 11: case 24: case 26: case 28: case 32: case 60: case 75:
    case 124: case 284: case 316: case 412: case 444: case 476: case 536:
    case 792: case 824: case 922: case 954:
        return true;
    default:
        return false;
    }
}
bool IsMemory(u32 p, u32 xo) noexcept {
    if (p != 31) return p >= 32 && p <= 55;
    switch (xo) {
    case 20: case 23: case 55: case 87: case 119: case 150: case 151: case 183:
    case 215: case 247: case 279: case 311: case 343: case 375: case 407: case 439:
    case 533: case 534: case 535: case 567: case 597: case 599: case 631: case 661:
    case 662: case 663: case 695: case 725: case 727: case 759: case 790: case 918:
    case 983:
        return true;
    default:
        return false;
    }
}
} // namespace

void RegisterRuns::Add(u64 length) noexcept {
    if (!length) return;
    instructions += length;
    longest = std::max(longest, length);
    ++counts[static_cast<std::size_t>(std::min(5, static_cast<int>(std::bit_width(length)) - 1))];
}

ExecutionProfile::ExecutionProfile(u32 sdram_bytes) : last_access_(sdram_bytes / 32U) {}

void ExecutionProfile::EndWindow() noexcept {
    for (unsigned i = 0; i < 2; ++i) {
        cpus_[i].runs.Add(pending_[i]);
        pending_[i] = 0;
    }
}

void ExecutionProfile::Dispatch(CpuId id, u32 op, bool decoded_hit) noexcept {
    const auto i = static_cast<unsigned>(id);
    auto& cpu = cpus_[i];
    ++cpu.dispatched;
    if (id == CpuId::Master) master_dispatched_ = true;
    else if (master_dispatched_) ++paired_;
    if (decoded_hit) ++cpu.decoded_fetch_hits;
    const u32 p = op >> 26U, xo = (op >> 1U) & 1023U;
    if (IsInteger(p, xo)) {
        ++cpu.integer;
        ++pending_[i];
        return;
    }
    if (p == 59 || p == 63) {
        ++cpu.floating;
        ++pending_[i];
        return;
    }
    cpu.runs.Add(pending_[i]);
    pending_[i] = 0;
    if (p == 16 || p == 18 || (p == 19 && (xo == 16 || xo == 528))) ++cpu.branches;
    else if (IsMemory(p, xo)) ++cpu.memory;
    else ++cpu.other;
}

void ExecutionProfile::Access(CpuId id, u32 pa, bool store, bool fast_hit) noexcept {
    auto& cpu = cpus_[static_cast<unsigned>(id)];
    if (store) ++cpu.stores;
    else ++cpu.loads;
    if (fast_hit) ++cpu.fast_data_hits;
    const auto line = (pa - mem::kSdramBase) / 32U;
    if (line >= last_access_.size()) return;
    ++cpu.sdram_accesses;
    // Adjacent CPU data references to a physical 32-byte line. This includes
    // false sharing and cache hits, excludes DMA, and implies no visibility.
    constexpr u8 valid = 4, write = 2;
    auto& last = last_access_[line];
    const auto owner = static_cast<u8>(id);
    if ((last & valid) && (last & 1U) != owner) {
        if (last & write) ++cpu.peer_after_store;
        else if (store) ++cpu.store_after_peer_read;
    }
    last = static_cast<u8>(valid | owner | (store ? write : 0));
}

} // namespace m2
