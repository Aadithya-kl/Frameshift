"""Compatibility check with a foreground FrameShift's author did not write: Microsoft Edge.

Edge shows a WebGL page and reports its own animation-frame times. This shows whether
telemetry and pacing work with an unmodified multi-process application. It is a small
check, not part of the main experiment.
"""
import argparse
import csv
import http.server
import json
import pathlib
import queue
import random
import subprocess
import sys
import tempfile
import threading
import time

import numpy as np

CONDITIONS = {"graphics_only": None, "unrestricted": ["--policy", "unrestricted"], "bucket_0.35": ["--policy", "bucket", "--duty", "0.35"],
              "deadline": ["--policy", "deadline"], "hybrid": ["--policy", "hybrid"]}
LOADING = 14.0
PAGE = pathlib.Path(__file__).with_name("browser.html")


def serve(results):
    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.end_headers()
            self.wfile.write(PAGE.read_bytes())

        def do_POST(self):
            results.put(json.loads(self.rfile.read(int(self.headers["Content-Length"]))))
            self.send_response(204)
            self.end_headers()

        def log_message(self, *_):
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def gpu_process(profile):
    """The process that does Edge's GPU work, found by its private profile so that other Edge windows are left out."""
    query = ("Get-CimInstance Win32_Process -Filter \"Name='msedge.exe'\" | Where-Object { $_.CommandLine -like '*--type=gpu-process*' "
             f"-and $_.CommandLine -like '*{pathlib.Path(profile).name}*' }} | ForEach-Object ProcessId")
    found = subprocess.run(["powershell", "-NoProfile", "-Command", query], capture_output=True, text=True, check=True, timeout=30).stdout.split()
    if len(found) != 1:
        raise RuntimeError(f"expected one Edge GPU process, found {len(found)}")
    return found[0]


def trial(options, server, results, condition):
    total = LOADING + options.seconds
    url = f"http://127.0.0.1:{server.server_port}/?seconds={total}&steps={options.steps}"
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as profile:
        edge = subprocess.Popen([options.edge, f"--user-data-dir={profile}", "--no-first-run", "--disable-extensions",
                                 "--force_high_performance_gpu", "--window-size=1300,820", f"--app={url}"],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        inference = None
        report = {}
        try:
            time.sleep(3)
            target = gpu_process(profile)  # also without inference, so that every condition starts alike
            begin = time.time() * 1e3 + 5e3
            if CONDITIONS[condition] is not None:
                inference = subprocess.Popen([options.bin / "frameshift.exe", "run", "--model", options.model, "--pid", target,
                                              "--loop", "true", "--json", "true", "--seconds", str(options.seconds + 2),
                                              "--target-fps", str(options.target_fps), *CONDITIONS[condition]],
                                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
                for line in inference.stderr:
                    if line.strip() == "ready":
                        begin = time.time() * 1e3 + 1e3
                        break
                output, messages = inference.communicate(timeout=total + 30)
                if inference.returncode:
                    raise RuntimeError(f"frameshift failed: {messages.strip()[-300:]}")
                report = json.loads(output)
            result = results.get(timeout=total + 30)
        finally:
            for process in (inference, edge):
                if process and process.poll() is None:
                    process.kill()
                    process.wait()
            time.sleep(1)
    if "NVIDIA" not in result["renderer"]:
        raise RuntimeError(f"Edge rendered on {result['renderer']}")
    stamps = np.array(result["stamps"])
    end = begin + options.seconds * 1e3
    if stamps[-1] < end:
        raise RuntimeError("the page ended before the measurement window did")
    intervals = np.diff(stamps[(stamps >= begin) & (stamps < end)])
    return {"condition": condition, "frames": len(intervals), "mean_fps": 1e3 / intervals.mean(),
            "interval_p50_ms": np.percentile(intervals, 50), "interval_p95_ms": np.percentile(intervals, 95),
            "interval_p99_ms": np.percentile(intervals, 99), "tokens_per_second": report.get("tokens_per_second"),
            "observed_frames_per_second": report["observed_frames"] / report["seconds"] if report else None,
            "observed_span_p99_ms": report.get("observed_span_p99_ms"), "renderer": result["renderer"]}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bin", type=pathlib.Path, required=True)
    parser.add_argument("--model", required=True)
    parser.add_argument("--out", type=pathlib.Path, required=True, help="CSV to write")
    parser.add_argument("--edge", default=r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe")
    parser.add_argument("--steps", type=int, default=400, help="cost of a frame")
    parser.add_argument("--target-fps", type=float, default=60)
    parser.add_argument("--seconds", type=float, default=12)
    parser.add_argument("--blocks", type=int, default=5)
    parser.add_argument("--conditions", nargs="*", default=list(CONDITIONS), choices=CONDITIONS)
    options = parser.parse_args()
    results = queue.Queue()
    server = serve(results)
    shuffler = random.Random(1)
    for block in range(options.blocks):
        order = list(options.conditions)
        shuffler.shuffle(order)
        for condition in order:
            row = {"block": block} | trial(options, server, results, condition)
            new = not options.out.exists()
            with open(options.out, "a", newline="", encoding="utf-8") as file:
                writer = csv.DictWriter(file, fieldnames=list(row))
                if new:
                    writer.writeheader()
                writer.writerow(row)
            print({k: round(v, 2) if isinstance(v, float) else v for k, v in row.items() if k != "renderer"}, flush=True)
    server.shutdown()
    return 0


if __name__ == "__main__":
    sys.exit(main())
