#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <iostream>

#include "m2/machine/machine.h"

#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; return EXIT_FAILURE; } } while (0)

int main() {
    using namespace m2;
    Machine machine({HardwareProfile::KonamiArcade});
    auto& bus = machine.Bus();
    constexpr PhysAddr io = 0x37e00000, ide = 0x3f000000, timekeeper = 0x36c00000;
    constexpr PhysAddr rtc = timekeeper + 0x1ff8 * 2;
    constexpr PhysAddr eeprom = 0x37400000;
    constexpr u32 clock = 66666667;

    CHECK(bus.Read32(0x04000280) == 0x63659000);
    CHECK(bus.Read32(0x04000204) == 0x80);
    CHECK(bus.Read32(mem::kWhoAmIBase, CpuId::Slave) == 0xc0000000);
    machine.SetArcadeDips(0x7d, false);
    CHECK(bus.Read16(io + 4) == 0x7d && bus.Read16(mem::kWhoAmIBase, CpuId::Slave) == 0x8000);
    CHECK(bus.Read32(mem::kBdaMctlBase) == 0x4800);
    CHECK(machine.CurrentFramebuffer().width == 512 && machine.CurrentFramebuffer().height == 384);
    auto& vdu = machine.Bulldog().VideoUnit();
    vdu.Write32(0x34, 0);
    vdu.Write32(4, 384U << 20U);
    vdu.AdvanceCycles(machine.CyclesPerFrame());
    CHECK(vdu.CurrentLine() == 0 && vdu.FieldParity() == 0);
    CHECK((vdu.Read32(4) & 0x80000000U) != 0);
    CHECK(bus.Read32(io + 8) == 0xffffffff);
    machine.SetArcadeInputs({true, true, true, true});
    machine.SetControlPadState(0, ControlPadButtons::Up | ControlPadButtons::B);
    machine.SetControlPadState(1, ControlPadButtons::Right | ControlPadButtons::Start);
    CHECK(bus.Read16(io + 6) == 0x1dec);
    CHECK(bus.Read16(io + 8) == 0x7ddb);
    CHECK(bus.Read16(io + 12) == 0xfffb);
    constexpr PhysAddr gun = 0x37a00020;
    CHECK(bus.Read16(gun + 0x10) == 0xffff);
    machine.SetArcadeGun(0, {0x123, 0x145, true});
    machine.SetArcadeGun(1, {0x101, 0x112, false});
    machine.SetArcadeGun(2, {300, 300, true});
    CHECK(bus.Read32(gun) == 0x23010101);
    CHECK(bus.Read32(gun + 8) == 0x45011201);
    CHECK(bus.Read32(gun + 4) == 0x0000ffff);
    CHECK(bus.Read16(gun + 0x10) == 0xfeff);
    machine.SetArcadeGun(0, {511, 100, true});
    machine.SetArcadeGun(1, {256, 100, false, true});
    CHECK(bus.Read32(gun) == 0 && bus.Read32(gun + 8) == 0);
    CHECK(bus.Read16(gun + 0x10) == 0xdeff);
    machine.SetArcadeGun(0, {256, 0, false});
    CHECK(bus.Read16(gun) == 1 && bus.Read16(gun + 0x10) == 0xcfff);
    machine.SetArcadeGun(0, {256, 0, false, true});
    CHECK(bus.Read16(gun) == 0 && bus.Read16(gun + 0x10) == 0xdeff);
    machine.SetArcadeDips(0x7d, true);
    CHECK(bus.Read16(gun + 0x10) == 0xfcff);
    machine.SetArcadeGun(0, {600, 240, true});
    CHECK(bus.Read16(gun) == 0);
    machine.SetArcadeGun(0, {600, 239, false});
    CHECK(bus.Read16(gun) == 0x5802 && bus.Read16(gun + 8) == 0xef00);
    bus.Write8(0x37c0001e, 0x67);
    bus.Write8(0x37c0001f, 0x89);
    CHECK(bus.Read16(0x37c0001e) == 0x6789);

    std::array<u8, 128> serial{};
    serial[126] = 0xa7;
    serial[127] = 0x81;
    serial[0] = 0x12;
    serial[1] = 0x34;
    CHECK(machine.Board().LoadArcadeMemory(ArcadeMemory::Eeprom, serial));
    const auto pulse = [&](u16 data, unsigned bits) {
        for (unsigned left = bits; left > 0; --left) {
            const u16 pins = static_cast<u16>(0x80U | (((data >> (left - 1)) & 1U) << 5U));
            bus.Write16(eeprom, pins);
            bus.Write16(eeprom, static_cast<u16>(pins | 0x40U));
        }
    };
    const auto read_word = [&] {
        u16 word = 0;
        for (unsigned i = 0; i < 16; ++i) {
            pulse(0, 1);
            word = static_cast<u16>((u32{word} << 1U) | ((bus.Read16(io + 6) >> 8U) & 1U));
        }
        return word;
    };
    pulse(0x1bf, 9); // READ address 63, then sequential wrap to address 0
    CHECK((bus.Read16(io + 6) & 0x100) == 0);
    CHECK(read_word() == 0xa781 && read_word() == 0x1234);
    bus.Write16(eeprom, 0);
    pulse(0x140, 9); // Discard WRITE until EWEN is received.
    pulse(0x2468, 16);
    bus.Write16(eeprom, 0);
    CHECK(machine.Board().ArcadeMemoryImage(ArcadeMemory::Eeprom)[0] == 0x12);
    pulse(0x130, 9); // EWEN
    bus.Write16(eeprom, 0);
    pulse(0x140, 9);
    pulse(0x2468, 16);
    bus.Write16(eeprom, 0);
    pulse(0x180, 9);
    CHECK(read_word() == 0x2468);
    bus.Write16(eeprom, 0);
    pulse(0x1c0, 9); // ERASE address 0
    bus.Write16(eeprom, 0);
    CHECK(ReadBe16(machine.Board().ArcadeMemoryImage(ArcadeMemory::Eeprom).data()) == 0xffff);

    std::array<u8, 8192> nvram{};
    constexpr std::array<u8, 8> leap_day{0, 0x59, 0x59, 0x23, 4, 0x29, 2, 0x24};
    std::copy(leap_day.begin(), leap_day.end(), nvram.end() - 8);
    CHECK(machine.Board().LoadArcadeMemory(ArcadeMemory::Timekeeper, nvram));
    bus.Write32(timekeeper, 0xa5005a00);
    CHECK(bus.Read32(timekeeper) == 0xa5005a00);
    CHECK(bus.Read8(timekeeper + 1) == 0 && bus.Read8(timekeeper + 2) == 0x5a);
    bus.Write8(rtc, 0x40);
    machine.Board().AdvanceCycles(clock, clock);
    CHECK(bus.Read8(rtc + 2) == 0x59);
    bus.Write8(rtc, 0);
    CHECK(bus.Read8(rtc + 2) == 0 && bus.Read8(rtc + 6) == 0);
    CHECK(bus.Read8(rtc + 10) == 1 && bus.Read8(rtc + 12) == 3);
    bus.Write8(rtc, 0x80);
    bus.Write16(rtc + 2, 0x9000); // Oscillator stop, 10 seconds
    bus.Write8(rtc, 0);
    machine.Board().AdvanceCycles(clock, clock);
    CHECK(bus.Read8(rtc + 2) == 0x90);
    machine.Reset();
    CHECK(bus.Read32(timekeeper) == 0xa5005a00 && bus.Read8(rtc + 2) == 0x90);
    CHECK(ReadBe16(machine.Board().ArcadeMemoryImage(ArcadeMemory::Eeprom).data() + 126) == 0xa781);

    constexpr PhysAddr ctl = 0x37600000;
    CHECK(bus.Read16(ide + 8) == 0x14ff && bus.Read16(ide + 10) == 0xebff);
    bus.Write16(ide + 14, 0xa100);
    CHECK((bus.Read16(io + 6) & 0x2000U) && bus.Read8(ide + 28) == 0x48);
    CHECK(bus.Read8(ide + 15) == 0xff && (bus.Read16(io + 6) & 0x2000U));
    CHECK(bus.Read16(ide + 14) == 0x48ff && !(bus.Read16(io + 6) & 0x2000U));
    CHECK(bus.Read16(ide) == 0x8085);
    bus.Write16(ctl, 0);
    CHECK(bus.Read16(ide + 14) == 0xffff);
    bus.Write16(ctl, 0x8000);
    CHECK(bus.Read8(ide + 14) == 0x40);
    return EXIT_SUCCESS;
}
