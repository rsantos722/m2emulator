#pragma once

#include "m2/common/types.h"

#include <array>
#include <vector>

namespace m2 {

// Dynamic instruction counts, not host timings. A run is a sequence of register
// operations on one CPU, cut at branches, memory/system operations, exceptions
// and scheduler boundaries. It is a candidate for compilation, not proof
// that fetch, tracing, timers or the other CPU can be ignored.
struct RegisterRuns {
    u64 instructions = 0;
    u64 longest = 0;
    std::array<u64, 6> counts{}; // lengths 1, 2-3, 4-7, 8-15, 16-31, 32+
    void Add(u64 length) noexcept;
};

struct CpuCounts {
    u64 dispatched = 0;
    u64 block_entries = 0;
    u64 block_instructions = 0;
    u64 branches = 0;
    u64 integer = 0;
    u64 floating = 0;
    u64 memory = 0;
    u64 other = 0;
    u64 decoded_fetch_hits = 0;
    u64 loads = 0;
    u64 stores = 0;
    u64 fast_data_hits = 0;
    u64 sdram_accesses = 0;
    u64 peer_after_store = 0;
    u64 store_after_peer_read = 0;
    RegisterRuns runs;
};

class ExecutionProfile {
public:
    explicit ExecutionProfile(u32 sdram_bytes);
    void EndWindow() noexcept;
    void RecordBlock(CpuId id, u64 instructions) noexcept {
        auto& counts = cpus_[static_cast<unsigned>(id)];
        ++counts.block_entries;
        counts.block_instructions += instructions;
    }
    void BeginStep(CpuId id) noexcept {
        if (id == CpuId::Master) master_dispatched_ = false;
    }
    void Dispatch(CpuId id, u32 op, bool decoded_hit) noexcept;
    void Access(CpuId id, u32 pa, bool store, bool fast_hit) noexcept;
    [[nodiscard]] const CpuCounts& Counts(CpuId id) const noexcept {
        return cpus_[static_cast<unsigned>(id)];
    }
    [[nodiscard]] u64 PairedDispatches() const noexcept { return paired_; }

private:
    std::array<CpuCounts, 2> cpus_{};
    std::array<u64, 2> pending_{};
    std::vector<u8> last_access_;
    bool master_dispatched_ = false;
    u64 paired_ = 0;
};

} // namespace m2
