"""Turn trials.csv into tables and figures, following docs/benchmarks/methodology.md."""
import argparse
import collections
import csv
import itertools
import math
import pathlib

import numpy as np

ADAPTIVE = ["reactive", "pid", "predictive", "deadline", "hybrid"]
# Two-sided 95% t quantiles by degrees of freedom.
T95 = [12.706, 4.303, 3.182, 2.776, 2.571, 2.447, 2.365, 2.306, 2.262, 2.228]
TITLES = {"medium60": "Light load, 60 FPS limit", "tight60": "Near the deadline, 60 FPS limit",
          "dynamic60": "Changing load, 60 FPS limit", "fast120": "120 FPS limit", "uncapped": "No frame limit",
          "queued": "No frame limit, two frames in flight"}
UNLIMITED = ("uncapped", "queued")


def is_static(condition):
    return condition in ("graphics_only", "unrestricted") or condition.startswith(("bucket_", "fixed_"))


def primary(scenario):
    """Column, unit and sign that turns it into a disturbance (larger is worse)."""
    return ("mean_fps", "FPS", -1) if scenario in UNLIMITED else ("response_p99_ms", "ms", 1)


def lower_hull(points):
    """Lower convex hull of (x, y) points, by increasing x."""
    hull = []
    for x, y in sorted(set(points)):
        if hull and hull[-1][0] == x:
            continue  # same x: the smaller y came first
        while len(hull) > 1:
            (x1, y1), (x2, y2) = hull[-2], hull[-1]
            if (x2 - x1) * (y - y1) - (y2 - y1) * (x - x1) <= 0:
                hull.pop()
            else:
                break
        hull.append((x, y))
    return hull


def hull_at(hull, x):
    """Hull height at x, or None beyond the fastest static setting."""
    if x < hull[0][0] or x > hull[-1][0]:
        return None
    return float(np.interp(x, [p[0] for p in hull], [p[1] for p in hull]))


def interval(values):
    """Mean and 95% t half-width; the half-width is NaN for a single value."""
    mean = float(np.mean(values))
    n = len(values)
    if n < 2:
        return mean, math.nan
    t = T95[n - 2] if n - 2 < len(T95) else 1.96 + 2.5 / (n - 1)
    return mean, t * float(np.std(values, ddof=1)) / math.sqrt(n)


def load(path):
    rows, seen = [], set()
    with open(path, newline="", encoding="utf-8") as file:
        reader = csv.DictReader(file)
        fields = reader.fieldnames or []
        required = {"block", "scenario", "condition", "steps_per_second", "mean_fps", "response_p99_ms"}
        if len(fields) != len(set(fields)) or not required.issubset(fields):
            raise ValueError("missing or duplicate trial columns")
        for line, row in enumerate(reader, 2):
            if None in row or None in row.values() or not row["condition"] or row["scenario"] not in TITLES:
                raise ValueError(f"malformed trial or unknown scenario on line {line}")
            for key, value in row.items():
                if key in ("scenario", "condition"):
                    continue
                number = float(value) if value not in ("", "None") else None
                if number is not None and not math.isfinite(number):
                    raise ValueError(f"non-finite {key} on line {line}")
                row[key] = number
            block, rate = row["block"], row["steps_per_second"]
            if block is None or not block.is_integer() or block < 0 or rate is None or rate < 0:
                raise ValueError(f"invalid block or throughput on line {line}")
            if (row["mean_fps"] or 0) <= 0 or (row["response_p99_ms"] or 0) <= 0:
                raise ValueError(f"invalid frame metric on line {line}")
            # A duplicate would count twice in the means but overwrite its pair in by_block.
            trial = block, row["scenario"], row["condition"]
            if trial in seen:
                raise ValueError(f"duplicate trial on line {line}")
            seen.add(trial)
            rows.append(row)
    if not rows:
        raise ValueError("no trials to analyze")
    return rows


def by_block(rows, scenario, measure=None):
    """block -> condition -> (throughput, disturbance)"""
    column, _, sign = measure or primary(scenario)
    blocks = collections.defaultdict(dict)
    for row in rows:
        if row["scenario"] == scenario:
            blocks[row["block"]][row["condition"]] = (row["steps_per_second"], sign * row[column])
    return blocks


def advantages(rows, scenario, policy, measure=None):
    """Per block: frontier disturbance at the policy's throughput minus the policy's own."""
    found, beyond = [], 0
    for points in by_block(rows, scenario, measure).values():
        if policy not in points or "graphics_only" not in points:
            continue
        x, y = points[policy]
        frontier = hull_at(lower_hull([p for c, p in points.items() if is_static(c)]), x)
        if frontier is None:
            beyond += 1
        else:
            found.append(frontier - y)
    return found, beyond


def held_out_advantages(rows, scenario, policy):
    """Like advantages(), but the static mix is chosen on the other blocks.

    The frontier of a block picks the settings that happened to do best in it, which
    flatters the static side. Here a pair of settings is chosen from the means of the
    other blocks and then judged, at equal throughput, on the block left out.
    """
    blocks = by_block(rows, scenario)
    found = []
    for block, points in blocks.items():
        others = collections.defaultdict(list)
        for other, theirs in blocks.items():
            for condition, point in theirs.items():
                if other != block and is_static(condition) and condition in points:
                    others[condition].append(point)
        if policy not in points or not others:
            continue
        x, y = points[policy]
        names = {tuple(np.mean(v, axis=0)): c for c, v in others.items()}
        hull = [names[p] for p in lower_hull(list(names))]
        for left, right in itertools.pairwise(hull):
            (x1, y1), (x2, y2) = points[left], points[right]
            if x1 <= x <= x2 and x1 < x2:
                found.append(y1 + (y2 - y1) * (x - x1) / (x2 - x1) - y)
                break
    return found


def pooled_p99(left, right, share):
    """p99 response when the setting `right` is used for `share` of the time and `left` for the rest."""
    values = np.concatenate([left, right])
    weights = np.concatenate([np.full(len(left), 1 - share), np.full(len(right), share)])
    order = np.argsort(values)
    return float(values[order][np.searchsorted(np.cumsum(weights[order]), .99 * weights.sum())])


def responses(raw, block, scenario, condition):
    with np.load(raw / f"{int(block)}_{scenario}_{condition}.npz") as trace:
        frames, (begin, end) = trace["frames"], trace["window"]
    inside = frames[(frames[:, 0] >= begin) & (frames[:, 1] <= end)]
    return inside[:, 1] - inside[:, 0]


def pooled_advantages(rows, scenario, policy, raw):
    """Advantage over real mixtures of two static settings, for p99 scenarios.

    The p99 of a mixture is not the weighted mean of two p99s, so the frames of both
    settings are pooled in the proportion that gives the policy's throughput. Returns
    the comparison with the best pair in each block, and with the pair that did best
    on average in the other blocks.
    """
    blocks = by_block(rows, scenario)
    mixtures, own = {}, {}
    for block, points in blocks.items():
        if policy not in points:
            continue
        x, own[block] = points[policy]
        static = {c: (p[0], responses(raw, block, scenario, c)) for c, p in points.items() if is_static(c)}
        mixtures[block] = {tuple(sorted((a, b))): pooled_p99(fa, fb, (x - xa) / (xb - xa))
                           for a, (xa, fa) in static.items() for b, (xb, fb) in static.items() if xa <= x <= xb and xa < xb}
    best, held = [], []
    for block, options in mixtures.items():
        if not options:
            continue
        best.append(min(options.values()) - own[block])
        others = [m for b, m in mixtures.items() if b != block]
        common = [pair for pair in options if others and all(pair in m for m in others)]
        if common:
            chosen = min(common, key=lambda pair: np.mean([m[pair] for m in others]))
            held.append(options[chosen] - own[block])
    return best, held


def late_trials(rows, raw):
    """Trials whose last unit ended well before the window did."""
    found = []
    for row in rows:
        path = raw / f"{int(row['block'])}_{row['scenario']}_{row['condition']}.npz"
        if row["steps_per_second"] and path.exists():
            with np.load(path) as trace:
                gap = trace["window"][1] - trace["units"][-1, 1]
            if gap > 500:
                found.append(f"block {int(row['block'])} {row['scenario']} {row['condition']}: {gap / 1e3:.1f} s")
    return found


def verdict(mean, half, threshold):
    if math.isnan(half):
        return "one block only"
    if mean - half > 0:
        return "better" if mean >= threshold else "better, too small to matter"
    if mean + half < 0:
        return "worse" if -mean >= threshold else "worse, too small to matter"
    return "no clear difference"


def paired(rows, scenario, first, second, column):
    """Difference first - second in every block that has both."""
    values = {(r["block"], r["condition"]): r[column] for r in rows if r["scenario"] == scenario}
    return [v - values[b, second] for (b, c), v in values.items() if c == first and (b, second) in values]


def exploratory(rows, scenarios, raw):
    """Comparisons chosen after the results were seen."""
    lines = ["", "## Exploratory: missed frames", "",
             "Percentage points of missed frames saved against the best static mix at the same throughput. A share of frames,",
             "unlike a p99, does average over a mix. Only scenarios in which some static setting misses over 1%.", "",
             "| Scenario | Policy | Saved |", "|---|---|---|"]
    for scenario in scenarios:
        missed = [r["missed_pct"] for r in rows if r["scenario"] == scenario and is_static(r["condition"])]
        if scenario in UNLIMITED or max(missed) <= 1:
            continue
        for policy in ADAPTIVE:
            values, _ = advantages(rows, scenario, policy, ("missed_pct", "points", 1))
            if values:
                lines.append("| {} | {} | {:+.1f} ± {:.1f} |".format(scenario, policy, *interval(values)))
    idle = "unrestricted_idle_priority"
    lines += ["", "## Exploratory: Windows' idle GPU priority against the static frontier", "",
              "Unrestricted inference at idle priority, compared like a policy.", "",
              "| Scenario | Planned method | Blocks | Pooled frames, held-out pair |", "|---|---|---|---|"]
    for scenario in scenarios:
        values, _ = ([], 0) if scenario in UNLIMITED else advantages(rows, scenario, idle)
        if values:
            held = pooled_advantages(rows, scenario, idle, raw)[1] if raw else []
            pooled = "{:+.2f} ± {:.2f} ms".format(*interval(held)) if held else "-"
            each = ", ".join(f"{v:+.2f}" for v in values)
            lines.append("| {} | {:+.2f} ± {:.2f} ms | {} | {} |".format(scenario, *interval(values), each, pooled))
    lines += ["", "## Exploratory: `deadline` against Windows' idle GPU priority", "",
              "Difference `deadline` minus `unrestricted_idle_priority` within a block. Throughput is not matched.", "",
              "| Scenario | Steps/s | p99 response, ms | Missed frames, points |", "|---|---|---|---|"]
    for scenario in scenarios:
        cells = []
        for column in ("steps_per_second", "response_p99_ms", "missed_pct"):
            values = [] if scenario in UNLIMITED else paired(rows, scenario, "deadline", "unrestricted_idle_priority", column)
            cells.append("{:+.2f} ± {:.2f}".format(*interval(values)) if values else "no valid trials")
        lines.append(f"| {scenario} | " + " | ".join(cells) + " |")
    return lines


def write_tables(rows, scenarios, out, raw):
    lines = ["<!-- Generated by benchmarks/analyze.py. Do not edit. -->", "", "## Adaptive policies against the static frontier", "",
             "Advantage = disturbance of the best static mix at the same throughput, minus that of the policy.",
             "Positive favours the policy. Mean and 95% interval over blocks.",
             "Held out: the static mix is chosen on the other blocks (secondary analysis).", "",
             "| Scenario | Policy | Advantage | Blocks | Reading | Held-out advantage |", "|---|---|---|---|---|---|"]
    for scenario in scenarios:
        column, unit, _ = primary(scenario)
        base = np.mean([r[column] for r in rows if r["scenario"] == scenario and r["condition"] == "graphics_only"])
        threshold = .01 * base if scenario in UNLIMITED else .3
        for policy in ADAPTIVE + ["hybrid_whole_token"]:
            values, beyond = advantages(rows, scenario, policy)
            if not values:
                if beyond:
                    lines.append(f"| {scenario} | {policy} | - | 0 (+{beyond} beyond the frontier) | faster than every static setting | - |")
                continue
            mean, half = interval(values)
            blocks = f"{len(values)}" + (f" (+{beyond} beyond the frontier)" if beyond else "")
            held = held_out_advantages(rows, scenario, policy)
            second = "{:+.2f} ± {:.2f} {} ({})".format(*interval(held), unit, len(held)) if held else "-"
            lines.append(f"| {scenario} | {policy} | {mean:+.2f} ± {half:.2f} {unit} | {blocks} | "
                         f"{verdict(mean, half, threshold)} | {second} |")
    if raw:
        lines += ["", "## The same comparison with pooled frames", "",
                  "Frames of two static settings are pooled in the proportion that gives equal throughput, and the p99 is taken",
                  "from the pool. Limited to the scenarios scored on p99.", "",
                  "| Scenario | Policy | Against the best pair in each block | Against the pair chosen on the other blocks | Reading of the latter |",
                  "|---|---|---|---|---|"]
        for scenario in scenarios:
            for policy in ADAPTIVE + ["hybrid_whole_token"]:
                best, held = pooled_advantages(rows, scenario, policy, raw) if scenario not in UNLIMITED else ([], [])
                if best and held:
                    first, second = interval(best), interval(held)
                    lines.append(f"| {scenario} | {policy} | {first[0]:+.2f} ± {first[1]:.2f} ms ({len(best)}) | "
                                 f"{second[0]:+.2f} ± {second[1]:.2f} ms ({len(held)}) | {verdict(*second, .3)} |")
        late = late_trials(rows, raw)
        lines += ["", "Trials in which no unit ran during the last half second of the window or longer: " + ("; ".join(late) or "none") + "."]
    lines += exploratory(rows, scenarios, raw)
    lines += ["", "## All conditions", "", "Means over blocks. Response (render completion) and interval in milliseconds."]
    for scenario in scenarios:
        lines += ["", f"### {scenario}", "",
                  "| Condition | Steps/s | Tokens/s | Mean FPS | 1% low | Response p50 | p95 | p99 | Interval p99 | Missed % | Token gap p99 | CPU % of one core | Core MHz | °C |",
                  "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
        chosen = collections.defaultdict(list)
        for row in rows:
            if row["scenario"] == scenario:
                chosen[row["condition"]].append(row)

        def cell(group, key, digits, scale=1):
            values = [r[key] * scale for r in group if r[key] is not None]
            return f"{np.mean(values):.{digits}f}" if values else "-"

        for condition, group in sorted(chosen.items(), key=lambda kv: np.mean([r["steps_per_second"] for r in kv[1]])):
            lines.append("| " + " | ".join([condition, cell(group, "steps_per_second", 1), cell(group, "tokens_per_second", 1), cell(group, "mean_fps", 1),
                                            cell(group, "low_1pct_fps", 1), cell(group, "response_p50_ms", 2),
                                            cell(group, "response_p95_ms", 2), cell(group, "response_p99_ms", 2),
                                            cell(group, "interval_p99_ms", 2), cell(group, "missed_pct", 2),
                                            cell(group, "token_gap_p99_ms", 0), cell(group, "cpu_share_of_one_core", 1, 100),
                                            cell(group, "core_mhz", 0), cell(group, "temperature_c", 0)]) + " |")
    (out / "tables.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


def draw(rows, scenarios, path):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    ink, muted, grid = "#191919", "#666666", "#e7e7e7"
    plt.rcParams.update({"font.family": ["Segoe UI", "DejaVu Sans"], "font.size": 10, "text.color": ink, "axes.labelcolor": muted,
                         "xtick.color": muted, "ytick.color": muted, "axes.edgecolor": "#c2c2c2"})
    columns = 2
    height = math.ceil(len(scenarios) / columns)
    figure, axes = plt.subplots(height, columns, figsize=(11, 4.1 * height), squeeze=False)
    for axis in axes.flat[len(scenarios):]:
        axis.set_visible(False)
    for axis, scenario in zip(axes.flat, scenarios):
        column, unit, _ = primary(scenario)
        means = {}
        for condition in {r["condition"] for r in rows if r["scenario"] == scenario}:
            group = [r for r in rows if r["scenario"] == scenario and r["condition"] == condition]
            means[condition] = (interval([r["steps_per_second"] for r in group])[0], *interval([r[column] for r in group]))
        static = sorted(v for c, v in means.items() if is_static(c))
        axis.errorbar([v[0] for v in static], [v[1] for v in static], yerr=[v[2] for v in static], fmt="o", color="#257de0",
                      markersize=6, elinewidth=1, label="Static settings (sweep)")
        for name, color, marker in (("deadline", "#f47230", "D"), ("hybrid", "#00b894", "s")):
            if name in means:
                x, y, half = means[name]
                axis.errorbar([x], [y], yerr=[half], fmt=marker, color=color, markersize=9, elinewidth=1.5, label=f"Adaptive: {name}",
                              markeredgecolor="white", zorder=5)
        axis.set_title(TITLES.get(scenario, scenario), loc="left", fontsize=11, color=ink)
        axis.set_xlabel("Inference throughput, model steps per second")
        axis.set_ylabel("Mean FPS (higher is better)" if column == "mean_fps" else f"p99 frame response, {unit} (lower is better)")
        axis.grid(color=grid, linewidth=.8)
        axis.set_axisbelow(True)
        axis.spines[["top", "right"]].set_visible(False)
    handles, labels = axes.flat[0].get_legend_handles_labels()
    figure.legend(handles, labels, loc="upper center", ncols=3, frameon=False)
    figure.tight_layout(rect=(0, 0, 1, .96))
    figure.savefig(path, dpi=150)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("results", type=pathlib.Path, help="directory containing trials.csv")
    parser.add_argument("--figure", type=pathlib.Path, help="PNG to write (default: RESULTS/tradeoff.png)")
    parser.add_argument("--raw", type=pathlib.Path, help="directory with per-trial traces, for the pooled comparison")
    options = parser.parse_args()
    rows = load(options.results / "trials.csv")
    scenarios = [s for s in TITLES if any(r["scenario"] == s for r in rows)]
    write_tables(rows, scenarios, options.results, options.raw)
    draw(rows, scenarios, options.figure or options.results / "tradeoff.png")
    print((options.results / "tables.md").read_text(encoding="utf-8"))


if __name__ == "__main__":
    main()
