#include "m2/common/scheduler.h"

#include <algorithm>
#include <limits>

namespace m2 {

void Scheduler::Reset() noexcept {
    current_cycle_ = 0;
    next_id_ = 1;
    events_.clear();
}

Scheduler::EventId Scheduler::ScheduleAfter(CycleCount delay_cycles, Callback callback) {
    return ScheduleAt(current_cycle_ + delay_cycles, std::move(callback));
}

Scheduler::EventId Scheduler::ScheduleAt(CycleCount target_cycle, Callback callback) {
    const EventId id = next_id_++;
    events_.push_back(Event{target_cycle, id, std::move(callback)});
    return id;
}

bool Scheduler::Cancel(EventId id) {
    const auto it = std::find_if(events_.begin(), events_.end(),
                                 [id](const Event& e) { return e.id == id; });
    if (it == events_.end()) {
        return false;
    }
    events_.erase(it);
    return true;
}

CycleCount Scheduler::NextEventCycle() const noexcept {
    if (events_.empty()) {
        return std::numeric_limits<CycleCount>::max();
    }
    CycleCount earliest = std::numeric_limits<CycleCount>::max();
    for (const auto& ev : events_) {
        if (ev.trigger_cycle < earliest) {
            earliest = ev.trigger_cycle;
        }
    }
    return earliest;
}

void Scheduler::AdvanceBy(CycleCount delta_cycles) {
    AdvanceTo(current_cycle_ + delta_cycles);
}

void Scheduler::AdvanceTo(CycleCount target_cycle) {
    while (!events_.empty()) {
        auto earliest = std::min_element(events_.begin(), events_.end(),
                                         [](const Event& a, const Event& b) {
                                             if (a.trigger_cycle != b.trigger_cycle) {
                                                 return a.trigger_cycle < b.trigger_cycle;
                                             }
                                             return a.id < b.id;
                                         });
        if (earliest->trigger_cycle > target_cycle) {
            break;
        }

        Event ev = std::move(*earliest);
        events_.erase(earliest);

        const CycleCount fire_cycle = std::max(current_cycle_, ev.trigger_cycle);
        const CycleCount lateness = fire_cycle - ev.trigger_cycle;
        current_cycle_ = fire_cycle;
        if (ev.callback) {
            ev.callback(lateness);
        }
    }
    if (target_cycle > current_cycle_) {
        current_cycle_ = target_cycle;
    }
}

}  // namespace m2
