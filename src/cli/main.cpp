#include <cstdlib>
#include <bit>
#include <atomic>
#include <charconv>
#include <chrono>
#include <limits>
#include <span>
#include <thread>
#include <utility>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <iostream>
#include <string_view>
#include <string>
#include <vector>

#include "m2/bus/memory_map.h"
#include "m2/machine/machine.h"
#include "fnv1a.h"
#include "zip_rom.h"
#include "../frontend/konami.h"
#include "../frontend/config.h"
#include "../frontend/persistent_memory.h"

namespace {

void PrintUsage() {
    std::cout
        << "m2emulator-cli " << M2EMU_VERSION << " (headless 3DO M2/M2X emulator runner)\n"
        << "Usage: m2emulator-cli [options]\n"
        << "  --config <path.json>                      Load shared launch profile (CLI flags override)\n"
        << "  --profile <fz35s|devkit|konami|kiosk>  Hardware profile (default: fz35s)\n"
        << "  --ram <8|16>                             Installed SDRAM capacity in MiB\n"
        << "  --rom <path>                              Boot ROM image or MAME ZIP set\n"
        << "  --disc <path>                             ISO-2048, BIN/CUE, CDRDAO TOC, or CHD disc image\n"
        << "  --hard-disk <path>                        Writable FZ-35S IDE disk image\n"
        << "  --floppy <path>                           Writable FZ-35S SuperDisk floppy image (1440 KiB)\n"
        << "  --sram-disk <path>                        Persistent 128 KiB FZ-35S SRAM disk\n"
        << "  --dbinfo <path>                           Optional DebuggerInfo blob (e.g. dbinfo.flash)\n"
        << "  --storage-card-rom <path>                 Microslot configuration ROM\n"
        << "  --storage-card <path>                     Persistent 128 KiB flash card image\n"
        << "  --arcade-dips <hex>                       Konami JAMMA DIP byte (default FF)\n"
        << "  --arcade-hires                            Use the Konami 512x384 video strap\n"
        << "  --eeprom <path>                           Konami 128-byte 93C46 image\n"
        << "  --timekeeper <path>                       Konami 8 KiB M48T58 image\n"
        << "  --ymz-rom <path>                          Konami YMZ280B sample ROM\n"
        << "  --nvram <path>                            Persistent 15-byte BattMem image\n"
        << "  --remote <dir>                            Read-only /remote host filesystem\n"
        << "  --cmd <line>                              Queue shell command (repeatable)\n"
        << "  --input <frame>:<buttons>[:<duration>]      P1 pulse (repeatable, default 1 frame)\n"
        << "     Buttons: UP+DOWN+LEFT+RIGHT+A+B+C+L+R+START/PLAY+STOP/X\n"
        << "      Konami also accepts COIN, COIN2, START2, SERVICE and TEST.\n"
        << "  --gun <frame>:<player>:<x>:<y>:<action>[:<duration>]\n"
        << "      Konami gun pulse, player 1 or 2, action 0 (aim), 1 (shoot), or reload.\n"
        << "      Zero-based frames, default duration 1. Use 640x240 or 512x384 beam pixels.\n"
        << "      Negative coordinates aim off-screen, and the last active pulse wins.\n"
        << "  --pads <1-8>                             Number of daisy-chained Control Pads\n"
        << "  --flightstick                             Connect a centered flightstick\n"
        << "  --lightgun                                Connect a Control Port lightgun\n"
        << "  --mouse                                   Connect a Control Port mouse\n"
        << "  --mouse-input <frame>:<dx>:<dy>:<buttons>  Move and set buttons (8 left, 4 middle, 2 right, 0 released)\n"
        << "  --eject-disc <frame>                      Eject at a zero-based frame (repeatable)\n"
        << "  --swap-disc <frame>:<path>                Insert a disc at a frame (repeatable)\n"
        << "  --frames <N>                              Frames to execute (default: 1)\n"
        << "  --bench                                   Time the emulation loop and print BENCH stats\n"
        << "  --warmup <N>                              Run N frames before timing or profiling starts\n"
        << "  --cpu-mode <interpreter|blocks>           PPC execution backend (default: interpreter)\n"
        << "  --cpu-profile                             Count PPC dispatches, register runs and data sharing after warmup\n"
        << "  --frame-profile <coarse|detail>           Report host time per emulator subsystem\n"
        << "      coarse: per-slice peripherals plus the whole CPU core\n"
        << "      detail: splits the CPU core into CPU, graphics engine and audio DSP\n"
        << "  --graphics-profile                       Print triangle and pixel counts by rasterizer state\n"
        << "  --reference-rasterizer                   Disable raster fast paths for comparison\n"
        << "  --hash                                    Print deterministic video/audio/state hashes\n"
        << "  --dump-audio <path.wav>                    Write 44.1 kHz stereo PCM audio\n"
        << "  --dump-frame <path.ppm>                    Write final framebuffer as binary PPM\n"
        << "  --steps <N>                               Execute N CPU cycles instead of frames\n"
        << "  --diag-port                               Attach a diagnostic serial terminal\n"
        << "  --trace-mmio                              Log MMIO reads and writes to stderr\n"
        << "  --version                                 Print version and exit\n"
        << "  --help                                    Show this help\n";
}

bool ParseProfile(std::string_view text, m2::HardwareProfile& out) {
    if (text == "consumer" || text == "fz35s") {
        out = m2::HardwareProfile::FZ35S;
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
    if (text == "kiosk" || text == "m2x" || text == "fz21s") {
        out = m2::HardwareProfile::KioskM2X;
        return true;
    }
    return false;
}

void PrintGraphicsProfile(const m2::TriangleEngine::RasterStats& stats) {
    using Te = m2::TriangleEngine;
    std::cout << "\nGRAPHICS PROFILE triangles=" << stats.triangles
              << " bbox_pixels=" << stats.bounding_box_pixels
              << " covered_pixels=" << stats.covered_pixels
              << " fast_triangles=" << stats.fast_path_triangles
              << " fast_covered_pixels=" << stats.fast_path_pixels
              << " host_ms=" << stats.host_ns / 1000000U << '\n';
    // Host cost per covered pixel; includes triangle setup and rejected rows.
    const auto ns_per_pixel = [](m2::u64 ns, m2::u64 pixels) {
        std::ostringstream text;
        text << std::fixed << std::setprecision(1)
             << (pixels == 0 ? 0.0 : static_cast<double>(ns) / static_cast<double>(pixels));
        return text.str();
    };
    for (std::size_t mode = 0; mode < stats.modes.size(); ++mode) {
        const auto& row = stats.modes[mode];
        if (row.triangles == 0) continue;
        std::cout << "  " << ((mode & Te::kRasterTextured) ? "textured" : "untextured")
                  << ((mode & Te::kRasterFlatColor) ? " flat" : " varying")
                  << ((mode & Te::kRasterBlended) ? " blend" : "")
                  << ((mode & Te::kRasterDepth) ? " depth" : "")
                  << ((mode & Te::kRasterSourceRead) ? " source-read" : "")
                  << " triangles=" << row.triangles << " covered_pixels=" << row.covered_pixels
                  << " host_ms=" << row.host_ns / 1000000U
                  << " ns_per_pixel=" << ns_per_pixel(row.host_ns, row.covered_pixels) << '\n';
    }
    std::vector<std::pair<std::array<m2::u32, 3>, Te::BlendStats>> blends(stats.blends.begin(),
                                                                    stats.blends.end());
    std::sort(blends.begin(), blends.end(), [](const auto& a, const auto& b) {
        return a.second.general_covered_pixels > b.second.general_covered_pixels;
    });
    for (const auto& [control, count] : blends) {
        std::cout << "  blend a=0x" << std::hex << control[0] << " b=0x" << control[1]
                  << " alu=0x" << control[2] << std::dec << " triangles=" << count.triangles
                  << " covered_pixels=" << count.covered_pixels
                  << " general_covered_pixels=" << count.general_covered_pixels
                  << " specialized_covered_pixels=" << count.specialized_covered_pixels
                  << " host_ms=" << count.host_ns / 1000000U
                  << " ns_per_pixel=" << ns_per_pixel(count.host_ns, count.covered_pixels)
                  << '\n';
    }
}

void PrintCpuProfile(const m2::ExecutionProfile& profile, m2::u64 cycles) {
    const auto paired = profile.PairedDispatches();
    const auto master = profile.Counts(m2::CpuId::Master).dispatched;
    const auto slave = profile.Counts(m2::CpuId::Slave).dispatched;
    std::cout << "\nCPU_PROFILE cycles=" << cycles << " both=" << paired
              << " master_only=" << master - paired << " slave_only=" << slave - paired
              << " neither=" << cycles - master - (slave - paired) << '\n';
    for (const auto id : {m2::CpuId::Master, m2::CpuId::Slave}) {
        const auto& c = profile.Counts(id);
        const auto* name = id == m2::CpuId::Master ? "master" : "slave";
        if (c.block_entries)
            std::cout << "CPU_BLOCKS cpu=" << name << " entries=" << c.block_entries
                      << " instructions=" << c.block_instructions
                      << " fallback=" << c.dispatched - c.block_instructions << '\n';
        std::cout << "CPU_DISPATCH cpu=" << name << " total=" << c.dispatched
                  << " integer=" << c.integer << " fp=" << c.floating
                  << " branch=" << c.branches << " memory=" << c.memory
                  << " other=" << c.other << " decoded_fetch_hits=" << c.decoded_fetch_hits << '\n'
                  << "CPU_DATA cpu=" << name << " loads=" << c.loads << " stores=" << c.stores
                  << " fast_hits=" << c.fast_data_hits << " sdram=" << c.sdram_accesses
                  << " peer_after_store=" << c.peer_after_store
                  << " store_after_peer_read=" << c.store_after_peer_read << '\n'
                  << "CPU_REGISTER_RUNS cpu=" << name << " instructions=" << c.runs.instructions
                  << " longest=" << c.runs.longest;
        constexpr std::array labels{"1", "2_3", "4_7", "8_15", "16_31", "32_plus"};
        for (std::size_t i = 0; i < labels.size(); ++i)
            std::cout << " len_" << labels[i] << '=' << c.runs.counts[i];
        std::cout << '\n';
    }
}

void PrintFrameProfile(const m2::MachineProfiler& profiler,
                       const std::array<std::uint64_t, m2::kProfileZoneCount>& phase_samples,
                       bool detail) {
    struct Row {
        m2::ProfileZone zone;
        std::uint64_t samples;
    };

    std::vector<Row> rows;
    std::uint64_t attributed_samples = 0;
    for (std::size_t i = 0; i < m2::kProfileZoneCount; ++i) {
        const auto zone = static_cast<m2::ProfileZone>(i);
        if (zone == m2::ProfileZone::FrameTotal || phase_samples[i] == 0) continue;
        rows.push_back({zone, phase_samples[i]});
        attributed_samples += phase_samples[i];
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return a.samples > b.samples;
    });

    const double frames = static_cast<double>(profiler.Frames());
    const double frame_total_ns = profiler.FrameTotalNanoseconds();
    const bool has_frame_time = frames > 0.0 && frame_total_ns > 0.0;

    std::cout << "\nFRAME PROFILE (" << (detail ? "detail" : "coarse") << ", "
              << attributed_samples << " samples, " << profiler.Frames() << " frames";
    if (has_frame_time) {
        std::cout << ", " << std::fixed << std::setprecision(3)
                  << frame_total_ns / 1e6 / frames << " ms/frame";
    }
    std::cout << ")\n";
    if (detail) {
        std::cout << "  cpu_batches=" << profiler.CpuBatches()
                  << " batched_cycles=" << profiler.BatchedCycles() << '\n';
    }

    const double denominator =
        attributed_samples > 0 ? static_cast<double>(attributed_samples) : 1.0;
    if (has_frame_time) {
        std::cout << "  " << std::left << std::setw(18) << "zone" << std::right
                  << std::setw(12) << "ms/frame" << std::setw(9) << "share" << '\n';
    } else {
        std::cout << "  " << std::left << std::setw(18) << "zone" << std::right
                  << std::setw(9) << "share" << '\n';
    }
    for (const auto& row : rows) {
        const double share = 100.0 * static_cast<double>(row.samples) / denominator;
        std::cout << "  " << std::left << std::setw(18) << m2::ProfileZoneName(row.zone)
                  << std::right;
        if (has_frame_time) {
            const double ms_per_frame =
                frame_total_ns * static_cast<double>(row.samples) / denominator / 1e6 / frames;
            std::cout << std::fixed << std::setprecision(3) << std::setw(12) << ms_per_frame;
        }
        std::cout << std::fixed << std::setprecision(1) << std::setw(8) << share << "%\n";
    }
}

struct InputPulse {
    m2::u64 start{}, duration{1};
    m2::ControlPadButtons buttons{};
    m2::ArcadeInputs arcade{};
    bool start2 = false;
};
struct MouseInput { m2::u64 frame{}; m2::i32 dx{}, dy{}; unsigned buttons{}; };

struct GunPulse {
    m2::u64 start{}, duration{1};
    m2::u32 player{};
    m2::ArcadeGun gun;
};

bool ParseGun(std::string_view text, GunPulse& pulse) {
    const auto number = [&](auto& value, bool last = false) {
        const auto end = text.find(':');
        if (last != (end == text.npos)) return false;
        const auto field = text.substr(0, end);
        const auto result = std::from_chars(field.data(), field.data() + field.size(), value);
        if (result.ec != std::errc{} || result.ptr != field.data() + field.size()) return false;
        if (!last) text.remove_prefix(end + 1);
        return true;
    };
    if (!number(pulse.start) || !number(pulse.player) || pulse.player < 1 || pulse.player > 2 ||
        !number(pulse.gun.x) || !number(pulse.gun.y)) return false;
    const auto separator = text.find(':');
    const auto action = text.substr(0, separator);
    if (action != "0" && action != "1" && action != "reload") return false;
    pulse.gun.trigger = action == "1";
    pulse.gun.reload = action == "reload";
    if (separator != text.npos) {
        text.remove_prefix(separator + 1);
        if (!number(pulse.duration, true) || pulse.duration == 0) return false;
    }
    return true;
}

bool ParseMouseInput(std::string_view text, MouseInput& input) {
    const auto read = [&](auto& value, bool last = false) {
        const auto end = text.find(':');
        if (last != (end == text.npos)) return false;
        const auto field = text.substr(0, end);
        const auto result = std::from_chars(field.data(), field.data() + field.size(), value);
        if (result.ec != std::errc{} || result.ptr != field.data() + field.size()) return false;
        if (!last) text.remove_prefix(end + 1);
        return true;
    };
    return read(input.frame) && read(input.dx) && read(input.dy) && read(input.buttons, true) &&
           input.buttons <= 15U;
}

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
        if (token == "COIN" || token == "COIN1") { out.arcade.coin1 = true; found = true; }
        if (token == "COIN2") { out.arcade.coin2 = true; found = true; }
        if (token == "START2") { out.start2 = true; found = true; }
        if (token == "SERVICE") { out.arcade.service = true; found = true; }
        if (token == "TEST") { out.arcade.test = true; found = true; }
        if (!found) return false;
        if (plus == text.npos) return true;
        text.remove_prefix(plus + 1);
    }
    return false;
}
}  // namespace

int main(int argc, char** argv) {
    m2::frontend::GlobalSettings global_settings;
    std::vector<std::string> expanded_arguments;
    std::string config_error;
    if (!m2::frontend::ExpandConfigArguments(argc, argv, global_settings, expanded_arguments, config_error)) {
        std::cerr << config_error << '\n'; return EXIT_FAILURE;
    }
    std::vector<char*> expanded_argv;
    for (auto& arg : expanded_arguments) expanded_argv.push_back(arg.data());
    argc = static_cast<int>(expanded_argv.size()); argv = expanded_argv.data();
    m2::MachineConfig config{};
    bool arcade_hires = false, arcade_dips_set = false;
    unsigned arcade_dips = 0xff;
    std::filesystem::path rom_path;
    std::filesystem::path dbinfo_path;
    std::filesystem::path disc_path;
    std::filesystem::path hard_disk_path;
    std::filesystem::path floppy_path;
    std::filesystem::path dump_path;
    std::filesystem::path audio_path, ymz_rom_path;
    std::filesystem::path remote_path;
    m2::frontend::PersistentMemory persistent_memory;
    std::vector<std::string> commands;
    std::vector<InputPulse> inputs;
    std::vector<MouseInput> mouse_inputs;
    std::vector<GunPulse> gun_pulses;
    struct MediaEvent { m2::u64 frame; std::filesystem::path path; std::shared_ptr<m2::DiscImage> disc; };
    std::vector<MediaEvent> media_events;
    unsigned pad_count = 1;
    bool flightstick = false, lightgun = false;
    bool mouse_connected = false;
    m2::u64 frames_to_run = 1;
    m2::u64 warmup_frames = 0;
    m2::u64 steps_to_run = 0;
    bool use_steps = false;
    bool diag_port = false;
    bool trace_mmio = false;
    bool bench = false;
    bool hash_output = false;
    bool cpu_profile = false;
    bool frame_profile = false;
    bool frame_profile_detail = false;
    bool graphics_profile = false;
    bool reference_rasterizer = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--graphics-profile") { graphics_profile = true; continue; }
        if (arg == "--reference-rasterizer") { reference_rasterizer = true; continue; }
        if (arg == "--help" || arg == "-h") {
            PrintUsage();
            return EXIT_SUCCESS;
        }
        if (arg == "--version") {
            std::cout << "m2emulator-cli " << M2EMU_VERSION << "\n";
            return EXIT_SUCCESS;
        }
        if (arg == "--profile" && (i + 1) < argc) {
            if (!ParseProfile(argv[++i], config.profile)) {
                std::cerr << "Unknown profile: " << argv[i] << "\n";
                return EXIT_FAILURE;
            }
            continue;
        }
        if (arg == "--cpu-mode") {
            const std::string_view mode = i + 1 < argc ? argv[++i] : "";
            if (mode == "interpreter") config.cpu_mode = m2::CpuExecutionMode::Interpreter;
            else if (mode == "blocks") config.cpu_mode = m2::CpuExecutionMode::Blocks;
            else {
                std::cerr << "Expected interpreter or blocks for --cpu-mode\n";
                return EXIT_FAILURE;
            }
            continue;
        }
        if (arg == "--cpu-profile") { cpu_profile = true; continue; }
        if (arg == "--frame-profile" && (i + 1) < argc) {
            const std::string_view mode(argv[++i]);
            if (mode == "coarse") {
                frame_profile = true;
            } else if (mode == "detail") {
                frame_profile = true;
                frame_profile_detail = true;
            } else {
                std::cerr << "Expected coarse or detail for --frame-profile\n";
                return EXIT_FAILURE;
            }
            continue;
        }
        if (arg == "--rom" && (i + 1) < argc) {
            rom_path = argv[++i];
            continue;
        }
        if (arg == "--ram" && (i + 1) < argc) {
            const std::string_view value(argv[++i]);
            if (value == "8") config.override_ram_bytes = m2::mem::kSdram8MiB;
            else if (value == "16") config.override_ram_bytes = m2::mem::kSdram16MiB;
            else { std::cerr << "Expected 8 or 16 MiB for --ram\n"; return EXIT_FAILURE; }
            continue;
        }
        if (arg == "--remote" && (i + 1) < argc) { remote_path = argv[++i]; continue; }
        if (arg == "--cmd" && (i + 1) < argc) { commands.emplace_back(argv[++i]); continue; }
        if (arg == "--dump-audio" && (i + 1) < argc) { audio_path = argv[++i]; continue; }
        if (arg == "--dump-frame" && (i + 1) < argc) { dump_path = argv[++i]; continue; }
        if (arg == "--storage-card-rom" && (i + 1) < argc) { persistent_memory.storage_rom_path = argv[++i]; continue; }
        if (arg == "--storage-card" && (i + 1) < argc) { persistent_memory.storage_path = argv[++i]; continue; }
        if (arg == "--arcade-dips" && (i + 1) < argc) {
            std::string_view value = argv[++i];
            if (value.starts_with("0x") || value.starts_with("0X")) value.remove_prefix(2);
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), arcade_dips, 16);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || arcade_dips > 0xff) {
                std::cerr << "Invalid --arcade-dips byte\n";
                return EXIT_FAILURE;
            }
            arcade_dips_set = true;
            continue;
        }
        if (arg == "--arcade-hires") { arcade_hires = true; continue; }
        if (arg == "--eeprom" && (i + 1) < argc) { persistent_memory.eeprom_path = argv[++i]; continue; }
        if (arg == "--timekeeper" && (i + 1) < argc) { persistent_memory.timekeeper_path = argv[++i]; continue; }
        if (arg == "--ymz-rom" && (i + 1) < argc) { ymz_rom_path = argv[++i]; continue; }
        if (arg == "--nvram" && (i + 1) < argc) { persistent_memory.nvram_path = argv[++i]; continue; }
        if ((arg == "--eject-disc" || arg == "--swap-disc") && i + 1 < argc) {
            const std::string_view value(argv[++i]);
            const auto colon = value.find(':');
            const auto frame_text = arg == "--swap-disc" ? value.substr(0, colon) : value;
            m2::u64 frame = 0;
            const auto result = std::from_chars(frame_text.data(), frame_text.data() + frame_text.size(), frame);
            if (result.ec != std::errc{} || result.ptr != frame_text.data() + frame_text.size() ||
                (arg == "--swap-disc" && (colon == std::string_view::npos || colon + 1 == value.size()))) {
                std::cerr << "Invalid media event: " << value << "\n"; return EXIT_FAILURE;
            }
            media_events.push_back({frame, arg == "--swap-disc" ? std::filesystem::path(value.substr(colon + 1)) :
                std::filesystem::path{}, {}});
            continue;
        }
        if (arg == "--flightstick") { flightstick = true; continue; }
        if (arg == "--lightgun" || arg == "--consumer-lightgun") { lightgun = true; continue; }
        if (arg == "--pads" && i + 1 < argc) {
            const std::string_view value(argv[++i]);
            const auto result = std::from_chars(value.data(), value.data() + value.size(), pad_count);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || pad_count < 1 || pad_count > 8) {
                std::cerr << "--pads requires 1 through 8\n"; return EXIT_FAILURE;
            }
            continue;
        }
        if (arg == "--disc" && (i + 1) < argc) { disc_path = argv[++i]; continue; }
        if (arg == "--hard-disk" && (i + 1) < argc) { hard_disk_path = argv[++i]; continue; }
        if ((arg == "--floppy" || arg == "--superdisk") && (i + 1) < argc) { floppy_path = argv[++i]; continue; }
        if ((arg == "--sram-disk" || arg == "--sram") && (i + 1) < argc) { persistent_memory.sram_disk_path = argv[++i]; continue; }
        if (arg == "--dbinfo" && (i + 1) < argc) {
            dbinfo_path = argv[++i];
            continue;
        }
        if (arg == "--input" && (i + 1) < argc) {
            InputPulse pulse;
            if (!ParseInput(argv[++i], pulse)) { std::cerr << "Invalid --input: " << argv[i] << "\n"; return EXIT_FAILURE; }
            inputs.push_back(pulse); continue;
        }
        if (arg == "--gun" && (i + 1) < argc) {
            GunPulse pulse;
            if (!ParseGun(argv[++i], pulse)) {
                std::cerr << "Invalid --gun: " << argv[i] << '\n';
                return EXIT_FAILURE;
            }
            gun_pulses.push_back(pulse);
            continue;
        }
        if (arg == "--mouse") { mouse_connected = true; continue; }
        if (arg == "--mouse-input" && (i + 1) < argc) {
            MouseInput input;
            if (!ParseMouseInput(argv[++i], input)) { std::cerr << "Invalid --mouse-input: " << argv[i] << "\n"; return EXIT_FAILURE; }
            mouse_inputs.push_back(input);
            mouse_connected = true;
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
        if (arg == "--warmup" && (i + 1) < argc) {
            warmup_frames = static_cast<m2::u64>(std::strtoull(argv[++i], nullptr, 10));
            continue;
        }
        if (arg == "--bench") {
            bench = true;
            continue;
        }
        if (arg == "--hash") {
            hash_output = true;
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

    if (use_steps && (!inputs.empty() || !mouse_inputs.empty() || !gun_pulses.empty() || !media_events.empty())) {
        std::cerr << "--input, --mouse-input, --gun and media events require frame execution\n";
        return EXIT_FAILURE;
    }
    if (warmup_frames != 0 && (use_steps || warmup_frames >= frames_to_run)) {
        std::cerr << "--warmup requires frame execution with --frames greater than the warmup\n";
        return EXIT_FAILURE;
    }
    if (!gun_pulses.empty() && config.profile != m2::HardwareProfile::KonamiArcade) {
        std::cerr << "--gun requires --profile konami\n";
        return EXIT_FAILURE;
    }
    if (config.profile != m2::HardwareProfile::KonamiArcade &&
        std::any_of(inputs.begin(), inputs.end(), [](const auto& pulse) {
            return pulse.arcade.coin1 || pulse.arcade.coin2 || pulse.arcade.service || pulse.arcade.test || pulse.start2;
        })) {
        std::cerr << "Coin, P2 start, service and test inputs require --profile konami\n";
        return EXIT_FAILURE;
    }
    if ((arcade_hires || arcade_dips_set) && config.profile != m2::HardwareProfile::KonamiArcade) {
        std::cerr << "Arcade DIP options require --profile konami\n";
        return EXIT_FAILURE;
    }
    if (config.profile == m2::HardwareProfile::KonamiArcade && rom_path.empty() && !disc_path.empty()) {
        std::cerr << "Konami disc boot requires a boot ROM; pass --rom or configure a ROM folder\n";
        return EXIT_FAILURE;
    }
    m2::Machine machine(config);
    machine.Bulldog().GraphicsEngine().SetRasterFastPathEnabled(!reference_rasterizer);
    if (arcade_hires || arcade_dips_set)
        machine.SetArcadeDips(static_cast<m2::u8>(arcade_dips), !arcade_hires);
    if (!hard_disk_path.empty()) {
        std::string error;
        if (!machine.LoadHardDisk(hard_disk_path, error)) {
            std::cerr << error << '\n';
            return EXIT_FAILURE;
        }
    }
    if (!floppy_path.empty()) {
        std::string error;
        if (!machine.LoadFloppy(floppy_path, error)) {
            std::cerr << error << '\n';
            return EXIT_FAILURE;
        }
    }
    for (unsigned port = 0; port < 8; ++port) machine.SetControlPadConnected(port, port < pad_count);
    machine.Bulldog().ControllerPort().SetFlightstickConnected(flightstick);
    machine.Bulldog().ControllerPort().SetLightgunConnected(lightgun);
    machine.SetConsoleCallback([](std::string_view text) {
        for (char c : text) {
            std::cout.put(c == '\r' ? '\n' : c);
        }
        std::cout.flush();
    });
    if (diag_port) {
        machine.SystemCde().SetDiagPortConnected(true);
    }

    std::vector<m2::u8> extracted_ymz;
    if (!rom_path.empty()) {
        std::vector<m2::u8> boot; std::string error;
        if (!m2::frontend::LoadBootRomAsset(rom_path,boot,extracted_ymz,error)) {
            std::cerr << error << "\n"; return EXIT_FAILURE;
        }
        machine.LoadBootRom(boot);
    }

    if (!dbinfo_path.empty()) {
        std::vector<m2::u8> dbinfo;
        if (!m2::frontend::LoadSmallFile(dbinfo_path, dbinfo)) {
            std::cerr << "Failed to load dbinfo file: " << dbinfo_path.string() << "\n";
            return EXIT_FAILURE;
        }
        machine.LoadDebugInfo(dbinfo);
    }

    // Resolve every replacement before execution; an invalid path cannot leave
    // a running guest with its original disc unexpectedly ejected.
    for (auto& event : media_events) {
        if (event.path.empty()) continue;
        event.disc = std::make_shared<m2::DiscImage>();
        std::string error;
        if (!event.disc->Load(event.path, error)) { std::cerr << error << "\n"; return EXIT_FAILURE; }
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
    if (!persistent_memory.Load(machine)) return EXIT_FAILURE;
    if (!m2::frontend::LoadYmzRom(machine, ymz_rom_path, extracted_ymz)) return EXIT_FAILURE;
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

    m2::cli::Fnv1a64 video_hash;
    m2::cli::Fnv1a64 audio_hash;
    m2::cli::Fnv1a64 state_hash;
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
    std::vector<m2::i16> samples;
    auto drain_audio = [&]() {
        machine.DrainStereoSamples(samples);
        if (hash_output) {
            for (const auto sample : samples)
                audio_hash.UpdateU16(std::bit_cast<m2::u16>(sample));
        }
        if (audio.is_open()) for (auto sample : samples) { little(static_cast<m2::u16>(sample), 2); audio_bytes += 2; }
    };
    auto& control_port = machine.Bulldog().ControllerPort();
    control_port.SetMouseConnected(mouse_connected);

    const auto& spec = machine.ProfileSpec();
    const auto hash_video = [&]() {
        const auto framebuffer = machine.CurrentFramebuffer();
        video_hash.UpdateU32(framebuffer.width);
        video_hash.UpdateU32(framebuffer.height);
        const auto pixels = static_cast<std::size_t>(framebuffer.width) *
                            static_cast<std::size_t>(framebuffer.height);
        for (std::size_t i = 0; i < pixels; ++i) video_hash.UpdateU32(framebuffer.rgba8888[i]);
    };

    m2::u64 frames_executed = 0;
    m2::u64 emulated_cycles = 0;
    // Attribute frame time by sampling the profiler's phase tag from another
    // thread. Host clocks cannot resolve single PPC602 steps (~20-40 ns), so
    // sampling is used instead of per-call timers.
    std::array<std::uint64_t, m2::kProfileZoneCount> phase_samples{};
    std::atomic<bool> stop_sampler{false};
    std::thread sampler;
    std::chrono::steady_clock::time_point bench_start{};
    // Timing, profiling and raster statistics cover only the frames after the
    // warmup, so a benchmark can skip boot and menus to measure gameplay.
    m2::u64 measured_frames_base = 0;
    m2::u64 measured_cycles_base = 0;
    const auto begin_measurement = [&]() {
        measured_frames_base = frames_executed;
        measured_cycles_base = emulated_cycles;
        if (cpu_profile) machine.EnableCpuProfile(true);
        machine.Bulldog().GraphicsEngine().ClearRasterStats();
        machine.Bulldog().GraphicsEngine().SetRasterStatsEnabled(graphics_profile);
        if (frame_profile) {
            machine.Profiler().Enable({frame_profile_detail});
            sampler = std::thread([&machine, &phase_samples, &stop_sampler] {
                while (!stop_sampler.load(std::memory_order_relaxed)) {
                    const auto index =
                        static_cast<std::size_t>(machine.Profiler().Phase());
                    if (index < m2::kProfileZoneCount) ++phase_samples[index];
                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                }
            });
        }
        if (bench) bench_start = std::chrono::steady_clock::now();
    };
    if (warmup_frames == 0) begin_measurement();
    if (use_steps) {
        while (steps_to_run != 0) {
            const auto chunk = std::min<m2::u64>(steps_to_run, 1000000U);
            machine.RunCycles(chunk); drain_audio(); steps_to_run -= chunk;
            emulated_cycles += chunk;
        }
    } else {
        for (m2::u64 f = 0; f < frames_to_run; ++f) {
            if (warmup_frames != 0 && f == warmup_frames) begin_measurement();
            for (const auto& event : media_events) {
                if (event.frame != f) continue;
                if (event.disc) machine.InsertDisc(event.disc); else machine.EjectDisc();
                std::cout << "Media " << (event.disc ? "insert" : "eject") << " at frame " << f << "\n";
            }
            auto buttons = m2::ControlPadButtons::None;
            bool start2 = false;
            m2::ArcadeInputs arcade;
            for (const auto& pulse : inputs) {
                if (f < pulse.start || f - pulse.start >= pulse.duration) continue;
                buttons = buttons | pulse.buttons;
                arcade.coin1 |= pulse.arcade.coin1;
                arcade.coin2 |= pulse.arcade.coin2;
                arcade.service |= pulse.arcade.service;
                arcade.test |= pulse.arcade.test;
                start2 |= pulse.start2;
            }
            machine.SetArcadeInputs(arcade);
            machine.SetControlPadState(0, buttons);
            if (config.profile == m2::HardwareProfile::KonamiArcade)
                machine.SetControlPadState(1, start2 ? m2::ControlPadButtons::Start : m2::ControlPadButtons::None);
            if (!gun_pulses.empty()) {
                std::array<m2::ArcadeGun, 2> guns{};
                for (const auto& pulse : gun_pulses)
                    if (f >= pulse.start && f - pulse.start < pulse.duration)
                        guns[pulse.player - 1] = pulse.gun;
                for (m2::u32 port = 0; port < guns.size(); ++port) machine.SetArcadeGun(port, guns[port]);
            }
            for (const auto& input : mouse_inputs)
                if (f == input.frame) control_port.UpdateMouse(input.dx, input.dy, static_cast<m2::u8>(input.buttons));
            emulated_cycles += machine.CyclesPerFrame();
            machine.RunFrame();
            drain_audio();
            ++frames_executed;
            if (hash_output) hash_video();
        }
    }
    const double wall_seconds = bench
        ? std::chrono::duration<double>(std::chrono::steady_clock::now() - bench_start).count()
        : 0.0;
    stop_sampler.store(true, std::memory_order_relaxed);
    if (sampler.joinable()) sampler.join();

    if (use_steps && hash_output) {
        machine.Bulldog().VideoUnit().RenderFrame();
        hash_video();
    }
    if (hash_output) {
        if (const auto* sdram = machine.Bus().SdramPointer(m2::mem::kSdramBase, spec.sdram_bytes)) {
            state_hash.UpdateBytes(
                std::span<const std::uint8_t>(sdram, static_cast<std::size_t>(spec.sdram_bytes)));
        }
        const auto hash_cpu = [&](const m2::Ppc602& cpu) {
            const auto& state = cpu.State();
            for (const auto value : state.gpr) state_hash.UpdateU32(value);
            for (const auto value : state.fpr) state_hash.UpdateU32(std::bit_cast<m2::u32>(value));
            state_hash.UpdateU32(state.pc);
            state_hash.UpdateU32(state.cr);
            state_hash.UpdateU32(state.lr);
            state_hash.UpdateU32(state.ctr);
            state_hash.UpdateU32(state.xer);
            state_hash.UpdateU32(state.msr);
            state_hash.UpdateU32(state.fpscr);
            state_hash.UpdateU32(state.srr0);
            state_hash.UpdateU32(state.srr1);
            state_hash.UpdateU64(state.tb);
            state_hash.UpdateU32(state.dec);
        };
        hash_cpu(machine.MasterCpu());
        hash_cpu(machine.SlaveCpu());
    }
    if (cpu_profile) PrintCpuProfile(*machine.CpuProfile(), emulated_cycles - measured_cycles_base);
    if (bench || hash_output) std::cout << '\n';
    if (bench) {
        const m2::u64 measured_frames = frames_executed - measured_frames_base;
        const m2::u64 measured_cycles = emulated_cycles - measured_cycles_base;
        const double fps = wall_seconds > 0.0
            ? static_cast<double>(measured_frames) / wall_seconds
            : 0.0;
        const double emulated_seconds = static_cast<double>(measured_cycles) /
                                        static_cast<double>(spec.cpu_clock_hz);
        const double realtime_pct = wall_seconds > 0.0
            ? 100.0 * emulated_seconds / wall_seconds
            : 0.0;
        std::cout << "BENCH frames=" << measured_frames << " cycles=" << measured_cycles
                  << std::fixed << std::setprecision(4) << " wall_s=" << wall_seconds
                  << std::setprecision(2) << " fps=" << fps
                  << " realtime_pct=" << realtime_pct;
        if (warmup_frames != 0) std::cout << " warmup=" << warmup_frames;
        std::cout << '\n';
    }
    if (frame_profile) {
        PrintFrameProfile(machine.Profiler(), phase_samples, frame_profile_detail);
    }
    if (graphics_profile) PrintGraphicsProfile(machine.Bulldog().GraphicsEngine().GetRasterStats());
    if (hash_output) {
        std::cout << "HASH video=" << std::hex << std::setw(16) << std::setfill('0')
                  << video_hash.Value() << " audio=" << std::setw(16) << audio_hash.Value()
                  << " state=" << std::setw(16) << state_hash.Value()
                  << std::dec << std::setfill(' ') << '\n';
    }

    if (!persistent_memory.Save(machine)) return EXIT_FAILURE;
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
    std::cout << "\nProfile: " << spec.name << " (" << (spec.sdram_bytes / (1024U * 1024U))
              << " MiB SDRAM, " << (spec.dual_cpu ? "Dual" : "Single") << " PPC602)\n"
              << "Board:   " << machine.Board().Name() << "\n"
              << "Frames:  " << machine.FrameCount() << "\n"
              << "PC[M]:   0x" << std::hex << machine.MasterCpu().State().pc << std::dec << "\n";
    return EXIT_SUCCESS;
}
