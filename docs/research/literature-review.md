# Literature review

Citation keys refer to `references.bib`. Labels and evidence depth are defined in `prior-art.md`. Performance figures are published claims, not FrameShift measurements.

## Question

Does adaptive pacing of background LLM inference protect foreground frame times better than a well-tuned static throttle at equal inference throughput, on Windows, with an unmodified foreground application?

## 1. Interference is established; its cause depends on the platform

**[Published claim]** Unmanaged inference can severely harm rendering. HeteroInfer reports a mobile game falling to zero FPS during GPU-only prefill and 46 FPS during decode [chen2025heteroinfer]. ARGUS reports a mobile game at 41.9% of its standalone frame rate [go2026argus]. A third-party Windows harness for LEGO reports a p99 frame interval of 30.65 ms with unrestricted inference against 17.44 ms without, from one short run.

Three causes appear in the literature:

1. **Queue occupancy.** HeteroInfer attributes the collapse to submitted kernels filling the GPU queue [chen2025heteroinfer].
2. **Memory bandwidth.** Sereno and EdgePace attribute loss to shared memory on unified-memory devices [xin2026sereno; mei2026edgepace]. Sereno's authors caution that discrete-GPU laptops differ.
3. **Memory capacity.** NVIDIA's client study reports that too large an LLM budget forces game assets into system memory, which lengthens frames and also delays the LLM [ukarande2026client].

**[Engineering assumption]** On a 6 GB discrete GPU under WDDM, queue occupancy and capacity will matter most. Because that study describes separate processes as time-sliced, bandwidth contention should be secondary for execution. This needs measurement.

## 2. Preemption cannot be assumed

**[Established fact]** Current CUDA documentation describes stream priority as a hint that does not interrupt running work. Windows defines several compute preemption granularities but publishes no latency for a given GPU.

Research systems build finer control in several ways: driver-level command scheduling [kato2011timegraph], kernel transformation [chen2017effisha; wu2017flep], resetting idempotent kernels [han2022reef], and timeslice manipulation [fan2025gpreempt]. XSched supplies a portable queue abstraction [shen2025xsched]; its README marks only the first level as complete for Ampere.

**[Engineering assumption]** FrameShift should treat submitted work as uninterruptible. The largest work unit then bounds the control delay it adds itself, and only one or a few units should be queued.

## 3. Splitting inference at layers is established practice

ConServe places safepoints between layers and reports about 20 microseconds per check [qiao2024conserve]. LEGO schedules at layer granularity within a game engine [zhao2026lego]. EdgePace suspends at sublayer level [mei2026edgepace]. Heimdall divided DNNs around rendering in 2020 [yi2020heimdall]. The technique is an implementation choice for FrameShift, not a contribution.

These results do not remove the need to measure overhead. **[Unverified hypothesis]** Smaller units may cost more under WDDM because of submission and synchronisation. Forum posts describe driver-side batching, but no official documentation was found.

## 4. Adaptive control is also established

| System | Signal | Controller |
|---|---|---|
| TGS [wu2023tgs] | Production kernel arrival rate | Additive increase, multiplicative decrease |
| Sereno [xin2026sereno] | Slowdown of its own subgraphs | PI with hysteresis and a starvation guard |
| ARGUS [go2026argus] | Foreground FPS and device pressure | Rule ladder at 1 Hz |
| EdgePace [mei2026edgepace] | Memory counters and deadlines | Risk- and slack-based admission |
| LEGO [zhao2026lego] | Rendering headroom | Headroom-maximising partitioning |
| GPUSched [kang2026gpusched] | Queue delay of empty kernels (secondary source) | Placement in idle intervals |

Two designs are directly useful. TGS shows that a simple controller can harvest spare capacity without application knowledge. Sereno shows that a background runtime can infer contention from its own timing, which would let FrameShift operate when ETW access is unavailable. Whether that signal carries over to a time-sliced discrete GPU is an **[unverified hypothesis]**.

ARGUS samples at 1 Hz. **[Engineering assumption]** That is suited to scene-level change, not single-frame spikes. FrameShift should separate a slow budget controller from fast per-unit admission.

## 5. Static baselines have been weak

Sereno compares against a 50% duty cycle and a cap near 50% frequency, each described at one setting, and reports 2.5x their throughput [xin2026sereno]. No tuned static baseline was found in ARGUS or in the LEGO Windows harness. The full LEGO and GPUSched papers were not available, so this observation does not extend to them.

This matters because any adaptive method can beat a poorly chosen constant. **[Unverified hypothesis]** With a steady foreground load, a tuned constant should be close to optimal, so adaptation should help mainly when load varies. The comparison must sweep the static settings and compare at matched throughput.

## 6. Cooperative integration has better information

NVIGI and CUDA in Graphics let compute run beside graphics with driver-level priority modes, but the documented path uses the game's D3D12 queue. LEGO modifies engine components. Both have information that an external process lacks, such as frame boundaries and pending render work.

**[Engineering assumption]** Where a developer can integrate one of these, that is likely the better choice. FrameShift addresses the remaining case, where the foreground cannot be changed.

NVIDIA's authors state that automatic co-scheduling of two demanding workloads needs a dedicated scheduler and leave it out of scope [ukarande2026client]. Hardware is also moving in this direction: NVIDIA describes a programmable context scheduler in Blackwell.

## 7. Memory is a precondition for timing control

FlexGen and PagedAttention improve memory use for batch and server workloads [sheng2023flexgen; kwon2023pagedattention]. ConServe checkpoints KV state incrementally so that memory can be reclaimed quickly [qiao2024conserve]. NVIDIA's result suggests a poor VRAM budget can dominate frame time [ukarande2026client].

**[Engineering assumption]** Pacing cannot compensate for eviction. Timing experiments should first confirm that both processes fit in their memory budgets, and pressure should be studied as a separate factor.

## 8. Prediction must beat simple forecasts

An online model reports 4.2% mean error for frame time on integrated GPUs [gupta2018online]. TimeGraph used command cost prediction [kato2011timegraph]. Mean error can hide failure on long frames, which determine p99. Sereno's authors prefer reactive sensing on the grounds that foreground bursts are hard to predict from outside [xin2026sereno]. FrameShift should compare any predictor with last-value and moving-average forecasts, scored on tail error and on the resulting frame times.

## Conclusions for design

1. Tune the static throttle as carefully as the controller, and report the whole trade-off curve.
2. Bound work-unit duration and queue depth; do not rely on priority or preemption.
3. Handle VRAM admission before pacing.
4. Test low-cost alternatives first: GPU process priority class, HAGS on and off, and a CIG context on a private queue.
5. Use present or display intervals from an independent tool as the outcome.
6. Treat prefill and decode as separate workloads.
