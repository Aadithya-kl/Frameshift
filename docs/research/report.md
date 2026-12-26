# FrameShift: pacing local language model inference beside unmodified graphics applications

An engineering report. It has not been peer reviewed. References are in
[references.bib](references.bib).

## Abstract

A language model running on the same GPU as a game or another real-time application delays
its frames. The usual remedy is a constant throttle. We ask whether a scheduler that
watches the application's frames from outside does better than a *well-tuned* throttle at
equal inference throughput. FrameShift is a Windows runtime that splits decoding into
layer groups of about 0.4 ms and observes another process through per-process GPU queue
counters, without elevated rights or changes to that process. In two randomised
experiments with 1020 trials (1008 valid) on one RTX 3050 laptop, a policy that places work in the gaps between frames
lowered the p99 frame response by 0.4 to 0.9 ms in all four frame-limited scenarios, both times.
Three policies that only adjust the rate did not in the planned comparison. Windows' idle
GPU priority, a single call, matched part of the gain in most of these scenarios, but not near
the deadline or in missed frames. When the application kept the GPU busy, no policy helped.

## 1. Problem

WDDM shares a GPU between processes in time. Submitted CUDA work cannot be recalled, and
priorities are hints. A 4.6 ms inference step that starts just before a frame can therefore
delay it by several milliseconds.

Beating *unrestricted* inference is easy: any throttle does it. A throttle costs one line of
code, so an adaptive scheduler has to beat a throttle that was tuned for the same
throughput. That is the comparison made here.

Let a setting reach throughput *x* (model steps per second) with disturbance *y* (p99 frame
response, or mean FPS lost). Sweeping static settings gives a frontier *S(x)*. The
advantage of a policy at *(x, y)* is *S(x) - y*.

## 2. Related work

The idea is not new. LEGO schedules layers of an LLM into rendering headroom inside a
modified game engine [zhao2026lego]. ARGUS paces an LLM from the foreground frame rate on
phones [go2026argus]. Sereno senses contention from its own timing [xin2026sereno].
ConServe yields between layers [qiao2024conserve], and TGS controls opportunistic GPU
work by feedback [wu2023tgs]. NVIDIA studies model and game side by side on Windows with
manual memory budgets [ukarande2026client].

We found no published comparison against a swept static throttle at matched throughput for
a separate, unmodified foreground on Windows. We have not read the full LEGO and GPUSched
papers, so we make no claim of priority. See the [novelty analysis](novelty-analysis.md).

## 3. Design

**Observation.** Every 0.5 ms a thread reads how many GPU packets the foreground process
has submitted and completed (`D3DKMTQueryStatistics`). A frame is the time during which
the queue is not empty. Bursts separated by very short pauses are merged.

**Execution.** Each group of two transformer layers is a CUDA graph. State stays on the GPU
between groups, so splitting does not change the output; tests compare it token by token with the
original implementation. A submission holds one to four groups, at most about 1.5 ms, and is
waited for before the next.

**Decision.** Before every group, a policy sees the frame state and a cautious cost
estimate, and returns "run *n* groups" or "wait *t*".

| Policy | Kind | Rule |
|---|---|---|
| fixed, bucket | static | constant interval, constant share of GPU time |
| reactive, pid, predictive | rate | adjust the share from frame intervals, GPU spans or a forecast |
| deadline | placement | run only when no frame is in flight and the group should end before the next is due |
| hybrid | placement | deadline and a guaranteed minimum share; in the first experiment also a guard time that grew after collisions |

**Two problems met on the way.** A group that waits behind a frame seems expensive. With
such samples included, cost estimates rose thirtyfold and inference stopped; contended samples are now
discarded unless they prove the estimate wrong. And a frame limiter hides contention:
the frame rate stays at 60 while frames finish later, so we score response time and not
frame rate.

## 4. Method

The foreground is a Direct3D 11 renderer with six load patterns that shares nothing with
FrameShift and records its own frame times. The background is TinyLlama-1.1B-Chat at
4 bits. Each block contains all 6 scenarios × 20 conditions in random order; there are 6
blocks. The analysis, primary candidates (`deadline`, `hybrid`) and threshold (0.3 ms p99
or 1% of FPS) were fixed first. [The methodology](../benchmarks/methodology.md) lists
later changes.

A stability run then showed that `hybrid` lost most of its speed within 20 seconds, which
10 s trials mostly hid. Its guard time grew with every collision and never recovered. We
removed that rule and planned a second experiment before running it: the four limited
scenarios, 15 conditions, 5 blocks and 30 s windows, with missed frames under changing load
as a secondary outcome.

## 5. Results

Full numbers are in [the results](../benchmarks/results.md).

![Trade-off between inference throughput and frame response, second experiment](../images/tradeoff-second.png)

### First experiment

1. **Placement beats a tuned throttle when there is a frame limit.** `deadline`: +0.86,
   +0.44, +0.57 and +0.67 ms of p99 response, all intervals clear of zero.
2. **Adjusting the rate brought little.** `reactive`, `pid` and `predictive` were equal or
   worse; near the deadline they were worse by 0.44 to 0.82 ms. With pooled frames (6)
   `predictive` gained 0.35 ms under changing load.
3. **The first `hybrid` lost the benefit where it is needed most.** It won under light load
   and at 120 FPS, but not near the deadline or under changing load.
4. **A full GPU leaves nothing to schedule.** Without a frame limit no policy bought
   throughput with fewer lost frames than a static setting.
5. **Work must be small enough to place.** With whole tokens, `hybrid` was worse than static
   near the deadline and at 120 FPS. Splitting tokens into batches of four groups brought nothing without a policy.
6. **Pooling frames favours the policies.** The plan interpolated p99, which flatters static
   mixtures. With real mixtures `deadline` gains 0.64 to 0.94 ms and `hybrid` 0.41 to 0.99
   ms, so `hybrid` then passes everywhere there is a frame limit.
7. **Simple forecasts suffice.** Repeating the last frame cost was the best forecast under changing load.
   No predictor foresaw load spikes.

Exploratory: under changing load `deadline` missed 5.8% of frames, against 26.8% for a
static setting with the same throughput. Windows' idle GPU priority also beat the static
frontier, by 0.53 ms under light and 0.52 ms under changing load, but not near the deadline,
it saved no missed frames, and at 120 FPS one block of six went badly wrong. On a saturated
GPU the model took about four times as long to load and ran at about a seventh of its speed.

### Second experiment

| Scenario | `deadline` | corrected `hybrid` | idle priority (exploratory) |
|---|---|---|---|
| Light load | +0.80 ± 0.17 ms | +0.80 ± 0.18 ms | +0.47 ± 0.10 ms |
| Near the deadline | +0.47 ± 0.18 ms | +0.34 ± 0.27 ms | -0.01 ± 0.07 ms |
| Changing load | +0.64 ± 0.13 ms | +0.48 ± 0.05 ms | +0.52 ± 0.19 ms |
| 120 FPS | +0.73 ± 0.05 ms | +0.73 ± 0.04 ms | +0.35 ± 0.09 ms |

8. **The result for `deadline` repeated**, with similar sizes.
9. **The saving in missed frames repeated as a planned outcome.** Under changing load
   `deadline` missed 3.7% of frames and saved 21.9 ± 1.3 points against static at equal
   throughput. Idle priority saved 1.7 ± 4.4.
10. **The corrected `hybrid` passed in all four scenarios**, narrowly near the deadline. The
    changing-load scene had been used to design the correction, so there it is not
    independent evidence.
11. **A guaranteed share still costs frames.** Under changing load `hybrid` missed 14.4%,
    10.7 ± 3.0 points more than `deadline`, without more throughput.

### Beside another application

As a compatibility check, FrameShift also ran beside Microsoft Edge with a WebGL page at
120 FPS. `hybrid` left its frame times unchanged at 3 tokens/s; a 35% static share gave 20
tokens/s and cost 10 FPS. Throughput was not matched, so this compares nothing.

## 6. Hypotheses

| | Hypothesis | Outcome |
|---|---|---|
| H1 | Adaptive pacing beats tuned static pacing under varying load | Supported for `deadline` in both experiments at the 0.3 ms threshold, not at the original 1 ms. No held-out applications. |
| H2 | No material benefit under steady load | Contradicted at 0.3 ms, not at the original 1 ms: `deadline` also won in three steady scenarios |
| H3 | Longer units raise tail harm | Supported under `hybrid`; not isolated without a policy |
| H5 | Splitting keeps at least 90% of throughput | Supported: 91% at two layers per unit, without a foreground |
| H8 | Prediction beats reaction | Weak: `predictive` was ahead of `reactive` in three of four limited scenarios, but not ahead of static. It used an EWMA, not the best forecast for changing load |
| H9 | System controls are not sufficient | Partly supported: with a frame limit idle priority matches part of the gain; on a full GPU it is very slow |
| H4, H6, H7, H10 | Queue depth, memory pressure, self-timing, prompt phase | Not tested |

H2, H3, H8 and H9 rest on comparisons that were not primary.

## 7. Limits and threats to validity

- **One machine.** An RTX 3050 laptop whose display hangs off the integrated GPU. Nothing
  here shows that other systems behave alike.
- **A kind foreground.** The renderer waits for each frame, which leaves clean gaps. Engines
  that queue several frames may leave none. In the `queued` scenario `deadline` ran nothing.
- **No display timing.** Response ends at GPU completion. PresentMon needs rights that were
  not available.
- **Clocks.** Fixing them needs administrator rights. In the light scenario inference raises
  them, so comparisons with graphics alone are not like for like there.
- **Tails from few frames.** A trial's p99 rests on 6 to 12 frames in the first experiment and 18 to 36 in the second, which is why trials, not
  frames, are the unit of analysis.
- **Same author.** Renderer, runtime and analysis come from one project. An independent
  review corrected one statistical error in the plan.

## 8. Future work

Decide the minimum share of `hybrid` by evidence that gaps are absent, rather than
granting it always; test other GPUs and real games with display timing; combine placement
with idle priority; compare with NVIDIA's own background scheduling.

## 9. Conclusion

For an application with a frame limit, a scheduler that only sees GPU activity from
outside can beat a tuned constant throttle, if it decides *when* to run. The gain is under
a millisecond at p99; under changing load it also avoided most missed frames. Part of it can
be had for nothing from the system's idle priority, which any such scheduler should be
measured against. Controllers that decide only *how much* to run brought little here, and
no scheduler creates time on a GPU that has none to spare.
