#include <cstdlib>
#include <iostream>

#include "m2/bus/memory_map.h"
#include "m2/machine/machine.h"

#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; return EXIT_FAILURE; } } while (0)

int main() {
    using namespace m2;
    Machine machine;
    auto& bus = machine.Bus();
    auto& clock = machine.SystemCde().BatteryClock();
    constexpr auto rtc = mem::kBattClockBase;
    const auto pulse = [&] { bus.Write8(rtc + 2, 0); bus.Write8(rtc + 2, 1); };
    const auto shift_out = [&](u8 byte) {
        for (u32 i = 0; i < 8; ++i) {
            bus.Write8(rtc + 3, static_cast<u8>((byte >> i) & 1U));
            pulse();
        }
    };
    const auto write_reg = [&](u8 reg, u8 value, u32 repeat = 1U) {
        bus.Write8(rtc + 1, 0);
        bus.Write8(rtc, 0);
        for (u32 i = 0; i < repeat; ++i) shift_out(static_cast<u8>(reg | (value << 4U)));
        bus.Write8(rtc, 1);
        bus.Write8(rtc + 1, 1);
    };
    const auto read_reg = [&](u8 reg) {
        bus.Write8(rtc + 1, 1);
        bus.Write8(rtc, 0);
        shift_out(reg);
        u32 result = 0;
        for (u32 i = 0; i < 8; ++i) {
            pulse();
            result |= static_cast<u32>(bus.Read8(rtc + 3)) << i;
        }
        bus.Write8(rtc, 1);
        return result >> 4;
    };

    CHECK(read_reg(7) == 1 && read_reg(9) == 1 && read_reg(14) == 0);
    write_reg(15, 2);
    write_reg(14, 0xa);
    write_reg(15, 3);
    write_reg(14, 0xb);
    CHECK(read_reg(14) == 0xb && clock.BatteryRam()[14] == 0xab);
    machine.Reset();
    CHECK(read_reg(14) == 0);
    write_reg(15, 2);
    CHECK(read_reg(14) == 0xa);

    // Reproduce the Batt folio's reset followed by increment commands.
    write_reg(15, 0);
    write_reg(13, 3);
    for (u8 i = 0; i < 13; ++i) write_reg(i, 0);
    clock.AdvanceCycles(100, 100);
    CHECK(read_reg(0) == 0);
    write_reg(13, 1);
    write_reg(9, 0); // February
    write_reg(8, 0, 2);
    write_reg(7, 0, 8); // 29th
    write_reg(4, 0, 23);
    write_reg(3, 0, 5);
    write_reg(2, 0, 9);
    write_reg(1, 0, 5);
    write_reg(0, 0, 9);
    CHECK(read_reg(7) == 9 && read_reg(8) == 2 && read_reg(9) == 2);
    CHECK(read_reg(4) == 3 && read_reg(5) == 2);
    clock.AdvanceCycles(99, 100);
    CHECK(read_reg(0) == 9);
    clock.AdvanceCycles(1, 100);
    CHECK(read_reg(0) == 0 && read_reg(1) == 0 && read_reg(4) == 0 && read_reg(5) == 0);
    CHECK(read_reg(7) == 1 && read_reg(8) == 0 && read_reg(9) == 3);
    machine.Reset();
    CHECK(read_reg(9) == 3 && clock.BatteryRam()[14] == 0xab);

    constexpr auto rws = mem::kCdeBase + 0x290;
    constexpr auto wob = mem::kCdeBase + 0x298;
    constexpr auto wo = mem::kCdeBase + 0x29c;
    constexpr auto status = mem::kCdeBase + 0x2a0;
    const auto select = [&](u32 slot) { bus.Write32(wo, 0x40 | (slot << 2U)); };
    const auto command = [&](u8 cmd, u32 address, u32 size) {
        bus.Write32(wob, cmd);
        for (const u32 shift : {16U, 8U, 0U}) bus.Write32(wob, (address >> shift) & 255U);
        bus.Write32(wob, (size - 1U) >> 8U);
        bus.Write32(wob, (size - 1U) & 255U);
    };
    const auto read = [&] { return bus.Read32(rws); };
    auto& card = machine.SystemCde().Microslot();
    CHECK(bus.Read32(status) == 8);
    const std::array<u8, 2> icon{0xc2, 0xa5};
    card.Insert(icon);
    select(1);
    CHECK(bus.Read32(status) == 8);
    select(0);
    CHECK(bus.Read32(status) == 16);
    bus.Write32(wo, 0x80);
    CHECK(bus.Read32(status) == 48 && read() == 0);
    bus.Write32(wo, 0xa0);
    CHECK(read() == 1 && bus.Read32(status) == 0);
    command(1, 0x800000, 3);
    CHECK(read() == 0xc2 && read() == 0xa5 && read() == 0xff);
    CHECK(bus.Read32(status) == 0);
    command(0, 0, 128);
    for (int i = 0; i < 128; ++i) CHECK(read() == 0xff);

    // An interrupted flash page does not alter the backing media.
    command(0x80, 0, 128);
    bus.Write32(wob, 0);
    bus.Write32(rws, 0);
    CHECK(!card.Dirty() && card.Media()[0] == 0xff);
    command(0x80, 0, 128);
    for (u32 i = 0; i < 128; ++i) bus.Write32(wob, i);
    CHECK(card.Dirty());
    machine.Reset();
    CHECK(bus.Read32(status) == 8);
    select(0);
    command(0, 0, 128);
    for (u32 i = 0; i < 128; ++i) CHECK(read() == i);
    command(0x80, 0, 128);
    for (u32 i = 0; i < 128; ++i) bus.Write32(wob, 0xff);
    CHECK(card.Media()[0] == 0xff && card.Media()[127] == 0xff);
    command(0x80, 1, 128);
    CHECK(bus.Read32(status) == 16);
    bus.Write32(wo, 0xa0);
    CHECK(read() == 2);

    card.Insert(icon, StorageCard::MemoryType::Sram);
    select(0);
    command(1, 1, 1);
    CHECK(read() == 2);
    command(0x80, 1, 1);
    bus.Write32(wob, 0x42);
    command(0, 1, 1);
    CHECK(read() == 0x42);
    return EXIT_SUCCESS;
}
