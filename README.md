# m2emulator

Experimental cross-platform emulator for 3DO M2 / M2X software (FZ-35S/FZ-21S titles, developer kits, Konami M2 arcade hardware, and Panasonic M2/M2X kiosks).

> Work in progress. Features, CLI flags, and the UI may change.

## Compatibility

See [COMPATIBILITY.md](COMPATIBILITY.md) for tracked M2/M2X software and current emulation status.

## Structure

- `src/core/` (`m2core`): Platform-agnostic emulator core (dual PPC602, memory bus, Bulldog ASIC, CDE, board expansions, scheduler).
- `src/frontend/`: Shared launch profiles, settings, ROM inspection, and media helpers.
- `src/cli/` (`m2emulator-cli`): Headless CLI runner for bring-up and debugging.
- `src/qt/` (`m2emulator`): Qt 6 desktop frontend (uses SDL3 for audio and gamepads).
- `tests/`: CTest unit tests.

## Building

Requires a C++20 compiler, CMake (>= 3.24), Ninja, and zlib. For the desktop frontend (`m2emulator`), also install Qt (>= 6.5, `Widgets` and `OpenGLWidgets`) and SDL (>= 3.2); on macOS with Homebrew, `brew install qtbase sdl3`.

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

## Profiling

Use a Release build for profiling. `--frame-profile` breaks down frame time by subsystem:

```sh
./build/release/src/cli/m2emulator-cli --profile fz35s \
  --rom path/to/boot-rom.bin --disc path/to/game.iso \
  --frames 600 --bench --frame-profile detail --hash
```

- `coarse` separates the CPU core from per-slice peripherals.
- `detail` splits the CPU core into master/slave PPC602, interrupts, Triangle Engine, and DSPP.

Profiling samples a host-side phase tag rather than timing individual emulated steps, so `--hash` output is unaffected (expect a few percent overhead while enabled).

`--graphics-profile` prints triangle and covered-pixel counts grouped by rasterizer state (texture, blend, depth, source-read, flat color) and blend mode, including pixels rejected before shading. Counters persist across guest resets. Pass `--reference-rasterizer` to disable rasterizer fast paths for A/B timing and hash checks.

## License

Licensed under the **GNU General Public License v2.0 or later** (`GPL-2.0-or-later`). See [LICENSE](LICENSE).
