# Throughput under shared foreground limits

This exploratory check was designed after the main run started and individual
trials had been seen. It complements the [planned analysis](methodology.md).
Use Python and NumPy with the original experiment folder.

```powershell
python benchmarks/objectives.py RESULTS
```

The script prints a Markdown table for each eligible scene. The main question
here is how much generation each setting delivers under a common pair of
foreground constraints. No interpolation between settings is used.

For each trial, compare with graphics alone in the same block and scenario.

- Mean FPS loss equals one minus the ratio of trial FPS to reference FPS.
  It must be strictly below 5%.
- The p99 render response increase equals the trial p99 divided by reference p99
  minus one. It must be strictly below 10%.
- Joint success additionally requires at least 15 generated tokens per second.

For each held-out block, choose a fixed interval, bucket, unrestricted setting
or graphics alone using only the other blocks. Eligible settings satisfy both
foreground limits on every training block. Pick the largest mean generated rate,
breaking exact ties alphabetically. The zero-throughput reference lets the rule
choose to pause if no inference setting qualifies. Evaluate the chosen setting
on the held-out block even if it violates a limit. The report lists these choices
in block order. Missing training data suppresses the tuned comparison for the
whole scenario. Missing trial pairs are counted and never imputed.

The scored rate assigns zero value to generation during a failed foreground
trial. This is an explicit utility assumption. The raw mean remains visible.
The output is descriptive. Training folds overlap, so the held-out observations
are dependent. The clock difference documented for `medium60` rules out a
like-for-like slowdown comparison there.

The thresholds use rounded CSV values. Results close to a cutoff can change
with rounding. Generation covers the full runtime, including prompt processing.
Frame summaries cover the warmed measurement window. The two windows differ,
so passing both checks does not prove simultaneous sustained service. Render
completion also omits compositor and display timing. Audit saved traces with
[the replay tool](audit.md) before interpreting a completed experiment.
