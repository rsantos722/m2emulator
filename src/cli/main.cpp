#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string_view>
#include <string>
#include <vector>

#include "m2/machine/machine.h"
#include "m2/media/boot_rom.h"

namespace {

void PrintUsage() {
    std::cout
        << "m2emu-cli " << M2EMU_VERSION << " (headless 3DO M2/M2X emulator runner)\n"
        << "Usage: m2emu-cli [options]\n"
        << "  --profile <consumer|devkit|konami|kiosk>  Hardware profile (default: consumer)\n"
        << "  --rom <path>                              Path to Boot ROM image (1-2 MiB)\n"
        << "  --disc <path>                             ISO-2048 disc image\n"
        << "  --dbinfo <path>                           Optional DebuggerInfo blob (e.g. dbinfo.flash)\n"
        << "  --remote <dir>                            Read-only /remote host filesystem\n"
        << "  --cmd <line>                              Queue shell command (repeatable)\n"
        << "  --frames <N>                              Frames to execute (default: 1)\n"
        << "  --dump-frame <path.ppm>                    Write final framebuffer as binary PPM\n"
        << "  --steps <N>                               Execute N CPU cycles instead of frames\n"
        << "  --diag-port                               Simulate diagnostic serial terminal attached\n"
        << "  --trace-mmio                              Log MMIO reads and writes to stderr\n"
        << "  --version                                 Print version and exit\n"
        << "  --help                                    Show this help\n";
}

bool ParseProfile(std::string_view text, m2::HardwareProfile& out) {
    if (text == "consumer" || text == "fz35s") {
        out = m2::HardwareProfile::ConsumerFZ35S;
        return true;
    }
    if (text == "devkit") {
        out = m2::HardwareProfile::DevKit16MB;
        return true;
    }
    if (text == "konami" || text == "arcade") {
        out = m2::HardwareProfile::KonamiArcade;
        return true;
    }
    if (text == "kiosk" || text == "m2x") {
        out = m2::HardwareProfile::KioskM2X;
        return true;
    }
    return false;
}

bool LoadSmallFile(const std::filesystem::path& path, std::vector<m2::u8>& out) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return false;
    }
    const std::streamoff size = file.tellg();
    if (size <= 0 || size > 4096) {
        return false;
    }
    out.resize(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(out.data()), size));
}

}  // namespace

int main(int argc, char** argv) {
    m2::MachineConfig config{};
    std::filesystem::path rom_path;
    std::filesystem::path dbinfo_path;
    std::filesystem::path disc_path;
    std::filesystem::path dump_path;
    std::filesystem::path remote_path;
    std::vector<std::string> commands;
    m2::u64 frames_to_run = 1;
    m2::u64 steps_to_run = 0;
    bool use_steps = false;
    bool diag_port = false;
    bool trace_mmio = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            PrintUsage();
            return EXIT_SUCCESS;
        }
        if (arg == "--version") {
            std::cout << "m2emu-cli " << M2EMU_VERSION << "\n";
            return EXIT_SUCCESS;
        }
        if (arg == "--profile" && (i + 1) < argc) {
            if (!ParseProfile(argv[++i], config.profile)) {
                std::cerr << "Unknown profile: " << argv[i] << "\n";
                return EXIT_FAILURE;
            }
            continue;
        }
        if (arg == "--rom" && (i + 1) < argc) {
            rom_path = argv[++i];
            continue;
        }
        if (arg == "--remote" && (i + 1) < argc) { remote_path = argv[++i]; continue; }
        if (arg == "--cmd" && (i + 1) < argc) { commands.emplace_back(argv[++i]); continue; }
        if (arg == "--dump-frame" && (i + 1) < argc) { dump_path = argv[++i]; continue; }
        if (arg == "--disc" && (i + 1) < argc) { disc_path = argv[++i]; continue; }
        if (arg == "--dbinfo" && (i + 1) < argc) {
            dbinfo_path = argv[++i];
            continue;
        }
        if (arg == "--frames" && (i + 1) < argc) {
            frames_to_run = static_cast<m2::u64>(std::strtoull(argv[++i], nullptr, 10));
            continue;
        }
        if (arg == "--steps" && (i + 1) < argc) {
            steps_to_run = static_cast<m2::u64>(std::strtoull(argv[++i], nullptr, 10));
            use_steps = true;
            continue;
        }
        if (arg == "--diag-port") {
            diag_port = true;
            continue;
        }
        if (arg == "--trace-mmio") {
            trace_mmio = true;
            continue;
        }
        std::cerr << "Unrecognized argument: " << arg << "\n";
        PrintUsage();
        return EXIT_FAILURE;
    }

    m2::Machine machine(config);
    machine.SetConsoleCallback([](std::string_view text) {
        for (char c : text) {
            std::cout.put(c == '\r' ? '\n' : c);
        }
        std::cout.flush();
    });
    if (diag_port) {
        machine.SystemCde().SetDiagPortConnected(true);
    }

    if (!rom_path.empty()) {
        const auto rom = m2::LoadBootRomFile(rom_path);
        if (!rom.ok) {
            std::cerr << rom.error << "\n";
            return EXIT_FAILURE;
        }
        machine.LoadBootRom(rom.bytes);
    }

    if (!dbinfo_path.empty()) {
        std::vector<m2::u8> dbinfo;
        if (!LoadSmallFile(dbinfo_path, dbinfo)) {
            std::cerr << "Failed to load dbinfo file: " << dbinfo_path.string() << "\n";
            return EXIT_FAILURE;
        }
        machine.LoadDebugInfo(dbinfo);
    }

    if (!disc_path.empty()) {
        auto disc = std::make_shared<m2::DiscImage>();
        std::string error;
        if (!disc->Load(disc_path, error)) { std::cerr << error << "\n"; return EXIT_FAILURE; }
        machine.MountDisc(std::move(disc));
    }
    if (!remote_path.empty()) {
        std::error_code error;
        if (!std::filesystem::is_directory(remote_path, error)) {
            std::cerr << "Invalid remote directory: " << remote_path << "\n";
            return EXIT_FAILURE;
        }
        machine.SetHostFsRoot(remote_path);
    }
    for (auto& command : commands) machine.QueueConsoleCommand(std::move(command));
    if (trace_mmio) {
        machine.Bus().SetMmioTraceCallback(
            [](m2::CpuId cpu, m2::PhysAddr addr, m2::u32 value, m2::u8 width, bool is_write) {
                std::cerr << "[MMIO][" << (cpu == m2::CpuId::Master ? 'M' : 'S') << "] "
                          << (is_write ? "W" : "R") << static_cast<int>(width * 8U) << " 0x"
                          << std::hex << std::setw(8) << std::setfill('0') << addr
                          << (is_write ? " <- 0x" : " -> 0x") << std::setw(8) << value << std::dec
                          << "\n";
            });
    }

    if (use_steps) {
        machine.RunCycles(steps_to_run);
    } else {
        for (m2::u64 f = 0; f < frames_to_run; ++f) {
            machine.RunFrame();
        }
    }

    if (!dump_path.empty()) {
        machine.Bulldog().VideoUnit().RenderFrame();
        const auto fb = machine.CurrentFramebuffer();
        std::ofstream out(dump_path, std::ios::binary);
        out << "P6\n" << fb.width << ' ' << fb.height << "\n255\n";
        for (std::size_t i = 0; i < static_cast<std::size_t>(fb.width) * fb.height; ++i) {
            const auto color = fb.rgba8888[i];
            const char rgb[3]{static_cast<char>(color >> 16U), static_cast<char>(color >> 8U), static_cast<char>(color)};
            out.write(rgb, 3);
        }
        if (!out) { std::cerr << "Failed to write framebuffer: " << dump_path << "\n"; return EXIT_FAILURE; }
    }
    const auto& spec = machine.ProfileSpec();
    std::cout << "\nProfile: " << spec.name << " (" << (spec.sdram_bytes / (1024U * 1024U))
              << " MiB SDRAM, " << (spec.dual_cpu ? "Dual" : "Single") << " PPC602)\n"
              << "Board:   " << machine.Board().Name() << "\n"
              << "Frames:  " << machine.FrameCount() << "\n"
              << "PC[M]:   0x" << std::hex << machine.MasterCpu().State().pc << std::dec << "\n";
    return EXIT_SUCCESS;
}
