#!/usr/bin/env python3
"""Regression tests for tools/bench/bench.py.

These tests mock the emulator CLI so they exercise comparison and baseline
saving behavior without needing ROM or disc assets.
"""

from __future__ import annotations

import importlib.util
import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest import mock

BENCH_PATH = Path(__file__).resolve().with_name("bench.py")
SPEC = importlib.util.spec_from_file_location("bench", BENCH_PATH)
assert SPEC is not None and SPEC.loader is not None
bench = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(bench)

VIDEO_A = "a" * 16
VIDEO_B = "b" * 16


def hashes(video: str = "0" * 16) -> dict:
    return {"video": video, "audio": "1" * 16, "state": "2" * 16}


def run(frames: int, wall_s: float, run_hashes: dict | None = None) -> dict:
    return {
        "bench": {
            "frames": frames,
            "cycles": frames * 100,
            "wall_s": wall_s,
            "fps": frames / wall_s,
            "realtime_pct": 1.0,
        },
        "hashes": run_hashes or hashes(),
    }


class BenchTests(unittest.TestCase):
    def setUp(self) -> None:
        self._temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self._temporary.cleanup)
        self.temp = Path(self._temporary.name).resolve()
        self.cli = self.temp / "m2emulator-cli"
        self.cli.write_text("", encoding="utf-8")
        self.rom = self.temp / "boot rom.bin"
        self.rom.write_bytes(b"test ROM")
        self.baseline_path = self.temp / "baseline.json"

    def invoke(
        self,
        arguments: list[str],
        runs: list[dict] | None = None,
        error: str | None = None,
    ) -> tuple[int, str, str]:
        stdout = io.StringIO()
        stderr = io.StringIO()
        argv = [
            "bench.py", "--cli", str(self.cli), "--name", "demo",
            "--profile", "fz35s", "--rom", str(self.rom), "--frames", "600",
            "--baseline", str(self.baseline_path), *arguments,
        ]
        with (
            mock.patch.object(bench, "git_commit", return_value="test"),
            mock.patch.object(bench, "run_title", return_value=(runs or [], error)),
            mock.patch.object(sys, "argv", argv),
            redirect_stdout(stdout),
            redirect_stderr(stderr),
        ):
            result = bench.main()
        return result, stdout.getvalue(), stderr.getvalue()

    def write_baseline(self, frames: int, wall_s: float, run_hashes: dict) -> bytes:
        payload = {
            "cli": "baseline-cli",
            "commit": "baseline-commit",
            "titles": {
                "demo": {
                    "frames": frames,
                    "wall_s": wall_s,
                    "fps": frames / wall_s,
                    "realtime_pct": 1.0,
                    "deterministic": True,
                    "hashes": run_hashes,
                }
            },
        }
        self.baseline_path.write_text(
            json.dumps(payload, indent=2) + "\n", encoding="utf-8"
        )
        return self.baseline_path.read_bytes()

    def test_launch_uses_supplied_paths(self) -> None:
        disc = self.temp / "my disc.iso"
        disc.write_bytes(b"test disc")
        output = (
            "BENCH frames=600 cycles=60000 wall_s=8.0000 fps=75.00 realtime_pct=1.00\n"
            + "HASH video=" + "0" * 16 + " audio=" + "1" * 16
            + " state=" + "2" * 16 + "\n"
        )
        with mock.patch.object(
            bench.subprocess, "run",
            return_value=mock.Mock(returncode=0, stdout=output),
        ) as execute:
            with mock.patch.object(sys, "argv", [
                "bench.py", "--cli", str(self.cli), "--name", "custom",
                "--profile", "konami", "--rom", str(self.rom),
                "--disc", str(disc), "--frames", "600",
                "--baseline", str(self.baseline_path),
            ]), mock.patch.object(bench, "git_commit", return_value="test"), \
                 redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
                self.assertEqual(bench.main(), 0)
        self.assertEqual(execute.call_args.args[0], [
            str(self.cli), "--bench", "--hash", "--profile", "konami",
            "--rom", str(self.rom), "--disc", str(disc), "--frames", "600",
        ])

    def test_warmup_and_inputs_reach_the_cli(self) -> None:
        output = (
            "BENCH frames=500 cycles=50000 wall_s=8.0000 fps=62.50 realtime_pct=1.00"
            " warmup=100\n"
            + "HASH video=" + "0" * 16 + " audio=" + "1" * 16
            + " state=" + "2" * 16 + "\n"
        )
        with mock.patch.object(
            bench.subprocess, "run",
            return_value=mock.Mock(returncode=0, stdout=output),
        ) as execute:
            with mock.patch.object(sys, "argv", [
                "bench.py", "--cli", str(self.cli), "--name", "race",
                "--profile", "fz35s", "--rom", str(self.rom), "--frames", "600",
                "--warmup", "100", "--input", "10:A:6", "--input", "20:A:600",
                "--baseline", str(self.baseline_path),
                "--save-baseline", str(self.baseline_path),
            ]), mock.patch.object(bench, "git_commit", return_value="test"), \
                 redirect_stdout(io.StringIO()) as stdout, redirect_stderr(io.StringIO()):
                self.assertEqual(bench.main(), 0)
        self.assertEqual(execute.call_args.args[0], [
            str(self.cli), "--bench", "--hash", "--profile", "fz35s",
            "--rom", str(self.rom), "--input", "10:A:6", "--input", "20:A:600",
            "--frames", "600", "--warmup", "100",
        ])
        self.assertIn("100-600", stdout.getvalue())
        entry = json.loads(self.baseline_path.read_text(encoding="utf-8"))["titles"]["race"]
        self.assertEqual(entry["warmup"], 100)
        self.assertEqual(entry["inputs"], ["--input", "10:A:6", "--input", "20:A:600"])

    def test_cli_frame_count_must_exclude_warmup(self) -> None:
        output = (
            "BENCH frames=600 cycles=60000 wall_s=8.0000 fps=75.00 realtime_pct=1.00\n"
            + "HASH video=" + "0" * 16 + " audio=" + "1" * 16
            + " state=" + "2" * 16 + "\n"
        )
        with mock.patch.object(
            bench.subprocess, "run",
            return_value=mock.Mock(returncode=0, stdout=output),
        ), redirect_stderr(io.StringIO()):
            runs, error = bench.run_title(
                self.cli, {"name": "race", "args": []}, 600, 1, warmup=100
            )
        self.assertEqual(runs, [])
        self.assertIn("expected 500 after warmup 100", error)

    def test_warmup_must_be_less_than_frames(self) -> None:
        with self.assertRaises(SystemExit) as error:
            self.invoke(["--warmup", "600"])
        self.assertEqual(error.exception.code, 2)

    def test_different_inputs_are_not_comparable(self) -> None:
        self.write_baseline(600, 32.0, hashes(video=VIDEO_A))

        result, stdout, stderr = self.invoke(
            ["--input", "10:A:6"], runs=[run(600, 8.0, hashes(video=VIDEO_B))]
        )

        self.assertEqual(result, 0, stderr)
        self.assertIn("NOT COMPARABLE (baseline inputs differ)", stdout)
        self.assertNotIn("HASH MISMATCH", stderr)

    def test_different_warmup_is_not_comparable(self) -> None:
        self.write_baseline(600, 32.0, hashes())

        result, stdout, stderr = self.invoke(
            ["--warmup", "100"], runs=[run(500, 8.0)]
        )

        self.assertEqual(result, 0, stderr)
        self.assertIn("NOT COMPARABLE (baseline warmup 0)", stdout)
        self.assertNotIn("4.000x", stdout)

    def test_missing_rom_is_an_error(self) -> None:
        with self.assertRaises(SystemExit) as error:
            self.invoke(["--rom", str(self.temp / "missing.bin")])
        self.assertEqual(error.exception.code, 2)

    def test_launch_configuration_is_required(self) -> None:
        with mock.patch.object(sys, "argv", ["bench.py"]), \
             redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
            bench.main()
        self.assertEqual(error.exception.code, 2)

    def test_equal_frames_report_speedup(self) -> None:
        self.write_baseline(600, 32.0, hashes())

        result, stdout, stderr = self.invoke(
            ["--baseline", str(self.baseline_path)], runs=[run(600, 8.0)]
        )

        self.assertEqual(result, 0, stderr)
        self.assertIn("4.000x", stdout)
        self.assertIn(" OK", stdout)
        self.assertNotIn("NOT COMPARABLE", stdout)

    def test_unequal_frames_are_not_comparable(self) -> None:
        self.write_baseline(600, 32.0, hashes(video=VIDEO_A))

        result, stdout, stderr = self.invoke(
            ["--baseline", str(self.baseline_path), "--frames", "150"],
            runs=[run(150, 8.0, hashes(video=VIDEO_B))],
        )

        self.assertEqual(result, 0, stderr)
        self.assertNotIn("4.000x", stdout)
        self.assertNotIn(" OK", stdout)
        self.assertIn("NOT COMPARABLE (baseline 600 frames)", stdout)
        self.assertIn("speedup and hash comparison skipped", stderr)
        self.assertNotIn("HASH MISMATCH", stderr)

    def test_unequal_frames_with_matching_hashes_are_not_ok(self) -> None:
        self.write_baseline(600, 32.0, hashes())

        result, stdout, stderr = self.invoke(
            ["--baseline", str(self.baseline_path), "--frames", "150"],
            runs=[run(150, 8.0, hashes())],
        )

        self.assertEqual(result, 0, stderr)
        self.assertNotIn("4.000x", stdout)
        self.assertNotIn(" OK", stdout)
        self.assertIn("NOT COMPARABLE (baseline 600 frames)", stdout)

    def test_same_frame_hash_mismatch_still_fails(self) -> None:
        self.write_baseline(600, 32.0, hashes(video=VIDEO_A))

        result, stdout, stderr = self.invoke(
            ["--baseline", str(self.baseline_path)],
            runs=[run(600, 8.0, hashes(video=VIDEO_B))],
        )

        self.assertEqual(result, 1)
        self.assertIn("HASH MISMATCH: demo changed: video", stderr)
        self.assertIn("CHANGED (video)", stdout)

    def test_nondeterministic_run_cannot_overwrite_baseline(self) -> None:
        original = self.write_baseline(600, 32.0, hashes())
        json_out = self.temp / "nondeterministic.json"
        repeats = [
            run(600, 8.0, hashes(video=VIDEO_A)),
            run(600, 9.0, hashes(video=VIDEO_B)),
        ]

        result, _, stderr = self.invoke(
            [
                "--baseline",
                str(self.baseline_path),
                "--save-baseline",
                str(self.baseline_path),
                "--repeat",
                "2",
                "--json",
                str(json_out),
            ],
            runs=repeats,
        )

        self.assertEqual(result, 1)
        self.assertIn("NONDETERMINISTIC: demo", stderr)
        self.assertIn("not saving baseline because the run failed", stderr)
        self.assertEqual(self.baseline_path.read_bytes(), original)
        diagnostic = json.loads(json_out.read_text(encoding="utf-8"))
        self.assertFalse(diagnostic["titles"]["demo"]["deterministic"])

    def test_nondeterministic_run_cannot_create_baseline(self) -> None:
        repeats = [
            run(600, 8.0, hashes(video=VIDEO_A)),
            run(600, 9.0, hashes(video=VIDEO_B)),
        ]

        result, _, stderr = self.invoke(
            [
                "--baseline",
                str(self.baseline_path),
                "--save-baseline",
                str(self.baseline_path),
                "--repeat",
                "2",
            ],
            runs=repeats,
        )

        self.assertEqual(result, 1)
        self.assertIn("not saving baseline because the run failed", stderr)
        self.assertFalse(self.baseline_path.exists())

    def test_failed_title_cannot_overwrite_baseline(self) -> None:
        original = self.write_baseline(600, 32.0, hashes())
        json_out = self.temp / "failed-title.json"

        result, _, stderr = self.invoke(
            [
                "--baseline",
                str(self.baseline_path),
                "--save-baseline",
                str(self.baseline_path),
                "--json",
                str(json_out),
            ],
            error="exit code 1: boom",
        )

        self.assertEqual(result, 1)
        self.assertIn("demo failed: exit code 1: boom", stderr)
        self.assertIn("not saving baseline because the run failed", stderr)
        self.assertEqual(self.baseline_path.read_bytes(), original)
        diagnostic = json.loads(json_out.read_text(encoding="utf-8"))
        self.assertEqual(diagnostic["titles"], {})

    def test_failed_title_cannot_create_baseline(self) -> None:
        result, _, stderr = self.invoke(
            [
                "--baseline",
                str(self.baseline_path),
                "--save-baseline",
                str(self.baseline_path),
            ],
            error="could not execute emulator",
        )

        self.assertEqual(result, 1)
        self.assertIn("not saving baseline because the run failed", stderr)
        self.assertFalse(self.baseline_path.exists())

    def test_successful_deterministic_run_saves_baseline(self) -> None:
        result, _, stderr = self.invoke(
            [
                "--baseline",
                str(self.baseline_path),
                "--save-baseline",
                str(self.baseline_path),
            ],
            runs=[run(600, 8.0)],
        )

        self.assertEqual(result, 0, stderr)
        self.assertIn("baseline saved", stderr)
        payload = json.loads(self.baseline_path.read_text(encoding="utf-8"))
        entry = payload["titles"]["demo"]
        self.assertEqual(entry["frames"], 600)
        self.assertAlmostEqual(entry["wall_s"], 8.0)
        self.assertEqual(entry["hashes"], hashes())
        self.assertTrue(entry["deterministic"])

    def test_suite_runs_each_window_serially_and_preserves_launch_settings(self) -> None:
        suite = self.temp / "suite.json"
        entries = [
            {"name": "race", "profile": "fz35s", "rom": self.rom.name,
             "ram": 16, "frames": 1300, "warmup": 1100, "input": ["650:A:6"]},
            {"name": "shooter", "profile": "konami", "rom": self.rom.name,
             "frames": 900, "warmup": 800, "gun": ["810:1:320:120:1:10"]},
        ]
        suite.write_text(json.dumps({"workloads": entries}), encoding="utf-8")

        def execute(command, **kwargs):
            frames = int(command[command.index("--frames") + 1])
            warmup = int(command[command.index("--warmup") + 1])
            return mock.Mock(returncode=0, stdout=(
                f"BENCH frames={frames - warmup} cycles=1000 wall_s=1.0000 "
                f"fps=100.00 realtime_pct=100.00 warmup={warmup}\n"
                + "HASH video=" + "0" * 16 + " audio=" + "1" * 16
                + " state=" + "2" * 16 + "\n"
            ))

        with mock.patch.object(sys, "argv", [
            "bench.py", "--cli", str(self.cli), "--suite", str(suite),
            "--repeat", "2", "--timeout", "7.5",
            "--baseline", str(self.baseline_path),
            "--save-baseline", str(self.baseline_path),
        ]), mock.patch.object(bench, "git_commit", return_value="test"), \
             mock.patch.object(bench.subprocess, "run", side_effect=execute) as calls, \
             redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            self.assertEqual(bench.main(), 0)
        payload = json.loads(self.baseline_path.read_text(encoding="utf-8"))["titles"]
        self.assertEqual(set(payload), {"race", "shooter"})
        self.assertEqual(payload["race"]["warmup"], 1100)
        self.assertEqual(payload["shooter"]["frames"], 900)
        self.assertEqual(len(calls.call_args_list), 4)
        for call, entry in zip(calls.call_args_list, [entries[0]] * 2 + [entries[1]] * 2):
            command = call.args[0]
            self.assertEqual(call.kwargs["timeout"], 7.5)
            self.assertEqual(command[command.index("--rom") + 1], str(self.rom))
            self.assertEqual(int(command[command.index("--frames") + 1]), entry["frames"])
            self.assertEqual(command[3:-4], payload[entry["name"]]["launch_args"])
        self.assertIn("--ram", payload["race"]["launch_args"])
        self.assertEqual(payload["shooter"]["inputs"], ["--gun", "810:1:320:120:1:10"])

    def test_invalid_suite_is_rejected_before_any_workload_runs(self) -> None:
        suite = self.temp / "suite.json"
        valid = {"name": "a", "profile": "fz35s", "rom": str(self.rom), "frames": 20}
        cases = [
            [valid, {**valid, "name": "b", "rom": "missing.bin"}],
            [valid, valid],
            [valid, {**valid, "name": "b", "warmup": 20}],
            [valid, {**valid, "name": "b", "frames": True}],
            [valid, {**valid, "name": "b", "inputs": ["10:A"]}],
        ]
        for entries in cases:
            with self.subTest(entries=entries):
                suite.write_text(json.dumps({"workloads": entries}), encoding="utf-8")
                with mock.patch.object(sys, "argv", ["bench.py", "--suite", str(suite)]), \
                     mock.patch.object(bench, "run_title") as execute, \
                     redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
                    bench.main()
                self.assertEqual(error.exception.code, 2)
                execute.assert_not_called()

    def test_timeout_cannot_overwrite_baseline(self) -> None:
        original = self.write_baseline(600, 32.0, hashes())
        with mock.patch.object(sys, "argv", [
            "bench.py", "--cli", str(self.cli), "--name", "demo",
            "--profile", "fz35s", "--rom", str(self.rom), "--frames", "600",
            "--timeout", "0.1", "--baseline", str(self.baseline_path),
            "--save-baseline", str(self.baseline_path),
        ]), mock.patch.object(bench, "git_commit", return_value="test"), \
             mock.patch.object(bench.subprocess, "run", side_effect=bench.subprocess.TimeoutExpired("cli", .1)), \
             redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            self.assertEqual(bench.main(), 1)
        self.assertEqual(self.baseline_path.read_bytes(), original)

    def test_different_ram_is_not_compared_to_saved_launch(self) -> None:
        # A changed launch must not cause a false regression or overwrite the
        # previous workload identity, even when its frame range is unchanged.
        self.write_baseline(600, 32.0, hashes(video=VIDEO_A))
        data = json.loads(self.baseline_path.read_text(encoding="utf-8"))
        data["titles"]["demo"]["launch_args"] = [
            "--profile", "fz35s", "--rom", str(self.rom), "--ram", "8",
        ]
        self.baseline_path.write_text(json.dumps(data), encoding="utf-8")
        original = self.baseline_path.read_bytes()
        result, stdout, _ = self.invoke(["--ram", "16"], runs=[run(600, 8.0, hashes(video=VIDEO_B))])
        self.assertEqual(result, 0)
        self.assertNotIn("4.000x", stdout)
        self.assertEqual(self.baseline_path.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
