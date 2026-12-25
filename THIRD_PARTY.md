# Third-party components

| Component | Licence | Use |
|---|---|---|
| [tinyinfer](https://github.com/Aadithya-kl/tinyinfer) | MIT, © 2026 Aadithya | Model file reader, tokenizer and CUDA kernels, fetched at a pinned commit. `src/inference/language_backend.cu` is derived from its `gpu_engine.cu`. |
| [Dear ImGui](https://github.com/ocornut/imgui) 1.93.1 | MIT, © Omar Cornut | Dashboard and demo interface, fetched at build time. |
| [ImPlot](https://github.com/epezent/implot) 1.1 | MIT, © Evan Pezent | Charts in the dashboard and demo, fetched at build time. |
| NVIDIA CUDA runtime | NVIDIA CUDA Toolkit EULA | Linked statically by GPU builds. Not redistributed in this repository. |
| Windows SDK | Microsoft SDK licence | Headers and import libraries. |

Model weights are not part of this repository. TinyLlama-1.1B-Chat, used in the
experiments, is published by its authors under Apache-2.0.
