# FrameShift

Runs local LLM inference beside a GPU application on Windows while watching, from
outside, when that application's frames need the GPU.

**Status: early development.** The scheduler, telemetry and inference backend work on
one machine (RTX 3050 6 GB Laptop). Controlled measurements are in progress and no
performance claims are made yet.

- Inference is split into groups of transformer layers of about 0.4 ms each.
- Foreground frames are observed through per-process GPU queue counters. This needs no
  administrator rights, injection or change to the application.
- Eight policies, from unrestricted to gap-aware, decide when the next group may run.

Build with `scripts/build.ps1 -Preset gpu -Test` (Visual Studio 2022 Build Tools, CUDA
Toolkit) or `-Preset cpu` for the hardware-independent part.

Licensed under [MIT](LICENSE). See [THIRD_PARTY.md](THIRD_PARTY.md) and
[docs/research](docs/research) for prior work.
