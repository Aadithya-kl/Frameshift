# Architecture

```mermaid
flowchart LR
  subgraph App["Foreground application (unmodified)"]
    F[Frames]
  end
  subgraph Windows
    Q[Per-process GPU queue counters]
  end
  subgraph FrameShift
    M[ForegroundMonitor<br/>samples every 0.5 ms] --> T[FrameTracker<br/>counts to frames]
    T --> P[Policy]
    C[UnitCost] --> P
    P -->|run n units| B[Backend<br/>layer groups on CUDA]
    B -->|measured time| C
  end
  F --> Q --> M
  R[Runtime loop] -.drives.- P
  R <-->|shared memory| V[Dashboard, demo]
```

| Part | Location | Depends on |
|---|---|---|
| Statistics, tracker, predictors, policies, simulator, settings | `src/core` | C++20 only |
| Queue counters, sensors, monitor thread, runtime loop, channel | `src/platform` | Windows |
| Synthetic load, language model | `src/inference` | CUDA, tinyinfer |
| Command line, dashboard, demo, benchmark scene | `apps` | the above |

## Runtime loop

One thread repeats: read the foreground state, ask the policy, then either run some units
and wait for them, or sleep. Nothing is queued ahead. A unit that has been submitted
cannot be recalled, so the only way to stay responsive is to have at most one short
submission outstanding.

## Threads and ownership

- The **scheduling thread** owns the backend, the policy and the cost model. Hooks run on
  it, so they need no locks, but a slow hook delays inference.
- The **monitor thread** samples the counters. It shares one `FrameTracker` with
  `sample_now()` under a mutex.
- `Controls` holds the only other cross-thread state, as atomics.
- **Viewers** are separate processes. They exchange whole structs through named shared
  memory under a named mutex. If one crashes or stalls while holding it, the scheduler
  skips an update and carries on.

Histories are bounded. GPU memory is allocated once, at load.

## What FrameShift does not do

It does not inject code, hook graphics calls, use elevated privileges, raise its own GPU
priority or touch other processes' work. It observes one process and regulates itself.
