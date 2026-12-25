"""Run foreground scene and inference side by side, in randomised blocks.

Each trial starts fresh processes. The scene records its own frames and knows
nothing about FrameShift; FrameShift records its units. Both use the
QueryPerformanceCounter clock, so the analysis window is the time in which both ran.

One block contains every scenario/condition pair once, in random order, so slow
drift (temperature, other software) spreads over all conditions.
"""
import argparse
import csv
import json
import pathlib
import random
import subprocess
import sys
import time

import numpy as np

SCENARIOS = {  # scene arguments; steps set the peak GPU cost of a frame
    "medium60": ["--steps", "600", "--target-fps", "60"],
    "tight60": ["--steps", "2300", "--target-fps", "60"],
    "dynamic60": ["--steps", "2300", "--target-fps", "60", "--scenario", "dynamic"],
    "fast120": ["--steps", "900", "--target-fps", "120"],
    "uncapped": ["--steps", "1500", "--target-fps", "0"],
}
CONDITIONS = {"graphics_only": None}
CONDITIONS["unrestricted"] = ["--policy", "unrestricted"]
CONDITIONS["unrestricted_whole_token"] = ["--policy", "unrestricted", "--layers-per-unit", "22"]
CONDITIONS["unrestricted_idle_priority"] = ["--policy", "unrestricted", "--gpu-priority", "idle"]
for duty in (0.05, 0.1, 0.2, 0.35, 0.5, 0.75):
    CONDITIONS[f"bucket_{duty}"] = ["--policy", "bucket", "--duty", str(duty)]
for interval in (1, 2, 4, 8):
    CONDITIONS[f"fixed_{interval}ms"] = ["--policy", "fixed", "--interval-ms", str(interval)]
for name in ("reactive", "pid", "predictive", "deadline", "hybrid"):
    CONDITIONS[name] = ["--policy", name]
CONDITIONS["hybrid_whole_token"] = ["--policy", "hybrid", "--layers-per-unit", "22"]

WARMUP = 1.5   # seconds of joint running that are discarded
LOADING = 7.0  # allowance for process start and model load


def sensors():
    fields = "temperature.gpu,clocks.gr,clocks.mem,power.draw"
    out = subprocess.run(["nvidia-smi", f"--query-gpu={fields}", "--format=csv,noheader,nounits"],
                         capture_output=True, text=True, check=False).stdout
    values = []
    for text in out.strip().split(","):
        try:
            values.append(float(text))
        except ValueError:
            values.append(None)  # unsupported sensors stay missing
    return dict(zip(("temperature_c", "core_mhz", "memory_mhz", "power_w"), values))


def frame_metrics(frames, begin, end, target_fps):
    """frames: start and completion in ms. Keeps frames completed inside the window."""
    inside = frames[(frames[:, 0] >= begin) & (frames[:, 1] <= end)]
    if len(inside) < 50:
        raise RuntimeError("too few frames in the measurement window")
    response = inside[:, 1] - inside[:, 0]
    interval = np.diff(inside[:, 1])
    slowest = np.sort(interval)[-max(1, len(interval) // 100):]
    row = {
        "frames": len(inside),
        "mean_fps": 1e3 / interval.mean(),
        "low_1pct_fps": 1e3 / slowest.mean(),  # mean of the slowest 1% of intervals
        "longest_interval_ms": interval.max(),
    }
    for name, values in (("response", response), ("interval", interval)):
        for q in (50, 95, 99):
            row[f"{name}_p{q}_ms"] = np.percentile(values, q)
    # A frame misses when it is not finished one period after it was started.
    row["missed_pct"] = 100 * np.mean(response > 1e3 / target_fps) if target_fps else None
    return row


def trial(options, raw, scenario, condition, seconds):
    frames_csv, units_csv = raw / "frames.csv", raw / "units.csv"
    scene_args = SCENARIOS[scenario]
    target_fps = float(scene_args[scene_args.index("--target-fps") + 1])
    total = LOADING + WARMUP + seconds + 1
    before = sensors()
    scene = subprocess.Popen([options.bin / "fs_scene.exe", "--seconds", str(total), "--csv", frames_csv, *scene_args],
                             stdout=subprocess.DEVNULL)
    result = {}
    during = {}
    try:
        arguments = CONDITIONS[condition]
        if arguments is None:
            time.sleep(LOADING + WARMUP + seconds / 2)
            during = sensors()
        else:
            command = [options.bin / "frameshift.exe", "run", "--model", options.model, "--process", "fs_scene.exe",
                       "--target-fps", str(target_fps or 60), "--loop", "true", "--seconds", str(WARMUP + seconds),
                       "--json", "true", "--trace", units_csv, *arguments]
            with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True) as inference:
                time.sleep(WARMUP + 1 + seconds / 2)
                during = sensors()
                output, _ = inference.communicate(timeout=seconds + 60)
            if inference.returncode:
                raise RuntimeError(f"frameshift exited with {inference.returncode}")
            result = json.loads(output)
        if scene.wait(timeout=total + 30):
            raise RuntimeError("the scene failed")
    finally:
        if scene.poll() is None:
            scene.kill()

    with open(frames_csv, encoding="ascii") as file:
        header = dict(part.split("=") for part in file.readline()[1:].split())
    ticks_per_ms = int(header["qpc_frequency"]) / 1e3
    frames = np.loadtxt(frames_csv, delimiter=",", skiprows=2)[:, :2] / ticks_per_ms
    if CONDITIONS[condition] is None:
        begin = frames[0, 0] + (LOADING + WARMUP) * 1e3
    else:
        units = np.loadtxt(units_csv, delimiter=",", skiprows=1, ndmin=2)
        begin = units[0, 0] / 1e6 + WARMUP * 1e3
        if units[-1, 1] / 1e6 > frames[-1, 1]:
            raise RuntimeError("the scene ended before inference did")
    row = {"scenario": scenario, "condition": condition}
    row |= frame_metrics(frames, begin, begin + seconds * 1e3, target_fps)
    for key in ("tokens_per_second", "first_token_ms", "token_gap_p50_ms", "token_gap_p99_ms", "gpu_share",
                "cpu_share_of_one_core", "observed_interval_p99_ms", "observed_span_p99_ms"):
        row[key] = result.get(key)
    row["temperature_before_c"] = before.get("temperature_c")
    row |= {f"{k}_during": v for k, v in during.items()}
    return row


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bin", type=pathlib.Path, required=True, help="directory with fs_scene.exe and frameshift.exe")
    parser.add_argument("--model", required=True)
    parser.add_argument("--out", type=pathlib.Path, required=True, help="result directory")
    parser.add_argument("--raw", type=pathlib.Path, help="scratch directory for traces (default: OUT/raw)")
    parser.add_argument("--blocks", type=int, default=5)
    parser.add_argument("--seconds", type=float, default=20, help="measured time; use multiples of 10 for dynamic60")
    parser.add_argument("--scenarios", nargs="*", default=list(SCENARIOS), choices=SCENARIOS)
    parser.add_argument("--conditions", nargs="*", default=list(CONDITIONS), choices=CONDITIONS)
    parser.add_argument("--seed", type=int, default=20261225)
    options = parser.parse_args()
    options.out.mkdir(parents=True, exist_ok=True)
    raw = options.raw or options.out / "raw"
    raw.mkdir(parents=True, exist_ok=True)

    path = options.out / "trials.csv"
    done = set()
    if path.exists():  # resume an interrupted run
        with open(path, newline="", encoding="utf-8") as file:
            done = {(r["block"], r["scenario"], r["condition"]) for r in csv.DictReader(file)}
    smi = subprocess.run(["nvidia-smi", "--query-gpu=name,driver_version,power.max_limit", "--format=csv,noheader"],
                         capture_output=True, text=True, check=False).stdout.strip()
    revision = subprocess.run(["git", "rev-parse", "HEAD"], capture_output=True, text=True, check=False,
                              cwd=pathlib.Path(__file__).parent).stdout.strip()
    meta = {"gpu": smi, "revision": revision, "model": pathlib.Path(options.model).name, "seconds": options.seconds,
            "blocks": options.blocks, "seed": options.seed, "windows": sys.getwindowsversion().build,
            "scenarios": {s: SCENARIOS[s] for s in options.scenarios},
            "conditions": {c: CONDITIONS[c] for c in options.conditions}}
    (options.out / "metadata.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")

    shuffler = random.Random(options.seed)
    pairs = [(s, c) for s in options.scenarios for c in options.conditions]
    failures = 0
    for block in range(options.blocks):
        order = pairs[:]
        shuffler.shuffle(order)
        for position, (scenario, condition) in enumerate(order):
            if (str(block), scenario, condition) in done:
                continue
            try:
                row = {"block": block, "position": position} | trial(options, raw, scenario, condition, options.seconds)
            except (RuntimeError, subprocess.TimeoutExpired, ValueError, OSError) as error:
                failures += 1
                print(f"FAILED block {block} {scenario} {condition}: {error}", file=sys.stderr, flush=True)
                continue
            new = not path.exists()
            with open(path, "a", newline="", encoding="utf-8") as file:
                writer = csv.DictWriter(file, fieldnames=list(row))
                if new:
                    writer.writeheader()
                writer.writerow({k: f"{v:.4f}" if isinstance(v, float) else v for k, v in row.items()})
            print(f"{block} {scenario:10} {condition:27} p99 {row['response_p99_ms']:6.2f} ms  fps {row['mean_fps']:5.1f}  "
                  f"missed {row['missed_pct'] if row['missed_pct'] is None else round(row['missed_pct'], 2)}  "
                  f"tok/s {row['tokens_per_second'] or 0:6.1f}  {row['temperature_c_during']} C", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
