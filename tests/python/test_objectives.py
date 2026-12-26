import json
import pathlib
import sys
import tempfile
import unittest
from decimal import Decimal

sys.path.insert(0, str(pathlib.Path(__file__).parents[2] / "benchmarks"))
import objectives


class Objectives(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.directory = pathlib.Path(self.temp.name)
        self.meta = {"blocks": 2, "scenarios": {"tight60": []},
                     "conditions": {"graphics_only": None, "fixed_1ms": [], "hybrid": []}}
        (self.directory / "metadata.json").write_text(json.dumps(self.meta), encoding="utf-8")
        self.csv = self.directory / "trials.csv"
        self.rows = [
            "block,scenario,condition,mean_fps,response_p99_ms,tokens_per_second",
            "0,tight60,graphics_only,100,10,",
            "0,tight60,fixed_1ms,99,10,20",
            "0,tight60,hybrid,99,10,15",
            "1,tight60,graphics_only,100,10,",
            "1,tight60,fixed_1ms,94,10,40",
            "1,tight60,hybrid,98,10,14",
        ]

    def report(self):
        self.csv.write_text("\n".join(self.rows), encoding="utf-8")
        return objectives.report(*objectives.load(self.directory))

    def test_limits_are_strict_and_rates_inclusive(self):
        ref = Decimal(60), Decimal("1.7"), 0
        self.assertFalse(objectives.outcome((57, 1, 30), ref)[0])
        self.assertFalse(objectives.outcome((60, Decimal("1.87"), 30), ref)[0])
        self.assertTrue(objectives.outcome((Decimal("57.01"), Decimal("1.8699"), 15), ref)[0])
        self.assertIn("| hybrid | 2/2 | 1/2 | 14.50 | 14.50 |", self.report())

    def test_new_traces_match_on_the_post_warmup_window(self):
        self.meta["window_source"] = "runtime_qpc_v1"
        (self.directory / "metadata.json").write_text(json.dumps(self.meta), encoding="utf-8")
        self.rows[0] += ",window_tokens_per_second"
        self.rows[1:] = [row + ",16" for row in self.rows[1:]]
        report = self.report()
        self.assertIn("share a window", report)
        self.assertIn("| hybrid | 2/2 | 2/2 | 16.00 | 16.00 |", report)

    def test_held_out_failure_is_counted(self):
        report = self.report()
        self.assertIn("block order are graphics_only, fixed_1ms.", report)
        self.assertIn("| Tuned static (held out) | 1/2 | 0/2 | 20.00 | 0.00 |", report)

    def test_static_ties_have_deterministic_resolution(self):
        data = [{"fixed_2ms": (True, 10), "bucket_0.1": (True, 10)}]
        self.assertEqual(objectives.choose_static(data, list(data[0])), "bucket_0.1")

    def test_incomplete_training_grid_is_visible(self):
        del self.rows[2]
        report = self.report()
        self.assertIn("Tuning unavailable", report)
        self.assertIn("fixed_1ms (1)", report)
        self.assertNotIn("Tuned static (held out)", report)

    def test_missing_adaptive_trial_is_not_zero(self):
        self.rows.pop()
        report = self.report()
        self.assertIn("hybrid (1)", report)
        self.assertIn("| hybrid (incomplete) | 1/1 | 1/1 | 15.00 | 15.00 |", report)
        self.assertIn("Tuned static (held out)", report)

    def test_invalid_input(self):
        for entry in (self.rows[2], "3,tight60,hybrid,90,10,10", "1,tight60,hybrid,90,10,NaN", "1,tight60,hybrid,90,10,"):
            with self.subTest(entry=entry):
                self.rows[-1] = entry
                with self.assertRaises(ValueError):
                    self.report()


if __name__ == "__main__":
    unittest.main()
