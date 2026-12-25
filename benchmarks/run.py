"""Run foreground scene and inference side by side, in randomised blocks.

Each trial starts fresh processes. The scene records its own frames and knows
nothing about FrameShift; FrameShift records its units. Both use the
QueryPerformanceCounter clock, so the analysis window is the time in which both ran.

One block contains every scenario/condition pair once, in random order, so slow
drift (temperature, other software) spreads over all conditions.
"""
import argparse
import csv
import hashlib
import json
import math
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile

import numpy as np
from audit import order
from trial_store import TrialStore, writer_lock

SCENARIOS = {  # scene arguments; steps set the peak GPU cost of a frame
    "medium60": ["--steps", "600", "--target-fps", "60"],
    "tight60": ["--steps", "2300", "--target-fps", "60"],
    "dynamic60": ["--steps", "2300", "--target-fps", "60", "--scenario", "dynamic"],
    "fast120": ["--steps", "900", "--target-fps", "120"],
    "uncapped": ["--steps", "1500", "--target-fps", "0"],
    "queued": ["--steps", "1500", "--target-fps", "0", "--in-flight", "2"],
}
# The frame rate each policy is asked to protect. Without a limiter the scene alone
# reaches about 100 FPS, and a user would accept a small loss.
TARGETS = {"medium60": 60, "tight60": 60, "dynamic60": 60, "fast120": 120, "uncapped": 90, "queued": 90}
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


SENSORS = {"temperature_c": "temperature.gpu", "core_mhz": "clocks.gr", "memory_mhz": "clocks.mem", "power_w": "power.draw"}


class Sensors:
    """One nvidia-smi process that reports every 500 ms for the whole trial, in every condition."""

    def __init__(self, path):
        self.path = path
        with open(path, "w", encoding="ascii") as file:
            self.process = subprocess.Popen(["nvidia-smi", f"--query-gpu={','.join(SENSORS.values())}",
                                             "--format=csv,noheader,nounits", "--loop-ms=500"],
                                            stdout=file, stderr=subprocess.DEVNULL)
        self.started = now_ms()

    def means(self, begin, end):
        """Means over the measurement window. The sample times are approximate."""
        rows = [[number(cell) for cell in line.split(",")] for line in self.path.read_text(encoding="ascii").splitlines()]
        first, last = (int((t - self.started) / 500) for t in (begin, end))
        rows = [r for r in rows[max(0, first):last + 1] if len(r) == len(SENSORS)]
        columns = zip(SENSORS, zip(*rows)) if rows else []
        return {name: float(np.mean(v)) if None not in v else None for name, v in columns}


def number(text):
    try:
        return float(text)
    except ValueError:
        return None  # unsupported sensor


def now_ms():
    """The clock both traced programs use: QueryPerformanceCounter."""
    return time.perf_counter_ns() / 1e6


def stop(process):
    if process.poll() is None:
        process.kill()
        process.wait(timeout=10)


def on_mains_power():
    import ctypes

    status = (ctypes.c_ubyte * 12)()
    return bool(ctypes.windll.kernel32.GetSystemPowerStatus(status)) and status[0] == 1


def model_steps(units, units_per_step, begin, end):
    """Model evaluations finished in the window, counted in layer groups.

    The last kind of unit is the output head. It is left out because it does not
    run while a prompt is being read, whereas every step runs all layers.
    """
    layers = units_per_step - 1
    inside = units[(units[:, 1] >= begin) & (units[:, 1] < end)]
    first = inside[:, 2]
    return float(np.sum(np.minimum(first + inside[:, 3], layers) - np.minimum(first, layers))) / layers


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


def read_frames(path):
    with open(path, encoding="ascii") as file:
        header = dict(part.split("=") for part in file.readline()[1:].split())
    return np.loadtxt(path, delimiter=",", skiprows=2)[:, :2] / (int(header["qpc_frequency"]) / 1e3)


def read_units(path, expected_units):
    """Check for dropped batches before using the trace to compute throughput."""
    units = np.loadtxt(path, delimiter=",", skiprows=1, ndmin=2)
    if units.shape[1] != 4 or units[:, 3].sum() != expected_units:
        raise RuntimeError("incomplete unit trace, cannot measure throughput")
    units[:, :2] /= 1e6
    return units


def trial(options, raw, scenario, condition, seconds):
    paths = {name: raw / name for name in ("frames.csv", "units.csv", "sensors.csv", "inference.log")}
    if not on_mains_power():
        raise SystemExit("the computer is on battery, which changes GPU clocks: stopping")
    scene_args = SCENARIOS[scenario]
    arguments = CONDITIONS[condition]
    total = LOADING + WARMUP + seconds + 1
    result = {}
    sensors = Sensors(paths["sensors.csv"])
    processes = [sensors.process]
    try:
        scene = subprocess.Popen([options.bin / "fs_scene.exe", "--seconds", str(total), "--csv", paths["frames.csv"], *scene_args],
                                 stdout=subprocess.DEVNULL)
        processes.append(scene)
        if arguments is not None:
            command = [options.bin / "frameshift.exe", "run", "--model", options.model, "--pid", str(scene.pid),
                       "--target-fps", str(TARGETS[scenario]), "--loop", "true", "--seconds", str(WARMUP + seconds),
                       "--json", "true", "--trace", paths["units.csv"], *arguments]
            with open(paths["inference.log"], "w", encoding="utf-8") as log:
                inference = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=log, text=True)
            processes.append(inference)
            output, _ = inference.communicate(timeout=total + 30)
            finished = now_ms()
            if inference.returncode:
                detail = paths["inference.log"].read_text(encoding="utf-8", errors="replace").strip()[-300:]
                raise RuntimeError(f"frameshift exited with {inference.returncode}: {detail}")
            result = json.loads(output)
        if scene.wait(timeout=total + 30):
            raise RuntimeError("the scene failed")
    finally:
        for process in reversed(processes):
            stop(process)

    frames = read_frames(paths["frames.csv"])
    units = np.empty((0, 4))
    if arguments is None:
        begin = frames[0, 0] + (LOADING + WARMUP) * 1e3
    else:
        if result["units"]:
            units = read_units(paths["units.csv"], result["units"])
            begin = units[0, 0] + WARMUP * 1e3
        else:  # the policy never found room: a result, not a failure
            begin = finished - (seconds + .5) * 1e3
    end = begin + seconds * 1e3
    if end > frames[-1, 1]:
        raise RuntimeError("the scene ended before the measurement window did")

    row = {"scenario": scenario, "condition": condition}
    frame_limit = float(scene_args[scene_args.index("--target-fps") + 1])
    row |= frame_metrics(frames, begin, end, frame_limit)
    row["steps_per_second"] = model_steps(units, result["units_per_step"], begin, end) / seconds if result else 0.0
    for key in ("tokens_per_second", "first_token_ms", "token_gap_p50_ms", "token_gap_p99_ms", "gpu_share",
                "cpu_share_of_one_core", "observed_interval_p99_ms", "observed_span_p99_ms"):
        row[key] = result.get(key)
    measured = sensors.means(begin, end)
    row |= {name: measured.get(name) for name in SENSORS}
    return row, frames, units, [begin, end]


def digest(path):
    with open(path, "rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def git(*arguments):
    return subprocess.run(["git", *arguments], capture_output=True, text=True, check=True, timeout=30,
                          cwd=pathlib.Path(__file__).parent).stdout.strip()


def describe(options):
    """Everything that must stay the same for trials to belong to one experiment."""
    gpu = subprocess.run(["nvidia-smi", "--query-gpu=name,driver_version,power.max_limit", "--format=csv,noheader"],
                         capture_output=True, text=True, check=True, timeout=30).stdout.strip()
    return {"gpu": gpu, "windows": sys.getwindowsversion().build, "revision": git("rev-parse", "HEAD"),
            "uncommitted_changes": bool(git("status", "--porcelain")),
            "sha256": {name: digest(path) for name, path in (("fs_scene.exe", options.bin / "fs_scene.exe"),
                                                             ("frameshift.exe", options.bin / "frameshift.exe"),
                                                             ("model", options.model))},
            "model": pathlib.Path(options.model).name, "seconds": options.seconds, "warmup": WARMUP,
            "soak": options.soak, "blocks": options.blocks, "seed": options.seed, "targets": {s: TARGETS[s] for s in options.scenarios},
            "scenarios": {s: SCENARIOS[s] for s in options.scenarios},
            "conditions": {c: CONDITIONS[c] for c in options.conditions}}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bin", type=pathlib.Path, required=True, help="directory with fs_scene.exe and frameshift.exe")
    parser.add_argument("--model", required=True)
    parser.add_argument("--out", type=pathlib.Path, required=True, help="result directory")
    parser.add_argument("--raw", type=pathlib.Path, help="directory for per-trial traces (default: OUT/raw)")
    parser.add_argument("--blocks", type=int, default=6)
    parser.add_argument("--soak", type=float, default=180, help="seconds of discarded load before the first trial")
    parser.add_argument("--allow-dirty", action="store_true", help="for trying things out, not for results")
    parser.add_argument("--seconds", type=float, default=10, help="measured time; use multiples of 10 for dynamic60")
    parser.add_argument("--scenarios", nargs="*", default=list(SCENARIOS), choices=SCENARIOS)
    parser.add_argument("--conditions", nargs="*", default=list(CONDITIONS), choices=CONDITIONS)
    parser.add_argument("--seed", type=int, default=20261225)
    options = parser.parse_args()
    if options.blocks < 1 or not math.isfinite(options.seconds) or options.seconds <= 0 or not math.isfinite(options.soak) or options.soak < 0:
        parser.error("need positive blocks and measurement duration, and nonnegative soak time")
    for names in (options.scenarios, options.conditions):
        if not names or len(set(names)) != len(names):
            parser.error("scenario and condition lists must be nonempty and unique")
    raw = options.raw or options.out / "raw"
    source = pathlib.Path(__file__).resolve().parents[1]
    for folder in (options.out.resolve(), raw.resolve()):
        if folder.is_relative_to(source) and not options.allow_dirty:
            relative = (folder / ".frameshift-writer").relative_to(source)
            if subprocess.run(["git", "check-ignore", "-q", "--", str(relative)], cwd=source, timeout=10, check=False).returncode:
                parser.error("choose an ignored or external results directory, for example .frameshift/results")
    options.out.mkdir(parents=True, exist_ok=True)
    raw.mkdir(parents=True, exist_ok=True)

    try:
        with writer_lock(options.out):
            return execute(options, raw, parser)
    except (OSError, ValueError, KeyError, TypeError, csv.Error, zipfile.BadZipFile) as error:
        parser.error(f"benchmark checkpoint or setup failed: {error}")


def execute(options, raw, parser):
    meta = describe(options)
    if meta["uncommitted_changes"] and not options.allow_dirty:
        parser.error("the source tree has uncommitted changes, so results could not be traced to a revision")
    plan = dict(order(meta))
    store = TrialStore(options.out, raw, meta, plan)
    if len(store.rows) == len(plan):
        print("all planned trials already recorded")
        return 0

    if options.soak and not on_mains_power():
        raise SystemExit("benchmark warmup needs mains power")
    if options.soak:  # bring the laptop to its working temperature; nothing is recorded
        print(f"warming up for {options.soak:g} s", flush=True)
        subprocess.run([options.bin / "fs_scene.exe", "--seconds", str(options.soak), *SCENARIOS["uncapped"]],
                       stdout=subprocess.DEVNULL, check=True, timeout=options.soak + 60)

    failures = 0
    for key in plan:
        if key in store.rows:
            continue
        block, scenario, condition = key
        try:
            with tempfile.TemporaryDirectory(dir=raw, prefix=".capture-") as scratch:
                capture = pathlib.Path(scratch)
                try:
                    row, frames, units, window = trial(options, capture, scenario, condition, options.seconds)
                    sensors = (capture / "sensors.csv").read_bytes()
                except Exception:
                    # Keep partial captures for diagnosis, outside the set of accepted traces.
                    failure = pathlib.Path(tempfile.mkdtemp(dir=raw, prefix=f"failed-{block}-{scenario}-{condition}-"))
                    for artifact in capture.iterdir():
                        shutil.copyfile(artifact, failure / artifact.name)
                    raise
        except (RuntimeError, subprocess.TimeoutExpired, ValueError, KeyError, OSError) as error:
            failures += 1
            print(f"FAILED block {block} {scenario} {condition}: {error}", file=sys.stderr, flush=True)
            continue
        store.commit(key, row, frames, units, window, sensors)
        print(f"{block} {scenario:10} {condition:27} p99 {row['response_p99_ms']:6.2f} ms  fps {row['mean_fps']:5.1f}  "
              f"missed {row['missed_pct'] if row['missed_pct'] is None else round(row['missed_pct'], 2)}  "
              f"steps/s {row['steps_per_second']:6.1f}  {row['core_mhz'] or 0:.0f} MHz  {row['temperature_c'] or 0:.0f} C", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
