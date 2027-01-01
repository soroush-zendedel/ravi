# Ravi

Ravi is a CPU-only GGUF inference engine for Linux x86_64, developed for RaviOS. It provides the `ravi` terminal executable, a headless HTTP inference server, benchmark tools, structured output and function calling. Its CPU backend uses runtime feature detection to select compatible x86 SIMD, AVX, AVX2, AVX-512, and AMX implementations.

Ravi is derived from the llama.cpp 1.1.1-dev source snapshot imported in commit `634586a`. The original upstream commit identifier is unknown. Ravi keeps the original MIT license, copyright notices, third-party notices, llama and ggml APIs, and upstream attribution. See [LICENSE](LICENSE), [AUTHORS](AUTHORS), and [third-party licenses](licenses/).

Current release target: **v0.3.0-alpha.1 — The Human Interface**. See [release notes](docs/releases/v0.3.0-alpha.1.md).

## Build and run

The supported target is Linux x86_64. The release preset compiles for a portable x86_64 baseline and enables runtime-selected CPU variants, so the binary does not require the CPU that built it. It does not configure GPU SDKs or accelerator backends.

```sh
cmake --preset ravi-local
cmake --build --preset ravi-local --parallel
ctest --test-dir build/local -L quick --output-on-failure
build/local/bin/ravi -m model.gguf --offline
build/local/bin/llama-server -m model.gguf --host 127.0.0.1 --port 8080
```

Use a local model. Ravi does not download model weights during configuration or build. For dependencies and the minimal runtime archive, see [Build Ravi](docs/build.md).

Running `ravi` in an interactive terminal opens the keyboard-driven TUI.
Use Up/Down or Tab, Enter, Escape, and Ctrl+C to navigate. `ravi tui` opens it
explicitly; redirected and parameterized invocations keep the CLI behavior.
See the [configuration and TUI guide](docs/stage25/configuration-manager.md).
The standard executable offers both Performance and Human compute policies
through the same persistent-worker backend. Human uses blocking worker waits
by default; Performance retains that backend's normal defaults. This provides
predictable CPU execution and efficient waiting through one user-facing
runtime, without claiming the same throughput as the previous OpenMP build.

Ravi can discover local GGUF files and save reusable inference profiles. For
example, use `ravi models add-dir ~/models`, then
`ravi profiles create writing -m ~/models/model.gguf -t 4`, and run
`ravi --profile writing --offline`. Profile settings are overridden by
explicit CLI arguments and supported environment variables. Profiles are
opt-in, so older CLI invocations keep their existing output behavior. See the
[configuration manager guide](docs/stage25/configuration-manager.md) for
commands, storage, and compute-policy requirements.
See [One Ravi](docs/stage25c/unified-cpu-runtime.md) for the standard and
optional OpenMP build distinction and the focused policy comparison.

Ravi consumes prepared GGUF models. Conversion, quantization, adapter export, and other model preparation use external tools and are outside Ravi. See [model inputs](docs/models.md).

## Afsun output

The CLI can cooperatively pause and resume one generated response through Afsun with manual physical authorization, bounded producer backpressure, live typing-speed control, cancellation, and revocation. Pause takes effect at a safe decoding boundary and preserves model context, KV cache, and sampler state. Ravi remains independently installable from Afsun. Legacy Afsun sessions continue without pause support; pause is negotiated with Afsun v0.2.0-beta.3. US English and the supported Persian layout are available. Text is sent to the focused window after the owner approves the request in Afsun. Automated checks use a mock endpoint and do not send desktop keyboard input.

```sh
build/release/bin/ravi -m model.gguf --output afsun
```

Read [Afsun output and authorization](docs/afsun.md) before use. Current limits include single-turn local text chat, no media or tool execution in keyboard mode, and characters outside the selected Afsun layout are rejected.

## Project records

- [Stage 23 storage, compatibility and CPU report](docs/ravi.md)
- [Architecture and test scopes](docs/architecture.md)
- [Build and test instructions](docs/build.md)
- [Model compatibility](docs/models.md)
- [Function calling](docs/function-calling.md)
- [C API](include/llama.h)
- [Server usage](src/server/README.md)
