#!/usr/bin/env python3
"""Benchmark and determinism harness for m2emu-cli.

Runs explicitly supplied media with the emulator's --bench and --hash flags,
reports throughput, and compares the hashes against a saved
baseline. A hash mismatch on the same frame count fails the run.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_CLI = str(REPO_ROOT / "build/release/src/cli/m2emu-cli")
DEFAULT_BASELINE = "build/bench/baseline.json"

BENCH_RE = re.compile(
    r"^BENCH frames=(\d+) cycles=(\d+) "
    r"wall_s=([0-9]+(?:\.[0-9]+)?) fps=([0-9]+(?:\.[0-9]+)?) "
    r"realtime_pct=([0-9]+(?:\.[0-9]+)?)(?: warmup=(\d+))?$"
)
HASH_RE = re.compile(
    r"^HASH video=([0-9a-f]{16}) audio=([0-9a-f]{16}) state=([0-9a-f]{16})$"
)


def resolve(path: str) -> Path:
    return Path(path).expanduser().resolve()


def parse_output(stdout: str) -> tuple[dict, dict] | tuple[None, None]:
    bench: dict | None = None
    hashes: dict | None = None
    for line in stdout.splitlines():
        line = line.rstrip()
        if line.startswith("BENCH "):
            match = BENCH_RE.match(line)
            if match is None:
                raise ValueError(f"malformed BENCH line: {line!r}")
            bench = {
                "frames": int(match.group(1)),
                "cycles": int(match.group(2)),
                "wall_s": float(match.group(3)),
                "fps": float(match.group(4)),
                "realtime_pct": float(match.group(5)),
                "warmup": int(match.group(6) or 0),
            }
        elif line.startswith("HASH "):
            match = HASH_RE.match(line)
            if match is None:
                raise ValueError(f"malformed HASH line: {line!r}")
            hashes = {
                "video": match.group(1),
                "audio": match.group(2),
                "state": match.group(3),
            }
    return bench, hashes


def git_commit() -> str:
    try:
        head = subprocess.run(
            ["git", "rev-parse", "--short", "HEAD"],
            cwd=REPO_ROOT,
            check=True,
            capture_output=True,
            text=True,
        ).stdout.strip()
        status = subprocess.run(
            ["git", "status", "--porcelain"],
            cwd=REPO_ROOT,
            check=True,
            capture_output=True,
            text=True,
        ).stdout
    except (OSError, subprocess.CalledProcessError):
        return "unknown"
    return head + ("-dirty" if status.strip() else "")


def load_baseline(path: Path) -> dict | None:
    if not path.is_file():
        return None
    with path.open(encoding="utf-8") as handle:
        data = json.load(handle)
    if not isinstance(data, dict):
        raise ValueError(f"{path} must contain a JSON object")
    return data


def run_title(
    cli_path: Path, title: dict, frames: int, repeats: int, warmup: int = 0
) -> tuple[list[dict], str | None]:
    command = [
        str(cli_path),
        "--bench",
        "--hash",
        *[str(argument) for argument in title["args"]],
        "--frames",
        str(frames),
    ]
    if warmup:
        command += ["--warmup", str(warmup)]
    measured = frames - warmup
    runs: list[dict] = []
    for repeat in range(repeats):
        print(
            f"Running {title['name']} ({frames} frames, repeat {repeat + 1}/{repeats})...",
            file=sys.stderr,
        )
        try:
            completed = subprocess.run(
                command,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
        except OSError as error:
            return runs, f"could not execute {cli_path}: {error}"
        if completed.returncode != 0:
            detail = completed.stderr.strip() or completed.stdout.strip()
            return runs, f"exit code {completed.returncode}: {detail[-500:]}"
        try:
            bench, hashes = parse_output(completed.stdout)
        except ValueError as error:
            return runs, str(error)
        if bench is None:
            return runs, "no BENCH line in output"
        if hashes is None:
            return runs, "no HASH line in output"
        if bench["frames"] != measured or bench["warmup"] != warmup:
            return runs, (
                f"reported {bench['frames']} frames after warmup {bench['warmup']}, "
                f"expected {measured} after warmup {warmup}"
            )
        runs.append({"bench": bench, "hashes": hashes})
    return runs, None


def build_payload(cli_value: str, commit: str, rows: list[dict]) -> dict:
    titles = {}
    for row in rows:
        titles[row["name"]] = {
            "frames": row["frames"],
            "warmup": row["warmup"],
            "inputs": row["inputs"],
            "wall_s": round(row["wall_s"], 6),
            "fps": round(row["fps"], 4),
            "realtime_pct": round(row["realtime_pct"], 4),
            "deterministic": row["deterministic"],
            "hashes": row["hashes"],
        }
    return {"cli": cli_value, "commit": commit, "titles": titles}


def frame_label(row: dict) -> str:
    """Frame column: total frames, with the timed range when warmup is used."""
    if row["warmup"]:
        return f"{row['warmup']}-{row['frames']}"
    return str(row["frames"])


def write_json(path: Path, payload: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8") as handle:
        json.dump(payload, handle, indent=2)
        handle.write("\n")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cli", default=DEFAULT_CLI, help=f"emulator CLI (default: {DEFAULT_CLI})")
    parser.add_argument("--name", required=True, help="benchmark name used as the baseline key")
    parser.add_argument("--profile", required=True, help="hardware profile passed to m2emu-cli")
    parser.add_argument("--rom", required=True, metavar="PATH", help="boot ROM or ROM ZIP path")
    parser.add_argument("--disc", metavar="PATH", help="optional disc image path")
    parser.add_argument("--frames", required=True, type=int, metavar="N", help="frames to execute")
    parser.add_argument(
        "--warmup",
        type=int,
        default=0,
        metavar="N",
        help="run N frames before timing starts, e.g. to skip boot and menus (default: 0)",
    )
    parser.add_argument(
        "--input",
        action="append",
        default=[],
        metavar="SPEC",
        help="controller pulse passed to m2emu-cli --input (repeatable)",
    )
    parser.add_argument(
        "--gun",
        action="append",
        default=[],
        metavar="SPEC",
        help="Konami gun pulse passed to m2emu-cli --gun (repeatable)",
    )
    parser.add_argument(
        "--repeat", type=int, default=1, metavar="N", help="runs per title (default: 1)"
    )
    parser.add_argument(
        "--save-baseline",
        nargs="?",
        const=DEFAULT_BASELINE,
        default=None,
        metavar="PATH",
        help=f"write the measured results as a baseline (default: {DEFAULT_BASELINE})",
    )
    parser.add_argument(
        "--baseline",
        default=DEFAULT_BASELINE,
        metavar="PATH",
        help=f"baseline to compare against (default: {DEFAULT_BASELINE})",
    )
    parser.add_argument("--json", metavar="PATH", help="write measured results as JSON")
    args = parser.parse_args()

    if args.frames < 1:
        parser.error("--frames must be at least 1")
    if args.repeat < 1:
        parser.error("--repeat must be at least 1")
    if args.warmup < 0 or args.warmup >= args.frames:
        parser.error("--warmup must be at least 0 and less than --frames")

    cli_path = resolve(args.cli)
    if not cli_path.is_file():
        print(
            f"error: emulator CLI not found: {args.cli}\n"
            "build it with: cmake --build --preset release --parallel",
            file=sys.stderr,
        )
        return 2

    launch_args = ["--profile", args.profile, "--rom", str(resolve(args.rom))]
    if args.disc:
        launch_args += ["--disc", str(resolve(args.disc))]
    for asset in (args.rom, args.disc):
        if asset is not None and not resolve(asset).is_file():
            parser.error(f"media file not found: {asset}")
    inputs: list[str] = []
    for spec in args.input:
        inputs += ["--input", spec]
    for spec in args.gun:
        inputs += ["--gun", spec]
    launch_args += inputs
    titles = [{"name": args.name, "args": launch_args}]

    baseline_path = resolve(args.baseline)
    try:
        baseline = load_baseline(baseline_path)
    except (OSError, ValueError, json.JSONDecodeError) as error:
        print(f"error: could not read baseline {args.baseline}: {error}", file=sys.stderr)
        return 2

    baseline_titles = baseline.get("titles", {}) if isinstance(baseline, dict) else {}
    commit = git_commit()
    rows: list[dict] = []
    failed = False

    for title in titles:
        frames = args.frames
        runs, error = run_title(cli_path, title, frames, args.repeat, args.warmup)
        if error is not None or not runs:
            print(f"error: {title['name']} failed: {error}", file=sys.stderr)
            failed = True
            continue

        reference_hashes = runs[0]["hashes"]
        differing = [key for key in ("video", "audio", "state") if any(
            run["hashes"][key] != reference_hashes[key] for run in runs[1:]
        )]
        deterministic = not differing
        best = min(runs, key=lambda run: run["bench"]["wall_s"])
        bench = best["bench"]
        hashes = best["hashes"]

        base_entry = baseline_titles.get(title["name"]) if baseline_titles else None
        speedup = None
        hash_status = "no-baseline"
        changed: list[str] = []
        if isinstance(base_entry, dict):
            # Older baselines predate warmup and inputs; they ran neither.
            base_warmup = base_entry.get("warmup", 0)
            base_inputs = base_entry.get("inputs", [])
            mismatch = []
            if base_entry.get("frames") != frames:
                mismatch.append(f"baseline {base_entry.get('frames')} frames")
            if base_warmup != args.warmup:
                mismatch.append(f"baseline warmup {base_warmup}")
            if base_inputs != inputs:
                mismatch.append("baseline inputs differ")
            if not mismatch:
                base_wall = base_entry.get("wall_s")
                if (
                    isinstance(base_wall, (int, float))
                    and float(base_wall) > 0.0
                    and bench["wall_s"] > 0.0
                ):
                    speedup = float(base_wall) / bench["wall_s"]
                base_hashes = base_entry.get("hashes", {})
                changed = [
                    key
                    for key in ("video", "audio", "state")
                    if not isinstance(base_hashes, dict)
                    or base_hashes.get(key) != hashes[key]
                ]
                hash_status = "CHANGED" if changed else "OK"
                if changed:
                    print(
                        f"HASH MISMATCH: {title['name']} changed: {', '.join(changed)}",
                        file=sys.stderr,
                    )
                    failed = True
            else:
                hash_status = f"NOT COMPARABLE ({', '.join(mismatch)})"
                print(
                    f"warning: {title['name']} baseline launch differs "
                    f"({', '.join(mismatch)}); "
                    "speedup and hash comparison skipped",
                    file=sys.stderr,
                )

        if not deterministic:
            hash_status = f"NONDETERMINISTIC ({', '.join(differing)})"
            print(
                f"NONDETERMINISTIC: {title['name']} hashes differ across "
                f"{args.repeat} repeats: {', '.join(differing)}",
                file=sys.stderr,
            )
            failed = True
        elif changed:
            hash_status = f"CHANGED ({', '.join(changed)})"

        rows.append(
            {
                "name": title["name"],
                "frames": frames,
                "warmup": args.warmup,
                "inputs": inputs,
                "wall_s": bench["wall_s"],
                "fps": bench["fps"],
                "realtime_pct": bench["realtime_pct"],
                "speedup": speedup,
                "hashes": hashes,
                "deterministic": deterministic,
                "hash_status": hash_status,
            }
        )

    print(
        f"{'title':<12} {'frames':>11} {'wall s':>9} {'fps':>8} "
        f"{'realtime %':>10} {'speedup':>9}  hashes"
    )
    for row in rows:
        speedup = f"{row['speedup']:.3f}x" if row["speedup"] is not None else "-"
        print(
            f"{row['name']:<12} {frame_label(row):>11} {row['wall_s']:>9.3f} "
            f"{row['fps']:>8.2f} {row['realtime_pct']:>10.2f} {speedup:>9}  "
            f"{row['hash_status']}"
        )

    payload = build_payload(args.cli, commit, rows)
    if args.save_baseline:
        if failed:
            print(
                "error: not saving baseline because the run failed",
                file=sys.stderr,
            )
        else:
            baseline_out = resolve(args.save_baseline)
            try:
                write_json(baseline_out, payload)
            except OSError as error:
                print(
                    f"error: could not write baseline {args.save_baseline}: {error}",
                    file=sys.stderr,
                )
                return 2
            print(f"baseline saved to {args.save_baseline}", file=sys.stderr)
    if args.json:
        json_out = resolve(args.json)
        try:
            write_json(json_out, payload)
        except OSError as error:
            print(f"error: could not write {args.json}: {error}", file=sys.stderr)
            return 2

    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
