# Ravi

Ravi is a CPU-only GGUF inference engine for Linux x86_64, developed for RaviOS. It provides the `ravi` terminal executable, a headless HTTP inference server, benchmark tools, structured output and function calling. Its CPU backend uses runtime feature detection to select compatible x86 SIMD, AVX, AVX2, AVX-512, and AMX implementations.

Ravi is derived from the llama.cpp 1.1.1-dev source snapshot imported in commit `634586a`. The original upstream commit identifier is unknown. Ravi keeps the original MIT license, copyright notices, third-party notices, llama and ggml APIs, and upstream attribution. See [LICENSE](LICENSE), [AUTHORS](AUTHORS), and [third-party licenses](licenses/).

Current release target: **v0.5.0-alpha.1 — The Dial of Thought**. See [release notes](docs/releases/v0.5.0-alpha.1.md).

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

## Manual inference

Generation is automatic by default. Opt-in manual mode uses
`--generation-mode manual` in the terminal or the native Afsun output. One
consumed permit authorizes one token selection, including a possible EOG
decision. A permit authorizes generation itself; it is not delayed playback
of tokens that were generated ahead of time. The sampler state, RNG, model
context and KV cache remain in place while Ravi waits. Readiness IDs are
single-use, and permits never accumulate into future generation credit.

Operator pause, hesitation blocking and manual permits are independent
conditions: clearing a pause or hesitation blocker still requires a fresh
manual permit. Expression Seed is configurable and defaults to 18 in profiles.
The experimental hesitation tolerance defaults to 0.66. Token uncertainty
describes the next-token distribution, not factual confidence, and a token is
not necessarily one visible character or word. Manual generation requires the
Human compute policy and blocking waits. CLI, TUI and saved profiles use the
shared configuration and validation. See [manual inference](docs/stage27/manual-inference.md)
and the [release notes](docs/releases/v0.5.0-alpha.1.md).

## Afsun output

Ravi can measure token uncertainty from the raw next-token distribution with `--hesitation off|observe|stop|pause`. This score describes how concentrated that distribution is; it does not measure factual correctness, what the model knows, or the evidence behind an answer. The experimental default tolerance is 0.66, and live adjustments use steps of 0.05. Pause retains the pending distribution and inference state at a safe decoding boundary. Afsun can adjust tolerance during an authorized session and report confirmed producer status. Pause requires the Human compute policy with `--poll 0 --poll-batch 0`. Legacy Afsun sessions retain supported modes without producer controls; Pause requires negotiated controls. See [token hesitation](docs/stage26d/hesitation.md), [Afsun usage](docs/afsun.md), and the [release notes](docs/releases/v0.4.0-alpha.1.md).

The CLI can cooperatively pause and resume one generated response through Afsun with manual physical authorization, bounded producer backpressure, live typing-speed control, cancellation, and revocation. Native manual generation requires published Afsun v0.4.0-beta.1. Ravi remains independently installable from Afsun. US English and the supported Persian layout are available. Text is sent to the focused window after the owner approves the request in Afsun. Automated checks use a mock endpoint and do not send desktop keyboard input.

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
