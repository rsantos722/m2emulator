#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace m2 {

/// Attribution buckets for the frame profiler.
///
/// Every zone except FrameTotal is attributed by a host-side sampling thread
/// reading Phase(). That keeps the cost independent of host clock resolution:
/// individual PPC602 steps are 20-40 ns and cannot be timed directly on
/// platforms whose clock ticks every ~40 ns.
enum class ProfileZone : std::size_t {
    FrameTotal,
    CpuCore,
    MasterCpu,
    SlaveCpu,
    Interrupts,
    GraphicsEngine,
    AudioDsp,
    CpuIdle,
    Bridgit,
    Cde,
    Board,
    BatteryClock,
    VideoUnit,
    ControllerPort,
    Mpeg,
    Scheduler,
    RenderFrame,
    Count,
};

inline constexpr std::size_t kProfileZoneCount = static_cast<std::size_t>(ProfileZone::Count);

[[nodiscard]] const char* ProfileZoneName(ProfileZone zone) noexcept;

/// True for the core execution zones only present in detail mode.
[[nodiscard]] bool ProfileZoneIsPerCycle(ProfileZone zone) noexcept;

struct MachineProfilerConfig {
    /// Split the CPU core into CPU cores, interrupt lines, graphics engine and
    /// audio DSP without changing batching or event horizons. Phase stores add
    /// host overhead, so use unprofiled runs for throughput comparisons.
    bool detail = false;
};

/// Optional, sampled frame profiler.
///
/// Instrumentation is passive: it only stamps a phase tag and reads the host
/// clock once per frame, never emulated state, so video/audio/state hashes stay
/// identical with profiling enabled or disabled.
class MachineProfiler {
public:
    using Clock = std::chrono::steady_clock;

    void Enable(MachineProfilerConfig config) noexcept;
    void Disable() noexcept;

    [[nodiscard]] bool Enabled() const noexcept { return enabled_; }
    [[nodiscard]] bool Detail() const noexcept { return detail_; }

    /// Frame wall time is measured with the host clock; at roughly 50 ms per
    /// frame the coarse clock is far more than sufficient.
    void BeginFrame() noexcept;
    void EndFrame() noexcept;

    [[nodiscard]] double FrameTotalNanoseconds() const noexcept {
        return static_cast<double>(frame_nanoseconds_);
    }
    [[nodiscard]] std::uint64_t Frames() const noexcept { return frames_; }

    /// Detail-mode scheduling diagnostics, excluding cycles handled by the
    /// idle fast-forward or single-cycle paths.
    void RecordCpuBatch(std::uint64_t cycles) noexcept {
        ++cpu_batches_;
        batched_cycles_ += cycles;
    }
    [[nodiscard]] std::uint64_t CpuBatches() const noexcept { return cpu_batches_; }
    [[nodiscard]] std::uint64_t BatchedCycles() const noexcept { return batched_cycles_; }

    /// Current phase tag. `ProfileZone::Count` means the emulator is outside
    /// any attributed section (frame setup, host audio drain, and so on).
    void SetPhase(ProfileZone zone) noexcept {
        if (!enabled_) return;
        phase_.store(PhaseValue(zone), std::memory_order_relaxed);
    }
    [[nodiscard]] ProfileZone Phase() const noexcept {
        const auto value = phase_.load(std::memory_order_relaxed);
        return value == 0
                   ? ProfileZone::Count
                   : static_cast<ProfileZone>(static_cast<std::size_t>(value - 1));
    }

private:
    static constexpr std::uint32_t PhaseValue(ProfileZone zone) noexcept {
        return zone == ProfileZone::Count
                   ? 0
                   : static_cast<std::uint32_t>(static_cast<std::size_t>(zone)) + 1U;
    }

    bool enabled_ = false;
    bool detail_ = false;
    std::uint64_t frames_ = 0;
    std::uint64_t frame_nanoseconds_ = 0;
    std::uint64_t cpu_batches_ = 0;
    std::uint64_t batched_cycles_ = 0;
    Clock::time_point frame_start_{};
    std::atomic<std::uint32_t> phase_{0};
};

}  // namespace m2
