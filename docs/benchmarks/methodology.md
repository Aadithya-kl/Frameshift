# Benchmark methodology

This page was written before the measurements it governs. Changes made afterwards are
listed at the end.

## Question

At equal inference throughput, does pacing by observed foreground frames disturb the
foreground less than a well-chosen static throttle?

## Setup

`benchmarks/run.py` starts two unrelated processes for every trial.

- **Foreground:** `fs_scene`, a Direct3D 11 renderer that shares nothing with
  FrameShift. It notes when it starts each frame and when a GPU fence reports the frame
  complete, and writes those times after rendering ends.
- **Background:** `frameshift run`, generating text with TinyLlama-1.1B-Chat (4-bit)
  under one policy.

Both use the QueryPerformanceCounter clock, so the measurement window is the time both
ran, minus a 1.5 s warm-up.

| Scenario | Frame limit | Load |
|---|---|---|
| `medium60` | 60 | about a quarter of the frame period |
| `tight60` | 60 | about nine tenths of the frame period |
| `dynamic60` | 60 | repeats every 10 s: light, medium, heavy, 200 ms spikes, light |
| `fast120` | 120 | about seven tenths of the frame period |
| `uncapped` | none | GPU-bound |

A block contains every scenario and condition once, in random order. Blocks are the unit
of replication.

## Metrics

- **Response time:** from the start of a frame to GPU completion. This is the primary
  foreground metric (p99), because a frame limiter hides contention from the frame rate
  until a deadline is missed.
- **Missed frames:** response longer than one frame period.
- **Interval, mean FPS, 1% low:** completion to completion. The 1% low is the reciprocal
  of the mean of the slowest 1% of intervals.
- **Throughput:** generated tokens per second. Reading the prompt is included in the time.

For `uncapped`, mean FPS is the primary metric.

## Analysis plan

1. **Static frontier.** In each block and scenario, the static conditions (`bucket_*`,
   `fixed_*`, `unrestricted`, and `graphics_only` at zero tokens/s) form a set of
   (throughput, disturbance) points. The frontier is the lower convex hull of that set:
   any point on it could be reached by a static setting or by alternating between two.
   This favours the static side.
2. **Comparison.** The advantage of an adaptive policy is the frontier's disturbance at
   the policy's own throughput minus the policy's disturbance, paired within a block.
3. **Uncertainty.** Mean over blocks with a 95% t interval.
4. **Decision.** `deadline` and `hybrid` are the primary candidates. An advantage counts
   if its interval excludes zero *and* its mean is at least 0.3 ms of p99 response (or
   1% of mean FPS for `uncapped`). Anything smaller is reported as no practical
   difference. The other policies are exploratory.

## Known limits

- One laptop, one driver, one model, one synthetic renderer.
- Response time ends at GPU completion. Composition and scan-out are not measured.
- The renderer waits for each frame before starting the next. Engines that queue frames
  behave differently.
- An idle GPU lowers its clocks. Background work can keep them high and make light
  frames *faster* than with graphics alone, so a negative disturbance is possible.
- Five blocks give wide intervals. Tail values within a trial come from a few hundred
  frames.
