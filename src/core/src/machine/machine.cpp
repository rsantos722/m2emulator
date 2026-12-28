#include "m2/machine/machine.h"

#include <algorithm>
#include <cstring>

#include "m2/bus/memory_map.h"
#include "m2/common/log.h"

namespace m2 {

Machine::Machine(const MachineConfig& config)
    : config_(config),
      spec_(GetProfileSpec(config.profile)),
      bda_(bus_),
      bridgit_(bus_),
      board_(CreateBoardExpansion(config.profile)),
      master_cpu_(CpuId::Master, bus_),
      slave_cpu_(CpuId::Slave, bus_) {
    if (config_.override_ram_bytes != 0) {
        spec_.sdram_bytes = config_.override_ram_bytes;
    }

    bus_.ConfigureRam(spec_.sdram_bytes);
    bus_.SetDualCpu(spec_.dual_cpu);
    bus_.AttachBda(&bda_);
    bus_.AttachBridgit(&bridgit_);
    bus_.AttachCde(&cde_);
    bus_.AttachBattClock(&cde_.BatteryClock());
    cde_.AttachBus(&bus_);
    bus_.SetDeviceAccessHook(&Machine::OnDeviceAccess, this);
    bus_.AttachBoardExpansion(board_.get());
    if (spec_.profile == HardwareProfile::KonamiArcade) {
        bda_.AudioDsp().SetOutputMixer([this](i16& left, i16& right) { board_->MixAudio(left, right); });
    }

    // Time Base ticks at BusClock / 4 = CPUClock / 8 (8.333 MHz on 66.67 MHz M2).
    const u32 tb_divider =
        (spec_.bus_clock_hz > 0) ? std::max<u32>(1U, (spec_.cpu_clock_hz * 4U) / spec_.bus_clock_hz)
                                 : 8U;
    master_cpu_.SetTimeBaseDivider(tb_divider);
    slave_cpu_.SetTimeBaseDivider(tb_divider);

    master_cpu_.SetExecutionMode(config_.cpu_mode);
    slave_cpu_.SetExecutionMode(config_.cpu_mode);

    cde_.SetDiscEjectCallback([this]() {
        bridgit_.MountDisc(nullptr);
        board_->ChangeDisc(nullptr);
    });
    cde_.SetResetCallbacks(
        [this]() { pending_soft_reset_ = true; },
        [this]() { pending_hard_reset_ = true; });

    Reset();
}

PhysAddr Machine::DebuggerInfoAddress() const {
    // SDK dbinfo images describe a fixed debugger page selected by the ROM
    // build. Installing an 8 MiB flash-ROM image on a 16 MiB machine must not
    // relocate its info block away from the mailboxes named by that image.
    if (dbinfo_bytes_.size() >= 0x20U && ReadBe32(dbinfo_bytes_.data()) == 0xe36ca3c8U &&
        ReadBe32(dbinfo_bytes_.data() + 4) == 3U) {
        const u32 in = ReadBe32(dbinfo_bytes_.data() + 0x10U);
        const u32 out = ReadBe32(dbinfo_bytes_.data() + 0x18U);
        if ((in & 255U) == 0xc0U && out == in + 0x20U) {
            const u32 base = in & ~255U;
            if (bus_.SdramPointer(base, dbinfo_bytes_.size()))
                return base;
        }
    }
    return mem::kSdramBase + spec_.sdram_bytes - 0x100U;
}

void Machine::WriteDebugInfoToSdram() {
    if (dbinfo_bytes_.empty()) {
        return;
    }
    const PhysAddr dbg_addr = DebuggerInfoAddress();
    if (u8* dst = bus_.SdramPointer(dbg_addr, dbinfo_bytes_.size())) {
        std::memcpy(dst, dbinfo_bytes_.data(), dbinfo_bytes_.size());
    }
}

void Machine::Reset() {
    pending_soft_reset_ = false;
    pending_hard_reset_ = false;

    const bool pal = (spec_.video_standard == VideoStandard::Pal);
    const PhysAddr dbg_addr = DebuggerInfoAddress();

    scheduler_.Reset();
    bda_.Reset(spec_.sdram_bytes, pal, spec_.profile == HardwareProfile::KonamiArcade);
    bridgit_.Reset(dbg_addr);
    board_->Reset();
    bus_.SetCpuIdStraps(board_->CpuIdStraps());
    bda_.VideoUnit().SetArcadeHighResolution(spec_.profile == HardwareProfile::KonamiArcade &&
                                           board_->CpuIdStraps() == 0);
    cde_.Reset(spec_.profile, spec_.video_standard, board_->SystemConfigStraps(),
               board_->BioBusDeviceDetect(), board_->BioBusMediaBlock());
    cde_.SetGpio1Input(board_->CdeGpio1Input());
    cde_irq_asserted_ = false;
    master_cpu_.Reset();
    slave_cpu_.Reset();
    if (spec_.dual_cpu) slave_cpu_.MutableState().halted = false;
    WriteDebugInfoToSdram();
    frame_count_ = 0;

    LogMessage(LogLevel::Info, "Machine", "Reset complete");
}

void Machine::SoftReset() {
    pending_soft_reset_ = false;
    cde_.ClearBlockEnableForSoftReset();
    master_cpu_.Reset(true);
    slave_cpu_.Reset(true);
    if (spec_.dual_cpu) slave_cpu_.MutableState().halted = false;
    LogMessage(LogLevel::Info, "Machine", "Soft reset complete");
}

void Machine::MountDisc(std::shared_ptr<const DiscImage> disc) {
    bridgit_.MountDisc(disc);
    const bool board_media = board_->MountDisc(disc);
    // The Konami drive is on BioBus. The FZ-21S LCCD supports CDs.
    if (spec_.profile == HardwareProfile::KonamiArcade ||
        (disc && disc->IsDvd() && spec_.profile == HardwareProfile::KioskM2X)) {
        cde_.MountDisc(nullptr);
    } else {
        cde_.MountDisc(std::move(disc));
    }
    if (board_media) cde_.SetMediaBlock(board_->BioBusMediaBlock());
}

void Machine::EjectDisc() {
    bridgit_.MountDisc(nullptr);
    if (board_->ChangeDisc(nullptr)) {
        // The ATAPI device remains on BioBus when its medium is removed.
        // DEV5_DIPIR means device/socket removal, not an IDE tray event.
        // Its INTRQ and UNIT ATTENTION carry optical media changes instead.
        cde_.MountDisc(nullptr);
    } else {
        cde_.EjectDisc();
    }
}

void Machine::InsertDisc(std::shared_ptr<const DiscImage> disc) {
    if (!disc) { EjectDisc(); return; }
    bridgit_.MountDisc(disc);
    if (board_->ChangeDisc(disc)) {
        cde_.MountDisc(nullptr);
    } else if (!disc->IsDvd()) {
        cde_.InsertDisc(std::move(disc));
    } else {
        // LCCD is CD-only. A DVD cannot become readable through this bridge.
        cde_.EjectDisc();
    }
}

bool Machine::LoadHardDisk(const std::filesystem::path& path, std::string& error) {
    if (!board_->LoadHardDisk(path, error)) return false;
    Reset();
    return true;
}

bool Machine::LoadFloppy(const std::filesystem::path& path, std::string& error) {
    if (!board_->LoadFloppy(path, error)) return false;
    Reset();
    return true;
}

void Machine::LoadBootRom(std::span<const u8> rom_bytes) {
    bus_.SetBootRom(rom_bytes);
    Reset();
}

void Machine::LoadDebugInfo(std::span<const u8> dbinfo_bytes) {
    dbinfo_bytes_.assign(dbinfo_bytes.begin(), dbinfo_bytes.end());
    bridgit_.Reset(DebuggerInfoAddress());
    WriteDebugInfoToSdram();
}

void Machine::SetControlPadState(u32 port, ControlPadButtons buttons) {
    if (spec_.profile == HardwareProfile::KonamiArcade) {
        // Console button values encode directions and A/B/C/Start in reverse bit order.
        constexpr ControlPadButtons keys[]{ControlPadButtons::Left, ControlPadButtons::Right,
            ControlPadButtons::Up, ControlPadButtons::Down, ControlPadButtons::A,
            ControlPadButtons::B, ControlPadButtons::C, ControlPadButtons::Start};
        u8 player = 0;
        for (u32 i = 0; i < 8; ++i)
            if (static_cast<u32>(buttons) & static_cast<u32>(keys[i])) player |= static_cast<u8>(1U << i);
        board_->SetArcadePlayer(port, player);
    } else {
        bda_.ControllerPort().SetControlPadState(port, buttons);
    }
}

void Machine::SetArcadeDips(u8 switches, bool low_res) {
    board_->SetArcadeDips(switches, low_res);
    bus_.SetCpuIdStraps(board_->CpuIdStraps());
    bda_.VideoUnit().SetArcadeHighResolution(spec_.profile == HardwareProfile::KonamiArcade && !low_res);
    bda_.VideoUnit().RenderFrame();
}

void Machine::SetHostFsRoot(std::filesystem::path root) { bridgit_.SetHostFsRoot(std::move(root)); }
void Machine::QueueConsoleCommand(std::string command) { bridgit_.QueueConsoleCommand(std::move(command)); }

void Machine::SetConsoleCallback(ConsoleCallback callback) {
    console_cb_ = std::move(callback);
    cde_.SetConsoleCallback(console_cb_);
    bridgit_.SetConsoleCallback(console_cb_);
}

void Machine::ProcessPendingResets() {
    if (pending_hard_reset_) {
        Reset();
    } else if (pending_soft_reset_) {
        SoftReset();
    }
}

void Machine::EnableCpuProfile(bool enabled) {
    cpu_profile_ = enabled ? std::make_unique<ExecutionProfile>(spec_.sdram_bytes) : nullptr;
    master_cpu_.profile_ = slave_cpu_.profile_ = cpu_profile_.get();
}

void Machine::RunCycles(CycleCount cpu_cycles) {
    constexpr CycleCount kSliceCycles = 64U;
    CycleCount remaining = cpu_cycles;

    while (remaining > 0) {
        const CycleCount slice = (remaining < kSliceCycles) ? remaining : kSliceCycles;
        if (profiler_.Detail()) {
            RunCyclesCore<true>(slice);
        } else {
            profiler_.SetPhase(ProfileZone::CpuCore);
            RunCyclesCore<false>(slice);
        }

        profiler_.SetPhase(ProfileZone::Bridgit);
        bridgit_.AdvanceCycles(slice);
        profiler_.SetPhase(ProfileZone::Cde);
        cde_.AdvanceCycles(slice);
        profiler_.SetPhase(ProfileZone::Board);
        board_->AdvanceCycles(slice, spec_.cpu_clock_hz);
        profiler_.SetPhase(ProfileZone::BatteryClock);
        cde_.BatteryClock().AdvanceCycles(slice, spec_.cpu_clock_hz);
        profiler_.SetPhase(ProfileZone::VideoUnit);
        bda_.VideoUnit().AdvanceCycles(slice);
        profiler_.SetPhase(ProfileZone::ControllerPort);
        bda_.ControllerPort().AdvanceCycles(slice, bda_.VideoUnit().CurrentLine());
        profiler_.SetPhase(ProfileZone::Mpeg);
        bda_.Mpeg().AdvanceCycles(slice);
        profiler_.SetPhase(ProfileZone::Scheduler);
        scheduler_.AdvanceBy(slice);
        remaining -= slice;
    }
    profiler_.SetPhase(ProfileZone::Count);
}

CycleCount Machine::SkipIdleCycles(CycleCount limit) {
    // While both CPUs are idle nothing reaches the bus, so interrupt inputs
    // and devices stay frozen apart from the per-cycle timers below. Stop
    // before any of them would produce an event and let the normal path run
    // that cycle, so results match stepping one cycle at a time.
    // Callers check master_cpu_.IsIdle() first.
    CycleCount cycles = std::min(limit, master_cpu_.IdleCyclesBeforeTimerEvent());
    if (spec_.dual_cpu) {
        // The master is idle, so its Step() cannot change this input.
        slave_cpu_.SetExternalInterrupt(bda_.SlaveInterruptAsserted());
        if (!slave_cpu_.IsIdle()) return 0;
        cycles = std::min(cycles, slave_cpu_.IdleCyclesBeforeTimerEvent());
    }
    cycles = std::min(cycles, bda_.GraphicsEngine().CyclesBeforeEvent());
    cycles = std::min(cycles, bda_.AudioDsp().CpuCyclesBeforeSample(spec_.cpu_clock_hz));
    if (cycles == 0) return 0;
    master_cpu_.SkipIdleCycles(cycles);
    if (spec_.dual_cpu) slave_cpu_.SkipIdleCycles(cycles);
    bda_.GraphicsEngine().AdvanceCycles(cycles);
    bda_.AudioDsp().SkipCpuCycles(cycles, spec_.cpu_clock_hz);
    return cycles;
}

void Machine::OnDeviceAccess(void* context) {
    auto& machine = *static_cast<Machine*>(context);
    if (!machine.batch_active_) return;
    machine.batch_device_access_ = true;
    if (machine.profiler_.Detail()) {
        // A CPU reached MMIO inside its Step(). Attribute deferred device work
        // separately, then restore the CPU phase for the access itself.
        const auto phase = machine.profiler_.Phase();
        machine.CatchUpBatch<true>();
        machine.profiler_.SetPhase(phase);
    } else {
        machine.CatchUpBatch<false>();
    }
}

template <bool Detail>
void Machine::CatchUpBatch() noexcept {
    const CycleCount cycles = batch_deferred_;
    if (cycles == 0) return;
    batch_deferred_ = 0;
    // Each deferred cycle is within every device's horizon, so these are the
    // exact equivalents of `cycles` per-cycle calls.
    if (spec_.dual_cpu && !batch_runs_slave_) {
        if constexpr (Detail) profiler_.SetPhase(ProfileZone::SlaveCpu);
        slave_cpu_.SkipIdleCycles(cycles);
    }
    if constexpr (Detail) profiler_.SetPhase(ProfileZone::GraphicsEngine);
    bda_.GraphicsEngine().AdvanceCycles(cycles);
    if constexpr (Detail) profiler_.SetPhase(ProfileZone::AudioDsp);
    bda_.AudioDsp().SkipCpuCycles(cycles, spec_.cpu_clock_hz);
}

CycleCount Machine::BatchHorizon(CycleCount limit) {
    CycleCount cycles = std::min(limit, bda_.GraphicsEngine().CyclesBeforeEvent());
    cycles = std::min(cycles, bda_.AudioDsp().CpuCyclesBeforeSample(spec_.cpu_clock_hz));
    if (cycles <= 1U) return 0;
    batch_runs_slave_ = false;
    if (spec_.dual_cpu) {
        // Device inputs cannot change until a CPU reaches a device, so the
        // slave's interrupt line holds for the whole batch.
        slave_cpu_.SetExternalInterrupt(bda_.SlaveInterruptAsserted());
        if (!slave_cpu_.IsIdle()) {
            batch_runs_slave_ = true;
            return cycles;
        }
        cycles = std::min(cycles, slave_cpu_.IdleCyclesBeforeTimerEvent());
    }
    return cycles > 1U ? cycles : 0U;
}

template <bool Detail>
void Machine::FinishCycleAfterMaster() {
    if (spec_.dual_cpu) {
        slave_cpu_.SetExternalInterrupt(bda_.SlaveInterruptAsserted());
        // The slave dozes almost permanently; skip the full Step() call.
        if constexpr (Detail) profiler_.SetPhase(ProfileZone::SlaveCpu);
        if (slave_cpu_.IsIdle()) slave_cpu_.SkipIdleCycles(1);
        else slave_cpu_.Step();
    }
    FinishCycleAfterCpus<Detail>();
}

template <bool Detail>
void Machine::FinishCycleAfterCpus() {
    // Step these at each architectural CPU tick: a write in the last
    // tick before a sample edge must affect that edge, never the
    // previous sample in this 64-cycle peripheral slice.
    if constexpr (Detail) profiler_.SetPhase(ProfileZone::GraphicsEngine);
    bda_.GraphicsEngine().AdvanceCycles(1);
    if constexpr (Detail) profiler_.SetPhase(ProfileZone::AudioDsp);
    bda_.AudioDsp().AdvanceCpuCycle(spec_.cpu_clock_hz);
    if (pending_hard_reset_ || pending_soft_reset_) {
        ProcessPendingResets();
    }
}

template <bool Detail>
CycleCount Machine::RunBatch(CycleCount limit) {
    // Between device accesses the CPUs only touch their caches and SDRAM,
    // which no other device reads before the horizon. Interrupt inputs and
    // the other devices therefore evolve exactly as in per-cycle stepping;
    // their per-cycle work is applied lazily, and before any device access
    // so the device sees the same state it would have at that cycle.
    // When the slave is busy it steps in lockstep after the master, in the
    // same order as the per-cycle loop.
    batch_active_ = true;
    batch_device_access_ = false;
    batch_deferred_ = 0;
    CycleCount done = 0;
    if (!batch_runs_slave_) {
        while (done < limit) {
            if constexpr (Detail) profiler_.SetPhase(ProfileZone::MasterCpu);
            if (master_cpu_.ExecutionMode() == CpuExecutionMode::Blocks) {
                const auto ran = master_cpu_.TryBlock(limit - done, batch_deferred_, batch_device_access_);
                done += ran;
                if (batch_device_access_) break;
                if (ran) continue;
            }
            master_cpu_.Step();
            ++done;
            if (batch_device_access_) break;
            ++batch_deferred_;
            if (master_cpu_.IsIdle()) break;
        }
        batch_active_ = false;
        // After a device access, earlier cycles were caught up by the hook.
        CatchUpBatch<Detail>();
        if (batch_device_access_) FinishCycleAfterMaster<Detail>();
        return done;
    }
    while (done < limit) {
        if constexpr (Detail) profiler_.SetPhase(ProfileZone::MasterCpu);
        master_cpu_.Step();
        ++done;
        if (batch_device_access_) {
            batch_active_ = false;
            FinishCycleAfterMaster<Detail>();
            return done;
        }
        if constexpr (Detail) profiler_.SetPhase(ProfileZone::SlaveCpu);
        if (slave_cpu_.IsIdle()) slave_cpu_.SkipIdleCycles(1);
        else slave_cpu_.Step();
        if (batch_device_access_) {
            batch_active_ = false;
            FinishCycleAfterCpus<Detail>();
            return done;
        }
        ++batch_deferred_;
        // Hand back so an idle slave can be fast-forwarded with the master.
        if (slave_cpu_.IsIdle()) break;
    }
    batch_active_ = false;
    CatchUpBatch<Detail>();
    return done;
}

template <bool Detail>
void Machine::RunCyclesCore(CycleCount count) {
    for (CycleCount i = 0; i < count; ++i) {
        if constexpr (Detail) profiler_.SetPhase(ProfileZone::Interrupts);
        cde_.SetGpio1Input(board_->CdeGpio1Input());
        SyncCdeInterrupt();
        master_cpu_.SetExternalInterrupt(bda_.HasPendingInterrupt());
        if (master_cpu_.IsIdle()) {
            if constexpr (Detail) profiler_.SetPhase(ProfileZone::CpuIdle);
            if (const CycleCount skipped = SkipIdleCycles(count - i); skipped != 0) {
                i += skipped - 1U;
                continue;
            }
        }
        if constexpr (Detail) profiler_.SetPhase(ProfileZone::CpuCore);
        if (const CycleCount horizon = BatchHorizon(count - i); horizon != 0) {
            const CycleCount done = RunBatch<Detail>(horizon);
            if (cpu_profile_) cpu_profile_->EndWindow();
            if constexpr (Detail) profiler_.RecordCpuBatch(done);
            i += done - 1U;
            continue;
        }
        if constexpr (Detail) profiler_.SetPhase(ProfileZone::MasterCpu);
        master_cpu_.Step();
        FinishCycleAfterMaster<Detail>();
        if (cpu_profile_) cpu_profile_->EndWindow();
    }
}

CycleCount Machine::CyclesPerFrame() const noexcept {
    if (spec_.profile == HardwareProfile::KonamiArcade && board_->CpuIdStraps() == 0) {
        return Vdu::ArcadeHighResolutionCyclesPerFrame();
    }
    const u32 fps = spec_.video_standard == VideoStandard::Pal ? 50U : 60U;
    return spec_.cpu_clock_hz / fps;
}

void Machine::RunFrame() {
    profiler_.BeginFrame();
    RunCycles(CyclesPerFrame());
    profiler_.SetPhase(ProfileZone::RenderFrame);
    bda_.VideoUnit().RenderFrame();
    profiler_.SetPhase(ProfileZone::Count);
    ++frame_count_;
    profiler_.EndFrame();
}

}  // namespace m2
