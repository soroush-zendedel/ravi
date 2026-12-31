# Multimodal inference

`src/multimodal/` implements image and audio model loading, preprocessing, and inference for prepared GGUF model and projector files. Its runtime library is `mtmd`; the CLI and HTTP server use this library for supported multimodal requests.

Model preparation is external to Ravi. Use an external GGUF-compatible tool to prepare model and `mmproj` files, then pass them to Ravi. See [multimodal model runtime guidance](../../docs/multimodal.md) and the model-specific pages in `docs/multimodal/`.

Relevant regression coverage is registered in `tests/CMakeLists.txt`; multimodal executables include `llama-mtmd-cli` and the server.
