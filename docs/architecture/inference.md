# Inference

The backend is derived from [tinyinfer](https://github.com/Aadithya-kl/tinyinfer), which
runs one decoding step as a single CUDA graph. FrameShift records one graph per group of
`layers-per-unit` transformer layers, plus one for the output head, and reuses the
kernels unchanged.

All state that crosses a group boundary (the residual stream and the key/value cache)
stays in GPU memory. Pausing between units therefore needs no saving or copying, and a
half-finished token can wait indefinitely.

## Correctness

`tests/inference_test.cpp` generates 96 tokens greedily with 1, 3 and 22 layers per unit,
submitted singly and in fours, and requires the same tokens as tinyinfer's own engine.
tinyinfer is in turn checked against a CPU implementation and Hugging Face in its own
repository. Cancelling halfway through a token must not change later output.

## Limits

- Decoding is greedy.
- The prompt is read one token at a time, as in tinyinfer, so long prompts are slow. The
  output head is skipped while reading.
- Supported models are those tinyinfer converts: Llama-style with 16, 8 or 4-bit weights.
- Precision and context never change at run time.
- tinyinfer's kernel launchers end the process on a CUDA error instead of throwing.

## Memory

Before loading, the backend compares the model size, cache and a reserve (`reserve-mb`,
512 by default) with free GPU memory and refuses to load if they do not fit.
