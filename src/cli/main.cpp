#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string_view>

#include "m2/machine/machine.h"
#include "m2/media/boot_rom.h"

namespace {

void PrintUsage() {
    std::cout
        << "m2emu-cli " << M2EMU_VERSION << " (headless 3DO M2/M2X emulator runner)\n"
        << "Usage: m2emu-cli [options]\n"
        << "  --profile <consumer|devkit|konami|kiosk>  Hardware profile (default: consumer)\n"
        << "  --rom <path>                              Path to Boot ROM image (1-2 MiB)\n"
        << "  --frames <N>                              Frames to execute (default: 1)\n"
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

}  // namespace

int main(int argc, char** argv) {
    m2::MachineConfig config{};
    std::filesystem::path rom_path;
    m2::u64 frames_to_run = 1;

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
        if (arg == "--frames" && (i + 1) < argc) {
            frames_to_run = static_cast<m2::u64>(std::strtoull(argv[++i], nullptr, 10));
            continue;
        }
        std::cerr << "Unrecognized argument: " << arg << "\n";
        PrintUsage();
        return EXIT_FAILURE;
    }

    m2::Machine machine(config);

    if (!rom_path.empty()) {
        const auto rom = m2::LoadBootRomFile(rom_path);
        if (!rom.ok) {
            std::cerr << rom.error << "\n";
            return EXIT_FAILURE;
        }
        machine.LoadBootRom(rom.bytes);
    }

    for (m2::u64 f = 0; f < frames_to_run; ++f) {
        machine.RunFrame();
    }

    const auto& spec = machine.ProfileSpec();
    std::cout << "Profile: " << spec.name << " (" << (spec.sdram_bytes / (1024U * 1024U))
              << " MiB SDRAM, " << (spec.dual_cpu ? "Dual" : "Single") << " PPC602)\n"
              << "Board:   " << machine.Board().Name() << "\n"
              << "Frames:  " << machine.FrameCount() << "\n"
              << "PC[M]:   0x" << std::hex << machine.MasterCpu().State().pc << std::dec << "\n";
    return EXIT_SUCCESS;
}
