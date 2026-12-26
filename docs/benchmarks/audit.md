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

With `runtime_qpc_v1`, replay also checks the runtime bounds and counts token
markers on submissions ending at the output head. Legacy archives do not
contain token markers. The audit does not verify model identity, driver state,
thermal history, CPU usage or power readings. It contains no display or
scan-out timestamps. The audit checks arithmetic and trace consistency only.
