# Research questions

> **Status.** This is the original, wider plan. The experiment that was run follows
> [the methodology](../benchmarks/methodology.md), which was fixed before it. It differs in
> three ways: the outcome is p99 *render completion time*, because a frame limiter hides
> contention from intervals; adaptive policies are compared with the interpolated static
> frontier; and the practical threshold is 0.3 ms rather than 1 ms or 10%. Condition 8 and
> held-out applications were not tested. Outcomes are in section 6 of the [report](report.md).

Every hypothesis below is an **unverified hypothesis**. Numerical thresholds are **engineering assumptions** and must be frozen, with the analysis code, before confirmatory trials.

## Primary comparison

- **Unit of analysis:** the trial, not the frame. Frames within a trial are correlated.
- **Outcome:** p99 frame-interval increase over the foreground-only trial in the same block. Also report p50, p95, p99.9, the share of frames over budget, and the longest frame.
- **Throughput:** completed tokens per second over the whole window, including pauses, with prefill and decode reported separately.
- **Equal throughput:** sweep the static settings to obtain a curve. Compare the adaptive result with a static setting whose measured throughput lies within 5%. If none matches, run an added static setting; interpolate only as a secondary analysis.

### Conditions

1. Foreground only.
2. Inference only.
3. Unmanaged inference.
4. Same work units, no added delay (isolates partitioning cost).
5. Static throttle, swept over unit size and delay.
6. Lowered GPU process priority, no pacing.
7. Adaptive controller.
8. Adaptive controller replaying a recorded delay sequence from another trial, shuffled in time (keeps the delay distribution, removes feedback).

Condition 8 tests whether feedback matters or only the mixture of delays.

## Hypotheses

### H1. Adaptive pacing beats tuned static pacing under varying load
At throughput within 5%, adaptive pacing gives a lower p99 increase than the best static setting when foreground load changes within a trial.
- **Controls:** static settings tuned on separate traces with the same tuning budget as the controller; scenes held out.
- **Refuted if:** the 95% interval for the paired difference includes zero or favours static on held-out scenes. If the interval is wide, report the result as inconclusive.
- **Practical threshold:** 1 ms or 10% of the p99 increase, whichever is larger. A smaller benefit is reported as not useful.

### H2. Adaptation gives no material benefit under steady load
With a steady foreground load, the two methods differ by less than the H1 threshold.
- **Controls:** fixed camera and scene, fixed clocks where possible.
- **Refuted if:** adaptive is better by more than the threshold. That would suggest the static sweep was too coarse or that hidden variation exists.

### H3. Work-unit duration limits tail harm
At equal throughput, p99 increase rises with the longest GPU work unit.
- **Controls:** vary layers per unit; hold the model, total work and queue depth constant.
- **Refuted if:** p99 shows no trend across at least a fourfold range of unit durations. That would indicate effective driver preemption or a different dominant cause.

### H4. Queue depth matters independently
At equal unit size and throughput, more queued units increase p99.
- **Controls:** depths 1, 2 and 4, with completion confirmed by events.
- **Refuted if:** no difference is found between depths 1 and 4.

### H5. Partitioning cost is acceptable
Splitting inference into units with no delay keeps at least 90% of unpartitioned throughput.
- **Controls:** no foreground application; identical output tokens under greedy decoding.
- **Refuted if:** throughput is below 90% at every unit size that also meets the frame-time goal.

### H6. Memory pressure dominates pacing
When combined demand exceeds available video memory, p99 harm persists even at very low inference duty.
- **Controls:** cross memory footprint (fits / exceeds) with duty cycle; include a condition with the model resident but idle.
- **Refuted if:** low duty restores p99 to near foreground-only while memory demand is still exceeded.

### H7. The runtime's own timing is a usable contention signal
Slowdown of calibrated work units predicts foreground load well enough to control pacing without ETW.
- **Controls:** calibrate per unit type; log clocks; compare against external frame telemetry on held-out traces.
- **Refuted if:** the controller using only its own timing is no better than tuned static pacing, or the signal mostly tracks GPU clock changes.

### H8. Prediction improves on reaction
A frame-time predictor gives lower p99 than a reactive controller at equal throughput.
- **Controls:** last-value and moving-average forecasts; the same admission rule for all.
- **Refuted if:** it does not beat both simple forecasts on held-out scenes, even if its mean error is lower.

### H9. Operating-system controls are not sufficient
Lowered GPU process priority, or a CIG context on a private queue, does not match adaptive pacing.
- **Controls:** HAGS state fixed and recorded; test each mechanism alone and combined with pacing.
- **Refuted if:** either mechanism alone gives an equal or better trade-off. FrameShift should then adopt it and simplify.

### H10. Prefill needs a different policy from decode
One policy tuned on decode causes more frame-time harm during prefill.
- **Controls:** fixed prompt lengths; phases marked in the trace.
- **Refuted if:** p99 increase is similar in both phases under the same policy.

## Sources of bias

| Source | Risk | Mitigation |
|---|---|---|
| Unequal tuning effort | Static baseline looks weak | Same search budget; publish the full sweep |
| Throughput mismatch | Adaptive wins by doing less work | Match measured tokens; report useful work only |
| Frame-rate cap or V-sync | Hides interference or adds quantisation | Test capped and uncapped; report separately |
| Thermal and power drift | Later trials look slower | Mains power, warm-up, randomised blocks, clocks and temperature logged |
| CPU contention | Mistaken for GPU contention | Foreground plus a CPU-only imitation of the runtime |
| Synthetic renderer | May not represent games | Label results as synthetic; repeat with an unmodified third-party application |
| Self-reported frame times | Shared errors with the test program | Validate with PresentMon on a common QPC clock |
| GPU timing under HAGS | PresentMon warns of high readings | Do not use GPU busy time as an outcome |
| Observer overhead | Telemetry changes the result | Trial with capture off; no Nsight in scored runs |
| Window focus and composition | Changes scheduling and presentation | Fix window mode; discard trials that lose focus, and report the count |
| Background applications | Random spikes | Record running processes; do not remove outlier frames after viewing results |
| Few long frames per trial | Unstable p99 | At least several thousand frames per trial; resample trials, not frames |
| Multiple hypotheses | False positives | H1 is primary; others are secondary with correction or labelled exploratory |
| Single machine | Poor generality | Limit conclusions to the tested GPU, driver and Windows build |

## Minimum procedure

1. Record the GPU, driver, Windows build, HAGS state, power source, display mode, model hash and settings.
2. Tune all methods on tuning traces only.
3. Run blocks containing every condition in random order. Use at least five blocks for a pilot, then set the final count from the observed variance.
4. Compute paired differences within blocks, with bootstrap intervals over blocks.
5. Publish every trial, including failures and exclusions with reasons.

## Decision rule

- **H1 supported on held-out, unmodified applications:** the adaptive controller is justified for the tested setup.
- **H1 refuted:** report that tuned static pacing is sufficient and make it the default.
- **H9 refuted:** prefer the operating-system or driver mechanism.
