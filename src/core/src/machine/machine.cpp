#include "m2/machine/machine.h"

#include "m2/common/log.h"

namespace m2 {

Machine::Machine(const MachineConfig& config)
    : config_(config),
      spec_(GetProfileSpec(config.profile)),
      bda_(bus_),
      board_(CreateBoardExpansion(config.profile)),
      master_cpu_(CpuId::Master, bus_),
      slave_cpu_(CpuId::Slave, bus_) {
    if (config_.override_ram_bytes != 0) {
        spec_.sdram_bytes = config_.override_ram_bytes;
    }

    bus_.ConfigureRam(spec_.sdram_bytes);
    bus_.SetDualCpu(spec_.dual_cpu);
    bus_.AttachBda(&bda_);
    bus_.AttachCde(&cde_);
    bus_.AttachBoardExpansion(board_.get());

    master_cpu_.SetExecutionMode(config_.cpu_mode);
    slave_cpu_.SetExecutionMode(config_.cpu_mode);

    Reset();
}

void Machine::Reset() {
    scheduler_.Reset();
    bda_.Reset(spec_.sdram_bytes);
    cde_.Reset();
    if (board_) {
        board_->Reset();
    }
    master_cpu_.Reset();
    slave_cpu_.Reset();
    frame_count_ = 0;

    LogMessage(LogLevel::Info, "Machine", "Reset complete");
}

void Machine::LoadBootRom(std::span<const u8> rom_bytes) {
    bus_.SetBootRom(rom_bytes);
    Reset();
}

void Machine::RunFrame() {
    const u32 fps = (spec_.video_standard == VideoStandard::Pal) ? 50U : 60U;
    const CycleCount cycles_per_frame = spec_.cpu_clock_hz / fps;

    // Interleave small time slices between Master and Slave CPUs + scheduler events.
    constexpr CycleCount kSliceCycles = 1024U;
    CycleCount remaining = cycles_per_frame;
    while (remaining > 0) {
        const CycleCount slice = (remaining < kSliceCycles) ? remaining : kSliceCycles;
        master_cpu_.RunCycles(slice);
        if (spec_.dual_cpu) {
            slave_cpu_.RunCycles(slice);
        }
        scheduler_.AdvanceBy(slice);
        remaining -= slice;
    }

    bda_.VideoUnit().RenderFrame();
    ++frame_count_;
}

}  // namespace m2
