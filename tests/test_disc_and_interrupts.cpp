#include <cstdlib>
#include <bit>
#include <fstream>
#include <iostream>
#include <vector>
#include "m2/machine/machine.h"
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; return EXIT_FAILURE; } } while (0)
int main() {
    using namespace m2;
    auto disc = std::make_shared<DiscImage>();
    std::vector<u8> bytes(4096);
    for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<u8>(i);
    CHECK(!disc->Assign({}));
    CHECK(!disc->Assign(std::span<const u8>(bytes).first(2049)));
    CHECK(disc->Assign(bytes));
    CHECK(disc->SectorCount() == 2);
    const std::filesystem::path fixture = "test-disc-image.synthetic";
    { std::ofstream file(fixture, std::ios::binary); file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())); }
    DiscImage loaded; std::string error;
    const bool loaded_ok = loaded.Load(fixture, error);
    CHECK(loaded_ok && error.empty() && loaded.SectorCount() == 2);
    std::vector<u8> streamed(2048);
    CHECK(loaded.ReadSector(1, streamed) && streamed[17] == 17);
    CHECK(loaded.Assign(bytes)); // close the stream before deleting the fixture (Windows)
    CHECK(std::filesystem::remove(fixture));
    CHECK(!loaded.Load(fixture, error) && !error.empty());
    std::vector<u8> sector(2048, 0);
    CHECK(disc->ReadSector(1, sector));
    CHECK(sector[17] == 17);
    CHECK(!disc->ReadSector(2, sector));
    CHECK(!disc->ReadSector(0, std::span<u8>(sector).first(2047)));
    Machine m;
    m.MountDisc(disc);
    auto& cd = m.SystemCde();
    CHECK(cd.Read32(0x2a0) == 8); // Empty Microcard slot
    for (const u32 b : {0x83U, 0U, 0U, 0U, 0U, 0U, 0U}) cd.Write32(0x28, b);
    CHECK((cd.Read32(0x18) & 0x38) == 0x38);
    CHECK(cd.Read32(0x2c) == 0x183);
    for (unsigned i = 1; i < 12; ++i) CHECK((cd.Read32(0x2c) & 0x100) != 0);
    CHECK(cd.Read32(0x2c) == 0);
    cd.Write32(0x418, 0x18); cd.Write32(0x28, 0x180);
    CHECK((cd.Read32(0x18) & 0x18) == 0);
    cd.Write32(0x308, 0x40001000); cd.Write32(0x30c, 2344);
    cd.Write32(0x318, 0x40002000); cd.Write32(0x31c, 2344);
    cd.Write32(0x300, 0xc0);
    cd.Write32(0x28, 8); cd.Write32(0x28, 3);
    cd.AdvanceCycles(444444);
    CHECK((cd.Read32(0x18) & 0x400) != 0);
    CHECK(m.Bus().Read32(0x40001000) == 0x00020001);
    CHECK(m.Bus().Read32(0x40001004) == 0x00010203);
    CHECK(m.Bus().Read32(0x40001924) == 0x00020001);
    CHECK(cd.Read32(0x308) == 0x40002000);
    cd.Write32(0x418, 0x400);
    cd.AdvanceCycles(444444);
    CHECK(m.Bus().Read32(0x40002000) == 0x00020101);
    CHECK((cd.Read32(0x300) & 0x80) == 0);
    cd.Write32(0x700, 0xffffffff);
    CHECK(cd.Read32(0x300) == 0);
    // Debugger HOST_CD mailbox: mount, sector read, and rejected out-of-range read.
    constexpr u32 info = 0x407fff00, request = 0x40003000, reply = 0x40003100;
    m.Bus().Write32(info, 0xe36ca3c8);
    m.Bus().Write32(info + 0x10, reply); m.Bus().Write32(info + 0x18, request);
    auto send = [&]() {
        m.Bus().Write8(request, 1); m.Bus().Write8(reply, 0);
        m.DebugBridge().Write32(0x34, 0x00818000);
        m.DebugBridge().AdvanceCycles(4095);
        if (m.Bus().Read8(request) != 1 || m.Bus().Read8(reply) != 0) std::abort();
        m.DebugBridge().AdvanceCycles(1);
    };
    m.Bus().Write8(request, 1); m.Bus().Write8(request + 1, 5); m.Bus().Write8(request + 2, 0);
    send();
    CHECK(m.Bus().Read8(request) == 0 && m.Bus().Read8(reply) == 1);
    CHECK(m.Bus().Read32(reply + 4) == 0);
    CHECK(m.Bus().Read32(reply + 8) == 2 && m.Bus().Read32(reply + 12) == 2048);
    m.Bus().Write8(request + 2, 1);
    m.Bus().Write32(request + 12, 0x40004000); m.Bus().Write32(request + 16, 2048);
    m.Bus().Write32(request + 20, 1); m.Bus().Write32(request + 28, 0x12345678);
    send();
    CHECK(m.Bus().Read32(reply + 4) == 0 && m.Bus().Read32(reply + 8) == 2048);
    CHECK(m.Bus().Read32(reply + 28) == 0x12345678);
    CHECK(m.Bus().Read32(0x40004000) == 0x00010203);
    m.Bus().Write32(request + 20, 2); send();
    CHECK(m.Bus().Read32(reply + 4) == 0xffffffff);
    m.Bus().Write8(request + 1, 2); send(); // no host filesystem attached
    CHECK((m.Bus().Read32(reply + 4) & 0x80000000U) != 0);
    // CDE mask, BDA mask, external exception, and source deassertion.
    cd.Write32(0x1c, 0x400);
    m.Bulldog().Write32(0x10040, 8);
    auto& cpu = m.MasterCpu().MutableState();
    cpu.pc = 0x40000000; cpu.msr = 0x8000;
    m.RunCycles(1);
    CHECK(cpu.external_irq_pending);
    CHECK(cpu.pc == 0x500);
    CHECK(cpu.srr0 == 0x40000000);
    cd.Write32(0x418, 0x400);
    m.RunCycles(1);
    CHECK(!cpu.external_irq_pending);
    cd.Write32(0x220, 0x19a1e); // one-wire reset
    cd.Write32(0x418, 0x100000); // kernel's workaround clears stale ready
    cd.AdvanceCycles(511);
    CHECK((cd.Read32(0x18) & 0x100000) == 0);
    cd.AdvanceCycles(1);
    CHECK((cd.Read32(0x18) & 0x100000) != 0 && cd.Read32(0x224) == 1);
    // VDU comparator raises each corresponding latched BDA source.
    auto& vdu = m.Bulldog().VideoUnit();
    vdu.Write32(4, 0x80108020); vdu.Write32(0x34, 0);
    vdu.AdvanceCycles(4237);
    CHECK((m.Bulldog().Read32(0x10050) & 0x01000000) != 0);
    vdu.AdvanceCycles(4237);
    CHECK((m.Bulldog().Read32(0x10050) & 0x00800000) != 0);
    // Unaligned integer accesses used by the ROM memcpy implementation.
    cpu.pc = 0x40000000; cpu.msr = 0; cpu.gpr[4] = 0x40001005;
    m.Bus().Write32(cpu.pc, 0x80640000); // lwz r3,0(r4)
    m.MasterCpu().Step();
    CHECK(cpu.gpr[3] == 0x01020304);
    m.Bus().Write32(cpu.pc, 0x90640000); // stw r3,0(r4)
    cpu.gpr[3] = 0x12345678;
    m.MasterCpu().Step();
    CHECK(m.Bus().Read32(0x40001005) == 0x12345678);
    cpu.msr = 0x0080c000;
    m.Bus().Write32(cpu.pc, 0x7c0004a8); // esa
    m.MasterCpu().Step();
    CHECK(cpu.esasrr == 13 && cpu.msr == 0x00400000);
    m.Bus().Write32(cpu.pc, 0x7c0004e8); // dsa
    m.MasterCpu().Step();
    CHECK(cpu.msr == 0x0080c000);
    cpu.msr = 0x2000; cpu.gpr[4] = 0x40005000;
    cpu.fpr[3] = std::bit_cast<float>(0x12345678U);
    m.Bus().Write32(cpu.pc, (31U << 26U) | (3U << 21U) | (4U << 16U) | (983U << 1U));
    m.MasterCpu().Step();
    CHECK(m.Bus().Read32(0x40005000) == 0x12345678);
    // Slave completion requests are injected through PB ERRSTAT, then cleared
    // by the master's ServiceMasterExceptions through its +0x400 alias.
    m.Bulldog().Write32(0x10060, 0xffffffffU);
    CHECK((m.Bulldog().Read32(0x10050) & 1U) == 0);
    m.Bulldog().Write32(0x10040, 1U);
    m.Bulldog().Write32(0x10060, 1U, CpuId::Slave);
    CHECK((m.Bulldog().Read32(0x10050) & 1U) != 0);
    CHECK(m.Bulldog().Read32(0x10060) == 1U);
    cpu.pc = 0x40000000; cpu.msr = 0x8000;
    m.RunCycles(1); CHECK(cpu.external_irq_pending && cpu.pc == 0x500);
    m.Bulldog().Write32(0x10460, 1U);
    m.RunCycles(1); CHECK(!cpu.external_irq_pending);
    CHECK((m.Bulldog().Read32(0x10050) & 1U) == 0);
    // A software-source acknowledge does not dismiss a still-asserted device.
    m.Bulldog().RaiseInterrupt(0x100U);
    m.Bulldog().Write32(0x10460, 0x100U);
    CHECK((m.Bulldog().Read32(0x10050) & 0x100U) != 0);
    m.Bulldog().ClearInterrupt(0x100U);
    auto& slave = m.SlaveCpu().MutableState();
    slave.pc = 0x40005000; slave.msr = 0x8000;
    m.Bulldog().Write32(0x20004, 0x00c00000); // GPIO3 output low
    m.RunCycles(1);
    CHECK(slave.external_irq_pending && slave.pc == 0x500 && slave.srr0 == 0x40005000);
    m.Bulldog().Write32(0x20004, 0x00e00000); // GPIO3 output high
    m.RunCycles(1);
    CHECK(!slave.external_irq_pending);
    return EXIT_SUCCESS;
}
