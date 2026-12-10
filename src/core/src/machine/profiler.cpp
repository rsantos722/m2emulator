#include "m2/machine/profiler.h"

namespace m2 {
namespace {

constexpr const char* kZoneNames[] = {
    "frame_total",
    "cpu_core",
    "master_cpu",
    "slave_cpu",
    "interrupts",
    "graphics_engine",
    "audio_dsp",
    "cpu_idle",
    "bridgit",
    "cde",
    "board",
    "battery_clock",
    "video_unit",
    "controller_port",
    "mpeg",
    "scheduler",
    "render_frame",
};

static_assert(sizeof(kZoneNames) / sizeof(kZoneNames[0]) == kProfileZoneCount);

}  // namespace

const char* ProfileZoneName(ProfileZone zone) noexcept {
    const auto index = static_cast<std::size_t>(zone);
    return index < kProfileZoneCount ? kZoneNames[index] : "unknown";
}

bool ProfileZoneIsPerCycle(ProfileZone zone) noexcept {
    return zone == ProfileZone::MasterCpu || zone == ProfileZone::SlaveCpu ||
           zone == ProfileZone::Interrupts || zone == ProfileZone::GraphicsEngine ||
           zone == ProfileZone::AudioDsp || zone == ProfileZone::CpuIdle;
}

void MachineProfiler::Enable(MachineProfilerConfig config) noexcept {
    detail_ = config.detail;
    enabled_ = true;
    frames_ = 0;
    frame_nanoseconds_ = 0;
    cpu_batches_ = 0;
    batched_cycles_ = 0;
    phase_.store(0, std::memory_order_relaxed);
}

void MachineProfiler::Disable() noexcept {
    enabled_ = false;
    detail_ = false;
    phase_.store(0, std::memory_order_relaxed);
}

void MachineProfiler::BeginFrame() noexcept {
    if (enabled_) frame_start_ = Clock::now();
}

void MachineProfiler::EndFrame() noexcept {
    if (!enabled_) return;
    const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
        Clock::now() - frame_start_);
    frame_nanoseconds_ += static_cast<std::uint64_t>(elapsed.count());
    ++frames_;
}

}  // namespace m2
