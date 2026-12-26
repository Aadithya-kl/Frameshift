# Novelty analysis

Search date: 2026-12-25. This is not an exhaustive or patent search. FrameShift should make no "first" claim on this basis.

## Already exists

| Idea | Precedent | Status |
|---|---|---|
| LLM inference and game rendering sharing one gaming GPU | LEGO, NVIGI, Atelico | Published or shipping |
| Splitting inference at layer boundaries in order to yield | ConServe, LEGO; finer in EdgePace | Published |
| Fitting inference into rendering headroom | LEGO; GPUSched on mobile (secondary source) | Published |
| Feedback control of background LLM work for foreground smoothness | Sereno, ARGUS | Published, mobile |
| Using foreground FPS to pace an LLM beside an unmodified game | ARGUS | Preprint, mobile |
| Inferring contention from the runtime's own timing | Sereno; GPUSched queue probe (secondary source) | Published, mobile |
| Adaptive rate control of opportunistic GPU work | TGS | Published, data centre |
| Protecting frame rates from competing GPU work | TimeGraph, 2011 | Published, Linux driver |
| User-space preemptive scheduling of CUDA on Windows | XSched | Open source per its README |
| Windows co-run of an LLM and an unmodified commercial game | NVIDIA client xLM study | Published, manual VRAM budget |
| Windows cooperative scheduling harness with PresentMon | LEGO-working | Open source, engine modified |
| Automatically stopping local AI when a game starts | GamePause | Open source |

None of FrameShift's individual mechanisms can be presented as new.

## Possible narrow gap

**[Unverified hypothesis]** No source found combines all of the following:

1. Windows under WDDM with a discrete NVIDIA GPU.
2. A foreground application that is neither modified nor linked to the runtime.
3. Fine-grained pacing of full-depth LLM inference, without layer skipping or cache eviction.
4. Adaptive control from external frame telemetry or the runtime's own timing.
5. Comparison with a swept static throttle at matched throughput, scored on tail frame times.

Item 5 is the most defensible contribution, because it is useful whichever way the result falls. Items 1-4 describe a combination of known techniques on a platform with less published evidence. That is engineering and measurement work, not a new scheduling principle.

## What could close the gap

- **The full LEGO paper.** Only the repository, metadata and secondary descriptions were available. It may include a static or external-process baseline.
- **The full GPUSched paper.** Its approach may already cover items 2-4 on mobile GPUs.
- **LEGO-working.** Active in December 2026 and already has an external-server contention baseline. It could add external pacing at any time.
- **NVIDIA.** The llama.cpp CIG patch already labels work as background or background with throttle. If this is effective across processes, much of the practical need disappears.
- **Unindexed work.** Commercial overlays, driver features, patents and non-English publications were not searched systematically.

## Factors that weaken the case

- Cooperative systems see frame boundaries and pending render work. FrameShift sees only that GPU work has been queued, up to about half a millisecond late, and never what is about to come.
- FrameShift cannot interrupt a running kernel or control the foreground application.
- A tuned static throttle may be sufficient, especially with steady load.
- Results from one 6 GB laptop will not generalise without further hardware.
- Users who value games above all may prefer simply to pause inference.

## Wording guidance

Acceptable now:

> FrameShift is an experimental Windows runtime that paces its own LLM inference beside an unmodified GPU application. It studies whether adaptive pacing improves on a tuned static throttle at equal throughput.

Avoid:

- "First", "novel scheduler", "unique" or "breakthrough".
- "Zero impact" or "no frame drops".
- "Preempts" for what is cooperative yielding between work units.
- "Works with any game" before testing.
- Direct numerical comparison with LEGO, Sereno or ARGUS, whose hardware and workloads differ.

Acceptable only after H1 is supported on held-out applications: a statement of the measured difference, naming the GPU, driver, applications, throughput match and interval.

## Required before publication

1. Read the full LEGO and GPUSched papers.
2. Test the CIG private-queue baseline. Idle process priority has been measured; see the
   [results](../benchmarks/results.md).
3. Repeat this search and record the date.
