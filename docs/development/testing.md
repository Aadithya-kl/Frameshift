# Testing

| Suite | Needs | Covers |
|---|---|---|
| `core` | nothing | statistics, frame tracking, predictors, settings, every policy in simulation |
| `inference` | NVIDIA GPU and a model | token-exact output, cancellation, limits, repeated loading, compute results |
| `platform` | Windows | process observation, channel, runtime loop with a fake backend |
| `tests/python` | Python, NumPy | benchmark metrics and statistics, Python API against a stand-in program |

```powershell
$env:FRAMESHIFT_TEST_MODEL = 'C:\models\tinyllama-q4.tinf'
./scripts/build.ps1 -Preset gpu -Test
$env:FRAMESHIFT_EXE = "$env:USERPROFILE\fs-build\gpu\bin\frameshift.exe"
python -m unittest discover -s tests/python
```

Without `FRAMESHIFT_TEST_MODEL` the inference suite is reported as skipped, as is the
Python test that starts the real program. Hosted CI has
no NVIDIA GPU, so it runs everything except that suite.

Simulated results show that a policy behaves sensibly. They are never quoted as
performance.
