# Software Compatibility List

Progress tracker for known publicly dumped **3DO M2 / Panasonic M2 / M2X** firmware, operating system builds, commercial/kiosk discs, prototypes, and SDK sample programs.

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
| Portfolio OS SDK Debug Flash Boot ROM (`ROM.m2.flash.debug`) | `ConsumerFZ35S` / `DevKit16MB` | `Boots` | Completes POST and DIPIR, boots to splash  |
| Panasonic FZ-35S Boot ROM | `ConsumerFZ35S` / `KioskM2X` | `Nothing` | |
| Panasonic FZ-21S / FZ-21S1 Boot ROM | `KioskM2X` | `Nothing` | |
| Konami M2 Boot ROMs (`BOOTROM.8Q`) | `KonamiArcade` | `Nothing` | Per-game 16 Mbit MaskROMs |
| Portfolio OS SDK test disc (`test.cdrom.image`, kernel V33.9) | `ConsumerFZ35S` | `Boots` | Mounts /rom, /CD-ROM, /CD-ROM_1 and read-only /remote; executes queued shell commands and SDK binaries |
| Portfolio OS (other v2.7 / v3.0 / v3.1 builds) — Kernel & Shell | `ConsumerFZ35S` / `DevKit16MB` | `Nothing` | Other builds not tested |
| Portfolio OS — Storage Manager (`storagemgr`) | `ConsumerFZ35S` / `DevKit16MB` | `Nothing` | Built-in ROM app |
| Portfolio OS — Eject Disk (`EjectDisk`) | `ConsumerFZ35S` / `DevKit16MB` | `Nothing` | Built-in ROM app |
| Portfolio OS — pForth (`pforth`) | `DevKit16MB` | `Nothing` | Built-in Forth interpreter |

---

## Konami M2 Arcade

| Title | Revision / Code | Year | Profile | Status | Notes |
| --- | --- | --- | --- | --- | --- |
| Battle Tryst | `ver JAC` (`636JAC02`) | 1998 | `KonamiArcade` | `Nothing` | |
| Evil Night | `ver UBA` (`810UBA02`) | 1998 | `KonamiArcade` | `Nothing` | Lightgun |
| Hell Night | `ver EAA` (`810EAA02`) | 1998 | `KonamiArcade` | `Nothing` | European version of *Evil Night* |
| Heat of Eleven '98 | `ver EAA` (`703EAA02`) | 1998 | `KonamiArcade` | `Nothing` | |
| Tobe! Polystars | `ver JAA` (`623JAA02`) | 1997 | `KonamiArcade` | `Nothing` | |
| Total Vice | `ver EBA` / `EAD` (`639EAD01`) | 1997 | `KonamiArcade` | `Nothing` | Lightgun |
| Total Vice | `ver JAD` (`639JAD01`) | 1997 | `KonamiArcade` | `Nothing` | Japan revision |
| Total Vice | `ver AAB` (`639AAB01`) | 1997 | `KonamiArcade` | `Nothing` | Asia revision |
| Total Vice | `ver UAC` (`639UAC01`) | 1997 | `KonamiArcade` | `Nothing` | US revision |

---

## Prototypes & Demo Compilations

| Title | Build / Notes | Profile | Status | Notes |
| --- | --- | --- | --- | --- |
| IMSA presents World Championship Racing | Prototype (`v2.21`) | `ConsumerFZ35S` | `Nothing` | Includes *shooter2d* on disc |
| shooter2d | Companion 2D shooter demo | `ConsumerFZ35S` | `Nothing` | Bundled on *IMSA* disc |
| Ironblood | Prototype / SDK Mercury build (`IB` / `IB_JOHN`) | `ConsumerFZ35S` / `DevKit16MB` | `Nothing` | |
| M2 Morsels (Tech Demo Compilation) | *D2* alpha demo, *Skater*, *Reflections*, *Mirror Car*, etc. | `ConsumerFZ35S` | `Nothing` | Community compilation of recovered M2 demos |

---

## Panasonic M2 / M2X Kiosk & Commercial Software

| Title | Version / Discs | Profile | Status | Notes |
| --- | --- | --- | --- | --- |
| Pon Pon Land M2 Vol. 1 | 1 disc | `KioskM2X` | `Nothing` | Japanese memory/mini-game kiosk software |
| vizHouse | 1 disc | `KioskM2X` | `Nothing` | Japanese 3D architectural / floor-plan app |
| General Motors — Cadillac | `v1.0`, `v2003.5` | `KioskM2X` | `Nothing` | Dealership interactive kiosk |
| General Motors — Chevrolet Truck | `v2.0` | `KioskM2X` | `Nothing` | Dealership interactive kiosk |
| General Motors — GMC | `v1.0`, `v2003.5` (Discs 1 & 2) | `KioskM2X` | `Nothing` | Dealership interactive kiosk |
| General Motors — Pontiac | `v2002.12` (Discs 1 & 2) | `KioskM2X` | `Nothing` | Dealership interactive kiosk |
| General Motors — OnStar | `v1.0` | `KioskM2X` | `Nothing` | Dealership / training kiosk |
| General Motors — Service Tips | `v1.0` | `KioskM2X` | `Nothing` | Dealership / training kiosk |
| IBC Reformatting Disk | Utility disc | `KioskM2X` | `Nothing` | Kiosk maintenance / formatting utility |

---

## Portfolio OS / M2 SDK Sample Programs

Individual sample applications from the dumped Portfolio OS v3.0 / M2 SDK source tree (targeted at `DevKit16MB` / `ConsumerFZ35S`, useful as incremental hardware bring-up tests).

### Mercury 3D Engine Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `mercury/helloworld` | Minimal Mercury 3D scene | `Playable` | Renders 32-bit Z-buffered lit DCI-textured spacefighter (`spacefig.bsf`/`spacefig.utf`) in 3D room; scripted A exits cleanly |
| `mercury/anim` | Skeletal / keyframe animation | `Nothing` | |
| `mercury/bigcircle` | Large polygon batch stress test | `Nothing` | |
| `mercury/bigcirclempm` | Dual-CPU (Master + Slave) Mercury batching | `Nothing` | Tests MP / Slave PPC602 |
| `mercury/testbboard` | Billboard sprite / quad rendering | `Nothing` | |
| `mercury/viewer` | 3D model viewer (single CPU) | `Nothing` | |
| `mercury/viewer_mp` | 3D model viewer (dual CPU MP) | `Nothing` | Tests MP / Slave PPC602 |
| `mercury/MPEG` | Mercury 3D + MPEG texture / video playback | `Nothing` | |

### Triangle Engine (CLT) Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `graphics/clt/gsquare` | Minimal Gouraud-shaded quad | `Playable` | Renders textured cow quad over blue background via TE |
| `graphics/clt/cltspinclip` | Rotating primitive + clip window | `Playable` | Renders rotating perspective-textured 3D faces with depth & clipping |
| `graphics/clt/cltsurface` | Textured surface rendering | `In-Game` | Boots and renders TE primitives |
| `graphics/clt/height_field` | 3D height-field mesh | `Nothing` | |
| `graphics/clt/scrolling` | Texture scrolling | `Nothing` | |

### 2D Graphics, Blitter, Graphics Folio & Font Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `graphics/graphicsfolio/basicview` | Minimal VDU / VDL view creation | `Playable` | Displays blue RGB555 view, waits 300 VBLs and exits normally; bottom two scanlines black |
| `graphics/graphicsfolio/autosizeview` | Automatic view sizing | `Nothing` | |
| `graphics/graphicsfolio/dbuf` | Double-buffered VBlank swapping | `Nothing` | |
| `graphics/graphicsfolio/manyview` | Multiple stacked VDL views | `Nothing` | |
| `graphics/blitter/testblit` | Basic blitter copy | `Nothing` | |
| `graphics/blitter/blur` | Blitter blur filter | `Nothing` | |
| `graphics/blitter/pan` | Blitter panning | `Nothing` | |
| `graphics/blitter/scroll` | Blitter scrolling | `Nothing` | |
| `graphics/frame2d/points` | 2D point plotting | `Nothing` | |
| `graphics/frame2d/drawlines` | 2D line drawing | `Nothing` | |
| `graphics/frame2d/rectangles` | 2D rectangle drawing | `Playable` | Renders filled 2D rectangles cleanly |
| `graphics/frame2d/simplesprite` | Single textured sprite | `Playable` | Renders textured cow sprite cleanly |
| `graphics/frame2d/movesprite` | Animated / moving sprite | `Nothing` | |
| `graphics/frame2d/automapper` | Sprite UV / corner mapping | `Nothing` | |
| `graphics/frame2d/renderorder` | Draw order / layering | `Nothing` | |
| `graphics/frame2d/spin3d2d` | Mixed 2D / 3D rendering | `Nothing` | |
| `graphics/fonts/showfont` | Basic font rendering | `Nothing` | Also `bounce`, `colors`, `newfont`, `rotate`, `showmessage`, `transform` |

### Audio (DSPP) Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `audio/Beep` | Minimal DSPP tone output | `Nothing` | Good first DSPP test |
| `audio/Misc/tone` | Triangle oscillator and audio cue | `Playable` | 439.41 Hz stereo triangle; two-second cue wait completes and program exits |
| `audio/Misc/playsample` | FIFO DMA sample playback | `In-Game` | System sinewave.aiff plays through sampler_16_f1; interactive controls unavailable |
| `audio/Misc/ta_timer` | Audio clock tests | `Playable` | Control Pad C runs rate-value tests; Stop exits with Finished |
| `audio/EZSound` | Simple sample playback | `Nothing` | |
| `audio/EZ3DSound` | Simple 3D spatial audio | `Nothing` | |
| `audio/SoundEffects` | Multi-voice SFX mixing | `Nothing` | |
| `audio/Sound3D` | Full 3D Doppler / spatializer patch | `Nothing` | |
| `audio/DrumBox` | Interactive drum sequencer | `Nothing` | |
| `audio/CoalRiver` | Music / synthesis demo | `Nothing` | |
| `audio/Juggler` | Audio Juggler sequence playback | `Nothing` | |
| `audio/MarkovMusic` | Procedural music synthesis | `Nothing` | |
| `audio/Patches` | AudioPatch DSP graph composition | `Nothing` | |
| `audio/Score` | MIDI / score playback | `Nothing` | |
| `audio/Spooling` | Streaming audio spooler (DMA) | `Nothing` | |

### MPEG & DataStream Video Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `mpeg/photo` | Still MPEG image decode | `Nothing` | Good first MPEG unit test |
| `mpeg/playfast` | Full-motion MPEG video decode | `Nothing` | |
| `streaming/DataPlayer` | Generic DataStream playback | `Nothing` | |
| `streaming/EZFlixPlayer` | EZFlix video stream playback | `Nothing` | |
| `streaming/PlaySA` | Streaming audio playback | `Nothing` | |
| `streaming/VideoPlayer` | Full DataStream video + audio player | `Nothing` | |

### Kernel, Assembly, Input & I/O Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `assembly/hello` | Minimal PPC602 assembly program | `Nothing` | Good first user-mode test |
| `assembly/numbers` | PPC602 arithmetic / formatting | `Nothing` | |
| `kernel` samples | `UserExceptions`, `msgpassing`, `signals`, `timerread`, `timersleep`, `fasttiming`, `metronome`, `memdebug` | `Nothing` | Core kernel / timer / exception bring-up |
| `eventbroker/lookie` | Control Pad input events | `Playable` | M2 pad enumerates; exact A and chord press/release masks verified |
| `eventbroker/cpdump` | Control Port inventory | `Boots` | Runs before pad login; EventBroker subsequently logs type 0xA0 |
| `eventbroker/EventBrokerTests` | Control Port / gamepad input events | `Nothing` | |
| `filesystem/ls` | Directory listing | `Playable` | Prebuilt FileSystem/ls lists /remote; shell ls lists /CD-ROM and /remote |
| `filesystem` samples | `type`, `walker` | `Nothing` | |
| `misc/dbgconsole` | Debug serial console I/O | `Nothing` | |
| `misc/compression` | Compression folio tests | `Playable` | 603-word input compresses to 513 words and decompresses identically |
| `kernel/argpassing` | Thread argument passing | `Playable` | Child receives arguments 123 and 456 |
| `Tests/Kernel/setjmp` | Nonlocal jumps | `Playable` | Initial setjmp succeeds; longjmp returns 107 |
| `Tests/Math/f16_muldiv` | Float and fixed-point arithmetic | `Playable` | Inputs 3.5 and 2 produce product 7 and quotient 1.75 for all three paths |
| `Tests/MP/testMP` | Multiprocessor dispatch | `Boots` | Loads mp.driver; no test completion output through 1000 frames |
