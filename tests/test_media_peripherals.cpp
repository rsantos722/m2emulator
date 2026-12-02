#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include "m2/machine/machine.h"

#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; return EXIT_FAILURE; } } while (0)
int main() {
    using namespace m2;
    Machine machine;
    auto& bus = machine.Bus();
    auto& cp = machine.Bulldog().ControllerPort();
    constexpr u32 input = 0x40001000, output = 0x40002000;
    const auto poll = [&] {
        cp.Write32(20, input); cp.Write32(24, output); cp.Write32(16, 20);
        cp.Write32(8, 0x70049); cp.Write32(28, 0x80000060);
        cp.AdvanceCycles(1000000, 20);
    };
    for (u32 port = 0; port < 8; ++port) {
        cp.SetControlPadConnected(port, true);
        cp.SetControlPadState(port, port & 1U ? ControlPadButtons::A : ControlPadButtons::B);
        bus.Write8(output + 95 - port, static_cast<u8>(port + 1));
    }
    cp.SetControlPadConnected(8, true); // invalid port is ignored
    poll();
    for (u32 port = 0; port < 8; ++port) {
        CHECK(bus.Read32(input + port * 8) == (port & 1U ? 0xa1000000U : 0xa0800000U));
        CHECK(cp.PadOutput(port) == port + 1);
    }
    CHECK(bus.Read8(input + 64) == 0xff && cp.PadOutput(8) == 0);
    cp.SetFlightstickConnected(true);
    cp.SetFlightstickState(1023, 513, 7, 0xabfc0000U);
    cp.SetLightgunConnected(true);
    cp.SetLightgunState(0xabcde, 17, 0xa8000000U);
    poll();
    const u32 stick = input + 64, gun = stick + 9;
    CHECK(bus.Read8(stick) == 1 && bus.Read8(stick + 1) == 0x73 && bus.Read8(stick + 2) == 8);
    CHECK((u32{bus.Read8(stick + 3)} * 4 + (bus.Read8(stick + 4) >> 6)) == 1023);
    CHECK(((u32{bus.Read8(stick + 4)} & 63U) * 16 + (bus.Read8(stick + 5) >> 4)) == 513);
    CHECK(((u32{bus.Read8(stick + 5)} & 15U) * 64 + (bus.Read8(stick + 6) >> 2)) == 7);
    CHECK(((u32{bus.Read8(stick + 6)} & 3U) << 18U |
        u32{bus.Read8(stick + 7)} << 24U | (u32{bus.Read8(stick + 8)} & 0xf0U) << 16U) == 0xabfc0000U);
    CHECK(bus.Read8(gun) == 0x4d && (bus.Read8(gun + 1) & 0xf8U) == 0xa8);
    CHECK(((u32{bus.Read8(gun + 1)} << 19U | u32{bus.Read8(gun + 2)} << 11U |
        u32{bus.Read8(gun + 3)} << 3U | bus.Read8(gun + 4) >> 5U) & 0xfffffU) == 0xabcde);
    CHECK((bus.Read8(gun + 4) & 31U) == 17 && bus.Read8(gun + 5) == 0xff);

    auto disc = std::make_shared<DiscImage>();
    std::array<u8, 4096> bytes{};
    CHECK(disc->Assign(bytes));
    machine.MountDisc(disc);
    Machine lccd({HardwareProfile::DevKit16MB});
    lccd.MountDisc(disc);
    auto& cde = lccd.SystemCde();
    cde.Write32(0x604, 0x88); cde.Write32(0x418, 0xffffffffU);
    cde.Write32(0x1c, 0x04000000U);
    cde.Write32(0x18, 0x1000U); // unrelated ARM abort must survive optical removal
    cde.Write32(0x308, input); cde.Write32(0x30c, 2048); cde.Write32(0x300, 0x80);
    lccd.EjectDisc();
    CHECK(cde.Read32(0x300) == 0 && cde.Read32(0x30c) == 0);
    CHECK((cde.Read32(0x18) & 0x1000U) != 0);
    CHECK(cde.Read32(0x204) & 0x88U);
    CHECK(cde.HasPendingInterrupt());
    cde.Write32(0x604, 0x88); cde.Write32(0x418, 0xffffffffU);
    lccd.InsertDisc(disc);
    CHECK((cde.Read32(0x204) & 0x88U) == 0x88U && cde.HasPendingInterrupt());
    // Query the LCCD current state after runtime removal and insertion.
    const auto state = [&] {
        cde.Write32(0x28, 0x0b); cde.Write32(0x28, 3);
        std::array<u8, 3> result{};
        for (auto& value : result) value = static_cast<u8>(cde.Read32(0x2c));
        cde.Write32(0x28, 0x180);
        return result;
    };
    CHECK((state() == std::array<u8, 3>{0x0b, 0x1b, 2}));
    // Disable reports, then software PPSO OPEN must eject, not merely change CIP.
    cde.Write32(0x28, 0x0b); cde.Write32(0x28, 0);
    cde.Read32(0x2c); cde.Write32(0x28, 0x180);
    cde.Write32(0x28, 8); cde.Write32(0x28, 0);
    cde.Read32(0x2c); cde.Write32(0x28, 0x180);
    CHECK((state() == std::array<u8, 3>{0x0b, 0x1b, 0}));

    // Door-limit edges are essential: HandleSwReport calls Jump2Dipir on
    // the close switch's falling edge, then sees the open limit reached.
    Machine switches({HardwareProfile::DevKit16MB});
    switches.MountDisc(disc);
    auto& sw = switches.SystemCde();
    const auto read_packet = [&](std::initializer_list<u8> expected) {
        for (u8 byte : expected) if (sw.Read32(0x2c) != (0x100U | byte)) return false;
        sw.Write32(0x28, 0x180);
        return true;
    };
    sw.Write32(0x28, 0x0d); sw.Write32(0x28, 3);
    CHECK(read_packet({0x0d}) && read_packet({0x1d, 2, 0}));
    sw.Write32(0x28, 0x0b); sw.Write32(0x28, 3);
    CHECK(read_packet({0x0b, 0x1b, 2}));
    sw.Write32(0x418, 0xffffffffU);
    switches.EjectDisc();
    CHECK((sw.Read32(0x18) & 0x04000000U) == 0);
    CHECK((sw.Read32(0x204) & 0x88U) == 0x88U);
    CHECK(read_packet({0x1b, 0}));
    CHECK(read_packet({0x1d, 0, 2}) && read_packet({0x1d, 1, 1}));
    switches.InsertDisc(disc);
    CHECK((sw.Read32(0x18) & 0x04000000U) != 0);
    CHECK(read_packet({0x1b, 0}) && read_packet({0x1b, 2}));
    CHECK(read_packet({0x1d, 0, 1}) && read_packet({0x1d, 2, 2}));
    sw.Write32(0x28, 8); sw.Write32(0x28, 0);
    CHECK(read_packet({8}) && read_packet({0x1b, 0}));
    CHECK(read_packet({0x1d, 0, 2}) && read_packet({0x1d, 1, 1}));

    constexpr u32 ide = 0x35000000;
    const auto packet = [&](std::array<u8, 12> p) {
        bus.Write8(ide + 8, 18); bus.Write8(ide + 10, 0); bus.Write8(ide + 14, 0xa0);
        for (unsigned i = 0; i < p.size(); i += 2) bus.Write16(ide, ReadBe16(p.data() + i));
    };
    machine.SystemCde().Write32(0x418, 0xffffffffU);
    machine.SystemCde().Write32(0x604, 0x1ffU);
    machine.EjectDisc();
    CHECK((machine.SystemCde().Read32(0x204) & 0x104U) == 0);
    CHECK((machine.SystemCde().Read32(0x18) & 0x04000000U) == 0);
    CHECK((bus.Read8(0x3f800000) & 0x40U) == 0); // no unsolicited idle INTRQ
    packet({0}); CHECK((bus.Read8(ide + 2) >> 4U) == 6);
    packet({3, 0, 0, 0, 18});
    std::array<u8, 18> sense{};
    for (unsigned i = 0; i < sense.size(); i += 2) WriteBe16(sense.data() + i, bus.Read16(ide));
    CHECK(sense[2] == 6 && sense[12] == 0x28);
    packet({0}); CHECK((bus.Read8(ide + 2) >> 4U) == 2);
    machine.InsertDisc(disc);
    packet({0}); CHECK((bus.Read8(ide + 2) >> 4U) == 6);
    packet({0}); CHECK((bus.Read8(ide + 14) & 1U) == 0);
    // Replacement aborts an in-flight data phase.
    packet({0x28, 0, 0, 0, 0, 0, 0, 0, 1});
    CHECK(bus.Read8(ide + 0x1c) & 8U);
    machine.EjectDisc(); CHECK((bus.Read8(ide + 0x1c) & 8U) == 0);

    auto replacement = std::make_shared<DiscImage>();
    bytes.fill(0x33); CHECK(replacement->Assign(bytes));
    machine.InsertDisc(replacement);
    packet({0}); // acknowledge medium changed
    packet({0x28, 0, 0, 0, 0, 0, 0, 0, 1});
    CHECK(bus.Read16(ide) == 0x3333);
    for (unsigned i = 1; i < 1024; ++i) bus.Read16(ide);
    CHECK((bus.Read8(ide + 14) & 1U) == 0);

    Machine arcade({HardwareProfile::KonamiArcade});
    arcade.Board().SetArcadeSioPeer([](u16 tx) { return static_cast<u16>(tx ^ 0xffffU); });
    arcade.Bus().Write16(0x37c0001e, 0x1234);
    CHECK(arcade.Bus().Read16(0x37c0001e) == 0xedcb);
    arcade.Board().SetArcadeSioPeer({});
    arcade.Bus().Write8(0x37c0001e, 0x56);
    CHECK(arcade.Bus().Read16(0x37c0001e) == 0x56cb);
    CHECK(arcade.Bus().Read16(0x37c00010) == 0);
    arcade.Reset(); CHECK(arcade.Bus().Read16(0x37c0001e) == 0);
    std::cout << "Media and peripheral tests passed\n";
}
