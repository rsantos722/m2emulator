# Benchmark and determinism harness

`bench.py` benchmarks one explicitly configured workload through
`m2emu-cli --bench --hash`. No ROMs, discs, or title configurations are bundled.
It reports throughput and video, audio, and selected CPU-register/SDRAM hashes.

## Build

```sh
cmake --preset release
cmake --build --preset release --parallel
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
  --frames 3000 --warmup 1100 --repeat 2 --save-baseline build/bench/my-game-play.json
```

Check that the scripted inputs reach gameplay with
`m2emu-cli ... --dump-frame <path.ppm> --graphics-profile` before saving a
baseline. A menu or video run draws few or no triangles.

`--name`, `--profile`, `--rom`, and `--frames` are required. Omit `--disc`
for a ROM-only run. Relative media and output paths resolve from your current
working directory; the default CLI path points to this checkout's Release build.
Missing media is an error. Run separate commands for different workloads, using
separate baseline files to retain each result.

The table shows wall time, frames per second, realtime percentage, speedup
relative to the baseline, and hash status (`OK`, `CHANGED`, `NOT COMPARABLE`,
or `no-baseline`). Speedup and hash comparison only apply when the current
frame count, warmup and inputs match the baseline; other runs are marked
`NOT COMPARABLE` and do not fail. A hash difference at the same frame count
exits non-zero and names the changed hash. Use the same media and profile for
comparisons; the name is the lookup key, not a check of media identity.

`--save-baseline` does not create or overwrite a baseline when the run fails
or repeats produce different hashes. `--json` still writes diagnostic results
in that case. Saved results record the short git commit and CLI path.

## Options

| Option | Meaning |
| --- | --- |
| `--name NAME` | Required workload name used as the baseline key |
| `--profile PROFILE` | Required hardware profile, as accepted by `m2emu-cli` |
| `--rom PATH` | Required boot ROM or ROM ZIP |
| `--disc PATH` | Optional disc image |
| `--frames N` | Required positive frame count |
| `--warmup N` | Run N frames before timing starts; the frames column shows the timed range |
| `--input SPEC` | Controller pulse passed to `m2emu-cli --input` (repeatable) |
| `--gun SPEC` | Konami gun pulse passed to `m2emu-cli --gun` (repeatable) |
| `--cli PATH` | Emulator binary (default: this checkout's Release CLI) |
| `--repeat N` | Run N times, report the fastest run, and require identical hashes |
| `--save-baseline [PATH]` | Save successful results (default `build/bench/baseline.json`) |
| `--baseline PATH` | Baseline to compare (default `build/bench/baseline.json`, if present) |
| `--json PATH` | Write measured results as JSON |

Run the asset-free regression tests with:

```sh
python3 -m unittest discover -s tools/bench -p 'test_*.py' -v
```
