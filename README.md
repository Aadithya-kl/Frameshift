# FrameShift

**Runs a local language model beside a game or other GPU application on Windows, and fits
the model's work into the gaps between that application's frames.**

A language model on the same GPU as a game delays its frames. The simple cure is to
throttle the model. FrameShift asks a harder question: can a scheduler that only watches
from outside do better than a throttle that was *tuned well*?

[![Watch the explainer on YouTube: a clay fox and a robot stand behind the word FrameShift](docs/images/video.jpg)](https://www.youtube.com/watch?v=azTWyZxpYD4)

*The idea in under two minutes, on [YouTube](https://www.youtube.com/watch?v=azTWyZxpYD4).*

![Dashboard showing the GPU span of each frame, the scheduler's decisions and token rate](docs/images/dashboard.png)

## What we found

Two randomised experiments, 1020 trials (1008 valid) on one RTX 3050 laptop, every policy
compared with the best static setting **at the same inference throughput**:

- **With a frame limit: yes.** Running only in the gaps (`deadline`) cut the p99 frame
  response time by 0.4 to 0.9 ms in all four scenarios, in both experiments. Under changing
  load it missed 3.7% of frames, against 26.7% for a throttle of nearly equal speed.
- **Without a frame limit: no.** If the application fills the GPU there are no gaps, and no
  policy beat a plain throttle.
- **The safe default is a compromise.** `hybrid` always leaves inference a small share. A
  defect held it to two wins of four in the first experiment. Corrected, it won all four in
  the second, but under changing load it missed 14.4% of frames.
- **Changing only the amount brought little.** Feedback, PID and forecast control did not
  beat the throttle in the planned comparison.
- **Windows can do part of this alone.** Its idle GPU priority also beat the throttle in two
  scenarios in the first experiment and three in the second, but not near the frame
  deadline, and it did not reliably save missed frames.

![Trade-off between inference throughput and frame response](docs/images/tradeoff-second.png)

`deadline` and `hybrid` were the candidates named before the runs. Missed frames were a
planned outcome only in the second experiment, and the correction to `hybrid` was designed
on the changing-load scene. The rest is exploratory.
[Results](docs/benchmarks/results.md) ·
[Methodology](docs/benchmarks/methodology.md) ·
[Report](docs/research/report.md)

## How it works

```mermaid
flowchart LR
  A[Any GPU application<br/>unmodified] -->|GPU queue counters<br/>every 0.5 ms| B[Frame tracker]
  B --> C{Policy:<br/>is there room<br/>before the next frame?}
  C -->|yes| D[Run 2 to 8 model layers<br/>0.4 to 1.5 ms]
  C -->|no| E[Wait]
  D -->|measured cost| C
```

- **Small steps.** Work sent to a GPU cannot be recalled, so inference is cut into groups of
  layers. The output is identical to running whole tokens.
- **Watching from outside.** Windows counts each process's GPU packets. Reading them needs no
  administrator rights, injection or changes to the application.
- **Eight policies**, from none to gap-aware, behind one interface that a deterministic
  simulator shares.

More: [architecture](docs/architecture/overview.md), [scheduler](docs/architecture/scheduler.md),
[inference](docs/architecture/inference.md), [telemetry](docs/architecture/telemetry.md).

## Quick start

You need Windows 10 or 11, an NVIDIA GPU, Visual Studio 2022 Build Tools and the CUDA
Toolkit. Developed and tested only on an RTX 3050 Laptop with CUDA 13.5.

```powershell
git clone https://github.com/Aadithya-kl/Frameshift.git
cd Frameshift
./scripts/build.ps1 -Preset gpu -Test
```

[Convert a model](docs/development/building.md#model-file), then:

```powershell
$fs = "$env:USERPROFILE\fs-build\gpu\bin\frameshift.exe"
& $fs doctor --model tinyllama-q4.tinf         # what works on this computer
& $fs run --model tinyllama-q4.tinf --prompt "Tell me a story." --process game.exe --policy deadline --target-fps 60
```

From Python, after `pip install ./python` and with `FRAMESHIFT_EXE` set to the program's
path:

```python
import frameshift

with frameshift.Runtime("tinyllama-q4.tinf", process="game.exe", target_fps=60) as runtime:
    for piece in runtime.generate("Explain GPU scheduling."):
        print(piece, end="", flush=True)
```

See the [Python guide](docs/python.md) and [troubleshooting](docs/troubleshooting.md).

### Which policy?

| Situation | Policy |
|---|---|
| The application has a frame limit or V-sync | `deadline` |
| You do not know, or inference should always get a little time | `hybrid` (default) |
| The application always fills the GPU | `bucket --duty 0.1`, or pause inference |

`deadline` runs nothing if it finds no gap. `hybrid` always grants a small share, which costs
some smoothness under heavy load. On a full GPU even that is a trickle: a reply can take minutes.

## Demo

```powershell
./scripts/demo.ps1 -Model tinyllama-q4.tinf
```

A rendered character answers through the local model while the load moves between light,
heavy and sudden spikes. Switch policies and watch the frame graph.

![Demo with the character, policy buttons and frame-time graph](docs/images/demo.png)

## Compared with other work

| | Application must change | Platform | Paces by |
|---|---|---|---|
| **FrameShift** | no | Windows, NVIDIA | observed frame gaps |
| LEGO | yes, engine parts | Windows | rendering headroom |
| GPUSched | apparently not (paper not read in full) | phones | idle gaps inferred from queues |
| ARGUS, Sereno | no | mainly phones | frame rate, or own slowdown |
| GamePause | no | Windows | stopping inference while a game runs |
| NVIDIA Compute in Graphics | documented through the game's queue | Windows, NVIDIA | driver |
| Windows idle GPU priority | no | Windows | system |

The idea of fitting inference around rendering is not new; see
[prior art](docs/research/prior-art.md). The contribution is an implementation for
unmodified Windows applications and a comparison with a properly tuned throttle.
If you can change the application, integrating with its engine gives a scheduler better
information.

## Limits

- One computer, one model and one synthetic renderer were measured, plus a small check beside
  Microsoft Edge. Other hardware and commercial games are untested.
- Frames are seen when their GPU work finishes, not when the display shows them.
- Applications that always keep a frame queued leave no visible gap.
- Only models that tinyinfer can convert are supported, and prompts are read one token at a time.
- The counters come from an interface that Microsoft reserves and may change.

Next steps are in the [roadmap](ROADMAP.md).

## Contributing and licence

[Contributing](CONTRIBUTING.md) · [Testing](docs/development/testing.md) ·
[Decisions](DECISIONS.md) · [Security](SECURITY.md)

[MIT](LICENSE). Uses [tinyinfer](https://github.com/Aadithya-kl/tinyinfer), Dear ImGui and
ImPlot; see [third-party notices](THIRD_PARTY.md).
