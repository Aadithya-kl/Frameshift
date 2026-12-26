# Throughput under shared foreground limits

This exploratory check was designed after the main run started and individual
trials had been seen. It complements the [planned analysis](methodology.md).
Use Python and NumPy with the original experiment folder.

```powershell
python benchmarks/objectives.py benchmarks/results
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
with rounding. For legacy archives generation covers the full runtime, including prompt
processing. In runs tagged `runtime_qpc_v1`, only generated tokens completing
in the same post-warmup window as the frame measurements count. The score
cannot establish sustained service outside the observed interval. Render
completion also omits compositor and display timing. Audit saved traces with
[the replay tool](audit.md) before interpreting a completed experiment.

## Six-block run at `1201710`

On `fast120`, deadline and hybrid met all three thresholds in every block.
Unrestricted generation averaged 41.47 tokens/s there but failed at least one
foreground limit in every block. On `dynamic60`, unrestricted generation
met all three thresholds in every block and outpaced both adaptive settings.

Each cell gives mean generated tokens/s and the number of joint passes out of
six. The static choice was identical across all six folds within each scene.

| Scene | Static choice | Tuned static | Deadline | Hybrid |
|---|---|---:|---:|---:|
| fast120 | bucket_0.05 | 5.85 (0/6) | 28.59 (6/6) | 25.26 (6/6) |
| dynamic60 | unrestricted | 82.93 (6/6) | 77.90 (6/6) | 53.32 (6/6) |
| tight60 | bucket_0.35 | 13.16 (0/6) | 6.94 (0/6) | 4.59 (0/6) |
| uncapped | bucket_0.05 | 1.16 (0/6) | 0.00 (0/6) | 0.85 (0/6) |
| queued | bucket_0.1 | 2.64 (0/6) | 0.00 (0/6) | 0.00 (0/6) |

All three columns passed both foreground limits in all blocks except
deadline on `uncapped` (4/6). On `queued`, both adaptive settings preserved
the foreground while generating zero tokens per second. That outcome fails
the background service goal. The light-load clock difference excludes
`medium60` from this comparison.

The source is the original `trials.csv` with SHA-256
`bd0cc5afff5546424199bc988806d34352919305028306391308fd853ac132c2`.
The [repository CSV](../../benchmarks/results/trials.csv) has the same rows
with LF line endings and SHA-256
`a555106593ce1d3ea92b629c4df3c51584fcf763ea9505d16ac8c6897476faa8`.
Replay with 22 layers and a default width of two reproduced frame metrics
and step rates for all 708 recorded trials. The audit reports an incomplete
matrix. All six idle-priority unrestricted trials in each of `uncapped` and
`queued` lacked scene coverage through the measurement window. None of those
12 trials enters the table or the static candidate set. The original traces
lack token markers, so generated rates here come from the recorded summaries.
Their longer measurement window prevents a claim of simultaneous sustained
service. These results apply to the original binaries and hardware only.
