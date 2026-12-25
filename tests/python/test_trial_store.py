import contextlib
import csv
import io
import pathlib
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).parents[2] / "benchmarks"))
import audit
import run
from trial_store import TrialStore, publish, writer_lock


class Checkpoints(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = pathlib.Path(tmp.name)
        self.raw = self.root / "raw"
        self.raw.mkdir()
        self.csv = self.root / "trials.csv"
        self.meta = {"blocks": 1, "seed": 1, "scenarios": {"tight60": ["--target-fps", "60"]},
                     "conditions": {"graphics_only": None, "fixed_1ms": []}, "seconds": 1, "warmup": .5, "revision": "test"}
        self.plan = dict(audit.order(self.meta))
        self.first, self.second = self.plan
        self.frames = np.column_stack([np.arange(200) * 10, np.arange(200) * 10 + 4])
        self.units = np.empty((0, 4))
        self.window = [500, 1500]

    def open(self):
        return TrialStore(self.root, self.raw, self.meta, self.plan)

    def metrics(self, key):
        return {"scenario": key[1], "condition": key[2], **run.frame_metrics(self.frames, *self.window, 60),
                "steps_per_second": 0.0, "core_mhz": None, "temperature_c": None}

    def save(self, store, key):
        store.commit(key, self.metrics(key), self.frames, self.units, self.window, b"42,1000\n")

    def test_completed_archive_recovers_after_interruption(self):
        store = self.open()
        self.save(store, self.first)
        original = self.csv.read_bytes()
        with patch.object(store, "_save_summary", side_effect=OSError("interrupted")), self.assertRaises(OSError):
            self.save(store, self.second)
        self.assertEqual(self.csv.read_bytes(), original)
        recovered = self.open()
        self.assertEqual(set(recovered.rows), set(self.plan))
        with self.csv.open(newline="", encoding="utf-8") as file:
            self.assertEqual(len(list(csv.DictReader(file))), 2)
        self.assertEqual(audit.audit(self.root, self.raw, 22, 2)["verified"], 2)
        with np.load(next(self.raw.glob("*.npz")), allow_pickle=False) as data:
            self.assertEqual(data["sensors_csv"].tobytes(), b"42,1000\n")
        with self.assertRaisesRegex(ValueError, "already saved"):
            self.save(recovered, self.first)

    def test_failed_publish_preserves_previous_file(self):
        def interrupted(file):
            file.write(b"partial")
            raise OSError("disk full")

        self.csv.write_bytes(b"old")
        with self.assertRaises(OSError):
            publish(self.csv, interrupted, replace=True)
        self.assertEqual(self.csv.read_bytes(), b"old")
        self.assertFalse(list(self.root.glob(".trial-*")))

    def test_changed_schedule_and_foreign_raw_directory(self):
        self.open()
        self.meta["conditions"] = dict(reversed(list(self.meta["conditions"].items())))
        with self.assertRaisesRegex(ValueError, "trial order"):
            self.open()
        other = self.root / "other"
        other.mkdir()
        with self.assertRaisesRegex(ValueError, "existing results"):
            TrialStore(other, self.raw, self.meta, self.plan)

    def test_reject_torn_duplicate_and_altered_rows(self):
        self.save(self.open(), self.first)
        original = self.csv.read_bytes()
        for damaged in (original[:-6], original + original.splitlines(keepends=True)[1], original.replace(b"100.0000", b"101.0000")):
            self.csv.write_bytes(damaged)
            with self.assertRaises(ValueError):
                self.open()
            self.assertEqual(damaged, self.csv.read_bytes())

    def test_lock_excludes_concurrent_writers_and_releases_on_error(self):
        with self.assertRaisesRegex(ValueError, "cannot lock"), writer_lock(self.root), writer_lock(self.root):
            self.fail("two writers acquired one output directory")
        with writer_lock(self.root):
            self.open()

    def test_first_orphan_requires_original_raw_directory(self):
        store = self.open()
        with patch.object(store, "_save_summary", side_effect=OSError("interrupted")), self.assertRaises(OSError):
            self.save(store, self.first)
        other = self.root / "other"
        other.mkdir()
        with self.assertRaisesRegex(ValueError, "raw directory identifier"):
            TrialStore(self.root, other, self.meta, self.plan)
        self.assertIn(self.first, self.open().rows)

    def test_runner_tracks_exact_scene_pid(self):
        scene = Mock(pid=125)
        scene.wait.return_value = 0
        inference = Mock(returncode=0)
        inference.communicate.return_value = ('{"units":0,"units_per_step":12}', None)
        sensors = Mock()
        sensors.means.return_value = {}
        options = SimpleNamespace(bin=self.root, model="unused")
        with (patch.object(run, "on_mains_power", return_value=True), patch.object(run, "Sensors", return_value=sensors),
              patch.object(run, "now_ms", return_value=2000), patch.object(run, "read_frames", return_value=self.frames),
              patch.object(run.subprocess, "Popen", side_effect=[scene, inference]) as launch):
            run.trial(options, self.raw, "tight60", "fixed_1ms", 1)
        command = launch.call_args_list[1].args[0]
        self.assertEqual(command[command.index("--pid") + 1], "125")
        self.assertNotIn("--process", command)

    def test_missing_archive_stops_resume(self):
        self.save(self.open(), self.first)
        next(self.raw.glob("*.npz")).unlink()
        with self.assertRaisesRegex(ValueError, "missing raw"):
            self.open()

    def test_runner_resumes_only_missing_trial_and_preserves_failure(self):
        calls = []

        def fake_trial(options, capture, scenario, condition, seconds):
            calls.append(condition)
            (capture / "sensors.csv").write_bytes(b"42,1000\n")
            if len(calls) == 1:
                raise RuntimeError("capture failed")
            return self.metrics((0, scenario, condition)), self.frames, self.units, self.window

        self.meta["uncommitted_changes"] = False
        unrelated = self.raw / "frames.csv"
        unrelated.write_bytes(b"unrelated")
        argv = ["run.py", "--bin", ".", "--model", "model", "--out", str(self.root), "--soak", "0"]
        with (patch.object(sys, "argv", argv), patch.object(run, "describe", return_value=self.meta),
              patch.object(run, "trial", side_effect=fake_trial), contextlib.redirect_stdout(io.StringIO()),
              contextlib.redirect_stderr(io.StringIO())):
            self.assertEqual(run.main(), 1)
            self.assertEqual(run.main(), 0)
            self.assertEqual(run.main(), 0)
        self.assertEqual(calls, [self.first[2], self.second[2], self.first[2]])
        self.assertEqual(unrelated.read_bytes(), b"unrelated")
        self.assertEqual(len(list(self.raw.glob("failed-*/sensors.csv"))), 1)


if __name__ == "__main__":
    unittest.main()
