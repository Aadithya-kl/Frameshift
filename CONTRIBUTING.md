# Contributing

Bug reports, measurements from other hardware and code are welcome.

## Code

1. Build and test as described in [building](docs/development/building.md) and
   [testing](docs/development/testing.md).
2. Keep `src/core` free of platform and GPU headers, so that it can be tested anywhere.
3. A new policy goes in `src/core/policy.cpp` with a simulator test. It must not read a
   clock: everything it may know arrives in `Observation`.
4. Compile without warnings. For Python run
   `ruff check --line-length 140 benchmarks tests/python python`.
5. Fixing a bug? Add the test that would have caught it.

## Measurements

- Label simulated and measured numbers as such.
- Follow the [methodology](docs/benchmarks/methodology.md). Decide what you will compare
  before you run it, and report results that go against you.
- Include `metadata.json` and `trials.csv`.

Results from other GPUs are the most useful contribution at the moment. Everything
published here comes from one laptop.

## Do not commit

Model files, raw traces, build output, credentials or personal paths.
