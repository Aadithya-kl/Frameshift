# Project state

Updated 2026-12-26.

- **Works, tested on the development machine:** runtime, eight policies, telemetry,
  inference backend, command line, dashboard, demo, Python API, benchmark, ZIP package.
- **Measured:** 720 trials at `1201710`; [results](docs/benchmarks/results.md) and
  [report](docs/research/report.md) are written.
- **Main finding:** with a frame limit, `deadline` beats a tuned static throttle at equal
  throughput. Without one, no policy does.
- **Fixed since:** `hybrid` slowed down in long runs. Its published numbers describe the old
  version.
- **Paused:** the [second experiment](docs/benchmarks/methodology.md#second-experiment), at
  30 of 300 trials. Next: finish it, analyse it, update the results.
- **Open:** other hardware, real games, a better `hybrid`. See the [roadmap](ROADMAP.md).

Tasks are in [TASKS.md](TASKS.md), decisions in [DECISIONS.md](DECISIONS.md).
