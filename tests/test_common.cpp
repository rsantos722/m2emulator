#include <array>
#include <cstdlib>
#include <iostream>
#include <vector>

#include "m2/common/scheduler.h"
#include "m2/common/types.h"

#define CHECK(cond)                                                                         \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "CHECK failed at " << __FILE__ << ":" << __LINE__ << ": " #cond    \
                      << "\n";                                                              \
            return EXIT_FAILURE;                                                            \
        }                                                                                   \
    } while (0)

int main() {
    // Big-endian serialization round-trips
    std::array<m2::u8, 8> buf{};
    m2::WriteBe16(buf.data(), 0x1234U);
    CHECK(buf[0] == 0x12U && buf[1] == 0x34U);
    CHECK(m2::ReadBe16(buf.data()) == 0x1234U);

    m2::WriteBe32(buf.data(), 0xDEADBEEFU);
    CHECK(buf[0] == 0xDEU && buf[1] == 0xADU && buf[2] == 0xBEU && buf[3] == 0xEFU);
    CHECK(m2::ReadBe32(buf.data()) == 0xDEADBEEFU);

    m2::WriteBe64(buf.data(), 0x0123456789ABCDEFULL);
    CHECK(buf[0] == 0x01U && buf[7] == 0xEFU);
    CHECK(m2::ReadBe64(buf.data()) == 0x0123456789ABCDEFULL);

    // Deterministic scheduler ordering & cancellation
    m2::Scheduler sched;
    std::vector<int> fired;
    sched.ScheduleAfter(100, [&](m2::CycleCount) { fired.push_back(2); });
    const auto cancelled_id = sched.ScheduleAfter(50, [&](m2::CycleCount) { fired.push_back(99); });
    sched.ScheduleAfter(50, [&](m2::CycleCount) { fired.push_back(1); });
    sched.ScheduleAfter(100, [&](m2::CycleCount) { fired.push_back(3); });

    CHECK(sched.Cancel(cancelled_id));
    CHECK(!sched.Cancel(cancelled_id));

    sched.AdvanceTo(100);
    CHECK(sched.Now() == 100);
    CHECK(fired.size() == 3);
    CHECK(fired[0] == 1 && fired[1] == 2 && fired[2] == 3);
    CHECK(!sched.HasPendingEvents());

    return EXIT_SUCCESS;
}
