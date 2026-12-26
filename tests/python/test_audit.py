import csv
import json
import pathlib
import sys
import tempfile
import unittest

import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).parents[2] / "benchmarks"))
import audit
import run


class Audit(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = pathlib.Path(temp.name)
        self.meta = {"seed": 5, "blocks": 1, "seconds": 1, "warmup": .5, "revision": "test",
                     "scenarios": {"tight60": ["--target-fps", "60"]}, "conditions": {"fixed_1ms": ["--policy", "fixed"]}}
        self.frames = np.column_stack([np.arange(200) * 10, np.arange(200) * 10 + 4]).astype(float)
        self.units = np.array([[0, 1, 0, 2], [490, 500, 0, 3], [740, 750, 0, 1], [1490, 1500, 1, 2]], float)
        self.window = np.array([500, 1500], float)
        self.row = {"block": 0, "position": 0, "scenario": "tight60", "condition": "fixed_1ms", "steps_per_second": 1.5}
        self.row.update(run.frame_metrics(self.frames, *self.window, 60))
        self.path = self.root / "0_tight60_fixed_1ms.npz"
        self.save_trace()

    def save_trace(self):
        np.savez_compressed(self.path, frames=self.frames, units=self.units, window=self.window)

    def check(self, copies=1):
        (self.root / "metadata.json").write_text(json.dumps(self.meta), encoding="utf-8")
        with (self.root / "trials.csv").open("w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=list(self.row))
            writer.writeheader()
            writer.writerows([self.row] * copies)
        return audit.audit(self.root, self.root, layers=4, default_width=2)

    def test_boundary_and_head_accounting(self):
        self.assertEqual(self.check()["verified"], 1)
        self.row["steps_per_second"] = 2
        self.assertIn("steps_per_second", self.check()["errors"][0])

    def test_missing_duplicate_and_wrong_position(self):
        self.meta["blocks"] = 2
        self.assertEqual(self.check()["missing"], 1)
        self.assertIn("duplicate", self.check(2)["errors"][0])
        self.row["position"] = 1
        self.assertIn("position", self.check()["errors"][0])

    def test_missing_and_corrupt_trace(self):
        self.path.unlink()
        self.assertTrue(self.check()["errors"])
        self.path.write_bytes(b"broken")
        self.assertTrue(self.check()["errors"])

    def test_invalid_timestamps_or_groups(self):
        self.frames[1, 0] = np.nan
        self.save_trace()
        self.assertIn("non-finite", self.check()["errors"][0])
        self.frames[1, 0] = 10
        self.units[-1, 3] = 3
        self.save_trace()
        self.assertIn("model step", self.check()["errors"][0])

    def test_checks_coverage_and_rounding(self):
        self.row["mean_fps"] += .000049
        self.assertFalse(self.check()["errors"])
        self.row["mean_fps"] += .000002
        self.assertIn("mean_fps", self.check()["errors"][0])
        self.window += 1000
        self.save_trace()
        self.assertIn("coverage", self.check()["errors"][0])

    def test_group_continuity(self):
        self.units[-1, 2] = 0
        self.save_trace()
        self.assertIn("discontinuous", self.check()["errors"][0])
        self.units[-1, 2:] = [1, 1]
        self.units = np.vstack([self.units, [1510, 1520, 2, 1], [1530, 1540, 0, 2]])
        self.save_trace()
        self.assertFalse(self.check()["errors"])

    def test_runtime_anchor_preserves_initial_wait_and_token_boundaries(self):
        self.meta["window_source"] = "runtime_qpc_v1"
        self.row.update(runtime_begin_ns=0, runtime_end_ns=1500000000, window_tokens_per_second=1)
        self.units[0, :2] = [250, 260]
        self.units = np.column_stack((self.units, [0, 1, 0, 1]))
        self.save_trace()
        self.assertEqual(self.check()["verified"], 1)
        self.row["window_tokens_per_second"] = 2
        self.assertIn("window_tokens_per_second", self.check()["errors"][0])
        self.row["runtime_end_ns"] = 1200000000
        self.assertIn("runtime window", self.check()["errors"][0])

    def test_zero_work_in_timed_archive(self):
        self.units = np.empty((0, 5))
        self.save_trace()
        self.row.update(runtime_begin_ns=0, runtime_end_ns=1500000000, steps_per_second=0, window_tokens_per_second=0)
        self.meta["window_source"] = "runtime_qpc_v1"
        self.assertEqual(self.check()["verified"], 1)
        self.meta["window_source"] = "unknown"
        with self.assertRaisesRegex(ValueError, "unknown timing"):
            self.check()

    def test_no_work_is_valid(self):
        self.units = np.empty((0, 4))
        self.row["steps_per_second"] = 0
        self.save_trace()
        self.assertEqual(self.check()["verified"], 1)
        self.assertEqual(self.check()["largest_end_gaps_ms"], {})


if __name__ == "__main__":
    unittest.main()
