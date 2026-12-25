# Engineering registry
ID | Owner | Task | Status | Requires | Acceptance | Evidence | Remaining
---|---|---|---|---|---|---|---
E0 | Lead | Environment | VERIFIED | none | GPU and repository identified | local environment log | runtime API probe in G0
G0 | Graphics | Independent renderer | IN_PROGRESS | E0 | Real timed D3D11 frames | pending | build and run
C0 | Lead | CUDA worker and control | IN_PROGRESS | E0 | validated output and policy tests | pending | build and run
B0 | Lead | Feasibility | READY | G0 C0 | repeated four-way trials | pending | analyze traces
R0 | Research | Prior art | IN_PROGRESS | E0 | primary references and limitations | pending | review
I0 | Inference | Audit and incremental backend | IN_PROGRESS | E0 | fixed-prompt consistency | pending | integrate
T1 | OS | External frame telemetry | BACKLOG | B0 | independent capture and fallback | pending | test permissions
S1 | Control | Compare controllers and forecasts | BACKLOG | B0 | held-out evaluation | pending | implement
P1 | Product | CLI, dashboard and demo | BACKLOG | T1 I0 | exercise documented commands | pending | implement
V1 | QA | Release verification | BACKLOG | P1 S1 | independent review and CI | pending | release checklist
