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
| Portfolio OS SDK Debug Flash Boot ROM (`ROM.m2.flash.debug`) | `ConsumerFZ35S` / `DevKit16MB` | `Boots` | Completes POST, clock calibration, and DIPIR; hands off to disc OS |
| Panasonic FZ-35S Boot ROM | `ConsumerFZ35S` / `KioskM2X` | `Nothing` | |
| Panasonic FZ-21S / FZ-21S1 Boot ROM | `KioskM2X` | `Nothing` | |
| Konami M2 Boot ROMs (`BOOTROM.8Q`) | `KonamiArcade` | `Nothing` | Per-game 16 Mbit MaskROMs |
| Portfolio OS SDK test disc (`test.cdrom.image`, kernel V33.9) | `ConsumerFZ35S` | `Boots` | Reaches dual-CPU kernel/operator/filesystem init banners; shell/apps not yet verified |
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

## Unreleased Consumer Prototypes & Demo Compilations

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
| `mercury/helloworld` | Minimal Mercury 3D scene | `Nothing` | |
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
| `graphics/clt/gsquare` | Minimal Gouraud-shaded quad | `Nothing` | Good first TE test |
| `graphics/clt/cltspinclip` | Rotating primitive + clip window | `Nothing` | |
| `graphics/clt/cltsurface` | Textured surface rendering | `Nothing` | |
| `graphics/clt/height_field` | 3D height-field mesh | `Nothing` | |
| `graphics/clt/scrolling` | Texture scrolling | `Nothing` | |

### 2D Graphics, Blitter, Graphics Folio & Font Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `graphics/graphicsfolio/basicview` | Minimal VDU / VDL view creation | `Nothing` | Good first VDU test |
| `graphics/graphicsfolio/autosizeview` | Automatic view sizing | `Nothing` | |
| `graphics/graphicsfolio/dbuf` | Double-buffered VBlank swapping | `Nothing` | |
| `graphics/graphicsfolio/manyview` | Multiple stacked VDL views | `Nothing` | |
| `graphics/blitter/testblit` | Basic blitter copy | `Nothing` | |
| `graphics/blitter/blur` | Blitter blur filter | `Nothing` | |
| `graphics/blitter/pan` | Blitter panning | `Nothing` | |
| `graphics/blitter/scroll` | Blitter scrolling | `Nothing` | |
| `graphics/frame2d/points` | 2D point plotting | `Nothing` | |
| `graphics/frame2d/drawlines` | 2D line drawing | `Nothing` | |
| `graphics/frame2d/rectangles` | 2D rectangle drawing | `Nothing` | |
| `graphics/frame2d/simplesprite` | Single textured sprite | `Nothing` | |
| `graphics/frame2d/movesprite` | Animated / moving sprite | `Nothing` | |
| `graphics/frame2d/automapper` | Sprite UV / corner mapping | `Nothing` | |
| `graphics/frame2d/renderorder` | Draw order / layering | `Nothing` | |
| `graphics/frame2d/spin3d2d` | Mixed 2D / 3D rendering | `Nothing` | |
| `graphics/fonts/showfont` | Basic font rendering | `Nothing` | Also `bounce`, `colors`, `newfont`, `rotate`, `showmessage`, `transform` |

### Audio (DSPP) Samples

| Sample | Focus | Status | Notes |
| --- | --- | --- | --- |
| `audio/Beep` | Minimal DSPP tone output | `Nothing` | Good first DSPP test |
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
| `eventbroker/EventBrokerTests` | Control Port / gamepad input events | `Nothing` | |
| `filesystem` samples | `ls`, `type`, `walker` | `Nothing` | OperaFS / File Folio bring-up |
| `misc/dbgconsole` | Debug serial console I/O | `Nothing` | |
| `misc/compression` | Compression folio tests | `Nothing` | |
