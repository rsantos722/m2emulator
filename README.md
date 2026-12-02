# m2emulator

Experimental cross-platform emulator for 3DO M2 / M2X software (consumer/prototype titles, developer kits, Konami M2 arcade hardware, and Panasonic M2/M2X kiosks).

## Stack & Structure

- **Language**: ISO C++20 (`CMAKE_CXX_EXTENSIONS OFF`) with deterministic floating-point flags (`-ffp-contract=off -fno-fast-math` / `/fp:precise /fp:contract-`) for PowerPC 602 and Triangle Engine accuracy.
- **Build**: CMake (>= 3.24) + Ninja, with a pinned libchdr source download at configure time for static CHD decoding.
- **Layout**:
  - `src/core/` (`m2core`): Platform-agnostic emulator core (dual PPC602, memory bus, Bulldog ASIC, CDE, board expansions, scheduler). 
  - `src/cli/` (`m2emu-cli`): Minimal headless runner for boot bring-up and debugging.
  - `src/sdl/` (`m2emu`): Optional SDL3 live window frontend (built automatically when SDL3 >= 3.2 is found).
  - `tests/`: CTest unit tests.

## Compatibility

See [COMPATIBILITY.md](COMPATIBILITY.md) for the tracked list of known publicly dumped M2/M2X software and current emulation status.

## Building

```sh
cmake --preset debug
cmake --build --preset debug --parallel
ctest --preset debug

./build/debug/src/cli/m2emu-cli --profile consumer --frames 1
```

## Media and controllers

`--disc` accepts ISO-2048, BIN/CUE, CHD, and CDRDAO TOC images. TOC files with
missing internal filenames can use a sibling `.bin` with the TOC's basename.

The headless runner accepts repeatable `--eject-disc <frame>` and
`--swap-disc <frame>:<path>` events. Frames start at zero; events at the same
frame execute in argument order. SDL's F7 key ejects the disc; F8
inserts the configured `--disc` image.

Use `--pads <1-8>`, `--flightstick`, and `--lightgun` in the headless runner to
connect consumer Control Port pods. The core accepts three 10-bit flightstick
axes and native lightgun beam-clock/hit-count reports through `ControlPort`.

## License

`m2emulator` is licensed under the **GNU General Public License v2.0 or later** (`GPL-2.0-or-later`). See [LICENSE](LICENSE) for the full text.
