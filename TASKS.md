# Tasks

| ID | Task | Status | Depends on | Accepted when | Evidence | Remaining |
|---|---|---|---|---|---|---|
| E0 | Environment | VERIFIED | | GPU, driver and tools identified | `frameshift doctor` | |
| G0 | Independent renderer | VERIFIED | E0 | real, timed Direct3D frames | `apps/scene` | |
| C0 | CUDA load and control | VERIFIED | E0 | output checked | inference tests | |
| I0 | Incremental inference | VERIFIED | E0 | tokens identical to tinyinfer | inference tests | |
| T1 | External frame telemetry | VERIFIED | G0 | matches the scene's own times | platform tests | display timing needs event tracing |
| S1 | Policies and simulator | VERIFIED | T1 | deterministic tests | core tests | |
| P1 | Command line, dashboard, demo | VERIFIED | T1, I0 | every documented command run | controls exercised through window messages, `docs/images` | |
| P2 | Python API | VERIFIED | P1 | test against the real program | `tests/python/test_api.py` | |
| B1 | Main experiment | VERIFIED | S1 | six blocks, plan fixed before | `docs/benchmarks/results.md` | 12 trials of one secondary condition failed |
| B4 | Second experiment, 30 s trials, corrected `hybrid` | VERIFIED | B1 | five blocks, plan fixed before | `docs/benchmarks/results.md` | |
| B2 | Forecast comparison | VERIFIED | B1 | chronological evaluation | `benchmarks/predictors.py` | |
| B3 | Unmodified third-party application | VERIFIED | B1 | Edge WebGL page | `benchmarks/results/browser.csv` | commercial games |
| R1 | Report | VERIFIED | B1, B2 | every number traceable | `docs/research/report.md` | |
| V1 | Release check | VERIFIED | all | review, CI, clean build | clean clone built and tested on the development machine, package demo run | publishing a release is the owner's decision |
