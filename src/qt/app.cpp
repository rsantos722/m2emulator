#include "shell.h"
#include "emu_thread.h"
#include "imgui_panel.h"
#include "ui_console.h"
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <QApplication>
#include <QKeyEvent>
#include <QPainter>
#include <QSurfaceFormat>
#include <QTimer>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "m2/machine/machine.h"
#include "zip_rom.h"
#include "konami.h"
#include "config.h"
#include "input_mapping.h"
#include "m2/media/disc_image.h"
#include "persistent_memory.h"

namespace {

void PrintUsage() {
    std::cout
        << "m2emulator " << M2EMU_VERSION << " (Qt 6 desktop 3DO M2/M2X emulator)\n"
        << "Usage: m2emulator [options]\n"
        << "  --config <path.json>                      Load shared launch profile (CLI flags override)\n"
        << "  --profile <fz35s|devkit|konami|kiosk>  Hardware profile (default: fz35s)\n"
        << "  --ram <8|16>                             Installed SDRAM capacity in MiB\n"
        << "  --rom <path>                              Boot ROM image or MAME ZIP set\n"
        << "  --dbinfo <path>                           Optional DebuggerInfo blob (e.g. dbinfo.flash)\n"
        << "  --disc <path>                             Optional ISO-2048, BIN/CUE, CDRDAO TOC, or CHD disc image\n"
        << "  --hard-disk <path>                        Writable FZ-35S IDE disk image\n"
        << "  --superdisk <path>                        Writable 1440 KiB SuperDisk (shares HDD slot)\n"
        << "  --sram <path>                             Persistent 128 KiB FZ-35S board SRAM\n"
        << "  --pads <1-8>                              Connect a daisy chain of Control Pads\n"
        << "  --flightstick                             Connect a flightstick\n"
        << "  --lightgun                              Connect a lightgun\n"
        << "  --crosshair                               Show a lightgun crosshair\n"
        << "  --mouse                                   Connect a Control Port mouse\n"
        << "  --storage-card-rom <path>                 Microslot configuration ROM\n"
        << "  --storage-card <path>                     Persistent 128 KiB flash card image\n"
        << "  --arcade-dips <hex>                       Konami JAMMA DIP byte (default FF)\n"
        << "  --arcade-hires                            Use the Konami 512x384 video strap\n"
        << "  --eeprom <path>                           Konami 128-byte 93C46 image\n"
        << "  --timekeeper <path>                       Konami 8 KiB M48T58 image\n"
        << "  --ymz-rom <path>                          Konami YMZ280B sample ROM\n"
        << "      Konami keys: 5/6 coin, 9 service, F3 test, P2 WASD/J/K/L/2.\n"
        << "      Konami guns: mouse aim, left click shoot, right click reload. Hold Shift for P2.\n"
        << "  --nvram <path>                            Persistent 15-byte BattMem image\n"
        << "  --remote <dir>                            Optional read-only /remote host directory\n"
        << "  --cmd <line>                              Queue a Portfolio shell command (repeatable)\n"
        << "  --diag-port                               Attach a diagnostic serial terminal\n"
        << "  --scale <N>                               Initial window scale factor (default: 1)\n"
        << "  --fullscreen                              Start in fullscreen mode\n"
        << "  --uncapped                                Disable 60/50 Hz frame pacing\n"
        << "  --max-frames <N>                          Exit automatically after N frames (0 = run forever)\n"
        << "  --version                                 Print version and exit\n"
        << "  --help                                    Show this help\n"
        << "\nHotkeys:\n"
        << "  Esc        Exit fullscreen  F1         Pause / Resume\n"
        << "  F2         Step 1 frame     Tab        Toggle uncapped speed\n"
        << "  F5         Hard reset       F6         Soft reset\n"
        << "  F7         Eject disc       F8         Insert configured --disc image\n"
        << "  F9         Toggle menu bar (also reveals it in fullscreen)\n"
        << "  F10        DevKit Console\n"
        << "  F11        Fullscreen       F12        Save PPM screenshot\n"
        << "\nControls:\n"
        << "  Pad 0: Arrows=D-Pad, Z/X/C=A/B/C, Q or A=L, E or S=R,\n"
        << "         Return=Start/Play, Backspace or RightShift=Stop/X\n"
        << "  Gamepads 0/1: D-Pad/left stick, South/East/West=A/B/C,\n"
        << "                shoulders=L/R, Start=Play, Back=Stop\n";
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

bool SaveFramebufferPpm(const m2::FramebufferView& fb, const std::filesystem::path& path) {
    if (fb.rgba8888 == nullptr || fb.width == 0 || fb.height == 0) {
        return false;
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out << "P6\n" << fb.width << " " << fb.height << "\n255\n";
    const std::size_t count = static_cast<std::size_t>(fb.width) * fb.height;
    std::vector<char> rgb(count * 3U);
    for (std::size_t i = 0; i < count; ++i) {
        const m2::u32 argb = fb.rgba8888[i];
        rgb[i * 3U + 0U] = static_cast<char>((argb >> 16U) & 0xFFU);
        rgb[i * 3U + 1U] = static_cast<char>((argb >> 8U) & 0xFFU);
        rgb[i * 3U + 2U] = static_cast<char>(argb & 0xFFU);
    }
    out.write(rgb.data(), static_cast<std::streamsize>(rgb.size()));
    return static_cast<bool>(out);
}

std::string FormatTitle(std::string_view title, double fps, double speed, bool paused, bool uncapped) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%.*s — m2emulator | %.1f FPS | %.0f%%%s%s",
                  static_cast<int>(title.size()), title.data(), fps, speed * 100.0,
                  paused ? " [Paused]" : "",
                  uncapped ? " [Uncapped]" : "");
    return std::string(buf);
}

}  // namespace

int main(int argc, char* argv[]) {
    using namespace m2::qt;
    m2::frontend::GlobalSettings global_settings;
    const bool welcome = argc == 1;
    std::filesystem::path settings_path;
    if (char* pref = SDL_GetPrefPath(nullptr, "m2emulator")) {
        settings_path = std::filesystem::path(pref) / "settings.json";
        SDL_free(pref);
        std::error_code ec;
        if (std::filesystem::exists(settings_path, ec)) {
            std::string error;
            if (!m2::frontend::LoadSettings(settings_path, global_settings, error)) std::cerr << error << '\n';
        }
    }
    m2::frontend::LaunchConfig resolved_frontend;
    std::filesystem::path startup_profile;
    std::vector<std::string> expanded_arguments;
    std::string config_error;
    if (!m2::frontend::ExpandConfigArguments(argc, argv, global_settings, expanded_arguments, config_error, true, settings_path.parent_path(), SDL_GetBasePath()?SDL_GetBasePath():"", &resolved_frontend, &startup_profile)) {
        std::cerr << config_error << '\n'; return EXIT_FAILURE;
    }
    std::vector<char*> expanded_argv;
    for (auto& arg : expanded_arguments) expanded_argv.push_back(arg.data());
    argc = static_cast<int>(expanded_argv.size()); argv = expanded_argv.data();
    m2::MachineConfig config{};
    bool arcade_hires = false, arcade_dips_set = false;
    std::filesystem::path ymz_rom_path;
    unsigned arcade_dips = 0xff;
    std::filesystem::path rom_path;
    std::filesystem::path dbinfo_path;
    std::filesystem::path disc_path;
    std::filesystem::path hard_disk_path;
    std::filesystem::path remote_path;
    m2::frontend::PersistentMemory persistent_memory;
    std::vector<std::string> commands;
    bool diag_port = false;
    bool mouse_connected = false, flightstick = false, lightgun = false;
    unsigned pad_count = 1;
    bool crosshair = false; // Resolved global/profile value arrives through expanded arguments.
    std::filesystem::path floppy_path;
    bool start_fullscreen = false;
    bool uncapped = false;
    int initial_scale = global_settings.scale;
    m2::u64 max_frames = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            PrintUsage();
            return EXIT_SUCCESS;
        }
        if (arg == "--version") {
            std::cout << "m2emulator " << M2EMU_VERSION << "\n";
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
        if (arg == "--ram" && (i + 1) < argc) {
            const std::string_view value(argv[++i]);
            if (value == "8") config.override_ram_bytes = m2::mem::kSdram8MiB;
            else if (value == "16") config.override_ram_bytes = m2::mem::kSdram16MiB;
            else { std::cerr << "Expected 8 or 16 MiB for --ram\n"; return EXIT_FAILURE; }
            continue;
        }
        if (arg == "--dbinfo" && (i + 1) < argc) {
            dbinfo_path = argv[++i];
            continue;
        }
        if (arg == "--disc" && (i + 1) < argc) {
            disc_path = argv[++i];
            continue;
        }
        if (arg == "--hard-disk" && (i + 1) < argc) {
            hard_disk_path = argv[++i];
            continue;
        }
        if (arg == "--superdisk" && i + 1 < argc) { floppy_path = argv[++i]; continue; }
        if (arg == "--sram" && i + 1 < argc) { persistent_memory.sram_disk_path = argv[++i]; continue; }
        if (arg == "--flightstick") { flightstick = true; continue; }
        if (arg == "--lightgun" || arg == "--consumer-lightgun") { lightgun = true; continue; }
        if (arg == "--crosshair") { crosshair = true; continue; }
        if (arg == "--pads" && i + 1 < argc) {
            const std::string_view value(argv[++i]);
            const auto result = std::from_chars(value.data(), value.data()+value.size(), pad_count);
            if (result.ec != std::errc{} || result.ptr != value.data()+value.size() || pad_count < 1 || pad_count > 8) {
                std::cerr << "Expected 1-8 for --pads\n"; return EXIT_FAILURE;
            }
            continue;
        }
        if (arg == "--mouse") { mouse_connected = true; continue; }
        if (arg == "--storage-card-rom" && (i + 1) < argc) {
            persistent_memory.storage_rom_path = argv[++i];
            continue;
        }
        if (arg == "--storage-card" && (i + 1) < argc) {
            persistent_memory.storage_path = argv[++i];
            continue;
        }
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
        if (arg == "--nvram" && (i + 1) < argc) {
            persistent_memory.nvram_path = argv[++i];
            continue;
        }
        if (arg == "--remote" && (i + 1) < argc) {
            remote_path = argv[++i];
            continue;
        }
        if (arg == "--cmd" && (i + 1) < argc) {
            commands.emplace_back(argv[++i]);
            continue;
        }
        if (arg == "--scale" && (i + 1) < argc) {
            initial_scale = std::clamp(std::atoi(argv[++i]), 1, 4);
            continue;
        }
        if (arg == "--diag-port") {
            diag_port = true;
            continue;
        }
        if (arg == "--fullscreen") {
            start_fullscreen = true;
            continue;
        }
        if (arg == "--uncapped") {
            uncapped = true;
            continue;
        }
        if (arg == "--max-frames" && (i + 1) < argc) {
            max_frames = static_cast<m2::u64>(std::strtoull(argv[++i], nullptr, 10));
            continue;
        }
        std::cerr << "Unrecognized argument: " << arg << "\n";
        PrintUsage();
        return EXIT_FAILURE;
    }

    if ((arcade_hires || arcade_dips_set) && config.profile != m2::HardwareProfile::KonamiArcade) {
        std::cerr << "Arcade DIP options require --profile konami\n";
        return EXIT_FAILURE;
    }
    if (!welcome && config.profile == m2::HardwareProfile::KonamiArcade && rom_path.empty() && !disc_path.empty()) {
        std::cerr << "Konami disc boot requires a boot ROM; pass --rom or configure a ROM folder\n";
        return EXIT_FAILURE;
    }
    bool machine_started = !welcome;
    auto machine = std::make_unique<m2::Machine>(config);
    if (arcade_hires || arcade_dips_set)
        machine->SetArcadeDips(static_cast<m2::u8>(arcade_dips), !arcade_hires);
    if (!welcome && !hard_disk_path.empty()) {
        std::string error;
        if (!machine->LoadHardDisk(hard_disk_path, error)) {
            std::cerr << error << '\n';
            return EXIT_FAILURE;
        }
    }
    if (!welcome && !floppy_path.empty()) {
        std::string error;
        if (!machine->LoadFloppy(floppy_path, error)) { std::cerr << error << '\n'; return EXIT_FAILURE; }
    }
    m2::frontend::ConsoleBuffer console_buffer;
    // The machine prints from the emulation thread while the console panel reads on the UI thread.
    std::mutex console_mutex;
    m2::qt::ConsoleDrawer console_drawer;
    const auto console_callback=[&console_buffer, &console_mutex](std::string_view text) {
        {
            const std::scoped_lock lock(console_mutex);
            console_buffer.AppendChunk(text);
        }
        std::cout << text << std::flush;
    };
    machine->SetConsoleCallback(console_callback);
    if (diag_port) {
        machine->SystemCde().SetDiagPortConnected(true);
    }

    std::vector<m2::u8> extracted_ymz;
    if (!welcome && !rom_path.empty()) {
        std::vector<m2::u8> boot; std::string error;
        if (!m2::frontend::LoadBootRomAsset(rom_path,boot,extracted_ymz,error)) {
            std::cerr << error << "\n"; return EXIT_FAILURE;
        }
        machine->LoadBootRom(boot);
    }

    if (!welcome && !dbinfo_path.empty()) {
        std::vector<m2::u8> dbinfo;
        if (!m2::frontend::LoadSmallFile(dbinfo_path, dbinfo)) {
            std::cerr << "Failed to load dbinfo file: " << dbinfo_path.string() << "\n";
            return EXIT_FAILURE;
        }
        machine->LoadDebugInfo(dbinfo);
    }

    std::shared_ptr<m2::DiscImage> inserted_disc;
    if (!welcome && !disc_path.empty()) {
        auto disc = std::make_shared<m2::DiscImage>();
        std::string disc_err;
        if (!disc->Load(disc_path, disc_err)) {
            std::cerr << disc_err << "\n";
            return EXIT_FAILURE;
        }
        inserted_disc = disc;
        machine->MountDisc(std::move(disc));
    }

    if (!welcome && !remote_path.empty()) {
        std::error_code ec;
        if (!std::filesystem::is_directory(remote_path, ec)) {
            std::cerr << "Invalid remote directory: " << remote_path << "\n";
            return EXIT_FAILURE;
        }
        machine->SetHostFsRoot(remote_path);
    }
    if (!welcome && !persistent_memory.Load(*machine)) return EXIT_FAILURE;
    if (!welcome && !m2::frontend::LoadYmzRom(*machine, ymz_rom_path, extracted_ymz)) return EXIT_FAILURE;
    for (const auto& cmd : commands) {
        machine->QueueConsoleCommand(cmd);
    }

    QSurfaceFormat format;
    format.setVersion(3, 2);
    format.setProfile(QSurfaceFormat::CoreProfile);
    QSurfaceFormat::setDefaultFormat(format);
    int qt_argc = 1;
    char* qt_argv[] = {argv[0], nullptr};
    QApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
    QApplication app(qt_argc, qt_argv);
    app.setApplicationName("m2emulator");
    app.setApplicationVersion(M2EMU_VERSION);

    SDL_SetMainReady();
    if (!SDL_Init(SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        return EXIT_FAILURE;
    }

    // 44.1 kHz stereo S16 audio stream matching Bulldog DSPP rate.
    SDL_AudioSpec audio_spec{};
    audio_spec.format = SDL_AUDIO_S16;
    audio_spec.channels = 2;
    audio_spec.freq = static_cast<int>(m2::Dspp::kSampleRateHz);
    SDL_AudioStream* audio_stream =
        SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &audio_spec, nullptr, nullptr);
    if (audio_stream) {
        SDL_ResumeAudioStreamDevice(audio_stream);
    }

    EmuThread emu(machine, audio_stream);
    emu.SetMaxFrames(max_frames);

    machine->Bulldog().ControllerPort().SetMouseConnected(mouse_connected);
    machine->Bulldog().ControllerPort().SetFlightstickConnected(flightstick);
    machine->Bulldog().ControllerPort().SetLightgunConnected(lightgun);
    // The title averages over a few samples, so a low frame rate still reads steadily.
    struct SpeedSample { m2::u64 wall_ns, pictures; std::chrono::nanoseconds emulated; };
    constexpr std::size_t kSpeedSamples = 5;
    constexpr m2::u64 kSpeedSampleNs = 500000000ULL;
    std::deque<SpeedSample> speed_samples;
    double measured_fps = 0.0, measured_speed = 0.0;

    global_settings.scale = initial_scale;
    Shell shell(settings_path, global_settings, welcome);
    int controller_count = 0;
    auto* controller_ids = SDL_GetJoysticks(&controller_count);
    for (int i = 0; i < controller_count; ++i) shell.input.AddController(controller_ids[i]);
    SDL_free(controller_ids);
    shell.uncapped = uncapped;
    shell.SyncActions();
    auto& paused = shell.paused;
    auto* video = shell.video;
    shell.active_profile_path=startup_profile;
    auto& launch = shell.launch;
    launch.input_bindings = resolved_frontend.input_bindings;
    launch.profile_bindings = resolved_frontend.profile_bindings;
    launch.crosshair=resolved_frontend.crosshair;
    launch.profile = config.profile == m2::HardwareProfile::DevKit16MB ? "devkit" :
                     config.profile == m2::HardwareProfile::KonamiArcade ? "konami" :
                     config.profile == m2::HardwareProfile::KioskM2X ? "kiosk" : "fz35s";
    launch.preset = config.profile == m2::HardwareProfile::DevKit16MB ? m2::frontend::HardwarePreset::DevKit16MB :
                    config.profile == m2::HardwareProfile::KonamiArcade ? m2::frontend::HardwarePreset::KonamiArcade : config.profile == m2::HardwareProfile::KioskM2X ? m2::frontend::HardwarePreset::FZ21S : m2::frontend::HardwarePreset::FZ35S;
    launch.boot_rom = rom_path.string(); launch.dbinfo = dbinfo_path.string();
    launch.disc_path = disc_path.string(); launch.hard_disk_path = hard_disk_path.string(); launch.superdisk_path = floppy_path.string();
    launch.remote_dir = remote_path.string(); launch.startup_commands = commands; launch.diag_port = diag_port;
    launch.ram_mib = static_cast<int>(config.override_ram_bytes / (1024U*1024U));
    launch.arcade_dips = static_cast<int>(arcade_dips); launch.arcade_hires = arcade_hires; launch.ymz_rom_path = ymz_rom_path.string();
    launch.pad_count = static_cast<int>(pad_count); launch.arcade_lightgun_crosshair = crosshair;
    launch.control_port_mode = mouse_connected ? m2::frontend::ControlPortMode::Mouse : flightstick ? m2::frontend::ControlPortMode::Flightstick : lightgun ? m2::frontend::ControlPortMode::Lightgun : m2::frontend::ControlPortMode::Pads;
    launch.nvram_path = persistent_memory.nvram_path.string(); launch.storage_card_path = persistent_memory.storage_path.string();
    launch.storage_card_rom_path = persistent_memory.storage_rom_path.string(); launch.sram_path = persistent_memory.sram_disk_path.string();
    launch.eeprom_path = persistent_memory.eeprom_path.string(); launch.timekeeper_path = persistent_memory.timekeeper_path.string();
    if (!welcome) {
        const auto media_path=!disc_path.empty()?disc_path:!remote_path.empty()?remote_path:rom_path;
        if (!media_path.empty()) shell.SetAdvisory(m2::frontend::FingerprintMedia(media_path), true);
    }
    auto apply_live = [&] {
        pad_count = static_cast<unsigned>(launch.pad_count);
        mouse_connected = launch.control_port_mode == m2::frontend::ControlPortMode::Mouse;
        flightstick = launch.control_port_mode == m2::frontend::ControlPortMode::Flightstick;
        lightgun = launch.control_port_mode == m2::frontend::ControlPortMode::Lightgun;
        crosshair = launch.arcade_lightgun_crosshair;
        auto& port = machine->Bulldog().ControllerPort();
        port.SetMouseConnected(mouse_connected); port.SetFlightstickConnected(flightstick); port.SetLightgunConnected(lightgun);
    };
    auto boot = [&]() -> bool {
        if (!shell.PrepareBoot()) return false;
        // Stage an entire new machine. Failed loads leave the running machine intact.
        m2::MachineConfig next_config{};
        if (!ParseProfile(launch.profile, next_config.profile)) { shell.ShowError("Unknown hardware profile"); return false; }
        if (launch.ram_mib) next_config.override_ram_bytes = static_cast<m2::u32>(launch.ram_mib)*1024U*1024U;
        if (!launch.hard_disk_path.empty() && !launch.superdisk_path.empty()) {
            shell.ShowError("IDE HDD and SuperDisk share one slot. Clear one to continue."); return false;
        }
        auto next = std::make_unique<m2::Machine>(next_config);
        std::string error;
        std::vector<m2::u8> boot, zip_ymz;
        if (launch.boot_rom.empty()) {
            shell.ShowError("Boot ROM is not configured.");
            return false;
        }
        if (!m2::frontend::LoadBootRomAsset(launch.boot_rom,boot,zip_ymz,error)) { shell.ShowError(error); return false; }
        next->LoadBootRom(boot);
        if (!launch.dbinfo.empty()) {
            std::vector<m2::u8> info;
            if (!m2::frontend::LoadSmallFile(launch.dbinfo, info)) { shell.ShowError("Cannot load DebuggerInfo"); return false; }
            next->LoadDebugInfo(info);
        }
        auto disc = std::make_shared<m2::DiscImage>();
        if (!launch.disc_path.empty()) {
            if (!disc->Load(launch.disc_path, error)) { shell.ShowError(error); return false; }
            next->MountDisc(disc);
        }
        if (!launch.hard_disk_path.empty() && !next->LoadHardDisk(launch.hard_disk_path,error)) { shell.ShowError(error); return false; }
        if (!launch.superdisk_path.empty() && !next->LoadFloppy(launch.superdisk_path,error)) { shell.ShowError(error); return false; }
        if (!launch.remote_dir.empty()) {
            std::error_code ec;
            if (!std::filesystem::is_directory(launch.remote_dir, ec)) { shell.ShowError("Invalid /remote folder"); return false; }
            next->SetHostFsRoot(launch.remote_dir);
        }
        m2::frontend::PersistentMemory persistence;
        persistence.nvram_path = launch.nvram_path; persistence.storage_path = launch.storage_card_path;
        persistence.storage_rom_path = launch.storage_card_rom_path; persistence.sram_disk_path = launch.sram_path;
        persistence.eeprom_path = launch.eeprom_path; persistence.timekeeper_path = launch.timekeeper_path;
        if (!launch.nvram_defaults.empty() &&
            m2::frontend::LoadKonamiNvramDefaults(launch.nvram_defaults, launch.nvram_defaults_set, persistence.eeprom_default, persistence.timekeeper_default)) {
            m2::frontend::SetKonamiNvramRegion(persistence.eeprom_default, launch.nvram_region);
            m2::frontend::SetKonamiNvramRegion(persistence.timekeeper_default, launch.nvram_region);
        }
        next->SystemCde().SetDiagPortConnected(launch.diag_port);
        if (next_config.profile == m2::HardwareProfile::KonamiArcade) next->SetArcadeDips(static_cast<m2::u8>(launch.arcade_dips), !launch.arcade_hires);
        next->SetConsoleCallback(console_callback);
        for (const auto& cmd : launch.startup_commands) next->QueueConsoleCommand(cmd);
        std::string failure;
        {
            // The running machine stays paused from its final save until the swap,
            // so the replacement opens backing files with every write flushed.
            auto lock = emu.Acquire();
            if (machine_started && !persistent_memory.Save(*machine)) failure = "Cannot save persistent memory";
            else if (!persistence.Load(*next) || !m2::frontend::LoadYmzRom(*next, launch.ymz_rom_path, zip_ymz))
                failure = "Cannot load persistent memory or YMZ ROM";
            if (failure.empty()) {
                machine = std::move(next); config = next_config; persistent_memory = std::move(persistence);
                commands = launch.startup_commands; inserted_disc = launch.disc_path.empty() ? nullptr : disc;
                arcade_hires = launch.arcade_hires; apply_live(); machine_started = true;
                emu.ClearAudio();
                emu.DropFrames();
            }
        }
        if (!failure.empty()) { shell.ShowError(failure); return false; }
        shell.MachineBooted();
        return true;
    };
    const auto sync_title = [&] {
        if (!shell.stopped) {
            const auto active = shell.ActiveTitle();
            const std::string_view label = active.empty() ? std::string_view(machine->ProfileSpec().name) : std::string_view(active);
            shell.setWindowTitle(QString::fromStdString(FormatTitle(label, measured_fps, measured_speed, paused, shell.uncapped)));
        }
    };
    const auto sync_run_state = [&] { emu.SetRunState(!shell.stopped && !paused, shell.uncapped); };
    const auto run_action = [&](Action action) {
        if (shell.stopped && action != Action::Boot && action != Action::ApplyLive) return false;
        switch (action) {
        case Action::Stop: {
            bool saved = false;
            {
                auto lock = emu.Acquire();
                emu.SetRunState(false, false);
                saved = persistent_memory.Save(*machine);
                if (saved) machine_started = false;
                emu.ClearAudio();
            }
            if (!saved) { shell.ShowError("Cannot save persistent memory"); return false; }
            shell.MachineStopped();
            break;
        }
        case Action::Boot: {
            const bool ok = boot();
            if (ok) sync_title();
            return ok;
        }
        case Action::ApplyLive: {
            auto lock = emu.Acquire();
            apply_live();
            break;
        }
        case Action::PauseChanged:
            if (paused) {
                // Let the frame in flight finish before dropping its audio.
                sync_run_state();
                auto lock = emu.Acquire();
                emu.ClearAudio();
            }
            sync_title();
            break;
        case Action::HardReset: {
            auto lock = emu.Acquire();
            machine->Reset();
            for (const auto& cmd : commands) machine->QueueConsoleCommand(cmd);
            break;
        }
        case Action::SoftReset: {
            auto lock = emu.Acquire();
            machine->SoftReset();
            break;
        }
        case Action::Step:
            if (paused) emu.Step();
            break;
        case Action::Eject: {
            {
                auto lock = emu.Acquire();
                machine->EjectDisc();
            }
            shell.Toast("Disc ejected");
            break;
        }
        case Action::Reinsert:
            if (inserted_disc) {
                {
                    auto lock = emu.Acquire();
                    machine->InsertDisc(inserted_disc);
                }
                shell.Toast("Disc inserted");
            }
            break;
        case Action::Insert: {
            auto disc = std::make_shared<m2::DiscImage>();
            std::string error;
            if (!disc->Load(launch.disc_path, error)) { shell.ShowError(error); return false; }
            {
                auto lock = emu.Acquire();
                machine->InsertDisc(disc);
            }
            inserted_disc = std::move(disc);
            shell.Toast("Inserted " + std::filesystem::path(launch.disc_path).filename().string());
            break;
        }
        }
        return true;
    };
    shell.dispatch = [&](Action action) {
        const bool ok = run_action(action);
        sync_run_state();
        return ok;
    };

    video->shortcut = [&](QKeyEvent& event) {
        switch (event.key()) {
        case Qt::Key_F1:
            shell.TogglePause();
            return true;
        case Qt::Key_F2: shell.dispatch(Action::Step); return true;
        case Qt::Key_F5: shell.dispatch(Action::HardReset); return true;
        case Qt::Key_F6: shell.dispatch(Action::SoftReset); return true;
        case Qt::Key_F7: shell.dispatch(Action::Eject); return true;
        case Qt::Key_F8: shell.dispatch(Action::Reinsert); return true;
        case Qt::Key_Tab:
            shell.ToggleUncapped();
            return true;
        case Qt::Key_Escape:
            // Esc only leaves fullscreen; otherwise it reaches the guest.
            if (!shell.isFullScreen()) return false;
            shell.ToggleFullscreen();
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (!event.modifiers().testFlag(Qt::AltModifier)) return false;
            shell.ToggleFullscreen();
            return true;
        case Qt::Key_F12: {
            if (shell.stopped) return true;
            std::string shot;
            bool saved = false;
            {
                auto lock = emu.Acquire();
                shot = "m2_frame_" + std::to_string(machine->FrameCount()) + ".ppm";
                saved = SaveFramebufferPpm(machine->CurrentFramebuffer(), shot);
            }
            if (saved) {
                std::cout << "\n[m2emulator] Saved screenshot: " << shot << "\n";
                shell.Toast("Saved screenshot: " + shot);
            }
            return true;
        }
        default: return false;
        }
    };

    bool console_open = true;
    shell.console_draw = [&] {
        // Commands wait until the console lock is released: the machine holds its
        // own lock while it prints, so taking both here could deadlock.
        std::vector<std::string> submitted;
        {
            const std::scoped_lock lock(console_mutex);
            console_drawer.Draw(console_open, console_buffer, [&](std::string_view command) {
                submitted.emplace_back(command);
            });
        }
        if (submitted.empty() || shell.stopped) return;
        auto lock = emu.Acquire();
        for (auto& command : submitted) machine->QueueConsoleCommand(std::move(command));
    };
    video->crosshair = [&](QPainter& painter, QPointF center, std::size_t gun) {
        if (!crosshair || shell.stopped ||
            (!lightgun && config.profile != m2::HardwareProfile::KonamiArcade)) return;
        const auto& settings = launch.crosshair;
        auto color = QColor::fromRgbF(settings.color[0], settings.color[1], settings.color[2], settings.color[3]);
        // Gun 2 uses the complementary hue so the two crosshairs stay distinguishable.
        if (gun == 1) {
            const int hue = color.hslHue();
            color.setHsl(hue < 0 ? 0 : (hue + 180) % 360, std::max(color.hslSaturation(), 160), color.lightness(), color.alpha());
        }
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(color, 2));
        const qreal size = settings.size;
        if (settings.style == m2::frontend::CrosshairStyle::Dot) {
            painter.setBrush(color);
            painter.setPen(Qt::NoPen);
            painter.drawEllipse(center, size, size);
        } else if (settings.style == m2::frontend::CrosshairStyle::Circle) {
            painter.drawEllipse(center, size, size);
        } else {
            painter.drawLine(center - QPointF(size, 0), center + QPointF(size, 0));
            painter.drawLine(center - QPointF(0, size), center + QPointF(0, size));
        }
    };

    // Input is sampled well above the frame rate so the emulation thread always
    // starts a frame with state at most a few milliseconds old.
    QTimer input_timer;
    input_timer.setTimerType(Qt::PreciseTimer);
    QObject::connect(&input_timer, &QTimer::timeout, &shell, [&] {
        SDL_Event event{};
        bool captured_input = false;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_JOYSTICK_ADDED) shell.input.AddController(event.jdevice.which);
            else if (event.type == SDL_EVENT_JOYSTICK_REMOVED) shell.input.RemoveController(event.jdevice.which);
            else if (shell.input.ProcessEvent(event)) captured_input = true;
        }
        // Inputs previews unsaved assignments while it is open.
        shell.input.AssignControllers(shell.input.open ? shell.input.assignments : shell.global.controller_assignments);

        using B = m2::ControlPadButtons;
        const bool focused = video->hasFocus() && shell.isActiveWindow();
        const bool input_enabled = !shell.stopped && !captured_input && !shell.input.Capturing() &&
            !QApplication::activeModalWidget() && (!shell.input.open || focused);
        // The pointer needs no click or keyboard focus: hovering the picture is enough.
        const bool pointer_enabled = input_enabled && shell.isActiveWindow();
        const bool mouse_active = pointer_enabled && video->underMouse();
        const auto& bindings = launch.input_bindings;
        const auto uses_mouse = [](const auto& controls) {
            return controls[0].gamepad_button.starts_with("Mouse ") || controls[1].gamepad_button.starts_with("Mouse ");
        };
        video->SetRelativeMouse(mouse_connected && uses_mouse(bindings.mouse) && pointer_enabled);
        const auto pointer = mouse_active ? video->Aim() : std::nullopt;
        const auto buttons = mouse_active ? QApplication::mouseButtons() : Qt::NoButton;
        Uint32 pointer_buttons = 0;
        if (buttons.testFlag(Qt::LeftButton)) pointer_buttons |= SDL_BUTTON_LMASK;
        if (buttons.testFlag(Qt::MiddleButton)) pointer_buttons |= SDL_BUTTON_MMASK;
        if (buttons.testFlag(Qt::RightButton)) pointer_buttons |= SDL_BUTTON_RMASK;
        if (buttons.testFlag(Qt::BackButton)) pointer_buttons |= SDL_BUTTON_X1MASK;
        if (buttons.testFlag(Qt::ForwardButton)) pointer_buttons |= SDL_BUTTON_X2MASK;
        const auto controller = [&](unsigned player) { return input_enabled ? shell.input.Pad(player) : nullptr; };
        const auto held = [&](const m2::frontend::InputBinding& binding, unsigned player, bool use_pointer = true) {
            return BindingHeld(binding, focused && input_enabled ? video->keys.data() : nullptr,
                controller(player), use_pointer ? pointer_buttons : 0);
        };
        // Qt reports one system mouse, so only pointer 0 exists here. Hosts that can
        // tell mice apart would fill one entry per device ("Mouse 2 X" reads index 1).
        const std::array<std::optional<QPointF>, 1> pointers{pointer};
        // Aim from the gun's own bindings. No position means off screen, so a shot
        // there reloads, as on the cabinets.
        const auto gun_aim = [&](const auto& gun, unsigned player) -> std::optional<QPointF> {
            const auto coordinate = [&](const std::string& source) -> std::optional<qreal> {
                if (const auto axis = m2::frontend::PointerAxis(source)) {
                    if (axis->first >= pointers.size() || !pointers[axis->first]) return std::nullopt;
                    const auto& point = *pointers[axis->first];
                    return axis->second ? point.y() : point.x();
                }
                if (auto value = ReadControllerAxis(source, controller(player)))
                    return std::min(static_cast<qreal>((*value + 1.0f) / 2.0f), 0.99999);
                return {};
            };
            const auto x = coordinate(gun[0].gamepad_button);
            const auto y = coordinate(gun[1].gamepad_button);
            if (x && y) return QPointF(*x, *y);
            return {};
        };
        m2::qt::InputFrame input;
        video->crosshair_positions = {};
        const bool arcade_mode = config.profile == m2::HardwareProfile::KonamiArcade;
        if (arcade_mode) {
            const auto& jamma = bindings.jamma;
            input.arcade = true;
            input.jamma = {held(jamma[0], 0), held(jamma[1], 1), held(jamma[2], 0), held(jamma[3], 0)};
            // Each gun has its own bindings and reads its player's controller (gun 1 -> Player 1).
            for (unsigned player = 0; player < 2; ++player) {
                const auto& bound = player == 0 ? bindings.lightgun : bindings.lightgun2;
                m2::ArcadeGun gun;
                gun.trigger = held(bound[2], player);
                gun.reload = held(bound[3], player);
                if (const auto aim = gun_aim(bound, player)) {
                    gun.x = static_cast<m2::i32>(aim->x() * (arcade_hires ? 512 : 640));
                    gun.y = static_cast<m2::i32>(aim->y() * (arcade_hires ? 384 : 240));
                    video->crosshair_positions[player] = aim;
                }
                input.guns[player] = gun;
            }
        }
        constexpr std::array<B, 11> control_buttons{B::Up, B::Down, B::Left, B::Right, B::A, B::B, B::C, B::L, B::R, B::Start, B::Stop};
        for (m2::u32 port = 0; port < bindings.pads.size(); ++port) {
            auto state = B::None;
            for (std::size_t i = 0; i < control_buttons.size(); ++i) {
                if (held(bindings.pads[port][i], port) ||
                    (arcade_mode && port == 1 && held(bindings.jamma[i + 4], port)))
                    state = state | control_buttons[i];
            }
            input.pad_connected[port] = port < pad_count;
            input.pads[port] = state;
        }
        if (flightstick) {
            const auto axis = [&](std::size_t i) -> m2::u16 {
                const auto value = ReadControllerAxis(bindings.flightstick[i].gamepad_button, controller(0)).value_or(0);
                return static_cast<m2::u16>(std::clamp(512.0f + value * 512.0f, 0.0f, 1023.0f));
            };
            m2::u32 state = 0;
            for (std::size_t i = 3; i < bindings.flightstick.size(); ++i)
                if (held(bindings.flightstick[i], 0)) state |= 0x80000000U >> (i - 3);
            input.flightstick = true;
            input.stick = {axis(0), axis(1), axis(2)};
            input.stick_buttons = state;
        }
        if (lightgun) {
            const auto aim = gun_aim(bindings.lightgun, 0);
            if (!arcade_mode) video->crosshair_positions[0] = aim;
            const int width = static_cast<int>(video->FrameWidth());
            const int height = static_cast<int>(video->FrameHeight());
            input.lightgun = true;
            input.gun_report = m2::frontend::MapLightgun(
                aim ? static_cast<int>(aim->x() * width) : -1,
                aim ? static_cast<int>(aim->y() * height) : -1,
                width, height, held(bindings.lightgun[2], 0), held(bindings.lightgun[3], 0));
        }
        m2::i32 mouse_dx = 0, mouse_dy = 0;
        if (mouse_connected) {
            // Pointer motion is held back while paused and delivered on resume.
            const auto movement = !shell.stopped && !paused ? video->TakeMouseDelta() : QPointF();
            const auto delta = [&](std::size_t axis, m2::i32& pointer, m2::i32& rate) {
                const auto& source = bindings.mouse[axis].gamepad_button;
                if (source == "Mouse X") pointer = static_cast<m2::i32>(movement.x());
                else if (source == "Mouse Y") pointer = static_cast<m2::i32>(movement.y());
                else {
                    const float value = ReadControllerAxis(source, controller(0)).value_or(0);
                    rate = std::abs(value) > 0.15f ? static_cast<m2::i32>(value * 18) : 0;
                }
            };
            input.mouse = true;
            delta(0, mouse_dx, input.mouse_rate_x);
            delta(1, mouse_dy, input.mouse_rate_y);
            for (std::size_t i = 2; i < bindings.mouse.size(); ++i)
                if (held(bindings.mouse[i], 0)) input.mouse_buttons |= static_cast<m2::u8>(8U >> (i - 2));
        }
        emu.SubmitInput(input, mouse_dx, mouse_dy);
    });

    // Tools, the title and run state refresh at display rate, even while paused.
    QTimer ui_timer;
    QObject::connect(&ui_timer, &QTimer::timeout, &shell, [&] {
        sync_run_state();
        shell.UpdateTools();
        if (shell.stopped || paused) {
            speed_samples.clear();
            return;
        }
        const auto now_ns = SDL_GetTicksNS();
        if (!speed_samples.empty() && now_ns - speed_samples.back().wall_ns < kSpeedSampleNs) return;
        speed_samples.push_back({now_ns, emu.PicturesDrawn(), emu.EmulatedTime()});
        if (speed_samples.size() > kSpeedSamples) speed_samples.pop_front();
        if (speed_samples.size() < 2) return;
        const auto& first = speed_samples.front();
        const auto& last = speed_samples.back();
        const auto wall_ns = static_cast<double>(last.wall_ns - first.wall_ns);
        measured_fps = static_cast<double>(last.pictures - first.pictures) * 1e9 / wall_ns;
        measured_speed = static_cast<double>((last.emulated - first.emulated).count()) / wall_ns;
        sync_title();
    });

    // The emulation thread announces each frame; one queued presentation at a
    // time is enough, since presenting always takes the newest due frame. Frames
    // finished early wait on the timer.
    std::atomic<bool> present_queued{false};
    QTimer present_timer;
    present_timer.setTimerType(Qt::PreciseTimer);
    present_timer.setSingleShot(true);
    const auto present = [&] {
        present_queued.store(false);
        emu.SetAudioStretch(shell.global.audio_stretch);
        if (shell.stopped) return;
        video->Present(emu, shell.global.keep_aspect, shell.global.integer_scale);
        if (const auto delay = emu.NextFrameDelay())
            present_timer.start(std::chrono::ceil<std::chrono::milliseconds>(*delay));
    };
    QObject::connect(&present_timer, &QTimer::timeout, &shell, present);

    emu.SetAudioStretch(shell.global.audio_stretch);
    sync_title();
    if (start_fullscreen) shell.ToggleFullscreen();
    else shell.show();
    sync_run_state();
    emu.Start(
        [&] {
            if (!present_queued.exchange(true)) QMetaObject::invokeMethod(&shell, present, Qt::QueuedConnection);
        },
        [&] { QMetaObject::invokeMethod(&app, &QCoreApplication::quit, Qt::QueuedConnection); });
    input_timer.start(4);
    ui_timer.start(16);
    const int result = app.exec();
    input_timer.stop();
    ui_timer.stop();
    present_timer.stop();
    emu.Stop();

    if (audio_stream) SDL_DestroyAudioStream(audio_stream);
    shell.input.CloseControllers();
    SDL_Quit();
    return result == 0 && (!machine_started || persistent_memory.Save(*machine)) ? EXIT_SUCCESS : EXIT_FAILURE;
}
