# Ravi architecture

| Responsibility | Location |
| --- | --- |
| Inference runtime, GGUF loading, models, context and KV cache | `src/inference/` |
| CPU tensor kernels and runtime dispatch | `src/ggml/` |
| Sampling, chat formatting and shared utilities | `src/common/` |
| CLI and terminal generation | `src/cli/` |
| Headless HTTP API | `src/server/` |
| Image and audio model support | `src/multimodal/` |
| Afsun Unix socket protocol adapter | `plugins/output/afsun/` |
| Public C and C++ headers | `include/` |
| Third-party dependencies | `third_party/` |
| Templates and grammars | `resources/templates/`, `resources/grammars/` |
| Benchmarks, examples and tests | `benchmarks/`, `examples/`, `tests/` |

Model preparation happens outside Ravi. The runtime accepts prepared GGUF files and executes them; it does not convert, quantize, or otherwise prepare model artifacts.

CMake builds `llama` from `src/inference/`, GGML libraries from `src/ggml/`, `llama-common` from `src/common/`, `mtmd` from `src/multimodal/`, and the `llama-server-impl` and `llama-cli-impl` libraries from `src/server/` and `src/cli/`. On Linux with `LLAMA_AFSUN=ON`, `llama-cli-impl` links the standalone `ravi-afsun-output` static target.

The CLI owns generation, templates, sampling, and cancellation. The Afsun target owns socket communication, protocol authorization, delivery, acknowledgements, and session cleanup. Ravi retains llama and ggml internal names and APIs for compatibility and attribution.
