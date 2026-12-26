# Benchmark methodology

This page was written, and revised after pilot runs, before the measurements it governs.
Changes made afterwards are listed at the end.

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

Both use the QueryPerformanceCounter clock. The measurement window is 10 s long and
starts 1.5 s after the first inference unit. `nvidia-smi` reports clocks, temperature and
power twice a second in every trial, graphics-only ones included.

| Scenario | Frame limit | Load |
|---|---|---|
| `medium60` | 60 | about a quarter of the frame period |
| `tight60` | 60 | about nine tenths of the frame period |
| `dynamic60` | 60 | repeats every 10 s: light, medium, heavy, 200 ms spikes, light |
| `fast120` | 120 | about seven tenths of the frame period |
| `uncapped` | none | GPU-bound, one frame at a time |
| `queued` | none | GPU-bound, a second frame always queued, as in most engines |

A block contains every scenario and condition once, in random order. Blocks are the unit
of replication; six are planned. Three minutes of discarded load bring the laptop to its
working temperature first. A run stops if the laptop loses mains power.

Policies are told to protect the frame limit, or 90 FPS where there is none (the scene
reaches about 100 FPS there on its own).

The runner refuses to start from a modified source tree. It records the revision and
SHA-256 of both programs and the model, and will not add trials to results made with
others. A policy that never finds room for a unit counts as zero throughput, not as a
failure. Failed trials are reported and can be repeated; they are never replaced by older
data.

## Metrics

- **Response time (render completion):** from the start of a frame to GPU completion. This is the primary
  foreground metric (p99), because a frame limiter hides contention from the frame rate
  until a deadline is missed.
- **Missed frames:** response longer than one frame period.
- **Interval, mean FPS, 1% low:** completion to completion. The 1% low is the reciprocal
  of the mean of the slowest 1% of intervals.
- **Throughput:** model steps per second inside the window, counted in layer groups, so
  a step in progress at either edge counts in part. Reading a prompt token and generating
  one are both a step. Generated tokens per second over the whole run is also reported,
  but it is not used for matching: slow conditions spend more of their time on the prompt.

For `uncapped` and `queued`, mean FPS is the primary metric.

## Analysis plan

1. **Static frontier.** In each block and scenario, the static conditions (`bucket_*`,
   `fixed_*`, `unrestricted`, and `graphics_only` at zero tokens/s) form a set of
   (throughput, disturbance) points. The frontier is the lower convex hull of that set:
   any point on it could be reached by a static setting or by alternating between two.
   Picking the settings that did best in each block favours the static side.
2. **Comparison.** The advantage of an adaptive policy is the frontier's disturbance at
   the policy's own throughput minus the policy's disturbance, paired within a block.
   As a secondary analysis, the static mix is chosen on the other blocks and judged on
   the block left out, which removes that favour.
3. **Uncertainty.** Mean over blocks with a 95% t interval.
4. **Decision.** `deadline` and `hybrid` are the primary candidates. An advantage counts
   if its interval excludes zero *and* its mean is at least 0.3 ms of p99 response (or
   1% of mean FPS for `uncapped` and `queued`). Anything smaller is reported as no practical
   difference. The other policies are exploratory.

## Second experiment

Planned on 2026-12-26 after the first experiment and before any trial of the second. It was
carried out as planned: 300 trials, none failed. It was interrupted after 30 trials and
resumed the next night with the same binaries.
[Results](results.md#second-experiment).

- **Why:** a 20-minute run showed that `hybrid` slowed down after its first seconds, which
  the 10 s trials mostly missed. Its learned guard time was removed
  ([details](../architecture/scheduler.md#gap-scheduling)).
- **Questions:** does the corrected `hybrid` beat the static frontier, and does the
  advantage of `deadline` repeat over longer trials?
- **Setup:** as before, with 30 s windows, five blocks, the four scenarios with a frame
  limit, and these conditions: all static settings, `deadline`, `hybrid` and
  `unrestricted_idle_priority`.
- **Analysis:** the same script, comparisons and 0.3 ms threshold. Candidates are `deadline`
  and `hybrid`. Missed frames under changing load are now a planned secondary outcome,
  judged by whether the interval excludes zero.
- **Limit:** the correction was designed on the `dynamic60` scene, so for `hybrid` that
  scenario is not independent evidence.

## Known limits

- The window starts at the first unit, so a policy that waits long for its first unit
  is credited with a little too little. The analysis lists trials this could affect.
- One laptop, one driver, one model, one synthetic renderer.
- Response time ends at GPU completion. Composition and scan-out are not measured.
- In every scenario but `queued`, the renderer waits for each frame before starting the
  next. That leaves clean gaps, which suits the policies that look for them.
- A lightly loaded GPU lowers its clocks: in pilots, 1732 MHz for `medium60` alone and
  about 1980 MHz with inference. Light frames can therefore be *faster* with inference
  than without. `graphics_only` is not a like-for-like baseline there, and no slowdown
  against it is claimed for `medium60`. Fixing the clocks needs administrator rights.
- Five or six blocks give wide intervals. Tail values within a trial come from 600 to 1200
  frames in the first experiment, so p99 rests on 6 to 12 of them; three times as many in
  the second.

## Changes after the run started

1. **Pooled frames.** Added while the first block was running, before any comparison was
   computed; only progress lines of single trials had been seen. Step 1 says any point on
   the static frontier can be reached by alternating between two settings. That is true of
   mean FPS but not of p99: half the time at 10 ms and half at 20 ms gives a p99 of 20 ms,
   not 15. The planned comparison is still reported. It is joined by one that pools the
   actual frames of two static settings in the proportion that gives equal throughput, both
   for the best pair in each block and for the pair chosen on the other blocks. An
   independent review found the mistake.
2. **Exploratory tables.** Added after the results were seen: missed frames at equal
   throughput, and `deadline` against idle GPU priority. They are labelled as exploratory.
3. **Failed trials.** All 12 trials of `unrestricted_idle_priority` in `uncapped` and
   `queued` failed because loading took longer than the trial allowed. They are missing
   from the tables and were not repeated with other settings. This condition is not part of
   the static frontier.
