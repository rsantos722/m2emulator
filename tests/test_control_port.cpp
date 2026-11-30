#include <cstdlib>
#include <iostream>
#include "m2/machine/machine.h"
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; return EXIT_FAILURE; } } while (0)
int main() {
    using namespace m2;
    Machine machine;
    auto& bus = machine.Bus();
    auto& cp = machine.Bulldog().ControllerPort();
    constexpr u32 input = 0x40001000, output = 0x40002000;
    auto start = [&](u32 count) {
        bus.Write32(0x70014, input); bus.Write32(0x70018, output);
        bus.Write32(0x70008, 0x70049); bus.Write32(0x70010, 20);
        bus.Write32(0x7001c, 0x80000000U | count);
    };
    auto finish = [&]() { cp.AdvanceCycles(1, 19); cp.AdvanceCycles(1000000, 20); };
    CHECK(cp.Read32(0) == 0); CHECK(cp.Read32(0x20) == 0);
    bus.Write32(0x7000c, 0x1234); CHECK(bus.Read32(0x7000c) == 0x1234);
    bus.Write32(0x7040c, 0x30); CHECK(bus.Read32(0x7000c) == 0x1204);
    bus.Write8(output + 31, 0xc0);
    start(32); CHECK(cp.Read32(28) == 0x80000020); CHECK(cp.Read32(0) == 0);
    finish(); CHECK(cp.Read32(0) == 1); CHECK(cp.Read32(28) == 32);
    CHECK(bus.Read32(input) == 0xa0000000); CHECK(bus.Read32(input + 4) == 0);
    CHECK(bus.Read8(input + 8) == 0xff); CHECK(cp.PadOutput(0) == 0xc0);
    // Decode each button independently using Portfolio's M2 pad wire formula.
    for (u32 bit = 21; bit < 32; ++bit) {
        const u32 button = 1U << bit;
        machine.SetControlPadState(0, static_cast<ControlPadButtons>(button));
        start(32); finish();
        const u32 raw = bus.Read32(input) & 0xffffff00U;
        const u32 decoded = ((raw << 3U) & 0xfe000000U) | ((raw << 6U) & 0x01e00000U) | ((raw >> 1U) & 0x001c0000U);
        CHECK(decoded == button);
    }
    machine.SetControlPadConnected(1, true);
    machine.SetControlPadState(0, ControlPadButtons::A | ControlPadButtons::Up);
    machine.SetControlPadState(1, ControlPadButtons::Stop | ControlPadButtons::R);
    bus.Write8(output + 30, 0x40); start(32); finish();
    CHECK(bus.Read32(input) == 0xa9000000); CHECK(bus.Read32(input + 8) == 0xa0030000);
    CHECK(bus.Read8(input + 16) == 0xff); CHECK(cp.PadOutput(1) == 0x40);
    machine.SetControlPadConnected(0, false); start(32); finish();
    CHECK(bus.Read32(input) == 0xa0030000); CHECK(bus.Read8(input + 8) == 0xff);
    machine.SetControlPadConnected(1, false); start(32); finish(); CHECK(bus.Read32(input) == 0xffffffffU);
    cp.SetMouseConnected(true);
    machine.SetControlPadConnected(0, true);
    cp.UpdateMouse(600, -600, 8);
    start(10); finish(); // a truncated poll does not consume motion
    CHECK(bus.Read8(input + 8) == 0x49);
    start(32); finish();
    CHECK(bus.Read32(input + 8) == 0x498801ff);
    start(32); finish();
    CHECK(bus.Read32(input + 8) == (0x49800000U | (936U << 10U) | 89U));
    cp.UpdateMouse(0, 0, 0);
    start(32); finish();
    CHECK(bus.Read32(input + 8) == 0x49000000U && bus.Read8(input + 12) == 0xff);
    cp.SetMouseConnected(false);
    start(32); finish(); CHECK(bus.Read8(input + 8) == 0xff);
    cp.Write32(0, 0); CHECK(cp.Read32(0) == 0);
    cp.Write32(4, 1); machine.Bulldog().Write32(0x10040, 0x200);
    start(32); finish(); CHECK(machine.Bulldog().HasPendingInterrupt());
    machine.MasterCpu().MutableState().msr |= 0x8000;
    machine.MasterCpu().MutableState().pc = 0x40000000;
    machine.RunCycles(1); CHECK(machine.MasterCpu().State().pc == 0xfff00500U);
    cp.Write32(0, 0); CHECK(!machine.Bulldog().HasPendingInterrupt());
    start(32); cp.Write32(28, 0); finish(); CHECK(cp.Read32(0) == 0);
    cp.Write32(20, 0); cp.Write32(24, 0); cp.Write32(28, 0x80000020); finish(); CHECK(cp.Read32(0) == 6);
    cp.Reset(); CHECK(cp.Read32(0) == 0); CHECK(cp.Read32(4) == 0);
    std::cout << "Control Port tests passed\n";
}
