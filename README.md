# m2emulator

Experimental cross-platform emulator for 3DO M2 / M2X software (FZ-35S/FZ-21S titles, developer kits, Konami M2 arcade hardware, and Panasonic M2/M2X kiosks).

> Early development — features, CLI flags, and the UI are actively changing.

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

Build in Release for realistic numbers, then attribute frame time to emulator
subsystems with `--frame-profile`:

```sh
./build/release/src/cli/m2emulator-cli --profile fz35s \
  --rom path/to/boot-rom.bin --disc path/to/game.iso \
  --frames 600 --bench --frame-profile detail --hash
```

`coarse` reports the whole CPU core plus each per-slice peripheral. `detail`
splits the CPU core into the master and slave PPC602, interrupt lines, graphics
engine, and audio DSP. Attribution samples a phase tag from a host thread, so it
works even where the host clock is too coarse to time a single emulated step;
frame total still comes from the host clock. Profiling is passive, so `--hash`
output is identical with and without it, at a few percent of host overhead while
enabled.

`--graphics-profile` adds opt-in triangle and covered-sample counts grouped by
texture, blending, depth, source-read and flat-color state. Covered samples include
scissor, depth and discard rejects; packed-fill fast-path counts describe
eligible triangles and their covered samples. Counters survive guest resets. Use
`--reference-rasterizer` to disable raster fast paths for equal-workload timing
and hash comparisons against the same binary.

Blend tuples report A/B multiplier controls and the ALU operation/scale, sorted
by covered samples outside the packed-fill cache (`general_covered_pixels`).
`specialized_covered_pixels` is the subset eligible for the specialized blend.
These counts also include samples rejected before shading.

## License

Licensed under the **GNU General Public License v2.0 or later** (`GPL-2.0-or-later`). See [LICENSE](LICENSE).
