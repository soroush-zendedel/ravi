# Source components

`inference/` contains the GGUF inference runtime and model implementations. `ggml/` supplies tensor operations and CPU kernels; `common/` provides shared sampling, chat, and utility code. `cli/` contains the terminal application and generation loop, `server/` the headless HTTP API, and `multimodal/` image and audio model support.

Build integration is owned by the repository root CMake project. CLI and server regression tests live in `tests/`; Afsun adapter tests are registered by `cli/`.
