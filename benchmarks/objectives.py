"""Exploratory comparison under shared foreground limits using measured settings only."""
import argparse
import csv
import json
import pathlib
import statistics
from collections import Counter
from decimal import Decimal, InvalidOperation

from analyze import is_static


def load(directory):
    meta = json.loads((directory / "metadata.json").read_text(encoding="utf-8"))
    if not meta["scenarios"] or meta["blocks"] < 2 or "graphics_only" not in meta["conditions"]:
        raise ValueError("need scenarios, at least two blocks and a graphics-only reference")
    if meta.get("window_source") not in (None, "runtime_qpc_v1"):
        raise ValueError("unknown timing convention")
    rate_field = "window_tokens_per_second" if meta.get("window_source") == "runtime_qpc_v1" else "tokens_per_second"
    trials = {}
    with (directory / "trials.csv").open(newline="", encoding="utf-8") as stream:
        for line, row in enumerate(csv.DictReader(stream), 2):
            scenario, condition, block = row["scenario"], row["condition"], int(row["block"])
            key = scenario, block, condition
            if key in trials:
                raise ValueError(f"duplicate trial on line {line}")
            if scenario not in meta["scenarios"] or condition not in meta["conditions"] or not 0 <= block < meta["blocks"]:
                raise ValueError(f"unexpected trial on line {line}")
            baseline = condition == "graphics_only"
            try:
                fps = Decimal(row["mean_fps"])
                p99 = Decimal(row["response_p99_ms"])
                tokens = Decimal(0) if baseline else Decimal(row[rate_field])
            except (TypeError, InvalidOperation) as error:
                raise ValueError(f"missing or malformed metric on line {line}") from error
            if not all(v.is_finite() for v in (fps, p99, tokens)) or fps <= 0 or p99 <= 0 or tokens < 0:
                raise ValueError(f"invalid metric on line {line}")
            trials[key] = fps, p99, tokens
    return meta, trials


def outcome(trial, reference):
    """Strict degradation limits, inclusive token target. Preserve CSV decimal precision."""
    fps, p99, tokens = trial
    foreground = 100 * fps > 95 * reference[0] and 100 * p99 < 110 * reference[1]
    return foreground, tokens


def choose_static(training, settings):
    """Select the fastest mean token rate among settings meeting both limits on every training block."""
    feasible = [name for name in settings if all(block[name][0] for block in training)]
    if not feasible:
        raise ValueError("no feasible reference")
    return min(feasible, key=lambda name: (-sum(block[name][1] for block in training), name))


def summarize(values):
    if not values:
        return "— | — | — | —"
    hits = sum(ok for ok, _ in values)
    both = sum(ok and rate >= 15 for ok, rate in values)
    mean_rate = statistics.mean(rate for _, rate in values)
    # Explicit utility of zero for a foreground violation. Keep raw throughput alongside.
    useful = statistics.mean(rate if ok else Decimal(0) for ok, rate in values)
    return f"{hits}/{len(values)} | {both}/{len(values)} | {mean_rate:.2f} | {useful:.2f}"


def report(meta, trials):
    settings = sorted(name for name in meta["conditions"] if is_static(name))
    planned = meta["blocks"]
    if not any(name != "graphics_only" for name in settings):
        raise ValueError("no static inference condition")
    timing = ("Generated tokens and frame measurements share a window after warmup." if meta.get("window_source") == "runtime_qpc_v1"
              else "Generated rates cover the full run including prompt overhead and warmup. Frame metrics exclude warmup.")
    lines = ["# Throughput under common foreground limits", "",
             ("Exploratory analysis using measured settings. The limits are less than 5% mean FPS loss and less than 10% "
             "p99 render response increase against graphics alone in the same block. Joint success also requires at least "
             "15 generated tokens/s. The last column scores a foreground violation "
             "as zero and averages across all evaluated blocks."), "",
             timing, "",
             ("This is separate from the planned equal-throughput analysis. Joint passes do not establish sustained "
              "simultaneous performance. Thresholds use rounded CSV values. Rows with missing pairs cannot be ranked."), "",
             ("The tuned static setting maximizes training throughput subject to both limits in every other block. "
             "Graphics alone is eligible at zero throughput. A missing static measurement prevents tuning for that scenario."), ""]
    for scenario in meta["scenarios"]:
        lines += [f"## {scenario}", ""]
        if scenario == "medium60":
            lines += ["Excluded from slowdown comparisons because the graphics-only GPU clocks differ under light load.", ""]
            continue
        blocks = []
        for block in range(planned):
            reference = trials.get((scenario, block, "graphics_only"))
            entries = {}
            if reference:
                for name in meta["conditions"]:
                    trial = trials.get((scenario, block, name))
                    if trial:
                        entries[name] = outcome(trial, reference)
            blocks.append(entries)
        missing = [(i, name) for i, b in enumerate(blocks) for name in settings if name not in b]
        absent = Counter(name for b in blocks for name in meta["conditions"] if name not in b)
        if absent:
            lines += [f"**Incomplete coverage.** Missing pairs out of {planned} blocks include " +
                      ", ".join(f"{name} ({count})" for name, count in sorted(absent.items())) + ".", ""]
        lines += ["| Setting | Foreground passes | Joint passes | Mean tokens/s | Mean scored tokens/s |",
                  "|---|---:|---:|---:|---:|"]
        choices = []
        if not missing:
            for i in range(planned):
                choices.append(choose_static(blocks[:i] + blocks[i+1:], settings))
            held = [b[name] for b, name in zip(blocks, choices)]
            lines.append(f"| Tuned static (held out) | {summarize(held)} |")
        for name in sorted(meta["conditions"]):
            values = [b[name] for b in blocks if name in b]
            label = name + (" (incomplete)" if name in absent else "")
            lines.append(f"| {label} | {summarize(values)} |")
        lines.append("")
        if missing:
            lines.append(f"Tuning unavailable. {len(missing)} static/reference pairs are missing.")
        else:
            lines.append("Held-out choices in block order are " + ", ".join(choices) + ".")
        lines.append("")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("results", type=pathlib.Path)
    args = parser.parse_args()
    try:
        print(report(*load(args.results)))
    except (KeyError, TypeError, ValueError, OSError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
