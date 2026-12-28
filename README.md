# m2emulator

m2emulator is an experimental cross-platform emulator for 3DO M2 software that can emulate an FZ-21S, FZ-35S, the devkit, or Konami M2. The emulator is a work in progress but already has an extremely high level of compatibility, and all known publicly-available software function properly. As the current focus is to keep this cycle-accurate, some software cannot run at full-speed yet.

The application is designed on purpose to give maximum flexibility in terms of hardware setup, so all software from the past, present, or future could potentially run. I have attempted to make the GUI as user friendly as possible with automatic setup for known software so you don't have to deal with most of the available options. As more software is discovered, I will try to keep this updated with automatic setup profiles.

## Compatibility

See [COMPATIBILITY.md](COMPATIBILITY.md) for known software emulation status.

## Structure

- `src/core/` (`m2core`): Emulator core 
- `src/cli/` (`m2emulator-cli`): Headless CLI runner.
- `src/qt/` (`m2emulator`): Desktop frontend built on Qt 6.
- - `src/frontend/`: Frontend profiles, settings, and helpers
- `tests/`: CTest.

## Building

Requires a C++20 compiler, CMake (>= 3.24), Ninja, and zlib. Desktop frontend requires Qt (>= 6.5, `Widgets` and `OpenGLWidgets`) and SDL (>= 3.2).

```sh
cmake --preset debug
cmake --build --preset debug --parallel
ctest --preset debug
```

Use `-DM2_BUILD_GUI=OFF` for a headless build or `-DM2_REQUIRE_GUI=ON` to require the desktop frontend. Pass `CMAKE_PREFIX_PATH` if Qt is installed outside default search paths.

Run the desktop app or headless CLI:

```sh
./build/debug/src/qt/m2emulator
./build/debug/src/cli/m2emulator-cli --profile fz35s --frames 1
```

## License

Licensed under the **GNU General Public License v2.0 or later** (`GPL-2.0-or-later`). See [LICENSE](LICENSE).
