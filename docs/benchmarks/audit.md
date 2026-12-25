# Replaying the benchmark record

Use the experiment directory containing `metadata.json` and `trials.csv`. The verifier
reads one saved NumPy archive per trial and never modifies the experiment.
For the TinyLlama run at revision `1201710`, the model has 22 layers and the runtime
defaults to two layers per unit. Condition-specific overrides come from metadata.

```powershell
python benchmarks/audit.py RESULTS --layers 22 --default-width 2
```

Use `--raw PATH` if the traces live outside `RESULTS/raw`. Python and NumPy suffice.
Exit 0 means every planned trial passed. Exit 1 means a record failed validation.
Exit 2 means planned rows are missing or the command could not load the experiment.
An in-progress run should have missing rows. Retry after the writer closes the CSV.

The verifier reconstructs the seeded trial positions, checks duplicate and missing
rows, validates frame and unit ordering and checks the measurement duration.
It recomputes all frame summary fields and model steps per second to CSV precision.
The latter counts layer groups in batches completing within the half-open window,
subtracting any output heads. Prompt steps can omit the head. A trace at the
runtime record cap is inconclusive. Older archives lack an independent total
unit count, so an omitted whole step can escape detection.

The end gap measures time from the final recorded inference completion to the end
of the measurement window, floored at zero. Large gaps merit inspection. They may
reflect starvation or the runtime finishing before the measurement window closes.
Zero-submission trials have no end gap. No rows are dropped based on this diagnostic.

The archive cannot establish model identity, driver state, thermal history,
token timings, process CPU usage or power readings. It contains no display or
scan-out timestamps. The audit checks arithmetic and trace consistency only.

## Restarting a checkpointed experiment

Use an empty, dedicated output folder outside the repository or under
`.frameshift/`. Use local storage supporting hard links and atomic replacement,
such as NTFS. Keep the hidden control files with the data. A second runner for
the same output folder cannot acquire its writer lock. Separate output folders
do not isolate GPU workloads. Run only one experiment per device.

Repeat the original command with the same program builds, model, revision,
settings, scenario order and condition order. The runner validates the stored
metadata, archive checksums, embedded rows and randomized positions before
warming up. A complete run returns without launching a scene. An unfinished run
warms up again and skips accepted trials. Legacy measurements such as those from
`1201710` remain readable by the audit tool. Resume those with their original
runner because they predate embedded checkpoints.

Each accepted archive includes a copy of its summary row, plus sensor output
as a byte array in `sensors_csv`. The runner publishes the archive before it
replaces the summary. If interrupted between these operations, it rebuilds the
missing row on restart. Mismatched or damaged rows stop the run for inspection.
The mechanism covers process interruption. It cannot guarantee survival of
storage failure. Failed trial captures remain under `failed-*` in the raw
directory and may include sensitive local paths in diagnostic logs. Keep them
private. A retried trial keeps its planned position even though it ran later.
