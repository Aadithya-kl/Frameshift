# Benchmark results

Two experiments on one RTX 3050 6 GB Laptop GPU (driver 610.62, Windows build 26300) with
TinyLlama-1.1B-Chat at 4 bits and a synthetic Direct3D 11 renderer, following
[the methodology](methodology.md):

| | Revision | Trials | Window | Scenarios | Data |
|---|---|---|---|---|---|
| First, 2026-12-26 | `1201710` | 720 (708 valid), 6 blocks | 10 s | all six | [trials](../../benchmarks/results/trials.csv), [settings](../../benchmarks/results/metadata.json), [tables](../../benchmarks/results/tables.md) |
| Second, 2026-12-26 and 27 | `a47a204` | 300 (all valid), 5 blocks | 30 s | the four with a frame limit | [trials](../../benchmarks/results/second/trials.csv), [settings](../../benchmarks/results/second/metadata.json), [tables](../../benchmarks/results/second/tables.md) |

## Answer

**With a frame limit, scheduling into the gaps beats a tuned static throttle. Without one,
no policy does.** At the same inference throughput, `deadline` lowered the p99 frame
response time by 0.4 to 0.9 ms in all four limited scenarios, in both experiments. When the
foreground kept the GPU full, no policy did better than a static throttle.

The gain is modest in milliseconds. It exceeds the 0.3 ms threshold fixed before the runs,
but not the 1 ms of the original, wider [research plan](../research/research-questions.md).
It shows most in missed frames under changing load: 3.7% with `deadline` against 26.7% for
a static throttle of nearly equal speed.

Two findings temper this. The default policy, `hybrid`, passed in only two of the four
limited scenarios at first; corrected, it passed in all four, but misses more frames than
`deadline`. And Windows' own [idle GPU priority](#windows-idle-gpu-priority), a single call,
also beats the static throttle in most of them.

## Second experiment

It was planned after the first, to test the corrected `hybrid` and to repeat the result for
`deadline` over longer trials. Advantage in p99 response at equal throughput; positive
favours the policy, bold passes the test:

| Scenario | `deadline` | `hybrid`, corrected | `deadline`, first experiment |
|---|---|---|---|
| Light load, 60 FPS | **+0.80 ± 0.17 ms** | **+0.80 ± 0.18 ms** | **+0.86 ± 0.07 ms** |
| Near the deadline, 60 FPS | **+0.47 ± 0.18 ms** | **+0.34 ± 0.27 ms** | **+0.44 ± 0.14 ms** |
| Changing load, 60 FPS | **+0.64 ± 0.13 ms** | **+0.48 ± 0.05 ms** | **+0.57 ± 0.12 ms** |
| 120 FPS | **+0.73 ± 0.05 ms** | **+0.73 ± 0.04 ms** | **+0.67 ± 0.07 ms** |

Choosing the static mix on held-out blocks, or pooling frames, changes no reading.

![Frame response against inference throughput in the second experiment](../images/tradeoff-second.png)

*Blue points are static settings. A policy is better than static when it lies below them.
Bars are 95% intervals over five blocks.*

Missed frames under changing load, this time a planned secondary outcome:

| | Missed frames | p99 response | Steps/s | Saved against static at equal throughput |
|---|---|---|---|---|
| Graphics only | 0.4% | 16.51 ms | 0 | |
| `deadline` | 3.7% | 16.89 ms | 84.1 | **21.9 ± 1.3 points** |
| `hybrid`, corrected | 14.4% | 17.05 ms | 84.5 | **11.4 ± 2.4 points** |
| Windows idle GPU priority | 24.3% | 17.02 ms | 85.5 | 1.7 ± 4.4 points |
| Static, 75% share | 26.7% | 17.56 ms | 82.9 | |
| Unrestricted | 26.9% | 17.58 ms | 88.2 | |

- **`deadline` repeated.** Its advantages lie close to those of the first experiment, and
  the saving in missed frames, found by looking at the first data, held up.
- **The corrected `hybrid` keeps its speed.** Under changing load its rate stayed within 1%
  over the three thirds of each trial. Its passes are weakest near the deadline, where two
  of five blocks gained less than 0.2 ms.
- **Its minimum share still has a price.** Under changing load it missed 10.7 ± 3.0
  points more frames than `deadline` and got no more work done. It is insurance for
  applications that leave no gaps, not an improvement where gaps exist.
- **Not fully independent for `hybrid`.** The correction was designed on the changing-load
  scene. The other three scenarios are the cleaner test.

A separate 20-minute run of the corrected `hybrid` beside the changing load, with the
dashboard open, averaged 74.2 tokens/s; the old version reached about 20 to 24. Between
minutes 2 and 20 process memory grew by 2.6 MiB, to 974 MiB, while handles and video memory
stayed flat. The tracker told apart about 46 of the 60 frames per second, because frames
merge in the heavy phases ([telemetry limits](../architecture/telemetry.md#limits)).

The generated tables call the missed-frame comparison exploratory, which it was in the
first experiment.

The rest of this page describes the first experiment, unless it says otherwise. Its
`hybrid` is the **old version**, whose learned guard time made it lose speed after its first
seconds ([details](../architecture/scheduler.md#gap-scheduling)).

![Frame response against inference throughput for static and adaptive settings](../images/tradeoff.png)

*First experiment. In the bottom row, higher is better. Bars are 95% intervals over six
blocks.*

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
- **The old `hybrid` was not a free upgrade.** It gained nothing near the deadline or under
  changing load.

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
points. This comparison was chosen after seeing the data;
[the second experiment](#second-experiment) repeated it as planned. The average frame rate hides all of it: every row is within 0.5 FPS of 60.

## Windows' idle GPU priority

Setting FrameShift's GPU priority to idle takes one call and no scheduler, so it is the
simplest rival. Compared with the static frontier as if it were a policy (exploratory):

| Scenario | Idle priority, first | Idle priority, second | `deadline`, second |
|---|---|---|---|
| Light load, 60 FPS | **+0.53 ± 0.03 ms** | **+0.47 ± 0.10 ms** (4 blocks) | **+0.80 ± 0.17 ms** |
| Near the deadline, 60 FPS | -0.00 ± 0.16 ms | -0.01 ± 0.07 ms | **+0.47 ± 0.18 ms** |
| Changing load, 60 FPS | **+0.52 ± 0.09 ms** | **+0.52 ± 0.19 ms** | **+0.64 ± 0.13 ms** |
| 120 FPS | -0.47 ± 2.15 ms | **+0.35 ± 0.09 ms** | **+0.73 ± 0.05 ms** |

So a scheduler is not the only way to beat a throttle. What `deadline` adds is the gain near
the deadline and far fewer missed frames under changing load. In the first experiment idle
priority was also 4.6 ms behind in one of six blocks at 120 FPS, where it missed 26% of
frames; none of the five later blocks repeated that. In the light scenario one block of the
second experiment is left out, because idle priority was faster there than any static
setting. Side by side in the first experiment, without matching throughput:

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
- 36 comparisons were made in the first experiment. The advantages of `deadline` are many times their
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
