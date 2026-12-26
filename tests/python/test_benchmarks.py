import math
import pathlib
import sys
import tempfile
import unittest

import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).parents[2] / "benchmarks"))
import analyze
import run


def row(block, condition, rate, p99, scenario="tight60"):
    return {"block": block, "scenario": scenario, "condition": condition, "steps_per_second": rate, "response_p99_ms": p99}


class TrialInput(unittest.TestCase):
    header = "block,scenario,condition,steps_per_second,mean_fps,response_p99_ms,missed_pct\n"
    trial = "0,queued,graphics_only,0,63,10,\n"

    def read(self, body):
        with tempfile.TemporaryDirectory() as folder:
            path = pathlib.Path(folder) / "trials.csv"
            path.write_text(self.header + body, encoding="utf-8")
            return analyze.load(path)

    def test_distinct_blocks_and_blank_optional_fields(self):
        rows = self.read(self.trial + "1,queued,graphics_only,0,62,11,\n")
        self.assertEqual(len(rows), 2)
        self.assertIsNone(rows[0]["missed_pct"])

    def test_duplicate_would_bias_paired_comparison(self):
        with self.assertRaisesRegex(ValueError, "duplicate trial"):
            self.read(self.trial + "0.0,queued,graphics_only,0,70,9,\n")

    def test_bad_inputs_rejected_before_analysis(self):
        for body in ("", self.trial.rstrip(",\n"), self.trial.replace("63", "nan"),
                     self.trial.replace("63", ""), self.trial.replace("queued", "unknown"),
                     self.trial.replace(",0,63", ",-1,63"), self.trial.replace("0,queued", "0.5,queued")):
            with self.subTest(body=body), self.assertRaises(ValueError):
                self.read(body)


class Hull(unittest.TestCase):
    def test_dominated_points_do_not_count(self):
        hull = analyze.lower_hull([(0, 10), (10, 14), (20, 12), (30, 20), (0, 11)])
        self.assertEqual(hull, [(0, 10), (20, 12), (30, 20)])
        self.assertAlmostEqual(analyze.hull_at(hull, 10), 11)

    def test_no_extrapolation(self):
        self.assertIsNone(analyze.hull_at([(0, 1), (5, 2)], 6))


class Comparison(unittest.TestCase):
    def test_advantage_is_paired_within_blocks(self):
        rows = []
        for block, drift in enumerate((0, 5)):  # drift shared by a whole block must cancel
            rows += [row(block, "graphics_only", 0, 10 + drift), row(block, "bucket_0.5", 20, 12 + drift),
                     row(block, "deadline", 10, 10.5 + drift)]
        values, beyond = analyze.advantages(rows, "tight60", "deadline")
        self.assertEqual(beyond, 0)
        np.testing.assert_allclose(values, [.5, .5])

    def test_held_out_choice_ignores_luck_in_the_judged_block(self):
        rows = []
        for block, lucky in enumerate((12, 12, 8)):  # fixed_2ms is usually bad, once lucky
            rows += [row(block, "graphics_only", 0, 10), row(block, "bucket_0.5", 20, 12),
                     row(block, "fixed_2ms", 10, lucky), row(block, "deadline", 10, 10.5)]
        np.testing.assert_allclose(analyze.advantages(rows, "tight60", "deadline")[0], [.5, .5, -2.5])
        held = analyze.held_out_advantages(rows, "tight60", "deadline")
        self.assertEqual(len(held), 3)
        self.assertAlmostEqual(held[2], .5)

    def test_pooled_p99_is_not_an_average(self):
        slow, fast = np.full(600, 20.), np.full(600, 10.)
        self.assertEqual(analyze.pooled_p99(fast, slow, .5), 20)
        self.assertEqual(analyze.pooled_p99(fast, slow, .005), 10)
        # Shares are of time, not of frames.
        self.assertAlmostEqual(analyze.pooled_p99(np.linspace(0, 1, 1001), np.linspace(0, 1, 1001), .3), .99, places=2)

    def test_pooled_comparison_reads_traces(self):
        with tempfile.TemporaryDirectory() as folder:
            raw, rows = pathlib.Path(folder), []
            for block in range(2):
                for condition, rate, cost in (("graphics_only", 0, 10), ("bucket_0.5", 20, 12), ("deadline", 10, 10.5)):
                    rows.append(row(block, condition, rate, cost))
                    start = np.arange(600) * 16.
                    np.savez(raw / f"{block}_tight60_{condition}.npz", frames=np.column_stack([start, start + cost]), window=[0, 1e4],
                             units=np.array([[0, 9900 if block else 5000, 0, 1]]))
            best, held = analyze.pooled_advantages(rows, "tight60", "deadline", raw)
            np.testing.assert_allclose(best, [1.5, 1.5])
            np.testing.assert_allclose(held, [1.5, 1.5])
            self.assertEqual(len(analyze.late_trials(rows, raw)), 2)

    def test_adaptive_points_never_form_the_frontier(self):
        self.assertTrue(analyze.is_static("fixed_2ms") and analyze.is_static("unrestricted"))
        self.assertFalse(any(analyze.is_static(p) for p in analyze.ADAPTIVE))

    def test_interval(self):
        mean, half = analyze.interval([1, 2, 3, 4, 5])
        self.assertEqual(mean, 3)
        self.assertAlmostEqual(half, 2.776 * math.sqrt(2.5 / 5), places=3)
        self.assertTrue(math.isnan(analyze.interval([1])[1]))

    def test_verdict_needs_size_and_certainty(self):
        self.assertEqual(analyze.verdict(.5, .1, .3), "better")
        self.assertEqual(analyze.verdict(.2, .1, .3), "better, too small to matter")
        self.assertEqual(analyze.verdict(.5, .6, .3), "no clear difference")
        self.assertEqual(analyze.verdict(-.5, .1, .3), "worse")


class Metrics(unittest.TestCase):
    def test_known_frames(self):
        start = np.arange(200) * 16.0
        frames = np.column_stack([start, start + 4.0])
        frames[100, 1] += 14  # one frame of 18 ms
        m = run.frame_metrics(frames, 0, 1e9, 60)
        self.assertEqual(m["frames"], 200)
        self.assertAlmostEqual(m["response_p50_ms"], 4)
        self.assertAlmostEqual(m["missed_pct"], .5)
        self.assertAlmostEqual(m["longest_interval_ms"], 30)
        self.assertAlmostEqual(m["mean_fps"], 62.5)

    def test_steps_count_layers_and_not_the_head(self):
        # Three units per step: two layer groups and the head. The first step reads the prompt.
        units = np.array([[0, 1, 0, 1], [1, 2, 1, 1], [2, 3, 0, 1], [3, 4, 1, 2], [4, 5, 0, 3], [5, 99, 0, 3]], float)
        self.assertEqual(run.model_steps(units, 3, 0, 10), 3)
        self.assertEqual(run.model_steps(units, 3, 3, 10), 2)  # a unit counts where it ends
        self.assertEqual(run.model_steps(np.empty((0, 4)), 3, 0, 10), 0)

    def test_every_scenario_has_a_target(self):
        self.assertEqual(set(run.SCENARIOS), set(run.TARGETS))
        self.assertEqual(set(run.SCENARIOS), set(analyze.TITLES))

    def test_short_window_is_an_error(self):
        with self.assertRaises(RuntimeError):
            run.frame_metrics(np.zeros((10, 2)), 0, 1, 60)


if __name__ == "__main__":
    unittest.main()
