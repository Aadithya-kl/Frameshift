# Project state

Updated 2026-12-27.

- **Works, tested on the development machine:** runtime, eight policies, telemetry,
  inference backend, command line, dashboard, demo, Python API, benchmark, ZIP package.
- **Measured:** 720 trials at `1201710` and 300 longer ones at `a47a204`; [results](docs/benchmarks/results.md) and
  [report](docs/research/report.md) are written.
- **Main finding:** with a frame limit, `deadline` beats a tuned static throttle at equal
  throughput, in both experiments. Without one, no policy does.
- **`hybrid`:** slowed down in long runs until `a47a204`. The corrected version beats the
  throttle too, but misses more frames than `deadline`.
- **Open:** other hardware, real games, a smarter minimum share. See the [roadmap](ROADMAP.md).

Tasks are in [TASKS.md](TASKS.md), decisions in [DECISIONS.md](DECISIONS.md).
