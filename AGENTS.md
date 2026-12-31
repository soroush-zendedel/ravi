# Ravi development guidance

Ravi is independently maintained as a Linux x86_64 CPU-only inference engine derived from llama.cpp. Keep existing attribution, copyright notices, licenses, and third-party requirements.

Ravi loads and executes prepared GGUF models. Conversion, quantization, and other model preparation happen outside the repository. Do not add implicit network downloads to builds or ordinary tests.

Keep changes narrowly scoped. Reuse validation results when affected code is unchanged, and use targeted regression tests for compatibility. Avoid unnecessary dependencies and generated tracked files.

## Source map

- Inference, GGUF loading, model execution: `src/inference/`
- CPU kernels and runtime dispatch: `src/ggml/`
- Sampling and shared chat behavior: `src/common/`
- CLI: `src/cli/`
- HTTP server: `src/server/`
- Image and audio inference: `src/multimodal/`
- Afsun output: `plugins/output/afsun/`
- Regression tests and CTest registration: `tests/`
- Build configuration: `CMakeLists.txt`, `CMakePresets.json`, and `src/ggml/CMakeLists.txt`

## User-facing interface consistency

- Implement each capability once in shared core logic.
- CLI and TUI use the same configuration validation, state transitions, and effective settings.
- When a user-facing setting changes, check only its relevant CLI/TUI entry points.
- Update affected TUI controls and state refresh behavior when a TUI exists.
- Do not require a TUI control for purely internal changes.
- Add focused tests for changed interface behavior when appropriate.
- If the TUI does not exist yet, document this interface requirement for its implementation stage.
