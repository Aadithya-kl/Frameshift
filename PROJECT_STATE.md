# Project state

Updated 2026-12-26.

- **Works:** runtime, eight policies, telemetry, inference backend, command line,
  dashboard, demo, benchmark.
- **Now:** the main experiment (six blocks, 120 trials each) is running from a frozen
  checkout of `1201710`.
- **Last verified revision:** `1201710`: 29 core, 10 platform and 5 inference tests pass on
  the development machine.
- **Not verified yet:** JSON-lines `serve`, Python API against the real program,
  `fs_forecast`, `scripts/demo.ps1`, browser check.
- **Next:** build and test the above once the GPU is free, analyse, write the results.

Tasks are in [TASKS.md](TASKS.md), decisions in [DECISIONS.md](DECISIONS.md).
