#pragma once

#include <functional>
#include <vector>

#include "m2/common/types.h"

namespace m2 {

/// Deterministic cycle-accurate event scheduler shared by dual PPC602 CPUs,
/// VDU scanlines/VBlank, DSPP 44.1 kHz audio frames, Triangle Engine DMA, and CD-ROM.
class Scheduler {
public:
    using EventId = u64;
    using Callback = std::function<void(CycleCount lateness)>;

    void Reset() noexcept;

    /// Schedule an event to fire `delay_cycles` after `Now()`.
    EventId ScheduleAfter(CycleCount delay_cycles, Callback callback);

    /// Schedule an event at an absolute cycle timestamp.
    EventId ScheduleAt(CycleCount target_cycle, Callback callback);

    /// Cancel a previously scheduled event (no-op if already fired or unknown).
    bool Cancel(EventId id);

    /// Advance the master clock to `target_cycle`, firing all due events in deterministic order.
    void AdvanceTo(CycleCount target_cycle);

    /// Advance the master clock by `delta_cycles`.
    void AdvanceBy(CycleCount delta_cycles);

    [[nodiscard]] CycleCount Now() const noexcept { return current_cycle_; }
    [[nodiscard]] CycleCount NextEventCycle() const noexcept;
    [[nodiscard]] bool HasPendingEvents() const noexcept { return !events_.empty(); }

private:
    struct Event {
        CycleCount trigger_cycle = 0;
        EventId id = 0;
        Callback callback;
    };

    CycleCount current_cycle_ = 0;
    EventId next_id_ = 1;
    std::vector<Event> events_;
};

}  // namespace m2
