# Software Compatibility List

Known publicly dumped **3DO M2 / Panasonic M2 / M2X** firmware, operating system builds, commercial/kiosk discs, prototypes, and SDK samples.

## Status Key

| Status | Meaning |
| --- | --- |
| `Nothing` | Does not boot or not yet tested |
| `Boots` | Executes boot code / initializes hardware |
| `Intro / Menu` | Reaches intro screens, attract mode, or menus |
| `In-Game` | Enters gameplay / main application with major issues |
| `Playable` | Completes with minor graphical, audio, or timing issues |
| `Perfect` | Runs accurately with no known issues |

---

## System Firmware & Operating System

| Title | Profile | Status | Notes |
| --- | --- | --- | --- |
| Portfolio OS SDK Debug Flash Boot ROM (`ROM.m2.flash.debug`) | `ConsumerFZ35S` / `DevKit16MB` | `Boots` | |
| Panasonic FZ-35S Boot ROM | `ConsumerFZ35S` | `Boots` | |
| Panasonic FZ-21S / FZ-21S1 Boot ROM | `KioskM2X` | `Boots` | |
| Konami M2 Boot ROMs (`BOOTROM.8Q`) | `KonamiArcade` | `Boots` | |
| Portfolio OS SDK test disc (`test.cdrom.image`, kernel V33.9) | `ConsumerFZ35S` | `Boots` | |
| Portfolio OS (other v2.7 / v3.0 / v3.1 builds) — Kernel & Shell | `ConsumerFZ35S` / `DevKit16MB` | `Nothing` | |
| Portfolio OS — Storage Manager (`StorageManager`) | `ConsumerFZ35S` | `Playable` | |
| Portfolio OS — Eject Disk (`EjectDisk`) | `ConsumerFZ35S` / `DevKit16MB` | `Nothing` | Built-in ROM app |
| Portfolio OS — pForth (`pforth`) | `ConsumerFZ35S` | `Playable` | |
| Portfolio OS — BattClock (`clock`) | `ConsumerFZ35S` | `Playable` | |
| Portfolio OS — Storage Card (`storagecard.driver`) | `ConsumerFZ35S` | `Playable` | |

---

## Konami M2 Arcade

| Title | Revision / Code | Year | Profile | Status | Notes |
| --- | --- | --- | --- | --- | --- |
| Battle Tryst | `ver JAC` (`636JAC02`) | 1998 | `KonamiArcade` | `In-Game` | 16 MiB SDRAM |
| Battle Tryst | `ver JAA` (`636JAA02`) | 1998 | `KonamiArcade` | `In-Game` | 16 MiB SDRAM, JAA EEPROM and Timekeeper |
| Battle Tryst | `ver AAA` (`636AAA02`) | 1998 | `KonamiArcade` | `In-Game` | 16 MiB SDRAM, AAA EEPROM and Timekeeper |
| Evil Night | `ver UBA` (`810UBA02`) | 1998 | `KonamiArcade` | `Nothing` | Lightgun |
| Evil Night (Hell Night Conversion) | Modded | 1998 | `KonamiArcade` | `Intro / Menu` | Lightgun, low-resolution arcade video, space-padded UBA EEPROM and Timekeeper |
| Hell Night | `ver EAA` (`810EAA02`) | 1998 | `KonamiArcade` | `In-Game` | Lightgun, 512×384 arcade video, initialized EEPROM |
| Heat of Eleven '98 | `ver EAA` (`703EAA02`) | 1998 | `KonamiArcade` | `In-Game` | 16 MiB SDRAM, 512×384 arcade video |
| World Soccer Championship | `ver JAA` (`703JAA02`) | 1998 | `KonamiArcade` | `In-Game` | 16 MiB SDRAM, 512×384 arcade video, JAA EEPROM and Timekeeper |
| Tobe! Polystars | `ver JAA` (`623JAA02`) | 1997 | `KonamiArcade` | `In-Game` | |
| Total Vice | `ver EBA` (`639EBA01`) | 1997 | `KonamiArcade` | `In-Game` | Lightgun |
| Total Vice | `ver EAC` (`639EAC01`) | 1997 | `KonamiArcade` | `Intro / Menu` | Lightgun, 512×384 arcade video, EAC EEPROM |
| Total Vice | `ver EAD` (`639EAD01`) | 1997 | `KonamiArcade` | `Nothing` | Lightgun |
| Total Vice | `ver JAD` (`639JAD01`) | 1997 | `KonamiArcade` | `In-Game` | Lightgun, 512×384 arcade video, JAD EEPROM |
| Total Vice | `ver AAB` (`639AAB01`) | 1997 | `KonamiArcade` | `Intro / Menu` | Lightgun, 512×384 arcade video, AAB EEPROM |
| Total Vice | `ver AAC` (`639AAC01`) | 1997 | `KonamiArcade` | `Intro / Menu` | Lightgun, 512×384 arcade video, AAB EEPROM |
| Total Vice | `ver UAC` (`639UAC01`) | 1997 | `KonamiArcade` | `Intro / Menu` | Lightgun, 512×384 arcade video, UAC EEPROM |

---

## Prototypes & Demo Compilations

| Title | Build / Notes | Profile | Status | Notes |
| --- | --- | --- | --- | --- |
| IMSA presents World Championship Racing | Prototype (`v2.21`) | `ConsumerFZ35S` / `DevKit16MB` | `In-Game` | Requires 16 MiB SDRAM for multiprocessor racing |
| Tobe! Polystars | `poly-wip4` | `DevKit16MB` | `Boots` | SDK flash ROM loader ABI mismatch with OS 32.3 |
| Tobe! Polystars | `poly-wip4` | `ConsumerFZ35S` | `In-Game` | Silent audio (disc sound module has playback stubs) |
| Battle Tryst (FZ-35S) | `btltryst_fz35_01` | `ConsumerFZ35S` | `In-Game` | Requires 16 MiB SDRAM |
| shooter2d | Companion 2D shooter demo | `ConsumerFZ35S` / `DevKit16MB` | `In-Game` | |
| Ironblood | `IB_RUNTIME.ISO` | `ConsumerFZ35S` | `In-Game` | |
| Ironblood | `IB_JOHN_RUNTIME2.ISO` | `ConsumerFZ35S` | `In-Game` | |
| M2 Morsels (Tech Demo Compilation) | *D2* alpha demo, *Skater*, *Reflections*, *Mirror Car*, etc. | `ConsumerFZ35S` | `In-Game` | Guest bug (not emulator): OS 32.3 TE driver frees task-owned timers on demo exit while keeping dangling pointers, corrupting the guest heap after *Mirror Car* causing a freeze |

---

## Panasonic M2 / M2X Kiosk & Commercial Software

| Title | Version / Discs | Profile | Status | Notes |
| --- | --- | --- | --- | --- |
| Pon Pon Land M2 Vol. 1 | 1 disc | `ConsumerFZ35S` / `KioskM2X` | `In-Game` | |
| vizHouse | v1.01 (2002-03-25) | `ConsumerFZ35S` / `KioskM2X` | `In-Game` | 16 MiB SDRAM. Floppy plans require FZ-35S SRAM and SuperDisk. |
| General Motors — Cadillac | `v1.0`, `v2003.5` | `KioskM2X` | `Nothing` | Dealership kiosk |
| General Motors — Chevrolet Truck | `v2.0` | `KioskM2X` | `Nothing` | Dealership kiosk |
| General Motors — GMC | `v1.0`, `v2003.5` (Discs 1 & 2) | `ConsumerFZ35S` | `In-Game` | Requires 16 MiB SDRAM and an IDE hard disk |
| General Motors — Pontiac | `v2002.12` (Discs 1 & 2) | `ConsumerFZ35S` | `In-Game` | Requires 16 MiB SDRAM and an IDE hard disk |
| General Motors — OnStar | `v1.0` | `KioskM2X` | `Nothing` | Dealership kiosk |
| General Motors — Service Tips | `v1.0` | `KioskM2X` | `Nothing` | Dealership kiosk |
| IBC Reformatting Disk | Utility disc | `KioskM2X` | `Nothing` | Kiosk formatting utility |

---

## Portfolio OS / M2 SDK Sample Programs

### Mercury 3D Engine Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `mercury/helloworld` | Minimal Mercury 3D scene | `Playable` | |
| `mercury/anim` | Skeletal / keyframe animation | `In-Game` | |
| `mercury/bigcircle` | Large polygon batch stress test | `Playable` | |
| `mercury/bigcirclempm` | Dual-CPU (Master + Slave) Mercury batching | `Playable` | |
| `mercury/testbboard` | Billboard sprite / quad rendering | `Playable` | |
| `mercury/viewer` | 3D model viewer (single CPU) | `Playable` | |
| `mercury/viewer_mp` | 3D model viewer (dual CPU MP) | `Playable` | |

### Triangle Engine (CLT) Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `graphics/clt/gsquare` | Minimal Gouraud-shaded quad | `Playable` | |
| `graphics/clt/cltspinclip` | Rotating primitive + clip window | `Playable` | |
| `graphics/clt/cltsurface` | Textured surface rendering | `Playable` | |
| `graphics/clt/scrolling` | Texture scrolling | `Playable` | |

### 2D Graphics, Blitter, Graphics Folio & Font Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `graphics/graphicsfolio/basicview` | Minimal VDU / VDL view creation | `Playable` | |
| `graphics/graphicsfolio/autosizeview` | Automatic view sizing | `Playable` | |
| `graphics/graphicsfolio/dbuf` | Double-buffered VBlank swapping | `Playable` | |
| `graphics/graphicsfolio/manyview` | Multiple stacked VDL views | `Playable` | |
| `graphics/blitter/testblit` | Basic blitter copy | `Playable` | |
| `graphics/blitter/blur` | Blitter blur filter | `Playable` | |
| `graphics/blitter/pan` | Blitter panning | `Playable` | |
| `graphics/blitter/scroll` | Blitter scrolling | `Playable` | |
| `graphics/frame2d/points` | 2D point plotting | `Playable` | |
| `graphics/frame2d/drawlines` | 2D line drawing | `Playable` | |
| `graphics/frame2d/rectangles` | 2D rectangle drawing | `Playable` | |
| `graphics/frame2d/simplesprite` | Single textured sprite | `Playable` | |
| `graphics/frame2d/movesprite` | Animated / moving sprite | `Playable` | |
| `graphics/frame2d/automapper` | Sprite UV / corner mapping | `Playable` | |
| `graphics/frame2d/renderorder` | Draw order / layering | `Playable` | |
| `graphics/fonts/showfont` | Basic font rendering | `Playable` | |
| `graphics/fonts/bounce` | Animated text | `Playable` | |
| `graphics/fonts/colors` | Foreground and background colors | `Playable` | |
| `graphics/fonts/newfont` | Individual glyph rendering | `Playable` | |
| `graphics/fonts/rotate` | Rotating text | `Playable` | |
| `graphics/fonts/showmessage` | Command-line text rendering | `Playable` | |
| `graphics/fonts/transform` | Interactive text transforms | `Playable` | |

### Audio (DSPP) Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `audio/Beep` | Minimal DSPP tone output | `Playable` | |
| `audio/Misc/tone` | Triangle oscillator and audio cue | `Playable` | |
| `audio/Misc/playsample` | FIFO DMA sample playback | `Playable` | |
| `audio/Misc/ta_timer` | Audio clock tests | `Playable` | |
| `audio/Misc/simple_envelope` | Envelope generation | `Playable` | |
| `audio/Misc/ta_attach` | Sample attachments and signals | `Playable` | |
| `audio/Misc/ta_customdelay` | Sample playback with custom delay | `Playable` | |
| `audio/Misc/ta_envelope` | Envelope start and release | `Playable` | |
| `audio/Misc/ta_pitchnotes` | Sample pitch control | `Playable` | |
| `audio/Misc/ta_sweeps` | DSP knob updates | `Playable` | |
| `audio/Misc/ta_tuning` | Custom musical tuning | `Playable` | |
| `audio/EZSound` | Simple sample playback | `Nothing` | |
| `audio/EZ3DSound` | Simple 3D spatial audio | `Nothing` | |
| `audio/SoundEffects` | Multi-voice SFX mixing | `Nothing` | |
| `audio/Sound3D` | Full 3D Doppler / spatializer patch | `Nothing` | |
| `audio/DrumBox` | Interactive drum sequencer | `Nothing` | |
| `audio/CoalRiver` | Music / synthesis demo | `Nothing` | |
| `audio/Juggler/tj_simple` | Timed event sequence | `Playable` | |
| `audio/Juggler/tj_multi` | Concurrent timed event sequences | `Playable` | |
| `audio/Juggler/tj_canon` | Audio Juggler sequence playback | `Nothing` | |
| `audio/MarkovMusic` | Procedural music synthesis | `Nothing` | |
| `audio/Patches` | AudioPatch DSP graph composition | `Nothing` | |
| `audio/Score` | MIDI / score playback | `Nothing` | |
| `audio/Spooling/ta_spool` | DMA buffer chaining | `Playable` | |
| `audio/Spooling/tsp_spoolsoundfile` | Threaded sound file playback | `Playable` | |
| `audio/Spooling/playsf` | Streaming audio spooler (DMA) | `Playable` | |
| `audio/SoundEffects/windpatch` | DSP instrument patch synthesis | `Playable` | |

### MPEG & DataStream Video Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `mpeg/photo` | Still MPEG image decode | `Playable` | |
| `mpeg/playfast` | Full-motion MPEG video decode | `Playable` | |
| `streaming/DataPlayer` | Generic DataStream playback | `Playable` | |
| `streaming/EZFlixPlayer` | EZFlix video stream playback | `Playable` | |
| `streaming/PlaySA` | Streaming audio playback | `Playable` | |
| `streaming/VideoPlayer` | Full DataStream video + audio player | `Playable` | |

### Kernel, Input & I/O Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `kernel` samples | `UserExceptions`, `msgpassing`, `signals`, `timerread`, `timersleep`, `fasttiming`, `metronome`, `memdebug` | `Playable` | |
| `kernel/argpassing` | Thread argument passing | `Playable` | |
| `eventbroker/lookie` | Control Pad input events | `Playable` | |
| `eventbroker/cpdump` | Control Port inventory | `Playable` | |
| `Tests/EventBroker/focus` | Event Broker focus query | `Playable` | |
| `Tests/EventBroker/luckie` | Control pad button events | `Playable` | |
| `Tests/EventBroker/maus` | Mouse motion and button events | `Playable` | Requires a mouse |
| `filesystem/ls` | Directory listing | `Playable` | |
| `filesystem` samples | `type`, `walker` | `Playable` | |
| `misc/dbgconsole` | On-screen debug console | `Playable` | |
| `misc/compression` | Compression folio tests | `Playable` | |
| `Tests/Kernel/setjmp` | Nonlocal jumps | `Playable` | |
| `Tests/Math/f16_muldiv` | Float and fixed-point arithmetic | `Playable` | |
| `Tests/MP/testMP` | Multiprocessor dispatch | `Playable` | |
