#include <cstdlib>
#include <charconv>
#include <chrono>
#include <limits>
#include <utility>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <span>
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
        << "  --storage-card-rom <path>                 Microslot icon ROM accepted by the guest\n"
        << "  --storage-card <path>                     Persistent 128 KiB flash card image\n"
        << "  --nvram <path>                            Persistent 15-byte BattMem image\n"
        << "  --remote <dir>                            Read-only /remote host filesystem\n"
        << "  --cmd <line>                              Queue shell command (repeatable)\n"
        << "  --input <frame>:<buttons>[:<duration>]      Pad 0 pulse (repeatable, default 1 frame)\n"
        << "     Buttons: UP+DOWN+LEFT+RIGHT+A+B+C+L+R+START/PLAY+STOP/X\n"
        << "  --frames <N>                              Frames to execute (default: 1)\n"
        << "  --dump-audio <path.wav>                    Write 44.1 kHz stereo PCM audio\n"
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

bool LoadBacking(const std::filesystem::path& path, std::span<m2::u8> bytes, bool& exists) {
    std::error_code error;
    exists = std::filesystem::exists(path, error);
    if (error || !exists) return !error;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() != static_cast<std::streamoff>(bytes.size())) return false;
    file.seekg(0);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(bytes.data()),
                                       static_cast<std::streamsize>(bytes.size())));
}

bool SaveBacking(const std::filesystem::path& path, std::span<const m2::u8> bytes) {
    auto staging = path;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    staging += ".m2emu-save-" + std::to_string(stamp);
    std::error_code error;
    if (!std::filesystem::create_directory(staging, error)) return false;
    const auto temp = staging / "image";
    std::ofstream file(temp, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (file) std::filesystem::rename(temp, path, error);
    const bool saved = file && !error;
    std::filesystem::remove(temp, error);
    std::filesystem::remove(staging, error);
    return saved;
}

struct InputPulse { m2::u64 start{}, duration{1}; m2::ControlPadButtons buttons{}; };
bool ParseInput(std::string_view text, InputPulse& out) {
    const auto colon = text.find(':');
    if (colon == text.npos) return false;
    auto number = [](std::string_view n, m2::u64& value) {
        const auto result = std::from_chars(n.data(), n.data() + n.size(), value);
        return !n.empty() && result.ec == std::errc{} && result.ptr == n.data() + n.size();
    };
    if (!number(text.substr(0, colon), out.start)) return false;
    text.remove_prefix(colon + 1);
    const auto end = text.find(':');
    if (end != text.npos) {
        if (!number(text.substr(end + 1), out.duration) || out.duration == 0) return false;
        text = text.substr(0, end);
    }
    if (out.duration > std::numeric_limits<m2::u64>::max() - out.start) return false;
    using B = m2::ControlPadButtons;
    constexpr std::pair<std::string_view, B> names[]{{"UP", B::Up}, {"DOWN", B::Down}, {"LEFT", B::Left},
        {"RIGHT", B::Right}, {"A", B::A}, {"B", B::B}, {"C", B::C}, {"L", B::L},
        {"R", B::R}, {"START", B::Start}, {"PLAY", B::Start}, {"P", B::Start},
        {"STOP", B::Stop}, {"X", B::Stop}};
    while (!text.empty()) {
        const auto plus = text.find('+');
        const auto token = text.substr(0, plus);
        bool found = false;
        for (auto [name, button] : names) if (token == name) { out.buttons = out.buttons | button; found = true; break; }
        if (!found) return false;
        if (plus == text.npos) return true;
        text.remove_prefix(plus + 1);
    }
    return false;
}
}  // namespace

int main(int argc, char** argv) {
    m2::MachineConfig config{};
    std::filesystem::path rom_path;
    std::filesystem::path dbinfo_path;
    std::filesystem::path disc_path;
    std::filesystem::path dump_path;
    std::filesystem::path audio_path;
    std::filesystem::path remote_path;
    std::filesystem::path storage_rom_path;
    std::filesystem::path storage_path;
    std::filesystem::path nvram_path;
    std::vector<std::string> commands;
    std::vector<InputPulse> inputs;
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
        if (arg == "--dump-audio" && (i + 1) < argc) { audio_path = argv[++i]; continue; }
        if (arg == "--dump-frame" && (i + 1) < argc) { dump_path = argv[++i]; continue; }
        if (arg == "--storage-card-rom" && (i + 1) < argc) { storage_rom_path = argv[++i]; continue; }
        if (arg == "--storage-card" && (i + 1) < argc) { storage_path = argv[++i]; continue; }
        if (arg == "--nvram" && (i + 1) < argc) { nvram_path = argv[++i]; continue; }
        if (arg == "--disc" && (i + 1) < argc) { disc_path = argv[++i]; continue; }
        if (arg == "--dbinfo" && (i + 1) < argc) {
            dbinfo_path = argv[++i];
            continue;
        }
        if (arg == "--input" && (i + 1) < argc) {
            InputPulse pulse;
            if (!ParseInput(argv[++i], pulse)) { std::cerr << "Invalid --input: " << argv[i] << "\n"; return EXIT_FAILURE; }
            inputs.push_back(pulse); continue;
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

    if (use_steps && !inputs.empty()) { std::cerr << "--input requires frame execution\n"; return EXIT_FAILURE; }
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
    auto& storage = machine.SystemCde().Microslot();
    auto& clock = machine.SystemCde().BatteryClock();
    bool storage_exists = false;
    bool nvram_exists = false;
    m2::BattClock::Ram initial_nvram{};
    if (!storage_path.empty() && storage_rom_path.empty()) {
        std::cerr << "--storage-card requires --storage-card-rom\n";
        return EXIT_FAILURE;
    }
    if (!storage_rom_path.empty()) {
        std::vector<m2::u8> rom;
        constexpr std::size_t min_tiny_volume_size = 16U + 64U; // header plus signature field
        if (!LoadSmallFile(storage_rom_path, rom) || rom.size() < min_tiny_volume_size ||
            rom.size() > m2::StorageCard::kConfigRomSize || rom[0] != 0xc2 || rom[1] != 0xa5 ||
            m2::ReadBe16(rom.data() + 2) < min_tiny_volume_size ||
            m2::ReadBe16(rom.data() + 2) > rom.size() || m2::ReadBe16(rom.data() + 4) != 8U) {
            std::cerr << "Invalid Microslot configuration ROM: " << storage_rom_path << "\n";
            return EXIT_FAILURE;
        }
        storage.Insert(rom);
        if (!storage_path.empty() && !LoadBacking(storage_path, storage.Media(), storage_exists)) {
            std::cerr << "Invalid 128 KiB storage card image: " << storage_path << "\n";
            return EXIT_FAILURE;
        }
    }
    if (!nvram_path.empty()) {
        if (!LoadBacking(nvram_path, initial_nvram, nvram_exists)) {
            std::cerr << "Invalid 15-byte BattMem image: " << nvram_path << "\n";
            return EXIT_FAILURE;
        }
        clock.SetBatteryRam(initial_nvram);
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

    std::ofstream audio;
    m2::u64 audio_bytes = 0;
    auto little = [&](m2::u32 value, unsigned bytes) {
        for (unsigned i = 0; i < bytes; ++i) audio.put(static_cast<char>(value >> (i * 8U)));
    };
    if (!audio_path.empty()) {
        audio.open(audio_path, std::ios::binary | std::ios::trunc);
        if (!audio) { std::cerr << "Failed to open audio dump\n"; return EXIT_FAILURE; }
        audio.write("RIFF", 4); little(0, 4); audio.write("WAVEfmt ", 8); little(16, 4);
        little(1, 2); little(2, 2); little(44100, 4); little(176400, 4);
        little(4, 2); little(16, 2); audio.write("data", 4); little(0, 4);
    }
    auto drain_audio = [&]() {
        auto samples = machine.Bulldog().AudioDsp().DrainStereoSamples();
        if (audio.is_open()) for (auto sample : samples) { little(static_cast<m2::u16>(sample), 2); audio_bytes += 2; }
    };
    if (use_steps) {
        while (steps_to_run != 0) {
            const auto chunk = std::min<m2::u64>(steps_to_run, 1000000U);
            machine.RunCycles(chunk); drain_audio(); steps_to_run -= chunk;
        }
    } else {
        for (m2::u64 f = 0; f < frames_to_run; ++f) {
            auto buttons = m2::ControlPadButtons::None;
            for (const auto& pulse : inputs) if (f >= pulse.start && f - pulse.start < pulse.duration) buttons = buttons | pulse.buttons;
            machine.SetControlPadState(0, buttons);
            machine.RunFrame();
            drain_audio();
        }
    }

    if (!storage_path.empty() && (!storage_exists || storage.Dirty()) &&
        !SaveBacking(storage_path, storage.Media())) {
        std::cerr << "Failed to save storage card image: " << storage_path << "\n";
        return EXIT_FAILURE;
    }
    if (!nvram_path.empty() && (!nvram_exists || clock.BatteryRam() != initial_nvram) &&
        !SaveBacking(nvram_path, clock.BatteryRam())) {
        std::cerr << "Failed to save BattMem image: " << nvram_path << "\n";
        return EXIT_FAILURE;
    }
    if (audio.is_open()) {
        if (audio_bytes > 0xffffffffULL - 36U) { std::cerr << "WAV exceeds RIFF size limit\n"; return EXIT_FAILURE; }
        audio.seekp(4); little(static_cast<m2::u32>(audio_bytes + 36), 4);
        audio.seekp(40); little(static_cast<m2::u32>(audio_bytes), 4);
        audio.flush();
        if (!audio) { std::cerr << "Failed to write audio dump\n"; return EXIT_FAILURE; }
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
