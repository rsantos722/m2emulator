#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "m2/common/log.h"
#include "m2/machine/machine.h"
#include "m2/media/boot_rom.h"
#include "../frontend/konami.h"
#include "m2/media/disc_image.h"
#include "../frontend/persistent_memory.h"

namespace {

void PrintUsage() {
    std::cout
        << "m2emu " << M2EMU_VERSION << " (SDL3 live window 3DO M2/M2X emulator)\n"
        << "Usage: m2emu [options]\n"
        << "  --profile <consumer|devkit|konami|kiosk>  Hardware profile (default: consumer)\n"
        << "  --ram <8|16>                             Installed SDRAM capacity in MiB\n"
        << "  --rom <path>                              Path to Boot ROM image (1-2 MiB)\n"
        << "  --dbinfo <path>                           Optional DebuggerInfo blob (e.g. dbinfo.flash)\n"
        << "  --disc <path>                             Optional ISO-2048, BIN/CUE, CDRDAO TOC, or CHD disc image\n"
        << "  --hard-disk <path>                        Writable FZ-35S IDE disk image\n"
        << "  --mouse                                   Connect a Control Port mouse\n"
        << "  --storage-card-rom <path>                 Microslot icon ROM accepted by the guest\n"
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
        << "  --diag-port                               Simulate diagnostic serial terminal attached\n"
        << "  --scale <N>                               Initial window scale factor (default: 1)\n"
        << "  --fullscreen                              Start in fullscreen mode\n"
        << "  --uncapped                                Disable 60/50 Hz frame pacing\n"
        << "  --max-frames <N>                          Exit automatically after N frames (0 = run forever)\n"
        << "  --version                                 Print version and exit\n"
        << "  --help                                    Show this help\n"
        << "\nHotkeys:\n"
        << "  Esc        Quit           F1         Pause / Resume\n"
        << "  F7         Eject disc    F8         Insert configured --disc image\n"
        << "  F2         Step 1 frame   Tab        Toggle uncapped speed\n"
        << "  F5         Hard reset     F6         Soft reset\n"
        << "  Pad 0: Arrows=D-Pad, Z/X/C=A/B/C, Q or A=L, E or S=R\n"
        << "         Return=Start/Play, Backspace or RightShift=Stop/X\n"
        << "  Gamepads 0/1: D-Pad/left stick, South/East/West=A/B/C,\n"
        << "               shoulders=L/R, Start=Play, Back=Stop\n"
        << "  F11        Fullscreen     F12        Save PPM screenshot\n";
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

std::string FormatTitle(std::string_view profile_name, double fps, m2::u64 frames, bool paused,
                        bool uncapped) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "m2emu %s — %.*s | %.1f fps | frame %llu%s%s",
                  M2EMU_VERSION, static_cast<int>(profile_name.size()), profile_name.data(), fps,
                  static_cast<unsigned long long>(frames), paused ? " [PAUSED]" : "",
                  uncapped ? " [UNCAPPED]" : "");
    return std::string(buf);
}

}  // namespace

int main(int argc, char* argv[]) {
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
    bool mouse_connected = false;
    bool start_fullscreen = false;
    bool uncapped = false;
    int initial_scale = 1;
    m2::u64 max_frames = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            PrintUsage();
            return EXIT_SUCCESS;
        }
        if (arg == "--version") {
            std::cout << "m2emu " << M2EMU_VERSION << "\n";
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
    m2::Machine machine(config);
    if (arcade_hires || arcade_dips_set)
        machine.SetArcadeDips(static_cast<m2::u8>(arcade_dips), !arcade_hires);
    if (!hard_disk_path.empty()) {
        std::string error;
        if (!machine.LoadHardDisk(hard_disk_path, error)) {
            std::cerr << error << '\n';
            return EXIT_FAILURE;
        }
    }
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
        if (!m2::frontend::LoadSmallFile(dbinfo_path, dbinfo)) {
            std::cerr << "Failed to load dbinfo file: " << dbinfo_path.string() << "\n";
            return EXIT_FAILURE;
        }
        machine.LoadDebugInfo(dbinfo);
    }

    std::shared_ptr<m2::DiscImage> inserted_disc;
    if (!disc_path.empty()) {
        auto disc = std::make_shared<m2::DiscImage>();
        std::string disc_err;
        if (!disc->Load(disc_path, disc_err)) {
            std::cerr << disc_err << "\n";
            return EXIT_FAILURE;
        }
        inserted_disc = disc;
        machine.MountDisc(std::move(disc));
    }

    if (!remote_path.empty()) {
        std::error_code ec;
        if (!std::filesystem::is_directory(remote_path, ec)) {
            std::cerr << "Invalid remote directory: " << remote_path << "\n";
            return EXIT_FAILURE;
        }
        machine.SetHostFsRoot(remote_path);
    }
    if (!persistent_memory.Load(machine)) return EXIT_FAILURE;
    if (!m2::frontend::LoadYmzRom(machine, ymz_rom_path)) return EXIT_FAILURE;
    for (const auto& cmd : commands) {
        machine.QueueConsoleCommand(cmd);
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        return EXIT_FAILURE;
    }

    const auto initial_fb = machine.CurrentFramebuffer();
    m2::u32 tex_w = initial_fb.width > 0 ? initial_fb.width : m2::Vdu::kDefaultWidth;
    m2::u32 tex_h = initial_fb.height > 0 ? initial_fb.height : m2::Vdu::kDefaultHeight;

    const std::string initial_title =
        FormatTitle(machine.ProfileSpec().name, 0.0, 0, false, uncapped);
    SDL_WindowFlags win_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (start_fullscreen) {
        win_flags |= SDL_WINDOW_FULLSCREEN;
    }

    SDL_Window* window = SDL_CreateWindow(initial_title.c_str(),
                                          static_cast<int>(tex_w) * initial_scale,
                                          static_cast<int>(tex_h) * initial_scale, win_flags);
    if (!window) {
        std::cerr << "SDL_CreateWindow failed: " << SDL_GetError() << "\n";
        SDL_Quit();
        return EXIT_FAILURE;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        std::cerr << "SDL_CreateRenderer failed: " << SDL_GetError() << "\n";
        SDL_DestroyWindow(window);
        SDL_Quit();
        return EXIT_FAILURE;
    }
    SDL_SetRenderVSync(renderer, uncapped ? 0 : 1);
    SDL_SetRenderLogicalPresentation(renderer, static_cast<int>(tex_w), static_cast<int>(tex_h),
                                     SDL_LOGICAL_PRESENTATION_LETTERBOX);

    auto create_texture = [&](m2::u32 w, m2::u32 h) -> SDL_Texture* {
        SDL_Texture* t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                           SDL_TEXTUREACCESS_STREAMING, static_cast<int>(w),
                                           static_cast<int>(h));
        if (t) {
            SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
        }
        return t;
    };

    SDL_Texture* framebuffer_tex = create_texture(tex_w, tex_h);
    if (!framebuffer_tex) {
        std::cerr << "SDL_CreateTexture failed: " << SDL_GetError() << "\n";
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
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

    const m2::u64 target_frame_ns = 1000000000ULL * machine.CyclesPerFrame() / machine.ProfileSpec().cpu_clock_hz;
    const auto samples_per_frame = static_cast<std::size_t>(
        (m2::Dspp::kSampleRateHz * machine.CyclesPerFrame() / machine.ProfileSpec().cpu_clock_hz + 1) * 2);
    std::vector<m2::i16> audio_buffer(samples_per_frame, 0);
    const int max_queued_audio_bytes =
        static_cast<int>(samples_per_frame * sizeof(m2::i16) * 4U);

    std::array<SDL_Gamepad*, 2> gamepads{};
    auto add_gamepad = [&](SDL_JoystickID id) {
        for (auto* pad : gamepads) if (pad && SDL_GetGamepadID(pad) == id) return;
        for (auto& pad : gamepads) if (!pad) { pad = SDL_OpenGamepad(id); return; }
    };
    int gamepad_count = 0;
    auto* gamepad_ids = SDL_GetGamepads(&gamepad_count);
    for (int i = 0; i < gamepad_count; ++i) add_gamepad(gamepad_ids[i]);
    SDL_free(gamepad_ids);
    auto& control_port = machine.Bulldog().ControllerPort();
    control_port.SetMouseConnected(mouse_connected);
    if (mouse_connected && !SDL_SetWindowRelativeMouseMode(window, true))
        std::cerr << "Could not capture relative mouse movement: " << SDL_GetError() << '\n';
    bool running = true;
    bool clean_exit = true;
    bool paused = false;
    bool fullscreen = start_fullscreen;
    m2::u64 title_last_ns = SDL_GetTicksNS();
    m2::u64 title_frames = 0;
    double measured_fps = 0.0;

    while (running) {
        const m2::u64 frame_start_ns = SDL_GetTicksNS();
        bool step_one = false;

        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
                add_gamepad(event.gdevice.which);
            } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
                for (auto& pad : gamepads) if (pad && SDL_GetGamepadID(pad) == event.gdevice.which) {
                    SDL_CloseGamepad(pad); pad = nullptr;
                }
            } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                const SDL_Keycode key = event.key.key;
                const bool alt = (event.key.mod & SDL_KMOD_ALT) != 0;
                if (key == SDLK_ESCAPE) {
                    running = false;
                } else if (key == SDLK_F1) {
                    paused = !paused;
                    SDL_SetWindowTitle(window,
                                       FormatTitle(machine.ProfileSpec().name, measured_fps,
                                                   machine.FrameCount(), paused, uncapped)
                                           .c_str());
                } else if (key == SDLK_F2 && paused) {
                    step_one = true;
                } else if (key == SDLK_F5) {
                    machine.Reset();
                    for (const auto& cmd : commands) {
                        machine.QueueConsoleCommand(cmd);
                    }
                } else if (key == SDLK_F6) {
                    machine.SoftReset();
                } else if (key == SDLK_F7) {
                    machine.EjectDisc();
                } else if (key == SDLK_F8) {
                    if (inserted_disc) machine.InsertDisc(inserted_disc);
                } else if (key == SDLK_TAB) {
                    uncapped = !uncapped;
                    SDL_SetRenderVSync(renderer, uncapped ? 0 : 1);
                    SDL_SetWindowTitle(window,
                                       FormatTitle(machine.ProfileSpec().name, measured_fps,
                                                   machine.FrameCount(), paused, uncapped)
                                           .c_str());
                } else if (key == SDLK_F11 || (alt && key == SDLK_RETURN)) {
                    fullscreen = !fullscreen;
                    SDL_SetWindowFullscreen(window, fullscreen);
                } else if (key == SDLK_F12) {
                    const std::string shot =
                        "m2_frame_" + std::to_string(machine.FrameCount()) + ".ppm";
                    if (SaveFramebufferPpm(machine.CurrentFramebuffer(), shot)) {
                        std::cout << "\n[m2emu] Saved screenshot: " << shot << "\n";
                    }
                }
            }
        }

        using B = m2::ControlPadButtons;
        const bool* keys = SDL_GetKeyboardState(nullptr);
        const bool focused = SDL_GetKeyboardFocus() == window;
        m2::ArcadeInputs arcade;
        if (config.profile == m2::HardwareProfile::KonamiArcade) {
            arcade.coin1 = focused && keys[SDL_SCANCODE_5];
            arcade.coin2 = focused && keys[SDL_SCANCODE_6];
            arcade.service = focused && keys[SDL_SCANCODE_9];
            arcade.test = focused && keys[SDL_SCANCODE_F3];
            if (gamepads[0]) arcade.coin1 |= SDL_GetGamepadButton(gamepads[0], SDL_GAMEPAD_BUTTON_BACK);
            if (gamepads[1]) arcade.coin2 |= SDL_GetGamepadButton(gamepads[1], SDL_GAMEPAD_BUTTON_BACK);
            machine.SetArcadeInputs(arcade);
            m2::ArcadeGun gun;
            if (SDL_GetMouseFocus() == window) {
                float x = 0, y = 0;
                const auto held = SDL_GetMouseState(&x, &y);
                gun.trigger = (held & SDL_BUTTON_LMASK) != 0;
                gun.reload = (held & SDL_BUTTON_RMASK) != 0;
                if (SDL_RenderCoordinatesFromWindow(renderer, x, y, &x, &y) &&
                    x >= 0 && y >= 0 && x < static_cast<float>(tex_w) && y < static_cast<float>(tex_h)) {
                    gun.x = static_cast<m2::i32>(x * (arcade_hires ? 512.0f : 640.0f) / static_cast<float>(tex_w));
                    gun.y = static_cast<m2::i32>(y * (arcade_hires ? 384.0f : 240.0f) / static_cast<float>(tex_h));
                }
            }
            const bool player_two = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
            machine.SetArcadeGun(0, player_two ? m2::ArcadeGun{} : gun);
            machine.SetArcadeGun(1, player_two ? gun : m2::ArcadeGun{});
        }
        for (m2::u32 port = 0; port < 2; ++port) {
            auto buttons = B::None;
            auto press = [&](bool down, B button) { if (down) buttons = buttons | button; };
            if (port == 0 && focused) {
                press(keys[SDL_SCANCODE_UP], B::Up); press(keys[SDL_SCANCODE_DOWN], B::Down);
                press(keys[SDL_SCANCODE_LEFT], B::Left); press(keys[SDL_SCANCODE_RIGHT], B::Right);
                press(keys[SDL_SCANCODE_Z], B::A); press(keys[SDL_SCANCODE_X], B::B);
                press(keys[SDL_SCANCODE_C], B::C);
                press(keys[SDL_SCANCODE_Q] || keys[SDL_SCANCODE_A], B::L);
                press(keys[SDL_SCANCODE_E] || keys[SDL_SCANCODE_S], B::R);
                press(keys[SDL_SCANCODE_RETURN], B::Start);
                press(keys[SDL_SCANCODE_BACKSPACE] || keys[SDL_SCANCODE_RSHIFT], B::Stop);
            }
            if (port == 1 && focused && config.profile == m2::HardwareProfile::KonamiArcade) {
                press(keys[SDL_SCANCODE_W], B::Up); press(keys[SDL_SCANCODE_S], B::Down);
                press(keys[SDL_SCANCODE_A], B::Left); press(keys[SDL_SCANCODE_D], B::Right);
                press(keys[SDL_SCANCODE_J], B::A); press(keys[SDL_SCANCODE_K], B::B);
                press(keys[SDL_SCANCODE_L], B::C); press(keys[SDL_SCANCODE_2], B::Start);
            }
            if (auto* pad = gamepads[port]) {
                const auto x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
                const auto y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
                auto held = [&](SDL_GamepadButton b) { return SDL_GetGamepadButton(pad, b); };
                press(held(SDL_GAMEPAD_BUTTON_DPAD_UP) || y < -16000, B::Up);
                press(held(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || y > 16000, B::Down);
                press(held(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || x < -16000, B::Left);
                press(held(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || x > 16000, B::Right);
                press(held(SDL_GAMEPAD_BUTTON_SOUTH), B::A); press(held(SDL_GAMEPAD_BUTTON_EAST), B::B);
                press(held(SDL_GAMEPAD_BUTTON_WEST), B::C);
                press(held(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER), B::L);
                press(held(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER), B::R);
                press(held(SDL_GAMEPAD_BUTTON_START), B::Start); press(held(SDL_GAMEPAD_BUTTON_BACK), B::Stop);
            }
            machine.SetControlPadConnected(port, port == 0 || gamepads[port] != nullptr);
            machine.SetControlPadState(port, buttons);
        }
        if (!paused || step_one) {
            if (mouse_connected) {
                float dx = 0, dy = 0;
                const auto held = SDL_GetRelativeMouseState(&dx, &dy);
                m2::u8 buttons = 0;
                if (held & SDL_BUTTON_LMASK) buttons |= 8U;
                if (held & SDL_BUTTON_MMASK) buttons |= 4U;
                if (held & SDL_BUTTON_RMASK) buttons |= 2U;
                control_port.UpdateMouse(static_cast<m2::i32>(dx), static_cast<m2::i32>(dy), buttons);
            }
            machine.RunFrame();
            ++title_frames;

            audio_buffer = machine.DrainStereoSamples();
            if (audio_stream &&
                SDL_GetAudioStreamQueued(audio_stream) < max_queued_audio_bytes) {
                SDL_PutAudioStreamData(audio_stream, audio_buffer.data(),
                                       static_cast<int>(audio_buffer.size() * sizeof(m2::i16)));
            }
        }

        const auto fb = machine.CurrentFramebuffer();
        if (fb.rgba8888 != nullptr && fb.width > 0 && fb.height > 0) {
            if (fb.width != tex_w || fb.height != tex_h) {
                SDL_DestroyTexture(framebuffer_tex);
                tex_w = fb.width;
                tex_h = fb.height;
                framebuffer_tex = create_texture(tex_w, tex_h);
                if (!framebuffer_tex) {
                    std::cerr << "SDL_CreateTexture resize failed: " << SDL_GetError() << "\n";
                    clean_exit = false;
                    break;
                }
                SDL_SetRenderLogicalPresentation(renderer, static_cast<int>(tex_w),
                                                 static_cast<int>(tex_h),
                                                 SDL_LOGICAL_PRESENTATION_LETTERBOX);
            }
            SDL_UpdateTexture(framebuffer_tex, nullptr, fb.rgba8888,
                              static_cast<int>(fb.width * sizeof(m2::u32)));
        }

        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        SDL_RenderTexture(renderer, framebuffer_tex, nullptr, nullptr);
        SDL_RenderPresent(renderer);

        const m2::u64 now_ns = SDL_GetTicksNS();
        if (now_ns - title_last_ns >= 500000000ULL) {
            measured_fps =
                static_cast<double>(title_frames) * 1e9 / static_cast<double>(now_ns - title_last_ns);
            title_frames = 0;
            title_last_ns = now_ns;
            SDL_SetWindowTitle(window, FormatTitle(machine.ProfileSpec().name, measured_fps,
                                                   machine.FrameCount(), paused, uncapped)
                                           .c_str());
        }

        if (!uncapped || paused) {
            const m2::u64 elapsed_ns = SDL_GetTicksNS() - frame_start_ns;
            if (elapsed_ns < target_frame_ns) {
                SDL_DelayNS(target_frame_ns - elapsed_ns);
            }
        }

        if (max_frames > 0 && machine.FrameCount() >= max_frames) {
            running = false;
        }
    }

    if (audio_stream) {
        SDL_DestroyAudioStream(audio_stream);
    }
    if (framebuffer_tex) {
        SDL_DestroyTexture(framebuffer_tex);
    }
    for (auto* pad : gamepads) if (pad) SDL_CloseGamepad(pad);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return clean_exit && persistent_memory.Save(machine) ? EXIT_SUCCESS : EXIT_FAILURE;
}
