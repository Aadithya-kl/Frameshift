# Benchmark results

Measured on 2026-12-26 at revision `1201710`, following [the methodology](methodology.md):
six blocks of 120 trials on one RTX 3050 6 GB Laptop GPU (driver 610.62, Windows build
26300) with TinyLlama-1.1B-Chat at 4 bits and a synthetic Direct3D 11 renderer. The
[trials](../../benchmarks/results/trials.csv), the
[settings and file hashes](../../benchmarks/results/metadata.json) and the
[full tables](../../benchmarks/results/tables.md) are in the repository.

## Answer

**With a frame limit, one adaptive policy beats a tuned static throttle. Without one, none
does.** At the same inference throughput, `deadline` lowered the p99 frame response time by
0.4 to 0.9 ms in all four limited scenarios. When the foreground kept the GPU full, no
policy did better than a static throttle.

The gain is modest in milliseconds. It exceeds the 0.3 ms threshold fixed before the run,
but not the 1 ms of the original, wider [research plan](../research/research-questions.md).

Two findings temper this. The default policy, `hybrid`, passes in only two of the four
limited scenarios in the planned comparison. And Windows' own
[idle GPU priority](#windows-idle-gpu-priority), a single call, also beats the static
throttle in two of them.

![Frame response against inference throughput for static and adaptive settings](../images/tradeoff.png)

*Blue points are static settings. A policy is better than static when it lies below them
(above them in the bottom row). Bars are 95% intervals over six blocks.*

> **`hybrid` has changed since.** These trials used a version whose learned guard time made
> it lose speed after its first seconds. It has been corrected, and a
> [second experiment](methodology.md#second-experiment) with longer trials is planned. The
> `hybrid` numbers on this page describe the old version. `deadline` is unaffected.

See the [exploratory service thresholds](objectives.md) for a separate comparison
that requires both a foreground limit and a minimum generation rate.

## Planned comparison

Advantage in p99 response at equal throughput. Positive favours the policy.

| Scenario | `deadline` | `hybrid` | `predictive` | `pid` | `reactive` |
|---|---|---|---|---|---|
| Light load, 60 FPS | **+0.86 ± 0.07 ms** | **+0.92 ± 0.04 ms** | -0.02 ± 0.04 | -0.01 ± 0.04 | -0.00 ± 0.06 |
| Near the deadline, 60 FPS | **+0.44 ± 0.14 ms** | +0.01 ± 0.34 | -0.44 ± 0.10 | -0.82 ± 0.15 | -0.63 ± 0.09 |
| Changing load, 60 FPS | **+0.57 ± 0.12 ms** | +0.09 ± 0.15 | +0.02 ± 0.08 | -0.21 ± 0.09 | -0.48 ± 0.06 |
| 120 FPS | **+0.67 ± 0.07 ms** | **+0.62 ± 0.03 ms** | -0.15 ± 0.04 | -0.04 ± 0.10 | -0.24 ± 0.05 |
| No limit (mean FPS) | -0.31 ± 0.34 | -0.08 ± 0.44 | -0.12 ± 0.32 | -0.15 ± 0.14 | +0.06 ± 0.52 |
| No limit, queued (mean FPS) | -0.00 ± 0.40 | +0.12 ± 0.33 | +0.11 ± 0.45 | -0.16 ± 0.29 | -0.03 ± 0.38 |

Bold: the interval excludes zero and the mean passes the threshold. `deadline` and `hybrid`
were the primary candidates. Choosing the static mix on held-out blocks
changes no reading for either.

- **`deadline` wins by timing, not by restraint.** It places work in the gap after a frame.
  A static throttle at the same rate lands on frames at random.
- **Adjusting a rate brought little.** `reactive`, `pid` and `predictive` change *how much*
  runs, not *when*. In this comparison they were never better than static, and with little
  headroom or changing load they were often worse. `predictive` used its default forecast,
  an EWMA, which is not the best one for changing load (see below).
- **`hybrid` is not a free upgrade.** Its guaranteed minimum share makes progress when there
  are no gaps, but also puts work on top of frames. It gains nothing near the deadline or
  under changing load.

### Pooled frames

The plan interpolated p99 between two static settings, which is not how a p99 behaves.
Pooling the actual frames, a correction added before any comparison was computed, gives
`deadline` +0.64 to +0.94 ms and `hybrid` +0.41 to +0.99 ms (static pair chosen on the
other blocks). By this measure `hybrid` passes in all four limited scenarios too, and
`predictive` passes under changing load (+0.35 ± 0.06 ms). Interpolation favours the static
side, so the pooled numbers are the fairer test; the planned ones are the stricter one. A
reading that holds in both is solid, and only `deadline` in all four scenarios and `hybrid`
in two of them do.

## Missed frames (exploratory)

The heavy phases of the changing load leave almost no spare time, so small delays push
frames past their deadline:

| | Missed frames | p99 response | Steps/s |
|---|---|---|---|
| Graphics only | 0.3% | 16.54 ms | 0 |
| `deadline` | 5.8% | 17.00 ms | 82.4 |
| Static, 75% share | 26.8% | 17.62 ms | 82.3 |
| Windows idle GPU priority | 26.9% | 17.06 ms | 83.5 |
| Unrestricted | 27.0% | 17.63 ms | 87.0 |

Against the best static mix at equal throughput, `deadline` saves 19.8 ± 2.3 percentage
points. This comparison was chosen after seeing the data, so it needs an independent
repeat. The average frame rate hides all of it: every row is within 0.5 FPS of 60.

## Windows' idle GPU priority

Setting FrameShift's GPU priority to idle takes one call and no scheduler, so it is the
simplest rival. Compared with the static frontier as if it were a policy (exploratory):

| Scenario | Idle priority | `deadline` |
|---|---|---|
| Light load, 60 FPS | **+0.53 ± 0.03 ms** | **+0.86 ± 0.07 ms** |
| Near the deadline, 60 FPS | -0.00 ± 0.16 ms | **+0.44 ± 0.14 ms** |
| Changing load, 60 FPS | **+0.52 ± 0.09 ms** | **+0.57 ± 0.12 ms** |
| 120 FPS | -0.47 ± 2.15 ms | **+0.67 ± 0.07 ms** |

So a scheduler is not the only way to beat a throttle. What `deadline` adds is the gain near
the deadline, far fewer missed frames under changing load, and steadiness: at 120 FPS idle
priority was ahead in five blocks and 4.6 ms behind in the sixth, where it missed 26% of
frames. Side by side, without matching throughput:

| Scenario | `deadline` steps/s, p99 | Idle priority steps/s, p99 |
|---|---|---|
| Light load, 60 FPS | 160.4, 4.27 ms | 166.2, 4.65 ms |
| Near the deadline, 60 FPS | 9.2, 15.03 ms | 12.6, 15.68 ms |
| Changing load, 60 FPS | 82.4, 17.00 ms | 83.5, 17.06 ms |
| 120 FPS | 33.1, 6.07 ms | 42.5, 7.46 ms |

With a frame limit it is a good option that also gives more throughput.

**All 12 trials of idle priority without a frame limit failed**: the scene ended before the
measurement window did. A separate check outside the experiment, one run per setting, showed why. Loading
and calibrating the model took about 14 s instead of 3.4 s, longer than the trial allowed,
and inference then ran at roughly a seventh of the normal unit rate. Windows gives idle
work very little on a full GPU. No values were filled in for these trials.

## Without a frame limit

Every model step costs frames. Static settings and policies fall on one line, from about
100 FPS with no inference to 91 FPS at 15 steps/s. With a second frame always queued the
GPU never looks idle, and `deadline` ran nothing at all in any block. That protects the
application but starves the model.

## Splitting the model

A unit is two layers, about 0.4 ms, and a submission holds up to four units, about 1.5 ms.
Compared with whole tokens (about 4.6 ms), both under `hybrid`:
whole tokens lose 1.06 ms to static near the deadline and 0.80 ms at 120 FPS, where a token
rarely fits a gap. Without a policy, splitting alone changes nothing: near the deadline
p99 is 16.25 ms split and 16.27 ms whole. Unrestricted
inference nearly always submitted four units together, so this says nothing about single
units without a policy.

## Forecasting frames (exploratory)

`benchmarks/predictors.py` replays the graphics-only traces through each predictor and
scores the second half. Mean absolute error in milliseconds:

| | Last value | Mean | EWMA | Holt | AR(1) | Kalman |
|---|---|---|---|---|---|---|
| Frame cost, changing load | **0.22** | 1.20 | 0.52 | 0.46 | 0.28 | 0.66 |
| Frame cost, near the deadline | 0.08 | 0.08 | 0.08 | 0.09 | 0.07 | 0.08 |
| Start interval, changing load | 0.29 | 0.19 | 0.21 | 0.25 | **0.17** | 0.21 |
| Start interval, 120 FPS | 0.20 | **0.13** | 0.15 | 0.17 | **0.13** | 0.14 |

No elaborate predictor was clearly better than the simple ones. "The same as last time" is best for cost
when load changes, because load moves in steps. For all of them the worst 1% of cost
forecasts under changing load is wrong by about 10 ms: an abrupt spike cannot be foreseen
from past frames.

## An application we did not write

`benchmarks/browser.py` runs pacing beside Microsoft Edge showing a WebGL page. The page
reports its own animation-frame times. Its load was chosen in short trials so that Edge
alone just holds 120 FPS and unrestricted inference disturbs it. Five randomised blocks of
12 s ([data](../../benchmarks/results/browser.csv)):

| | Mean FPS | p99 frame interval | Tokens/s |
|---|---|---|---|
| Graphics only | 120.0 | 8.5 ms | - |
| `deadline` | 120.0 | 8.5 ms | 0.1 |
| `hybrid` | 120.0 | 8.5 ms | 3.0 |
| Static, 35% share | 110.0 ± 1.0 | 16.7 ms | 20.0 |
| Unrestricted | 107.0 ± 0.4 | 16.8 ms | 20.7 |

Pacing protected an unmodified application made of several processes, although observation was
incomplete: of 120 frames per second the tracker told apart about 103 with `deadline`, 83
with `hybrid` and almost none with the static settings, whose load kept Edge's queue from
draining ([telemetry limits](../architecture/telemetry.md#limits)). This is
**not** evidence that adaptive beats static: the throughputs differ widely, and a smaller
static share might protect Edge as well. It also shows the price of protection on a nearly
full GPU. At a lighter load (400 steps, one trial each) Edge kept 120 FPS under every
setting and `deadline` reached 140 tokens/s; those trials are not in the data file. To
repeat the table, add `--steps 3000 --target-fps 120`.

## Cost of FrameShift itself

- Splitting tokens into two-layer units: 187 against 205 tokens/s, about 9%, measured
  without a foreground in a separate check.
- CPU: `frameshift` used 1.4 to 7% of one logical processor.

## Reasons for caution

- One laptop, one driver, one model and one synthetic renderer that waits for each frame.
  This favours gap scheduling.
- Response time ends when the GPU finishes, not when the display shows the frame.
- In the light scenario, inference raises the GPU clock from 1732 to about 1980 MHz.
  `deadline` therefore looks *faster* than graphics alone (4.27 against 4.73 ms). That is
  the clock, not the scheduler. The static settings it is compared with ran at the higher
  clock too.
- 36 comparisons were made. The advantages of `deadline` are many times their
  uncertainty; results near zero deserve less trust.
- `hybrid_whole_token` often submitted its last unit seconds before the window ended, so
  its throughput rests on few units. The affected trials are listed in the full tables.

## Repeat it

```powershell
python benchmarks/run.py --bin $env:USERPROFILE\fs-build\gpu\bin --model model.tinf --out results --blocks 6
python benchmarks/analyze.py results --raw results/raw
```

The run takes about four hours on mains power, with nothing else using the GPU. The raw
traces (about 28 MB) are not in the repository; without them, `analyze.py` leaves out
the pooled comparison.
