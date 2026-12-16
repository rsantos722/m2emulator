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
