"""Read-only audit of a FrameShift experiment against its saved per-trial traces."""
import argparse
import csv
import itertools
import json
import math
import pathlib
import random
import re
import sys
import zipfile

import numpy as np


def order(meta):
    """Reconstruct the original positions, including trials subsequently retried."""
    rng = random.Random(meta["seed"])
    pairs = list(itertools.product(meta["scenarios"], meta["conditions"]))
    if not pairs or meta["blocks"] < 1:
        raise ValueError("empty experiment plan")
    for name in (*meta["scenarios"], *meta["conditions"]):
        if not re.fullmatch(r"[A-Za-z0-9_.-]+", name):
            raise ValueError("invalid scenario or condition name")
    for block in range(meta["blocks"]):
        shuffled = pairs.copy()
        rng.shuffle(shuffled)
        for position, (scenario, condition) in enumerate(shuffled):
            yield (block, scenario, condition), position


def check_array(data, columns):
    if data.ndim != 2 or data.shape[1] != columns or not np.isfinite(data).all():
        raise ValueError("invalid trace shape or non-finite value")
    if (data[:, 1] < data[:, 0]).any() or (np.diff(data[:, :2], axis=0) < 0).any():
        raise ValueError("backwards timestamps")


def replay(frames, units, window, fps, groups):
    """Independent calculation from QPC milliseconds. Groups exclude the output head."""
    check_array(frames, 2)
    check_array(units, 4)
    if window.shape != (2,) or not np.isfinite(window).all() or window[0] >= window[1]:
        raise ValueError("invalid window")
    begin, end = window
    if not len(frames) or frames[0, 0] > begin or frames[-1, 1] < end:
        raise ValueError("incomplete scene coverage")
    left = frames[:, 0].searchsorted(begin)
    right = frames[:, 1].searchsorted(end, side="right")
    selected = frames[left:right]
    if len(selected) < 50:
        raise ValueError("insufficient frames")
    response = selected[:, 1] - selected[:, 0]
    gaps = np.diff(selected[:, 1])
    elapsed = selected[-1, 1] - selected[0, 1]
    if elapsed <= 0:
        raise ValueError("zero elapsed time")
    tail = max(1, len(gaps) // 100)
    metrics = {
        "frames": len(selected),
        "mean_fps": 1000 * len(gaps) / elapsed,
        "low_1pct_fps": 1000 / np.partition(gaps, -tail)[-tail:].mean(),
        "longest_interval_ms": max(gaps),
        "missed_pct": 100 * np.count_nonzero(response > 1000 / fps) / len(response) if fps else None,
    }
    for name, samples in (("response", response), ("interval", gaps)):
        for q, value in zip((50, 95, 99), np.quantile(samples, [.50, .95, .99])):
            metrics[f"{name}_p{q}_ms"] = value

    if groups <= 0 or (units[:, 2:] != np.floor(units[:, 2:])).any():
        raise ValueError("invalid group count")
    starts, counts = units[:, 2], units[:, 3]
    if (starts < 0).any() or (counts < 1).any() or (starts + counts > groups + 1).any():
        raise ValueError("submission exceeds model step")
    if len(units) >= 1 << 22:
        raise ValueError("runtime trace capacity reached, completeness unknown")
    # Prompt steps can skip the head. Decode steps include it, possibly in a separate submission.
    ends = starts[:-1] + counts[:-1]
    reset = (ends >= groups) & (starts[1:] == 0)
    if len(units) and (starts[0] != 0 or not ((ends == starts[1:]) | reset).all()):
        raise ValueError("discontinuous model groups")
    if (units[1:, 0] < units[:-1, 1]).any():
        raise ValueError("overlapping inference submissions")
    # Each submission can include at most one head, always at the end.
    inside = (units[:, 1] >= begin) & (units[:, 1] < end)
    heads = np.count_nonzero((starts + counts == groups + 1) & inside)
    metrics["steps_per_second"] = (counts[inside].sum() - heads) * 1000 / (groups * (end - begin))
    return metrics


def check_trial(meta, row, path, layers, default_width):
    scenario, condition = row["scenario"], row["condition"]
    args = meta["scenarios"][scenario]
    fps = float(args[args.index("--target-fps") + 1])
    options = meta["conditions"][condition] or []
    width = int(options[options.index("--layers-per-unit") + 1]) if "--layers-per-unit" in options else default_width
    if not 1 <= width <= layers:
        raise ValueError("invalid layer group width")
    with np.load(path, allow_pickle=False) as trace:
        frames, units, window = trace["frames"], trace["units"], trace["window"]
    timed = meta.get("window_source") == "runtime_qpc_v1"
    if timed:
        check_array(units, 5)
    metrics = replay(frames, units[:, :4] if timed else units, window, fps, math.ceil(layers / width))
    if abs(window[1] - window[0] - meta["seconds"] * 1000) > .001:
        raise ValueError("wrong window duration")
    if condition == "graphics_only" and len(units):
        raise ValueError("graphics-only trace contains inference")
    if timed and condition == "graphics_only":
        if any(row[key] != "" for key in ("runtime_begin_ns", "runtime_end_ns", "window_tokens_per_second")):
            raise ValueError("unexpected inference fields in graphics-only trial")
    elif timed:
        start, stop = int(row["runtime_begin_ns"]) / 1e6, int(row["runtime_end_ns"]) / 1e6
        if abs(window[0] - start - meta["warmup"] * 1000) > .001 or window[1] > stop + .001:
            raise ValueError("wrong runtime window")
        if len(units) and (units[0, 0] < start or units[-1, 1] > stop):
            raise ValueError("unit outside runtime bounds")
        ends = units[:, 2] + units[:, 3]
        if not np.isin(units[:, 4], (0, 1)).all() or ((units[:, 4] == 1) & (ends != math.ceil(layers / width) + 1)).any():
            raise ValueError("invalid token marker")
        emitted = units[units[:, 4] == 1, 1]
        metrics["window_tokens_per_second"] = (emitted.searchsorted(window[1]) - emitted.searchsorted(window[0])) / meta["seconds"]
    elif not timed and len(units) and abs(window[0] - units[0, 0] - meta["warmup"] * 1000) > .001:
        raise ValueError("wrong warmup offset")
    for key, value in metrics.items():
        # Trial summaries are rounded to four decimal places by the runner.
        if value is None:
            if row[key] != "":
                raise ValueError(f"{key} should be unavailable")
        elif not math.isclose(float(row[key]), value, rel_tol=0, abs_tol=.0000501):
            raise ValueError(f"{key} differs from trace ({row[key]} vs {value:.6g})")
    return float(max(0, window[1] - units[-1, 1])) if len(units) else None


def audit(results, raw, layers, default_width):
    meta = json.loads((results / "metadata.json").read_text(encoding="utf-8"))
    if meta.get("window_source") not in (None, "runtime_qpc_v1"):
        raise ValueError("unknown timing convention")
    plan = dict(order(meta))
    errors, verified, seen = [], set(), set()
    tails = {}
    with (results / "trials.csv").open(newline="", encoding="utf-8") as stream:
        for line, row in enumerate(csv.DictReader(stream), 2):
            try:
                key = int(row["block"]), row["scenario"], row["condition"]
                if key not in plan:
                    raise ValueError("trial absent from plan")
                if key in seen:
                    raise ValueError(f"duplicate trial {key}")
                seen.add(key)
                if int(row["position"]) != plan[key]:
                    raise ValueError(f"unexpected randomization position for {key}")
                name = "{}_{}_{}".format(*key)
                gap = check_trial(meta, row, raw / (name + ".npz"), layers, default_width)
                if gap is not None:
                    tails[name] = gap
                verified.add(key)
            except (KeyError, TypeError, IndexError, OSError, EOFError, ValueError, zipfile.BadZipFile) as error:
                errors.append(f"line {line}: {error}")
    return {
        "replayed": ["frame_metrics", "steps_per_second"] + (
            ["window_tokens_per_second"] if meta.get("window_source") == "runtime_qpc_v1" else []),
        "revision": meta["revision"], "planned": len(plan), "verified": len(verified),
        "missing": len(plan.keys() - seen), "errors": errors,
        "largest_end_gaps_ms": dict(sorted(tails.items(), key=lambda item: -item[1])[:10]),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("results", type=pathlib.Path)
    parser.add_argument("--raw", type=pathlib.Path)
    parser.add_argument("--layers", required=True, type=int, help="transformer layer count")
    parser.add_argument("--default-width", required=True, type=int, help="layers per unit unless overridden by a condition")
    args = parser.parse_args()
    try:
        result = audit(args.results, args.raw or args.results / "raw", args.layers, args.default_width)
    except (KeyError, ValueError, TypeError, OSError) as error:
        parser.error(str(error))
    print(json.dumps(result, indent=2, allow_nan=False))
    return 1 if result["errors"] else 2 if result["missing"] else 0


if __name__ == "__main__":
    sys.exit(main())
