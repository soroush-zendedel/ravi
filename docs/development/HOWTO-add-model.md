# Add runtime support for a GGUF model architecture

Ravi's model boundary is a prepared GGUF file. Model conversion and weight preparation belong to external tools; Ravi implements loading and inference for the resulting format.

For a new runtime architecture:

1. Add model metadata and tensor loading support in `src/inference/`.
2. Build the inference graph using the existing GGML operations and preserve CPU dispatch behavior.
3. Add multimodal runtime support under `src/multimodal/` when the architecture needs image or audio inputs.
4. Add model-free loader and inference regression cases in `tests/`, following `test-llama-archs.cpp` and `test-llama-context.cpp`.
5. Validate with a prepared GGUF fixture and the relevant Quick tests.

Keep GGUF metadata and tensor names compatible with existing published models. Do not add model conversion logic or external preparation dependencies to Ravi.
