"""Compare one-step forecasts of frame cost and frame interval on recorded traces.

Uses the graphics-only traces of a finished run. Predictors learn online and their
constants were fixed before these traces existed. Each trace is replayed in order and
scored on its second half only, so nothing is judged on data it has already seen.
"""
import argparse
import collections
import pathlib
import subprocess

import numpy as np


def forecast(tool, series):
    done = subprocess.run([tool], input="\n".join(f"{v:.6f}" for v in series), capture_output=True, text=True, check=True, timeout=120)
    names, *rows = done.stdout.split()
    costs = {name: float(ns) for name, ns in (line.split() for line in done.stderr.splitlines())}
    return dict(zip(names.split(","), np.array([r.split(",") for r in rows], float).T)), costs


def score(signal, actual, predicted):
    # Harmful errors: a frame that costs more than forecast, or starts sooner.
    error = predicted - actual if signal == "start interval" else actual - predicted
    return {"mean": np.mean(np.abs(error)), "p99": np.quantile(np.abs(error), .99),
            "harmful": 100 * np.mean(error > .5)}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("raw", type=pathlib.Path, help="directory with the .npz traces of benchmarks/run.py")
    parser.add_argument("--tool", type=pathlib.Path, required=True, help="path of fs_forecast.exe")
    options = parser.parse_args()
    scores, costs = collections.defaultdict(list), collections.defaultdict(list)
    for path in sorted(options.raw.glob("*_graphics_only.npz")):
        scenario = path.stem.split("_")[1]
        frames = np.load(path)["frames"]
        for signal, series in (("frame cost", frames[:, 1] - frames[:, 0]), ("start interval", np.diff(frames[:, 0]))):
            predicted, cost = forecast(options.tool, series)
            half = len(series) // 2
            for name, values in predicted.items():
                scores[signal, scenario, name].append(score(signal, series[half:], values[half:]))
                costs[name].append(cost[name])
    if not scores:
        parser.error(f"no graphics-only traces in {options.raw}")
    names = list(costs)
    for signal in ("frame cost", "start interval"):
        print(f"\n### {signal.capitalize()}\n\nMean absolute error / 99th percentile of absolute error, ms / forecasts wrong by over 0.5 ms in the harmful direction, %\n")
        print("| Scenario | " + " | ".join(names) + " |\n|" + "---|" * (len(names) + 1))
        for scenario in dict.fromkeys(k[1] for k in scores if k[0] == signal):
            cells = []
            for name in names:
                group = scores[signal, scenario, name]
                cells.append("{:.2f} / {:.2f} / {:.1f}".format(*(np.mean([g[k] for g in group]) for k in ("mean", "p99", "harmful"))))
            print(f"| {scenario} | " + " | ".join(cells) + " |")
    print("\nCost per forecast and update, ns: " + ", ".join(f"{n} {np.median(c):.0f}" for n, c in costs.items()))


if __name__ == "__main__":
    main()
