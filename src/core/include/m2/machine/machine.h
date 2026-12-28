#pragma once

#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "m2/bda/bda.h"
#include "m2/boards/board.h"
#include "m2/bus/address_bus.h"
#include "m2/cde/bridgit.h"
#include "m2/cde/cde.h"
#include "m2/common/scheduler.h"
#include "m2/cpu/ppc602.h"
#include "m2/machine/machine_profile.h"
#include "m2/machine/profiler.h"

namespace m2 {

struct MachineConfig {
    HardwareProfile profile = HardwareProfile::FZ35S;
    CpuExecutionMode cpu_mode = CpuExecutionMode::Interpreter;
    u32 override_ram_bytes = 0;  // 0 = use profile default
};

/// Top-level 3DO M2 / M2X emulated machine owning the dual PowerPC 602 CPUs,
/// Bulldog ASIC (BDA), Custom Device Engine (CDE), Bridgit debug bridge,
/// board expansion, memory bus, and deterministic cycle scheduler.
class Machine {
public:
    using ConsoleCallback = std::function<void(std::string_view text)>;

    explicit Machine(const MachineConfig& config = {});

    // Start a fresh measurement, or detach the counters and release line history.
    void EnableCpuProfile(bool enabled);
    [[nodiscard]] const ExecutionProfile* CpuProfile() const noexcept { return cpu_profile_.get(); }

    void Reset();
    void SoftReset();
    void EjectDisc();
    void InsertDisc(std::shared_ptr<const DiscImage> disc);
    void MountDisc(std::shared_ptr<const DiscImage> disc);
    bool LoadHardDisk(const std::filesystem::path& path, std::string& error);
    bool LoadFloppy(const std::filesystem::path& path, std::string& error);
    void LoadBootRom(std::span<const u8> rom_bytes);

    /// Load a debug-ROM `DebuggerInfo` block (e.g. `dbinfo.flash`) at top of SDRAM.
    void LoadDebugInfo(std::span<const u8> dbinfo_bytes);

    void SetHostFsRoot(std::filesystem::path root);
    void QueueConsoleCommand(std::string command);
    void SetConsoleCallback(ConsoleCallback callback);
    void SetControlPadState(u32 port, ControlPadButtons buttons);
    void SetArcadeInputs(ArcadeInputs inputs) { board_->SetArcadeInputs(inputs); }
    void SetArcadeGun(u32 port, ArcadeGun gun) { board_->SetArcadeGun(port, gun); }
    bool LoadYmzRom(std::span<const u8> bytes) { return board_->LoadYmzRom(bytes); }
    void SetArcadeDips(u8 switches, bool low_res);
    std::vector<i16> DrainStereoSamples() { return bda_.AudioDsp().DrainStereoSamples(); }
    void DrainStereoSamples(std::vector<i16>& destination) { bda_.AudioDsp().DrainStereoSamples(destination); }
    void SetControlPadConnected(u32 port, bool connected) { bda_.ControllerPort().SetControlPadConnected(port, connected); }

    /// Advance the emulated system by `cpu_cycles` cycles (stepping CPUs, VDU, scheduler).
    void RunCycles(CycleCount cpu_cycles);

    /// Advance the emulated system by one video field/frame (~1/60s NTSC or ~1/50s PAL).
    void RunFrame();
    [[nodiscard]] CycleCount CyclesPerFrame() const noexcept;

    [[nodiscard]] const MachineProfileSpec& ProfileSpec() const noexcept { return spec_; }
    [[nodiscard]] u64 FrameCount() const noexcept { return frame_count_; }

    /// Optional host-time profiler for per-subsystem frame analysis.
    [[nodiscard]] MachineProfiler& Profiler() noexcept { return profiler_; }
    [[nodiscard]] const MachineProfiler& Profiler() const noexcept { return profiler_; }

    [[nodiscard]] AddressBus& Bus() noexcept { return bus_; }
    [[nodiscard]] const AddressBus& Bus() const noexcept { return bus_; }
    [[nodiscard]] Scheduler& MasterScheduler() noexcept { return scheduler_; }
    [[nodiscard]] Ppc602& MasterCpu() noexcept { return master_cpu_; }
    [[nodiscard]] Ppc602& SlaveCpu() noexcept { return slave_cpu_; }
    [[nodiscard]] Bda& Bulldog() noexcept { return bda_; }
    [[nodiscard]] Bridgit& DebugBridge() noexcept { return bridgit_; }
    [[nodiscard]] Cde& SystemCde() noexcept { return cde_; }
    [[nodiscard]] BoardExpansion& Board() noexcept { return *board_; }

    [[nodiscard]] FramebufferView CurrentFramebuffer() const noexcept {
        return bda_.VideoUnit().Framebuffer();
    }

private:
    [[nodiscard]] PhysAddr DebuggerInfoAddress() const;
    void WriteDebugInfoToSdram();
    void ProcessPendingResets();

    // Both instantiations use identical scheduling; detail only adds phase tags.
    template <bool Detail> void RunCyclesCore(CycleCount count);
    /// Fast-forward through cycles where both CPUs are idle and no per-cycle
    /// device reaches an event. Returns the cycles consumed (0 = step normally).
    CycleCount SkipIdleCycles(CycleCount limit);
    /// Cycles the CPUs can run ahead of the other per-cycle devices: neither
    /// the graphics engine nor the DSPP reaches an event. Also chooses whether
    /// the batch steps the slave (busy) or defers it (idle, bounded by its
    /// timer). Returns 0 when the cycle must be stepped normally.
    [[nodiscard]] CycleCount BatchHorizon(CycleCount limit);
    /// Run up to `limit` cycles (limit from BatchHorizon) and return the
    /// cycles completed. Stops after a step that reaches a device.
    template <bool Detail> CycleCount RunBatch(CycleCount limit);
    /// Apply the deferred per-cycle work of the steps run so far in a batch.
    template <bool Detail> void CatchUpBatch() noexcept;
    template <bool Detail> void FinishCycleAfterMaster();
    template <bool Detail> void FinishCycleAfterCpus();
    static void OnDeviceAccess(void* context);

    /// Forward the CDE interrupt line into the BDA only when it changes; the
    /// line is clear on almost every cycle.
    void SyncCdeInterrupt() noexcept {
        const bool asserted = cde_.HasPendingInterrupt();
        if (asserted == cde_irq_asserted_) return;
        cde_irq_asserted_ = asserted;
        if (asserted) bda_.RaiseInterrupt(8U);
        else bda_.ClearInterrupt(8U);
    }

    MachineConfig config_;
    MachineProfileSpec spec_;
    Scheduler scheduler_;
    AddressBus bus_;
    Bda bda_;
    Bridgit bridgit_;
    Cde cde_;
    std::unique_ptr<BoardExpansion> board_;
    Ppc602 master_cpu_;
    Ppc602 slave_cpu_;
    MachineProfiler profiler_;
    std::unique_ptr<ExecutionProfile> cpu_profile_;
    std::vector<u8> dbinfo_bytes_;
    ConsoleCallback console_cb_;
    bool pending_soft_reset_ = false;
    bool pending_hard_reset_ = false;
    bool cde_irq_asserted_ = false;
    bool batch_active_ = false;
    bool batch_device_access_ = false;
    bool batch_runs_slave_ = false;
    CycleCount batch_deferred_ = 0;
    u64 frame_count_ = 0;
};

}  // namespace m2
