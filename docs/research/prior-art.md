# Prior art

All sources accessed 2026-12-25 unless stated. FrameShift has produced no results cited here.

## Labels and evidence depth

- **[Fact]** Documented behaviour in official documentation or source repositories.
- **[Claim]** Result or property reported by the authors or vendor; not reproduced here.
- **[Assumption]** Engineering judgement made for FrameShift.
- **[Hypothesis]** Untested; see `research-questions.md`.

Evidence depth: **F** = relevant sections of the full text or documentation read; **A** = abstract or landing page only; **S** = known only through a secondary source or search extract; **M** = bibliographic metadata only.

## Summary

| System | Unmodified foreground | Windows + discrete NVIDIA | Feedback or prediction from the foreground | Depth |
|---|---|---|---|---|
| NVIGI / CUDA in Graphics | No, needs the game's D3D12 queue | Yes | No, a mode hint set by the application | F |
| Atelico | No, in-process engine | Yes | Not documented | A |
| LEGO (HPCA 2026) | No, scheduler replaces UE4 components | Yes (RTX 4090 reported) | Yes, rendering headroom | S + repository README |
| LEGO-working (third-party port) | No, engine edits | Yes | Yes, frame and fence state | F (README) |
| GPUSched (PerCom 2026) | Appears so | No, mobile GPU | Yes, queue-delay probe | S |
| ARGUS (2026 preprint) | Yes | No, Galaxy S25 and Jetson | Yes, foreground FPS at 1 Hz | F |
| Sereno (OSDI 2026) | Yes | No, mobile NPU | Yes, own subgraph latency | F |
| EdgePace (2026 preprint) | No, tasks publish deadlines | No, unified memory | Yes, PMU counters and deadlines | F |
| NVIDIA client xLM (MLSys 2026) | Yes | Yes | No, manual VRAM budget | F |
| TimeGraph (ATC 2011) | Yes | No, Linux open driver | Yes, command cost prediction | F (abstract, scope) |
| XSched (OSDI 2025) | Yes, for compute APIs | Yes, CUDA | Policy dependent | A + README |
| GamePause | Yes | Yes | Binary: game running or not | F (README) |

## 1. Direct overlap: LLM inference beside rendering

### LEGO
- **URL:** https://github.com/sjtu-epcc/LEGO ; https://doi.org/10.1109/HPCA68181.2026.11408477
- **Date:** HPCA, January 2026; repository last pushed 2026-01-10.
- **Mechanism:** [Claim] A layer-skipping adaptor combined with a scheduler that partitions inference to fit rendering headroom.
- **Requirements:** [Fact] The repository README specifies Unreal Engine 4 with DirectX 12, replacement of engine scheduling components, and a modified llama.cpp frontend loaded as a dynamic library. It states that a port needs exposed frame boundaries and inference subtasks schedulable at layer granularity.
- **Demonstrated:** [Claim, S] Latency targets met on an RTX 4090, with up to 28.6% better headroom utilisation.
- **Limitations:** [Claim, via ARGUS] The adaptor is trained offline per game and model pair. [Fact] Published scripts are templates and need local modification. Skipping layers changes model output.
- **Overlap:** Very high. Layer-granular LLM scheduling into frame headroom on a gaming GPU is already published. FrameShift differs in having no engine access and in keeping full-depth inference.

### LEGO-working (third-party Windows harness)
- **URL:** https://github.com/DavidTarrab/LEGO-working
- **Date:** Created 2026-10-24, last pushed 2026-12-20.
- **Mechanism:** [Fact] Uses the llama.cpp evaluation callback as a cooperative checkpoint inside decode. Policies: unrestricted, inter-frame, intra-frame.
- **Requirements:** [Fact] Licensed UE 4.27.2 source, engine edits, CUDA 12.8, elevated PresentMon 1.5.2 capture. Validated on an RTX 5070 Ti 16 GB.
- **Demonstrated:** [Claim] One 20 s run per mode at a 60 FPS cap: unrestricted inference gave a 30.65 ms p99 frame interval against 17.44 ms for rendering only. Both gated modes returned to about 17.3 ms but missed all action deadlines.
- **Limitations:** [Fact] Its README describes a prototype, not a reproduction of the paper: no layer skipping, no headroom prediction, no statistical significance. CUDA graph replay is disabled, and a pause cannot interrupt a running kernel. No fixed duty-cycle baseline is listed.
- **Overlap:** The closest public code. Its test design, five modes on shared QPC time with rotated order, is a useful reference.

### GPUSched
- **URL:** https://doi.org/10.1109/PerCom67906.2026.11524458
- **Date:** PerCom, March 2026.
- **Mechanism:** [Claim, via ARGUS] Estimates foreground render completion from the queueing delay of zero-work OpenCL kernels, then places DNN chunks in the resulting idle intervals.
- **Requirements / limitations:** [Claim, via ARGUS] Mobile GPU. In the ARGUS evaluation, a reimplementation raised LLM time between tokens to 2.64-3.49x that of llama.cpp.
- **Overlap:** High. Appears to be graphics-aware chunk scheduling without application cooperation. **The full paper was not opened and should be read before any novelty statement is published.**

### ARGUS
- **URL:** https://arxiv.org/abs/2612.27983
- **Date:** 17 December 2026 (preprint).
- **Mechanism:** [Claim] A manager process polls resources and foreground FPS at 1 Hz, with hysteresis. Actions include KV-cache compression, GPU yield, decode delay and CPU offload. Its published Galaxy S25 policy climbs a ladder of yield frequencies and per-token pauses and derives target FPS from periods when the engine is idle.
- **Requirements:** Android phone or Jetson; per-platform rules.
- **Demonstrated:** [Claim] Co-runner performance held at 95.6% or more of standalone; llama.cpp fell to 41.9% in PUBG Mobile at 8K context.
- **Limitations:** [Claim] Compression can alter output quality; rules need per-platform tuning. The paper as read reports FPS, and no tuned static-throttle baseline was found.
- **Overlap:** High. FPS-feedback pacing of a local LLM beside an unmodified game exists on mobile.

### Sereno
- **URL:** https://www.usenix.org/system/files/osdi26-xin.pdf
- **Date:** OSDI, 2026, pp. 2299-2318.
- **Mechanism:** [Claim] Infers contention from the relative slowdown of its own calibrated subgraphs. A PI controller with hysteresis drives draft preemption, batch selection and 1-2 ms sleeps between 5-8 ms subgraphs. A token bucket prevents starvation.
- **Requirements:** Mobile NPU, speculative decoding and a draft model.
- **Demonstrated:** [Claim] Jank reduced 58.5% on average against PowerServe. Reported 2.5x the throughput of two static strategies: a 50% duty-cycle sleep and a cap at roughly 50% NPU frequency.
- **Limitations:** [Claim] The authors note that discrete-GPU laptops differ because inference and rendering may use separate memory. Each static strategy is described at one setting, so the comparison is not against a tuned static frontier.
- **Overlap:** High in control design, low in platform. Provides a probe signal that needs no foreground telemetry.

### EdgePace
- **URL:** https://arxiv.org/abs/2610.37307
- **Date:** 27 October 2026; v4 15 December 2026 (preprint).
- **Mechanism:** [Claim] Safe sublayer suspension points in prefill and decode, foreground demand and stall counters, and scheduling by deadline slack and output freshness.
- **Requirements:** Unified memory; foreground producers publish releases and deadlines.
- **Demonstrated:** [Claim] Deadline misses reduced by 24.1-96.1% while retaining 64.9-98.5% of throughput.
- **Limitations:** Targets sensor pipelines rather than games; needs CPU performance counters.
- **Overlap:** High for the work-unit mechanism, low for platform and telemetry.

### NVIDIA client xLM inference
- **URL:** https://arxiv.org/abs/2604.26334
- **Date:** MLSys 2026, industry track.
- **Mechanism:** [Claim] Pipelined sharding runs a model within a chosen VRAM budget.
- **Demonstrated:** [Claim] Qwen3-30B beside Cyberpunk 2077 on Windows 11 as separate processes. Excessive LLM memory pushes game assets to system memory, lengthens frames, and also starves the LLM because slow graphics calls preempt poorly. A middle budget gives good results for both.
- **Limitations:** [Claim] The best budget was found manually. Compute was time-sliced, not concurrent. Automatic co-scheduling was declared out of scope.
- **Overlap:** The same deployment shape as FrameShift, addressing memory rather than time. Identifies the scheduling problem as open work.

### HeteroInfer
- **URL:** https://doi.org/10.1145/3731569.3764808 ; https://arxiv.org/abs/2501.14794
- **Date:** SOSP, October 2025.
- **Mechanism:** GPU-NPU partitioning on a mobile SoC.
- **Demonstrated:** [Claim] GPU-only inference dropped a mobile game to zero FPS in prefill and 46 FPS in decode; the hybrid modes did not reduce FPS.
- **Limitations:** Requires a capable NPU and unified memory.
- **Overlap:** Motivation, and evidence that prefill and decode need separate treatment.

### Heimdall
- **URL:** https://doi.org/10.1145/3372224.3419192
- **Date:** MobiCom, September 2020.
- **Mechanism:** [Claim, S] Splits DNNs into smaller units and coordinates them with rendering on mobile GPUs for augmented reality.
- **Limitations:** Full text could not be opened.
- **Overlap:** Early precedent for splitting inference around rendering.

### Atelico AI Engine
- **URL:** https://atelico-docs.pages.dev/docs/
- **Date:** Undated page.
- **Mechanism:** [Claim] Three priority modes (graphics, balanced, compute), plus NVIDIA Compute-in-Graphics where the driver supports it. Press material names a proprietary Compute Graphics Scheduler.
- **Requirements:** [Fact] The engine embeds in the game process through its SDKs; a separate HTTP server is also offered.
- **Limitations:** No scheduler internals or frame-time benchmark were found. The GamesBeat interview returned HTTP 403.
- **Overlap:** Same goal, for cooperating applications.

### GamePause
- **URL:** https://github.com/Vkuparin/gamepause-for-local-ai
- **Date:** Created 2026-10-03, last pushed 2026-12-23.
- **Mechanism:** [Fact] A Windows tray application that unloads local models when a game starts and restores them afterwards.
- **Limitations:** [Fact] Waits for an active generation to finish; in-memory caches are lost.
- **Overlap:** The practical alternative FrameShift must beat: pausing gives zero background throughput and minimal interference.

## 2. NVIDIA and Windows platform mechanisms

### NVIGI GPU scheduling and CUDA in Graphics (CIG)
- **URLs:** https://docs.nvidia.com/nvigi-sdk/1.7.0/docs/nvigi_core/docs/GpuSchedulingForAI.html ; https://docs.nvidia.com/cuda/cuda-driver-api/group__CUDA__CTX.html ; https://docs.nvidia.com/nvigi-sdk/1.6.0/docs/nvigi_core/docs/llamacpp_CIG_patch.html ; https://docs.nvidia.com/deeplearning/tensorrt-rtx/latest/inference-library/compute-graphics.html
- **Date:** NVIGI 1.7.0 page updated 2026-08-14; CIG patch page updated 2026-05-22.
- **Mechanism:** [Fact] A CIG context is created against a D3D12 command queue. NVIGI offers modes that prioritise graphics, prioritise compute, or balance; Balance is its default. Plain CUDA defaults to prioritising compute. The modes are hints.
- **Requirements:** [Fact] Driver 575.00 for CUDA beside D3D12 with settable priority. HAGS is required for CUDA on Windows 11. TensorRT-RTX documentation excludes Turing and sets a 48 KiB shared-memory limit on Ampere and Ada.
- **Demonstrated:** [Fact] NVIDIA publishes a patch that initialises CIG in llama-bench from a D3D device and tags launches as foreground, background, or background with throttle.
- **Limitations:** [Fact] Incompatible with compute-only CUDA contexts, CUDA virtual memory and `cudaMallocAsync`. NVIGI integration needs the game's graphics queue. The documentation advises comparing total frame time with AI on and off instead of relying on GPU event timers.
- **Overlap:** The strongest option for cooperating games. [Hypothesis] A CIG context built on FrameShift's own D3D12 queue might receive favourable treatment beside a separate process. No source consulted documents this cross-process case.

### CUDA stream priorities
- **URLs:** https://docs.nvidia.com/cuda/cuda-runtime-api/group__CUDART__STREAM.html (13.5) ; https://docs.nvidia.com/cuda/cuda-programming-guide/03-advanced/advanced-host-programming.html
- **Mechanism:** [Fact] A hint that favours pending higher-priority work.
- **Limitations:** [Fact] Running work is not preempted, there is no ordering guarantee, and host-device copies are unaffected. A search extract of the CUDA 9.0 archive (page not opened) said higher-priority work may preempt; current wording says the opposite, so use the current text.
- **Overlap:** [Assumption] Orders work within FrameShift only; not a means of yielding to another process.

### CUDA Graphs
- **URL:** https://docs.nvidia.com/cuda/cuda-programming-guide/04-special-topics/cuda-graphs.html
- **Mechanism:** [Fact] Define and instantiate once, then launch repeatedly with lower CPU cost. Parameters can be updated and nodes disabled.
- **Limitations:** [Fact] Scheduling inside a graph is left to CUDA; the portion of the page read describes no pause or per-node priority control.
- **Overlap:** [Assumption] Use one graph per layer group, not one per token, so each launch remains a control point. ConServe reports that per-layer graphs suit its safepoints.

### WDDM preemption
- **URLs:** https://learn.microsoft.com/en-us/windows-hardware/drivers/display/gpu-preemption (updated 2025-07-18) ; https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmdt/ne-d3dkmdt-_d3dkmdt_compute_preemption_granularity (updated 2024-02-22)
- **Mechanism:** [Fact] Since WDDM 1.2 the OS issues preemption requests before starting timeout recovery. Drivers report a compute granularity from none, through DMA buffer and dispatch, to thread and shader boundaries.
- **Limitations:** [Fact] If long packets cannot be preempted, high-priority work such as desktop composition is delayed and may glitch. The model describes capability, not latency.
- **Overlap:** The granularity reported by the target driver is unknown and must be measured.

### Hardware-accelerated GPU scheduling (HAGS)
- **URL:** https://devblogs.microsoft.com/directx/hardware-accelerated-gpu-scheduling/
- **Date:** 2020-06-30.
- **Mechanism:** [Fact] Moves quantum management and context switching to a GPU-side processor; Windows still sets priority among contexts.
- **Requirements:** [Fact] WDDM 2.7 driver and supporting GPU.
- **Limitations:** [Fact] PresentMon warns that its GPU timing metrics may read high with hardware scheduling.
- **Overlap:** An experimental factor to record and, where possible, vary.

### GPU process priority class
- **URL:** https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/nf-d3dkmthk-d3dkmtsetprocessschedulingpriorityclass (updated 2024-02-22)
- **Mechanism:** [Fact] Sets a process's GPU scheduling priority class.
- **Limitations:** The page does not say how CUDA contexts respond, and no such source was found.
- **Overlap:** A one-call baseline that could remove the need for much of FrameShift. Test it early.

### AI Management Processor
- **URL:** https://www.nvidia.com/content/dam/en-zz/Solutions/design-visualization/quadro-product-literature/pdf/NVIDIA-RTX-Blackwell-PRO-GPU-Architecture-v1_1.pdf
- **Date:** Not confirmed.
- **Mechanism:** [Claim] A RISC-V context scheduler in Blackwell that matches the HAGS model.
- **Limitations:** Described for Blackwell; the target RTX 3050 is an earlier generation.
- **Overlap:** May reduce the value of user-space pacing on newer hardware.

### Video memory budgets
- **URLs:** https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_4/ns-dxgi1_4-dxgi_query_video_memory_info ; https://learn.microsoft.com/en-us/windows-hardware/drivers/display/process-residency-budgets (updated 2025-07-18)
- **Mechanism:** [Fact] Each process receives a changing residency budget. Exceeding it may cause stutter or performance penalties.
- **Overlap:** Budget and usage should be logged in every trial and used as an admission limit.

## 3. Measurement tools

### Intel PresentMon
- **URLs:** https://raw.githubusercontent.com/GameTechDev/PresentMon/main/README.md ; https://raw.githubusercontent.com/GameTechDev/PresentMon/main/README-ConsoleApplication.md
- **Mechanism:** [Fact] ETW-based frame analysis for DirectX, OpenGL and Vulkan, provided as a library, console application, service with API, and capture GUI.
- **Requirements:** [Fact] Membership of the Performance Log Users group; otherwise session start may fail with access denied. Without administrator rights, some processes appear as unknown and cannot be targeted by name.
- **Limitations:** [Fact] Less accurate CPU metrics for OpenGL and Vulkan; GPU timing may read high under hardware scheduling.
- **Overlap:** Independent measurement source and candidate control input. [Assumption] Use present and display intervals as primary outcomes, not GPU busy time.

### Nsight Systems
- **URL:** https://docs.nvidia.com/nsight-systems/UserGuide/index.html (v2026.6; first part of the guide read)
- **Mechanism:** [Fact] Can trace CUDA, D3D12 and WDDM, including hardware scheduling queues as additional events.
- **Requirements:** [Fact] The Windows CLI must run as administrator.
- **Limitations:** [Fact] Several options carry significant overhead.
- **Overlap:** Diagnosis in separate runs, never during scored trials.

## 4. LLM runtimes and memory management

### llama.cpp
- **URL:** https://raw.githubusercontent.com/ggml-org/llama.cpp/master/tools/server/README.md
- **Mechanism:** [Fact] Partial layer offload, automatic fitting to device memory with a default 1024 MiB margin, KV cache type and placement controls, and CPU thread priority.
- **Limitations:** No option for pacing GPU work around another application was found in the portion read.
- **Overlap:** Unmanaged baseline, and a possible backend through its evaluation callback.

### vLLM / PagedAttention
- **URLs:** https://arxiv.org/abs/2309.06180 ; https://docs.vllm.ai/en/latest/getting_started/installation/index.html
- **Date:** SOSP 2023.
- **Mechanism:** [Claim] Pages the KV cache to limit fragmentation; 2-4x throughput over contemporary servers.
- **Limitations:** The installation page does not list Windows. Gains come mainly from batching many requests.
- **Overlap:** Low. A single background request gains little from paging [Assumption].

### FlexGen
- **URL:** https://arxiv.org/abs/2303.06865
- **Date:** March 2023, revised June 2023.
- **Mechanism:** [Claim] Places weights, activations and cache across GPU, CPU and disk using linear programming; 4-bit compression.
- **Limitations:** Aimed at latency-tolerant batches. Relies on transfers over PCIe, which FrameShift would share with the game [Assumption].
- **Overlap:** Offload techniques, not co-scheduling.

### ConServe
- **URLs:** https://arxiv.org/abs/2410.01228 ; https://web.cs.ucla.edu/~harryxu/papers/conserve-icml26.pdf
- **Date:** October 2024; v2 September 2025.
- **Mechanism:** [Claim] Token-level scheduling, layer-boundary safepoints, and incremental KV checkpointing.
- **Demonstrated:** [Claim] About 20 microseconds per safepoint, against several milliseconds per layer in its setting.
- **Limitations:** Both workloads are LLM requests inside one engine on server GPUs.
- **Overlap:** Direct precedent for layer-wise yielding.

## 5. GPU sharing and real-time scheduling

| System | URL | Venue | Mechanism | Limitation relative to FrameShift | Depth |
|---|---|---|---|---|---|
| TimeGraph | https://www.usenix.org/conference/usenixatc11/timegraph-gpu-scheduling-real-time-multi-tasking-environments | ATC 2011 | [Claim] Driver-level command scheduling with priorities, reservations and cost prediction; protected frame rates of OpenGL programs | Built on the open Nouveau driver under Linux | F |
| Gdev | https://www.usenix.org/conference/atc12/technical-sessions/presentation/kato | ATC 2012 | [Claim] OS-level GPU management and virtual GPUs | Linux, OS-level | A |
| GPUSync | https://doi.org/10.1109/RTSS.2013.12 | RTSS 2013 | [Claim] Real-time locking protocols around closed drivers; chunked copies | Cooperating tasks on a real-time Linux | F (parts) |
| EffiSha | https://doi.org/10.1145/3018743.3018748 | PPoPP 2017 | [Claim, S] Software-only preemptive kernel scheduling | Kernel transformation | S |
| FLEP | https://doi.org/10.1145/3037697.3037742 | ASPLOS 2017 | [Claim, S] Temporal and spatial kernel preemption | Kernel transformation | S |
| REEF | https://www.usenix.org/conference/osdi22/presentation/han | OSDI 2022 | [Claim] Kills and restores idempotent kernels; pads real-time kernels | Main system on an AMD GPU; restricted NVIDIA port | A |
| TGS | https://www.usenix.org/conference/nsdi23/presentation/wu | NSDI 2023 | [Claim] AIMD control of opportunistic kernel launches from production kernel arrival rate | Containers and training; intercepts both jobs | F (parts) |
| Orion | https://doi.org/10.1145/3627703.3629578 | EuroSys 2024 | [Claim, S] Interference-aware operator scheduling for several clients | Intercepts all clients | S |
| XSched | https://www.usenix.org/conference/osdi25/presentation/shen-weihang ; https://gitee.com/openeuler/xsched | OSDI 2025 | [Claim] Preemptible command queue over ten accelerators | README lists Windows validation (August 2025) but only its first preemption level as complete for Ampere | A |
| GPreempt | https://www.usenix.org/node/308445 | ATC 2025 | [Claim] Timeslice-based yield, about 40 microseconds | Co-located compute tasks; Windows not mentioned in the abstract | A |
| Hummingbird | https://arxiv.org/abs/2601.04071 | arXiv, January 2026 | [Claim] Microsecond-scale preemption and idle harvesting on closed GPUs | Tested on compute workloads per the abstract | A |

[Assumption] Systems that depend on driver changes, or on intercepting the foreground application, are outside FrameShift's constraint of controlling only its own work.

## 6. Frame-time prediction

### Online GPU frame-time model
- **URL:** https://arxiv.org/abs/2003.11740
- **Date:** IEEE Transactions on Computers, December 2018; arXiv March 2020.
- **Mechanism:** [Claim] Adaptive runtime model with no offline characterisation; 4.2% mean absolute percentage error for frame time.
- **Limitations:** Integrated GPUs and power management. Mean error does not describe accuracy on rare long frames.
- **Overlap:** Candidate predictor to compare with last-value and moving-average forecasts.
