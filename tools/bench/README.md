# Benchmark and determinism harness

`bench.py` benchmarks explicitly configured workloads through
`m2emulator-cli --bench --hash`. No ROMs, discs, or title configurations are bundled.
It reports throughput and video, audio, and selected CPU-register/SDRAM hashes.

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

Check that the scripted inputs reach gameplay with
`m2emulator-cli ... --dump-frame <path.ppm> --graphics-profile` before saving a
baseline. Inspect the capture to identify gameplay; triangle counts distinguish
active rendering from a blank or video-only window, but menus can render too.

For a single workload, `--name`, `--profile`, `--rom`, and `--frames` are required. Omit `--disc`
for a ROM-only run. Relative media and output paths resolve from your current
working directory; the default CLI path points to this checkout's Release build.
Missing media is an error. Use separate baseline files for individual workloads,
or retain multiple windows together in a suite.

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

These inputs illustrate the format; determine and visually verify the sequence
and timed range for each title. Keep windows short (for example 100–200 measured
frames), and retain the same inputs and RAM configuration between comparisons.
Suite media paths resolve relative to the suite file. Names must be unique.
Suite structure and media paths are validated before execution; workloads and
repeats run serially.

```sh
python3 tools/bench/bench.py --suite /path/to/gameplay.json --repeat 2 \
  --timeout 45 --save-baseline build/bench/gameplay.json
python3 tools/bench/bench.py --suite /path/to/gameplay.json --repeat 2 \
  --timeout 45 --baseline build/bench/gameplay.json
```

`--suite` replaces the individual workload options. Each run has a 60-second
timeout by default, including warmup. A timeout or any failed/nondeterministic
workload prevents saving the entire suite as a baseline.

The table shows wall time, frames per second, realtime percentage, speedup
relative to the baseline, and hash status (`OK`, `CHANGED`, `NOT COMPARABLE`,
or `no-baseline`). Speedup and hash comparison only apply when the current
frame count, warmup, inputs and recorded launch arguments match the baseline;
other runs are marked
`NOT COMPARABLE` and do not fail. A hash difference at the same frame count
exits non-zero and names the changed hash. New baselines record resolved media
paths, profile and RAM arguments. Files are not fingerprinted: keep media
contents unchanged. Older baselines have no launch arguments and can only
check frames, warmup and inputs.

Use unprofiled runs for throughput. `--frame-profile detail` now retains CPU
batching and event horizons, and reports batch counts alongside subsystem
samples. Phase tagging still adds host overhead. Coarse and detail percentages
describe different bucket sizes and should not be compared as speed measurements.

`--save-baseline` does not create or overwrite a baseline when the run fails
or repeats produce different hashes. `--json` still writes diagnostic results
in that case. Saved results record the short git commit and CLI path.

## Options

| Option | Meaning |
| --- | --- |
| `--name NAME` | Required workload name used as the baseline key |
| `--suite PATH` | Caller-owned JSON workloads, instead of individual launch options |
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

Run the asset-free regression tests with:

```sh
python3 -m unittest discover -s tools/bench -p 'test_*.py' -v
```
