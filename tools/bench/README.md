# Benchmark and determinism harness

`bench.py` runs `m2emulator-cli --bench --hash` on your local ROMs and disc images, reporting throughput alongside video, audio, and CPU/SDRAM state hashes.

## Build

```sh
cmake --preset release
cmake --build --preset release --parallel 1
```

## Usage

Supply your own paths and choose a stable name for the workload. Record a
baseline before changing the emulator:

```sh
python3 tools/bench/bench.py --name my-game --profile fz35s \
  --rom "/path/to/boot-rom.bin" --disc "/path/to/game.iso" \
  --frames 600 --repeat 2 --save-baseline build/bench/my-game.json
```

After optimizing, repeat the same launch configuration and compare:

```sh
python3 tools/bench/bench.py --name my-game --profile fz35s \
  --rom "/path/to/boot-rom.bin" --disc "/path/to/game.iso" \
  --frames 600 --repeat 2 --baseline build/bench/my-game.json
```

To measure gameplay instead of boot and menus, script the controller with
`--input` (or `--gun` on the Konami profile) and exclude the frames before
gameplay from timing with `--warmup`:

```sh
python3 tools/bench/bench.py --name my-game-play --profile fz35s \
  --rom "/path/to/boot-rom.bin" --disc "/path/to/game.iso" \
  --input 650:A:6 --input 740:A:6 --input 1000:A:5000 \
  --frames 1300 --warmup 1100 --repeat 2 --save-baseline build/bench/my-game-play.json
```

Verify that your scripted inputs reach gameplay before saving a baseline by running `m2emulator-cli` with `--dump-frame <path.ppm>` (and `--graphics-profile` to check draw activity) and inspecting the output frame.

Single runs require `--name`, `--profile`, `--rom`, and `--frames` (omit `--disc` for ROM-only runs). Relative paths resolve from the current working directory, and `--cli` defaults to this checkout's Release build.

For several gameplay windows, put your launch settings in a local JSON file:

```json
{
  "workloads": [
    {
      "name": "game-a-play",
      "profile": "fz35s",
      "rom": "/path/to/boot.bin",
      "disc": "/path/to/game-a.iso",
      "ram": 16,
      "frames": 1300,
      "warmup": 1100,
      "input": ["650:A:6", "740:A:6", "1000:A:5000"]
    },
    {
      "name": "game-b-play",
      "profile": "konami",
      "rom": "/path/to/boot.zip",
      "disc": "/path/to/game-b.cue",
      "frames": 1500,
      "warmup": 1400,
      "input": ["1000:COIN:6", "1100:START:6"]
    }
  ]
}
```

The inputs above are examples; adjust and verify the timing for each title. Short windows (100–200 measured frames) work best, and inputs and RAM settings must match across runs you compare. Suite media paths resolve relative to the suite file, workload names must be unique, and everything runs serially after upfront validation.

```sh
python3 tools/bench/bench.py --suite /path/to/gameplay.json --repeat 2 \
  --timeout 45 --save-baseline build/bench/gameplay.json
python3 tools/bench/bench.py --suite /path/to/gameplay.json --repeat 2 \
  --timeout 45 --baseline build/bench/gameplay.json
```

`--suite` replaces the individual workload options. Each run has a 60-second
timeout by default, including warmup. A timeout or any failed/nondeterministic
workload prevents saving the entire suite as a baseline.

Output includes wall time, FPS, realtime percentage, speedup vs. baseline, and hash status (`OK`, `CHANGED`, `NOT COMPARABLE`, or `no-baseline`).

- Speedup and hash checks only run when frame count, warmup, inputs, and launch arguments match the baseline; mismatched runs are marked `NOT COMPARABLE` without failing.
- A hash change on a comparable run exits non-zero and reports which hash changed. Media files are matched by path, not content, so keep the underlying images unchanged.
- `--save-baseline` will not create or overwrite a file if a run fails or repeats disagree on hashes (`--json` still writes output for debugging). Saved baselines record the short git commit and CLI path.

Measure throughput without `--frame-profile`. Even though `detail` preserves CPU batching and event horizons, phase tagging adds host overhead, and `coarse` vs. `detail` percentages are not comparable as speed metrics.

## Options

| Option | Meaning |
| --- | --- |
| `--name NAME` | Required workload name used as the baseline key |
| `--suite PATH` | JSON file of workloads (replaces individual launch flags) |
| `--profile PROFILE` | Required hardware profile, as accepted by `m2emulator-cli` |
| `--rom PATH` | Required boot ROM or ROM ZIP |
| `--disc PATH` | Optional disc image |
| `--ram 8\|16` | Optional installed SDRAM in MiB |
| `--frames N` | Required positive frame count |
| `--warmup N` | Run N frames before timing starts; the frames column shows the timed range |
| `--input SPEC` | Controller pulse passed to `m2emulator-cli --input` (repeatable) |
| `--gun SPEC` | Konami gun pulse passed to `m2emulator-cli --gun` (repeatable) |
| `--cli PATH` | Emulator binary (default: this checkout's Release CLI) |
| `--repeat N` | Run N times, report the fastest run, and require identical hashes |
| `--timeout SECONDS` | Per-run wall-time cap including warmup (default 60) |
| `--save-baseline [PATH]` | Save successful results (default `build/bench/baseline.json`) |
| `--baseline PATH` | Baseline to compare (default `build/bench/baseline.json`, if present) |
| `--json PATH` | Write measured results as JSON |

Run the unit tests (no ROMs or discs required):

```sh
python3 -m unittest discover -s tools/bench -p 'test_*.py' -v
```

## CPU execution profile

Run the CLI directly with `--cpu-profile` to count guest activity. This example
uses six short A presses to enter an IMSA race and measures frames 1500–1619.

```sh
./build/release/src/cli/m2emulator-cli --profile fz35s --ram 16 \
  --rom "/path/to/boot.bin" --disc "/path/to/game.iso" \
  --input 650:A:6 --input 740:A:6 --input 830:A:6 --input 920:A:6 \
  --input 1000:A:6 --input 1080:A:6 --warmup 1500 --frames 1620 \
  --cpu-profile --graphics-profile --hash --dump-frame build/race.ppm
```

- `CPU_PROFILE` divides cycles by which CPUs dispatched an instruction. Spin loops count as dispatches. Idle cycles and steps spent entering an interrupt can have no dispatch.
- `CPU_DISPATCH` counts instructions by opcode class, including attempts that fault. `decoded_fetch_hits` counts reuse of the current decoded instruction block.
- `CPU_DATA` counts translated loads and stores, including split accesses. `fast_hits` counts the decoded handler's direct data-cache path. For each physical 32-byte SDRAM line, `peer_after_store` counts accesses following a store by the other CPU, and `store_after_peer_read` counts stores following a read by the other CPU. This can include different words and excludes DMA, instruction fetches and cache maintenance.
- `CPU_REGISTER_RUNS` groups consecutive integer and floating-point instructions per CPU. Branches, memory and other instructions, exceptions, resets and scheduler window boundaries end a run. Each length bucket counts runs. These are candidates for compilation. Fetch effects, timers and CPU ordering still need to be checked.

For a Konami attract loop, omit inputs and supply the matching ROM and disc
with `--profile konami`. Use disposable copies of the matching `--eeprom` and
`--timekeeper` images where required. Restore the same initial copies for each run.
Check the final frame and triangle counts before interpreting a window.
Repeat with profiling disabled to compare hashes or measure throughput.

## Portable block execution

Add `--cpu-mode blocks` to a CLI run to try the portable block interpreter.
The default is `--cpu-mode interpreter`. Both use the same instruction handlers.
Blocks stay inside one resident instruction-cache line and run only during
master CPU batches with the slave idle. Dual-CPU work still runs in lockstep.

With `--cpu-profile`, a CPU that used blocks also prints `CPU_BLOCKS`.
Divide `instructions` by `entries` for the mean executed block length.
`fallback` counts instructions dispatched outside blocks, including lockstep
execution. Compare `--hash` output across modes with identical inputs and
initial persistent memory. Disable profilers for timing runs.
