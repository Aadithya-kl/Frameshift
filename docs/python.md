# Python API

```python
import frameshift

with frameshift.Runtime("tinyllama-q4.tinf", process="game.exe", target_fps=60) as runtime:
    for piece in runtime.generate("Explain GPU scheduling."):
        print(piece, end="", flush=True)
    print(runtime.metrics())
```

Install with `pip install ./python`. Set `FRAMESHIFT_EXE` to the path of
`frameshift.exe`, or pass `executable=`.

- `Runtime(model, *, target_fps=60, policy="hybrid", process=None, executable=None, **settings)`.
  Every command line setting works as a keyword with underscores, such as
  `layers_per_unit=4`. `frameshift config list` prints them.
- `generate(prompt)` yields text. Read each reply to its end before the next prompt; to
  abandon one, call `stop()`.
- `metrics()` returns measurements since the start. A value that could not be measured is
  `None`.
- Failures raise `FrameShiftError` with the program's own message.

## Protocol

Other languages can start `frameshift serve --json true --model FILE` and use the same
protocol. Write one prompt per line, with `\n` for a newline and `\\` for a backslash.
Each output line is an object with an `event`:

| Event | Fields |
|---|---|
| `ready` | |
| `text` | `text` |
| `error` | `message`; `done` follows |
| `done` | `tokens`, `session` (metrics) |
| `closed` | `session` |

Closing standard input ends the session after the current reply. Diagnostics go to
standard error.
