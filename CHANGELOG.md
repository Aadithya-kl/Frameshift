# Changelog

## 0.1.0 (unreleased)

First version.

- Runtime that splits LLM inference into layer groups and paces them between the frames
  of another process.
- Policies: unrestricted, fixed, bucket, reactive, pid, predictive, deadline, hybrid.
- Frame telemetry from per-process GPU queue counters, without administrator rights.
- `hybrid` no longer learns a guard time, which made it slow down in long runs.
- Command line, dashboard, interactive demo and Python API.
- Deterministic simulator, and a randomised benchmark against a sweep of static settings.
- Results of two experiments with 1020 trials on one RTX 3050 laptop, with tables, trials and
  analysis code.
