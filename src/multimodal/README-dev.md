# Multimodal runtime development

`src/multimodal/` owns image and audio model loading, input processing, and inference for prepared GGUF model and projector files. Model conversion and artifact preparation are external to Ravi.

The multimodal runtime is built as `mtmd` and used by the `llama-mtmd-cli` and headless server targets. Add architecture-specific runtime behavior in `src/multimodal/models/` and add model-free or synthetic-GGUF regression coverage under `tests/`.
