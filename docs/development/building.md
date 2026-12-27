# Building

## Requirements

- Windows 10 or 11, x64
- Visual Studio 2022 Build Tools with the C++ workload (includes CMake and Ninja)
- For inference: an NVIDIA GPU and the CUDA Toolkit. Developed with 13.5.
- Internet access on the first build. tinyinfer, Dear ImGui and ImPlot are fetched at
  pinned commits.

## Build

```powershell
./scripts/build.ps1 -Preset gpu -Test
```

`-Preset cpu` leaves out CUDA. Binaries go to `%USERPROFILE%\fs-build\<preset>\bin`,
outside the source tree, because synchronised folders such as OneDrive lock files during
a build.

The `gpu` preset targets RTX 30 cards. For others, set `CMAKE_CUDA_ARCHITECTURES`, for
example `89` for RTX 40.

The hardware-independent core also builds on Linux:

```sh
cmake -S . -B build -DFRAMESHIFT_CUDA=OFF && cmake --build build && ctest --test-dir build
```

## Package

```powershell
cpack --config "$env:USERPROFILE\fs-build\gpu\CPackConfig.cmake" -B "$env:USERPROFILE\fs-build"
```

This writes a ZIP with the programs, the documentation and the licences of everything
linked into them. It contains no model. The programs need the Microsoft Visual C++
Redistributable.

The compilers store the build path in the programs. Before sharing a package, build it from
a clone in a folder whose path contains no personal name, with `USERPROFILE` set to that
folder for the build.

## Model file

FrameShift reads tinyinfer's `.tinf` format. To convert TinyLlama-1.1B-Chat (Apache-2.0),
follow the quick start in the
[tinyinfer README](https://github.com/Aadithya-kl/tinyinfer#readme) and choose 4-bit
quantization. The result is about 640 MB.
