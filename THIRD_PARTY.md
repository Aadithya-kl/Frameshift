# Third-party components

| Component | Licence | Use |
|---|---|---|
| [tinyinfer](https://github.com/Aadithya-kl/tinyinfer) | MIT, © 2026 Aadithya | Model file reader, tokenizer and CUDA kernels, fetched at a pinned commit. `src/inference/language_backend.cu` is derived from its `gpu_engine.cu`. |
| NVIDIA CUDA runtime | NVIDIA CUDA Toolkit EULA | Linked statically by GPU builds. Not redistributed in this repository. |
| Windows SDK | Microsoft SDK licence | Headers and import libraries. |

Model weights are not part of this repository. TinyLlama-1.1B-Chat, used in the
experiments, is published by its authors under Apache-2.0.
