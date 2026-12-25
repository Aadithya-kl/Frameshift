# Tasks

| ID | Task | Status | Depends on | Accepted when | Evidence | Remaining |
|---|---|---|---|---|---|---|
| E0 | Environment | VERIFIED | | GPU, driver and tools identified | `frameshift doctor` | |
| G0 | Independent renderer | VERIFIED | E0 | real, timed Direct3D frames | `apps/scene` | |
| C0 | CUDA load and control | VERIFIED | E0 | output checked | inference tests | |
| I0 | Incremental inference | VERIFIED | E0 | tokens identical to tinyinfer | inference tests | |
| T1 | External frame telemetry | VERIFIED | G0 | matches the scene's own times | platform tests | display timing needs event tracing |
| S1 | Policies and simulator | VERIFIED | T1 | deterministic tests | core tests | |
| P1 | Command line, dashboard, demo | IN_REVIEW | T1, I0 | every documented command run | | click through controls |
| P2 | Python API | IN_REVIEW | P1 | test against the real program | stand-in tests | real test |
| B1 | Main experiment | IN_PROGRESS | S1 | six blocks, plan fixed before | `docs/benchmarks/methodology.md` | analysis |
| B2 | Forecast comparison | READY | B1 | chronological evaluation | | run |
| B3 | Unmodified third-party application | READY | B1 | Edge WebGL page | | run |
| R1 | Report | BACKLOG | B1, B2 | every number traceable | | write |
| V1 | Release check | BACKLOG | all | review, CI, clean build | | |
