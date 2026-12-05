# m2emulator

Experimental cross-platform emulator for 3DO M2 / M2X software (FZ-35S/FZ-21S titles, developer kits, Konami M2 arcade hardware, and Panasonic M2/M2X kiosks).

## Stack & Structure

- **Language**: ISO C++20 (`CMAKE_CXX_EXTENSIONS OFF`) with deterministic floating-point flags (`-ffp-contract=off -fno-fast-math` / `/fp:precise /fp:contract-`) for PowerPC 602 and Triangle Engine accuracy.
- **Build**: CMake (>= 3.24) + Ninja and zlib development files, with pinned libchdr and nlohmann/json source downloads; the desktop frontend also fetches Dear ImGui v1.91.9b.
- **Layout**:
  - `src/core/` (`m2core`): Platform-agnostic emulator core (dual PPC602, memory bus, Bulldog ASIC, CDE, board expansions, scheduler). 
  - `src/cli/` (`m2emu-cli`): Minimal headless runner for boot bring-up and debugging.
  - `src/qt/` (`m2emu`): Qt 6 desktop frontend with Dear ImGui tools. SDL3 supplies audio and gamepad support.
  - `src/frontend/`: Shared, platform-independent launch profiles, settings, ROM inspection and blank-media helpers.
  - `tests/`: CTest unit tests.

## Compatibility

See [COMPATIBILITY.md](COMPATIBILITY.md) for the tracked list of known publicly dumped M2/M2X software and current emulation status.

## Building

```sh
cmake --preset debug
cmake --build --preset debug --parallel
ctest --preset debug

./build/debug/src/cli/m2emu-cli --profile fz35s --frames 1
```

Install Qt 6.5 or newer (Widgets and OpenGLWidgets) and SDL 3.2 or newer for
the desktop build. On macOS with Homebrew, install `qtbase` and `sdl3`. When
using a Qt installation outside CMake's search paths, pass its prefix through
`CMAKE_PREFIX_PATH`. Use `-DM2_REQUIRE_GUI=ON` to require the desktop target or
`-DM2_BUILD_GUI=OFF` for a headless build.

Launch the desktop application with `./build/debug/src/qt/m2emu`. The DevKit
console and control configuration panels require desktop OpenGL 3.2.

## Media and controllers

`--disc` accepts ISO-2048, BIN/CUE, CHD, and CDRDAO TOC images. TOC files with
missing internal filenames can use a sibling `.bin` with the TOC's basename.

The headless runner accepts repeatable `--eject-disc <frame>` and
`--swap-disc <frame>:<path>` events. Frames start at zero; events at the same
frame execute in argument order. In the desktop app, F7 ejects the disc; F8
inserts the configured `--disc` image.

Use `--pads <1-8>`, `--flightstick`, and `--lightgun` in the headless runner to
connect Control Port pods. The core accepts three 10-bit flightstick
axes and native lightgun beam-clock/hit-count reports through `ControlPort`.

## Frontend and launch profiles

Run `m2emu` without arguments to open the game list. An empty list offers **Add Game
Folder…**, **Open File…** and **Set Up Firmware…**, and shows which firmware is set.
The toolbar holds Open, Play, Pause, Stop, Reset, Fullscreen, Game Config,
Controllers and Settings. The File, Emulation, Media, Controls, View, Debug and Help
menus cover the rest. Titles whose boot ROM is missing show a warning icon. Settings are
saved to `SDL_GetPrefPath("m2emulator", "m2emu")/settings.json`; launch profiles
use `.m2profile.json`. Firmware inspection labels describe size/signature
candidates, not authenticated ROM identities.

Both runners accept raw boot ROMs or MAME ZIP sets with `--rom`, for example
`m2emu-cli --rom /roms/polystar.zip --frames 1`. ZIPs support STORE and DEFLATE;
Konami boot dumps are loaded unchanged, and Total Vice / Evil Night sample ROMs
are extracted automatically. An explicit `--ymz-rom` takes precedence. Clone-only
archives need a complete boot ROM set; EEPROM/timekeeper contents are not imported.
The Library resolves Konami disc boot ROMs from the Settings → Firmware Konami ROMs folder,
from a `bootroms/konami` or `roms` folder beside the media or a library folder,
or from a donor set when a clone-only archive omits the parent boot ROM. An
explicit non-empty boot ROM override still takes precedence; an empty saved
value defers to automatic discovery. A missing boot ROM now opens the machine
configuration instead of booting from blank memory.

`data/software_db.json` supplies optional friendly titles, regions, notes and
recommended launch defaults. Matching keys (`volume_label`, `arcade_set` disc/ZIP
stem, `fingerprint`) accept a string or an array of alternatives; different keys
must all match, case-insensitively. Generic `CD-ROM` labels are deliberately not
used as identities. `arcade_rom_set` names the title's boot/sample ZIP stem;
optional `boot_rom_set` names a donor set for clone-only or partial archives;
optional `required_media` (`hard_disk`, `superdisk` or `storage_card`) opens
configuration when that writable medium is not set. Search order is the user
settings directory, executable location (including adjacent `data/`), then
source/install data. Missing databases are silent; unknown discs remain fully
configurable. **Game Configuration** offers **Reset to Recommended** (or **Reset to Preset
Defaults**); every field remains editable.

Both runners accept `--config <path.json>`. Explicit CLI flags override profile
values regardless of argument order. Resolution uses global defaults, a hardware
preset, optional advisory hints, then user overrides. Advisory hints never
restrict user choices. Example profile:

```json
{
  "preset": "FZ35S",
  "boot_rom": "/path/to/fz35s.bin",
  "disc_path": "/path/to/disc.iso",
  "pad_count": 2,
  "control_port_mode": "Pads"
}
```

Presets are `FZ35S`, `FZ21S` (kiosk/LCCD, 16 MiB),
`DevKit16MB` and `KonamiArcade`; `ram_mib: 0` retains the hardware default.
Control Port changes in **Controllers** or the **Controls** menu apply immediately.
In Game Configuration, **Save & Restart** saves and hard resets a running title.

The desktop frontend accepts `--superdisk <path>`, `--sram <path>`, `--flightstick`,
`--lightgun`, `--pads <1-8>` and `--crosshair`. The headless runner
also accepts `--superdisk` / `--sram` aliases for `--floppy` / `--sram-disk`.
HDD and SuperDisk share one IDE slot;
choose one. Blank images contain zeroed raw sectors and need guest formatting.

Shortcuts: F1 pauses, F2 steps one paused frame, F5/F6 reset,
F7 ejects, F8 reinserts, Tab toggles uncapped speed, F11 toggles fullscreen,
F12 saves a PPM, and F9 toggles the menu bar and toolbar. Fullscreen hides them by
default. Esc leaves fullscreen. **Help → Keyboard Shortcuts** lists every shortcut.
Quitting while a title runs asks for confirmation. Gameplay shortcuts are active when the game view has focus.

Open **Controllers** from the toolbar or from **Controls → Configure Controllers…**.
The shortcut is **Command+I** on macOS and **Ctrl+I** on Windows and Linux.

- The **Control Port** row sets the number of control pads (1-8) and one optional
  extra device: Mouse, Flightstick or Lightgun. Pads stay connected alongside it.
- The sidebar lists connected devices. **Show unconnected devices** lists the rest.
  The Konami preset adds Konami JAMMA, Lightgun 1 and Lightgun 2 for its two guns.
- Each player page chooses a **Physical controller** and shows its bindings.
  **Automatic** assigns controllers in connection order. Assignments apply to all
  titles. A saved controller is restored when SDL identifies it uniquely.
- Each control has one button listing every input bound to it. Click it and press a
  key or controller input. That replaces bindings of the same kind, so a new key
  keeps the controller binding. Shift+click adds another input; each control holds
  up to two keys, two controller inputs and one mouse button. Escape cancels.
  Right-click to pick a mouse button, remove one input, clear all, or invert an axis.
  Lightgun pages also hold the crosshair settings, shared by both guns. Gun 2's
  crosshair uses the complementary color.
- Changes apply live, so they can be tested in game. **Save** keeps them and
  **Cancel** reverts them. With a title open, **Save changes for** chooses all
  titles or only that title. An asterisk marks bindings changed for one title.
  Right-click **Use Default Binding** to restore inheritance.

**Debug → DevKit Console** (**F10**) opens a console window with bounded logs,
auto-scroll, Clear and Copy All. Enter submits a DevKit/homebrew console command;
Up/Down recalls command history. Console output also remains available on stdout.
With a Control Port mouse, the cursor hides while it is over the game view and the
mouse drives the guest; move it out of the view to get it back. Nothing is captured,
so no click or Esc is needed. Movement stops at the screen edge, so use a window
rather than fullscreen for long drags. Mouse and
flightstick bindings use Player 1's controller when a controller input is selected.
Lightgun 1 drives the Control Port lightgun and Konami gun 1. Lightgun 2 drives
Konami gun 2. Each gun has its own bindings and reads its player's controller.
By default the mouse aims gun 1, left-click fires and right-click reloads. Gun 2
aims with Player 2's right stick. Both guns fire and reload with the right and left
triggers. Firing outside the picture is an off-screen shot, which reloads. Lightgun aim
uses nominal NTSC beam timing and may need in-game calibration.

## License

`m2emulator` is licensed under the **GNU General Public License v2.0 or later** (`GPL-2.0-or-later`). See [LICENSE](LICENSE) for the full text.

With no arguments, `m2emu` opens the game list. Add game folders,
refresh, search, and double-click a title to play it. Right-click a row for
Game Configuration, its containing folder, or to reset its game configuration. Settings manages
firmware, library directories, and per-title save isolation (enabled by default).
Isolated saves live in a title-specific directory under the configured saves
root; explicit persistence paths remain authoritative. Storage-card saves require
a configured card ROM.

**File → New Custom System…** saves disc-less DevKit `/remote` folders and startup
commands, or kiosk configurations with an HDD or SuperDisk. Custom systems and game
settings are stored under `profiles/` and `titles/` beside `settings.json`.
`.m2profile.json` files load and save from the **Debug** menu. Stop returns
to the game list. **File → Open…** while a title runs asks before stopping it;
**Media → Swap Disc…** changes the disc instead. Drop a disc onto the game list to boot its saved setup or
configure it; drop a folder to configure a DevKit with `/remote`. During emulation,
dropping a disc swaps the mounted disc.
