# AGENTS.md

Project guidance for working in `m2emulator`.

## Core Principles

1. ** `m2core` (`src/core/`) is platform-agnostic**:
   - No SDL, Win32, Cocoa, POSIX-only, or Android/JNI includes inside `src/core/`.
   - Stick strictly to ISO C++20 (`CMAKE_CXX_EXTENSIONS OFF`) so MSVC, MinGW, Apple Clang, Linux GCC/Clang, and Android NDK Clang all compile cleanly with warnings enabled.
2. **Preserve deterministic floating-point math**:
   - PowerPC 602 hardware FPU is single-precision only (`f32`), and Triangle Engine rasterization relies on exact float semantics. Keep `-ffp-contract=off -fno-fast-math` (GCC/Clang) and `/fp:precise /fp:contract-` (MSVC) enabled globally.
3. **Respect board/profile boundaries**:
   - Shared silicon (dual PPC602, Bulldog ASIC, CDE/CDE2) belongs in `src/core/{cpu,bda,cde}/`.
   - Konami M2 arcade peripherals (JAMMA, 93C46, ATAPI CR-583, lightgun) and Panasonic M2/M2X kiosk peripherals belong in `src/core/src/boards/` via `BoardExpansion`.
4. **Never commit copyrighted assets**:
   - Be mindful of what you are commiting to git. Much of this project relies on what could be considered abandonware, but there is still content that is under copywright and should be handled with care. (see `.gitignore`).
5. **Keep `COMPATIBILITY.md` a terse fact sheet**:
   - Update only table rows. Leave `Notes` blank unless noting a concrete hardware requirement (e.g. `Lightgun`, `Requires --remote`) or specific known defect. Never add progress-log prose, test-run details, or "not yet tested / unverified" copy.

## Common Commands

```sh
cmake --preset debug
cmake --build --preset debug --parallel
ctest --preset debug
```
