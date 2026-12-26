# Scheduling policies

A policy receives the time, the foreground state, a cautious cost estimate for the next
unit and the number of units available. It answers how many to run, or how long to wait.
Policies read no clock and use no randomness, so the simulator runs the same code as the
real system.

| Policy | Rule |
|---|---|
| `unrestricted` | Always run. |
| `fixed` | Start one unit every `interval-ms`. |
| `bucket` | Spend at most the share `duty` of GPU time, with bursts up to `burst-ms`. |
| `reactive` | Bucket whose share grows slowly and is cut by 40% when the p95 frame interval exceeds the target by 1.5 ms. |
| `pid` | Bucket whose share holds the p95 GPU span at 85% of the frame period. |
| `predictive` | Bucket whose share is the part of the period the next frame is forecast to leave. |
| `deadline` | Run only while no frame is in flight, and only what should finish before the next is due. |
| `hybrid` | `deadline`, plus a guaranteed `min-share`. |

`fixed` and `bucket` are static: they ignore the foreground and serve as baselines.

## Choosing one

Measured on one laptop ([results](../benchmarks/results.md)): `deadline` and
`hybrid` beat a tuned static throttle in every scenario with a frame limit. `deadline`
misses the fewest frames, but runs nothing when the foreground leaves no gaps. `hybrid`
always gets a small share and is the default for that reason; under changing load that
share cost about 11 points more missed frames than `deadline`. `reactive`, `pid` and `predictive` did no better than static in the
planned comparison and are kept for reference.

## Gap scheduling

```text
frame start          frame end                              next frame due
|=== in flight ======|-- unit --|-- unit --|-- unit --|.guard.|
                                                              ^ start + period
```

The period is the 10th percentile of the last 32 start-to-start times. A low quantile is
used because expecting a frame too early wastes a little idle time, while expecting it too
late delays the frame. If no frame arrives for half a period past the due time, the
application is taken to be paused and units run one at a time.

Until 2026-12-26 `hybrid` also widened its guard by 0.25 ms whenever a frame began before
its last unit had ended, and narrowed it by 0.005 ms otherwise. That settles only if fewer
than 2% of frames collide. Frame limiters jitter, and `deadline` overlaps 6 to 22% of
frames, mostly by a little. The guard therefore grew to half a period and stayed there, and
inference beside a changing load fell to about a third within 20 seconds. Tests now cover
this, and the guard is a constant.

## Cost estimates

The cost of each unit kind is the 90th percentile of recent runs. A unit that had to wait
for the foreground measures the wait, not the unit, so such samples are dropped, unless
they are shorter than the estimate, which proves it too high. An early version kept them.
Estimates grew thirtyfold under load, no unit seemed to fit any gap, and inference
stopped.

A run shorter than the estimate replaces it at once, so under constant contention the
estimate moves towards the shortest run. Budgets charge no more than the estimate, so
`duty` is a nominal share: the share of time actually used can be higher.

Dropping samples has its own risk: if the GPU slows down while every unit is contended, the
estimate stays too low. Waiting can only add time, so once even the shortest of 32
contended runs in a row exceeds the estimate, that shortest run becomes the new estimate.

## Infeasible goals

Policies report the reason for every decision. If the foreground leaves no gaps,
`deadline` runs nothing and `hybrid` runs its minimum share. Neither can create GPU time
the application does not leave.
