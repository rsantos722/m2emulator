#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include "m2/machine/machine.h"

#define CHECK(condition) do { if (!(condition)) { std::cerr << "Failed at " << __LINE__ << ": " #condition "\n"; return EXIT_FAILURE; } } while (false)

int main() {
    namespace fs = std::filesystem;
    struct TemporaryDirectory {
        fs::path path = fs::temp_directory_path() / ("m2-host-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        TemporaryDirectory() { fs::create_directories(path); }
        ~TemporaryDirectory() { std::error_code ec; fs::remove_all(path, ec); }
    } temp;
    fs::create_directory(temp.path / "sub");
    { std::ofstream file(temp.path / "sample", std::ios::binary); file << std::string(8192, 'a') << "tail"; }
    m2::Machine machine;
    machine.SetHostFsRoot(temp.path);
    auto& bus = machine.Bus();
    constexpr m2::u32 info = 0x407fff00, send = 0x40001000, recv = 0x40001100, data = 0x40002000, name = 0x40005000;
    bus.Write32(info, 0xe36ca3c8);
    bus.Write32(info + 16, recv);
    bus.Write32(info + 24, send);
    const auto request = [&](m2::u8 unit, m2::u8 cmd, m2::u32 token, m2::u32 offset, m2::u32 length, std::string text = "") {
        std::fill_n(bus.SdramPointer(send, 32), 32, m2::u8{0});
        bus.Write8(recv, 0);
        bus.Write8(send, 1); bus.Write8(send + 1, unit); bus.Write8(send + 2, cmd);
        bus.Write32(send + 4, name); bus.Write32(send + 8, static_cast<m2::u32>(text.size() + 1));
        std::copy(text.begin(), text.end(), bus.SdramPointer(name, text.size() + 1));
        bus.Write8(name + static_cast<m2::u32>(text.size()), 0);
        bus.Write32(send + 12, data); bus.Write32(send + 16, length);
        bus.Write32(send + 20, offset); bus.Write32(send + 24, token); bus.Write32(send + 28, 0x12345678);
        machine.DebugBridge().Write32(0x34, 0x00818000);
        machine.DebugBridge().AdvanceCycles(4096);
    };
    request(2, 0, 0, 0, 32);
    CHECK(bus.Read32(recv + 4) == 0);
    CHECK(std::string(reinterpret_cast<const char*>(bus.SdramPointer(data, 7))) == "remote");
    const auto root = bus.Read32(recv + 12);
    CHECK(root != 0 && bus.Read32(recv + 28) == 0x12345678);
    request(2, 7, root, 1, 80);
    CHECK(bus.Read32(recv + 4) == 0 && bus.Read32(data + 16) == 8196);
    request(2, 7, root, 3, 80);
    CHECK(bus.Read32(recv + 4) != 0);
    request(2, 12, root, 0, 104);
    CHECK(bus.Read32(recv + 4) == 0 && bus.Read32(recv + 8) == 104);
    CHECK(bus.Read32(data + 84) == 2048);
    request(2, 6, root, 0, 80, "sample");
    CHECK(bus.Read32(recv + 4) == 0 && bus.Read32(data + 12) == 2048);
    request(2, 1, root, 0, 0, "sample");
    CHECK(bus.Read32(recv + 4) == 0);
    const auto file = bus.Read32(recv + 12);
    request(2, 11, file, 0, 68);
    CHECK(bus.Read32(data + 8) == 2048 && bus.Read32(data + 12) == 5);
    CHECK(0x11000U % bus.Read32(data + 8) == 0); // EZFlix mad.stream
    request(2, 9, file, 4, 2048);
    CHECK(bus.Read32(recv + 4) == 0 && bus.Read32(recv + 8) == 4);
    CHECK(bus.Read8(data) == 't' && bus.Read8(data + 4) == 0);
    request(2, 10, file, 0, 0);
    CHECK((bus.Read32(recv + 4) & 0xff) == 12);
    request(2, 1, root, 0, 0, "../");
    CHECK(bus.Read32(recv + 4) != 0);
    std::error_code ec;
    fs::create_directory_symlink(temp.path.parent_path(), temp.path / "escape", ec);
    if (!ec) { request(2, 1, root, 0, 0, "escape"); CHECK(bus.Read32(recv + 4) != 0); }
    request(2, 2, file, 0, 0);
    CHECK(bus.Read32(recv + 4) == 0);
    request(2, 9, file, 0, 1);
    CHECK(bus.Read32(recv + 4) != 0);
    request(6, 0, 0, 0, 32);
    CHECK(bus.Read8(send) == 0 && bus.Read8(recv) == 0);
    // A pending console read releases the send channel for filesystem requests.
    request(2, 7, root, 2, 80);
    CHECK(bus.Read32(recv + 4) == 0);
    machine.QueueConsoleCommand("echo hello");
    machine.DebugBridge().AdvanceCycles(64);
    CHECK(bus.Read8(recv + 1) == 2); // unread FS reply cannot be overwritten
    bus.Write8(recv, 0);
    machine.DebugBridge().AdvanceCycles(64);
    CHECK(bus.Read8(recv) == 1 && bus.Read8(recv + 1) == 6);
    CHECK(bus.Read32(recv + 8) == 10 && bus.Read32(recv + 28) == 0x12345678);
    CHECK(std::string(reinterpret_cast<const char*>(bus.SdramPointer(data, 10)), 10) == "echo hello");
    machine.QueueConsoleCommand("second");
    request(6, 0, 0, 0, 32);
    CHECK(bus.Read32(recv + 8) == 6);
    // With no exported directory the advertised debugger service has an empty
    // read-only host volume. It is not the remote boot volume sought by DIPIR.
    machine.SetHostFsRoot({});
    request(2, 0, 0, 0, 32);
    CHECK(bus.Read8(send) == 0 && bus.Read8(recv) == 1);
    CHECK(bus.Read32(recv + 4) == 0 && bus.Read32(recv + 8) == 5);
    CHECK(std::string(reinterpret_cast<const char*>(bus.SdramPointer(data, 5))) == "host");
    const auto empty_root = bus.Read32(recv + 12);
    CHECK(empty_root != 0 && bus.Read32(recv + 28) == 0x12345678);
    request(2, 11, empty_root, 0, 68);
    CHECK(bus.Read32(recv + 4) == 0 && bus.Read32(data + 48) == 0x2b);
    request(2, 12, empty_root, 0, 104);
    CHECK(bus.Read32(recv + 4) == 0);
    CHECK(std::string(reinterpret_cast<const char*>(bus.SdramPointer(data + 44, 5))) == "host");
    request(2, 1, empty_root, 0, 0, "System.m2");
    CHECK(bus.Read32(recv + 4) != 0); // never expose a process-relative host path
    request(2, 1, empty_root, 0, 0, "../../");
    CHECK(bus.Read32(recv + 4) != 0);
    request(2, 10, empty_root, 0, 0);
    CHECK((bus.Read32(recv + 4) & 255U) == 12);
    request(2, 7, empty_root, 1, 80);
    CHECK(bus.Read32(recv + 4) != 0 && bus.Read32(recv + 8) == 0);
    // Preserve packet identity and do not overwrite an unread receive packet.
    bus.Write8(send, 1); bus.Write8(send + 1, 2); bus.Write8(send + 2, 7);
    bus.Write32(send + 28, 0x87654321);
    machine.DebugBridge().Write32(0x34, 0x00818000);
    machine.DebugBridge().AdvanceCycles(4096);
    CHECK(bus.Read8(send) == 1 && bus.Read32(recv + 28) == 0x12345678);
    bus.Write8(recv, 0);
    machine.DebugBridge().AdvanceCycles(64);
    CHECK(bus.Read8(send) == 0 && bus.Read32(recv + 28) == 0x87654321);
    CHECK(bus.Read32(recv + 4) != 0 && bus.Read32(recv + 8) == 0);
    request(2, 16, empty_root, 0, 0);
    CHECK(bus.Read32(recv + 4) == 0);
    request(2, 0, 0, 1, 32); // end of DIPIR's volume enumeration
    CHECK(bus.Read32(recv + 4) != 0);
    machine.Reset();
    request(2, 7, root, 1, 80);
    CHECK(bus.Read32(recv + 4) != 0);
    return EXIT_SUCCESS;
}
