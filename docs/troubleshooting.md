# Troubleshooting

Start with `frameshift doctor --model FILE`.

| Symptom | Cause and remedy |
|---|---|
| `the target is not running or has not used this GPU` | On laptops an application may render on the integrated GPU. Choose the NVIDIA GPU for it in Windows graphics settings, or pass `--adapter`. |
| `Windows denies access to the target process` | It runs elevated or is protected. FrameShift does not work around this. Inference is held to its minimum share. |
| `GPU queue never drains, frames not separable` | The application saturates the GPU. A frame limit in the application gives gap scheduling something to use. |
| Very low tokens/s | The foreground leaves little GPU time, or the goal is infeasible. Look at the last decision in the dashboard. |
| `model needs about ... MiB` | Free GPU memory, lower `--context` or lower `--reserve-mb`. |
| `another FrameShift scheduler is already running` | Only one can publish to the dashboard. `run` continues without a live view; `serve` stops. |
| `LNK1168: cannot open ... for writing` | A program from the last build is still running. |
| Frames are faster with inference than without | An idle GPU lowers its clocks. See [methodology](benchmarks/methodology.md). |
