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
| `hybrid` | `deadline`, plus a guard time that grows after collisions, plus a guaranteed `min-share`. |

`fixed` and `bucket` are static: they ignore the foreground and serve as baselines.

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

## Cost estimates

The cost of each unit kind is the 90th percentile of recent runs. A unit that had to wait
for the foreground measures the wait, not the unit, so such samples are dropped, unless
they are shorter than the estimate, which proves it too high. An early version kept them.
Estimates grew thirtyfold under load, no unit seemed to fit any gap, and inference
stopped.

## Infeasible goals

Policies report the reason for every decision. If the foreground leaves no gaps,
`deadline` runs nothing and `hybrid` runs its minimum share. Neither can create GPU time
the application does not leave.
