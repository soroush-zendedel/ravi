# Ravi Stage 23 audit and validation

Local Linux development branch `feature/ravi-cpu-only`. The owner review and Stage 23 physical validation gate remains open.

Stage 25C runtime update: standard Ravi local and portable release presets use
GGML's non-OpenMP persistent CPU workers. Both Performance and Human policies
are available in the same standard executable. The optional `ravi-openmp`
preset remains for development compatibility and is not packaged. The Stage 24
build descriptions and measurements below are historical and retain the
backend and configuration used at that time.

Stage 24 changes the official support target to Linux x86_64 only. The architecture experiment recorded below is historical Stage 23 validation and does not indicate current support. No ARM build or test was run for Stage 24.

| Revision | Local commit |
| --- | --- |
| llama.cpp 1.1.1-dev import, upstream hash unknown | `634586a19b685dc304ab12a8f681d69656b27016` |
| Stage 22 Afsun and comparison baseline | `e19b1137074b568636e565dbe0a6cf3403df8194` |
| Stage 23 implementation | `259f7f7cf90bad46a46d3f8077f8b5b0b94506a9` |

The implementation retains the upstream MIT license, AUTHORS and third-party notices. Internal library names, the C API, architecture implementations, CPU kernels and Afsun producer are unchanged. The new native `ravi` target and `llama-cli` share the CLI implementation. No public release, history rewrite or system install was performed.

## Stage 24 x86_64 runtime (historical configuration)

Ravi is the Linux x86_64 CPU-only engine for RaviOS, derived from the llama.cpp source snapshot imported at `634586a`. The upstream commit identifier for that snapshot is unknown. This repository keeps the existing source history as a local development and recovery reference; a future public export may use a clean initial commit while retaining this attribution.

Linux x86_64 is the only supported platform. Windows, macOS, and ARM are outside the support and release scope. Historical ARM build results below record work performed in Stage 23 and do not establish current support. The isolated non-x86 CPU implementation directories and registrations have since been removed; shared portable source may still contain architecture conditionals.

At Stage 24, the release preset used an x86-64-v1 baseline and dynamically selected a compatible x86 CPU backend. It built 14 CPU variants, including x64, SSE4.2, Ivy Bridge, Haswell, Skylake-X, Alder Lake, Zen 4, and Sapphire Rapids. `GGML_NATIVE` was disabled so the primary executable did not require the build host's instruction set. No GPU backend or SDK was configured. Stage 25C retains these portable dispatch settings and changes the standard worker backend to non-OpenMP.

| Artifact or tree | Measured size |
| --- | ---: |
| Stripped `ravi` in runtime package | 1,142,248 bytes |
| Stripped `llama-server` in runtime package | 26,888 bytes |
| Complete extracted CLI and server runtime, CPU variants and docs | 42 MiB |
| Compressed runtime archive | 18,447,116 bytes (17.59 MiB) |
| Release build directory, including development outputs and model fixture | 603 MiB |
| Development build directory | 1.6 GiB |
| Source working tree, excluding `.git` and build directories | 126 MiB |
| Git object database | 41 MiB (39.94 MiB packed) |

The archive SHA-256 from the historical validation build was `97892bcfe6e799e513f0e49cd5b3578de10444c1d466af531c8ce8c3fbdb7c68`. That archive contained both public executables, their private Ravi shared libraries, all CPU dispatch modules, and license, attribution, README, and Afsun documentation. Its target system supplied glibc, libstdc++, OpenMP, and OpenSSL. No GPU runtime was linked or needed. Development build tools and model weights were excluded. Current package dependencies are derived from the packaged ELF files by the release workflow.

The pinned Qwen2.5 0.5B Q2_K validation model was 415,182,688 bytes and is acquired only by explicitly running `scripts/get-ravi-test-model.sh`. It is not part of the source tree or runtime package.

## Stage 24 validation

On Linux x86_64 with an Intel Core i5-10500T, the development CPU backend operation run passed 1,431/1,431 checks across ADD, MUL, RMS_NORM, SOFT_MAX, and ROPE. The focused tokenizer, parser, sampling, structured grammar, and Afsun regression set passed 26/26. The model-backed Afsun run passed all eight scenarios, including English and Persian byte streaming, backpressure, authorization denial, cancellation, revocation, SIGINT, and SIGTERM. Tests used a private mock endpoint and did not inject desktop keyboard input. Stage 22 owner-reported physical validation remains a separate result in [the Afsun documentation](afsun.md#owner-reported-stage-22-physical-validation).

Terminal output from the Stage 23 CLI and Stage 24 `ravi` matched byte-for-byte for the same model and generation parameters. In six paired, CPU-affined benchmark runs, median prompt throughput was 351.82 tokens/s for Stage 23 and 342.71 for Stage 24 (-2.59%); median generation throughput was 59.01 and 58.44 tokens/s (-0.97%). These short runs do not establish a performance change. Peak RSS for the sampled CLI run was 636,764 KiB and 637,016 KiB, respectively. Measurements used the same Qwen2.5 0.5B Q2_K model, four threads, and identical benchmark parameters.

Loopback server checks passed for health and model endpoints, forced function calling, and strict JSON-schema output. The packaged executables ran from the extracted archive and resolved Ravi libraries beside the executables. `ldd` showed only package-local Ravi libraries and system OpenSSL, C/C++ runtime, OpenMP, math, and C libraries. No accelerator runtime dependency appeared.

The broad local CTest run passed 65/70 tests. The five failures were the optional vocabulary repository test (Git LFS pointer files instead of GGUF data), the Python Jinja test (`jinja2` from the system Python raised on `int('inf')`), the FP8 conversion test (missing `numpy`), the KV cache scales test (missing `torch`), and quantization type selection (two Hugging Face metadata requests timed out after 120 seconds). The GGUF model metadata test failed on a transient request in its first run and passed on retry. The focused Stage 24 tokenizer suite uses the retained local fixtures and passed. No test was weakened to account for those conditions.

## Storage

Measured locally in MiB (1,048,576 bytes), rounded at the implementation commit before adding this report. Disk allocation uses `du -sk`. Tracked bytes sum the sizes in `git ls-tree -rl` per path. Exclude only the top-level build trees and .git when measuring source. A blanket build-* exclusion would also drop tracked workflow files and scripts.

| Item | Stage 22 | Ravi |
| --- | ---: | ---: |
| Entire checkout including local builds and Git | 503.46 | 430.77 |
| Source checkout, allocated | 217.64 | 126.65 |
| Tracked files, logical | 202.93 | 116.44 |
| Tracked file count | 5,432 | 3,624 |
| Git directory including index and refs | 68.21 | 41.30 |
| docs | 51.61 | 1.38 |
| ggml | 32.93 | 6.40 |
| models | 75.08 | 63.96 |
| ui | 22.03 | 22.03 |
| tools | 6.83 | 6.76 |
| tests | 4.84 | 4.79 |
| Existing build-cpu retained | 114.21 | 114.21 |
| Obsolete build-baseline | 103.41 | 0 |
| New build-ravi with all tools and tests, after fixture cleanup | 0 | 148.61 |

The working tree includes ignored local artifacts. The tracked source shrank by 42.6%. A fresh full clone needs the checked-out files plus compressed historical objects and Git metadata. It excludes local builds, untracked models and caches. A shallow clone has a different transfer size and may lack the optional fixture commit. No fresh distribution or public clone was made. A temporary private prefix install used 31.75 MiB including tools, headers, libraries and package metadata. A deployment needs only its executables, dependent libraries and a separately supplied model.

The initial object store held 5,936 loose objects. Normal `git repack -ad` packed reachable history with delta compression. Historical blobs remain available. No branch or commit was removed. The baseline build contained generated CMake/Ninja files and a CPU CLI. Its Testing directory had no recorded results. The [Stage 22 measurements](afsun.md#measurements) remain available. Reproduce in a separate checkout of the import with `cmake -S . -B build-baseline -G Ninja -DCMAKE_BUILD_TYPE=Release -DGGML_CPU=ON` and `cmake --build build-baseline -j 6 --target llama-cli`. The obsolete directory was moved out of the checkout and cleaned with Ninja after validation.

## What changed

- Runtime and build inputs include ggml core, CPU, GGUF, tokenizer, sampling, KV cache, all model implementations, common utilities, CMake files, headers, server, CLI, Afsun, conversion and benchmark tools. The 4.16 MB miniaudio header supplies audio decoding for multimodal support. Vendor sources and notices stay together.
- CPU implementations retained include native SIMD, AVX through AVX-512, AMX, threading, quantization, repacking, llamafile, OpenMP and optional BLAS and AMD ZenDNN. Availability depends on hardware and build flags. RPC remains an optional transport, off by default. Remote execution cannot guarantee a CPU-only peer.
- Removed 1,682 backend source files (23,384,962 bytes), associated headers, device-only tools, tests, recipes and documentation for CUDA, HIP/ROCm, Vulkan, Metal, OpenCL, SYCL, WebGPU, CANN, ET, Hexagon, HRX, MUSA, VirtGPU, IBM zDNN and OpenVINO. IBM zDNN uses a mainframe accelerator. The mixed OpenVINO implementation unconditionally required OpenCL and exposed GPUs and NPUs even though it also supported CPUs. Splitting it would require separate engineering. The largest accelerator implementation file was the 1.04 MB Vulkan backend.
- CMake rejects these accelerator backend switches and a disabled CPU. Default builds do no automatic plugin discovery. Opt-in dynamic builds search CPU, BLAS, ZenDNN and RPC names. Automatic loading via GGML_BACKEND_PATH was removed. The explicit library loader remains an API for trusted callers. Use bundled ggml for the tested configuration. A system ggml or custom plugin is outside these guarantees. GPU-layer requests fail with a diagnostic on the CPU CLI and server. Use 0 or auto. The benchmark accepts 0 or its default -1.
- Removed all 15 generated operation CSVs (52,282,866 bytes). OpenCL alone occupied 4,915,943 bytes. CPU, BLAS and ZenDNN reports depend on the build and can be [generated locally](ops.md). Verified generation of a 126-operation CPU table. Removed 2,441,499 bytes of DGX Spark benchmark outputs and notes including a 1.61 MB result JSON and 0.78 MB HTML. Benchmark executables remain available.
- The embedded web chat frontend and its frontend-only build and runtime assets have since been removed. The server is headless and retains its inference, OpenAI-compatible and multimodal APIs.
- Examples and the upstream unified app are opt-in. Test targets remain available by default and are excluded from installation. Optional CPU dependencies can fetch third-party sources when explicitly enabled. The ordinary release build needs neither Python nor network access. The inherited multi-accelerator release workflow is disabled. Upstream packaging, Nix variants, third-party licensing for redistribution and publishing automation still need a separate distribution review.

## Vocabulary dependencies

At Stage 23, the 19 initial GGUF files contained 77,556,152 bytes of vocabularies. No compiler or linker target needs them. The registered tests and conversion helpers used the following files.

| Fixture name | Consumer |
| --- | --- |
| bert-bge, command-r, deepseek-coder, deepseek-llm, falcon, gemma-4, gpt-2, llama-bpe, llama-spm, mpt, phi-3, qwen2, qwen35, refact, starcoder | Offline tokenizer regression, including Gemma decode checks |
| llama-spm | Additional test-tokenizer-1-spm and built-in conversion vocabulary |
| llama-bpe | Optional test-grammar-llguidance |
| gpt-neox | Mamba conversion fallback in tools/conversion/conversion/mamba.py |
| baichuan | Supplemental randomized tokenizer script |
| 87 templates | Chat and parser regressions |

Gemma 4 (15.78 MB), Command R (10.87 MB), Llama BPE (7.82 MB) and the two Qwen vocabularies (5.93 MB each) are among the largest required files. Generic tokenizer tools can also take a path explicitly. The network test test-tokenizers-ggml-vocabs uses a separate repository.

Aquila (4,825,676 bytes) has a commented-out BPE case. Nomic BERT MoE (6,821,877 bytes) has no local CTest path. Neither has a local expected-output pair or built-in converter dependency. Stage 23 kept those optional files out of the committed tree. Stage 24A.1 stores all 49 vocabulary and tokenizer test files in the ignored `test-fixtures/vocab` directory and records their imported-snapshot provenance and SHA-256 values in `tests/fixtures/vocab/manifest.tsv`. Their original model licenses have not been independently verified, so the files remain local-only. Restore them from retained Git objects with `scripts/restore-ravi-vocab-fixtures.sh`.

## Stage 24A.1 fixture and development policy

The 49 files total 77,618,052 bytes (about 74 MiB), including 77,556,152 bytes of GGUF vocabularies and 61,900 bytes of input and expected-output text. Tracked source size fell from 115.60 MiB at Stage 24A to 52.11 MiB after Stage 24A.1. Fifteen registered tokenizer-0 cases and the tokenizer-1 SentencePiece case use this bundle. Two additional vocabularies are used by built-in conversion helpers. The CTest registrations are preserved and appear only when `RAVI_TEST_VOCAB_FIXTURES=ON`; CMake verifies every manifest checksum and fails with the restore command if a file is missing or changed. The network-backed vocabulary repository test is also Full-only. Normal builds do not download or require these fixtures.

The CTest scopes are Quick (`quick` label), Standard (`standard` label), and Full (`full` label). Full includes Standard plus local vocabulary regressions, optional Python dependency tests, model download tests, and remote metadata tests. The Full preset enables all fixture registrations. See [exact build and test commands](build.md#vocabulary-test-fixtures).

## Reproduction and performance

Use the [release instructions](../README.md#build-and-run). Benchmarks used an Intel Core i5-10500T, Linux x86_64, GNU 13.3.0, Ninja, CMake 3.28.3, native CPU Release, shared libraries and OpenMP. The comparison used an isolated extraction of Stage 22 and a clean Ravi build. Both targeted llama-cli, llama-server, llama-bench and test-afsun with seven parallel jobs. Ravi also built its new executable. Build times include configure and are single observations before final help and diagnostic edits. The full Ravi build was rebuilt after committing the implementation.

| Build or runtime item | Stage 22 | Ravi |
| --- | ---: | ---: |
| Timed target build, seconds | 153.95 | 155.16 |
| Timed build directory, MiB | 106.59 | 107.37 |
| Primary CLI, bytes | 1,559,304 | 1,559,304 |
| Additional CLI compatibility copy, bytes | 0 | 1,559,304 |
| Server / benchmark, bytes | 30,864 / 17,880 | 30,872 / 17,888 |
| libggml / libggml-cpu, bytes | 60,648 / 1,475,952 | 32,888 / 1,475,952 |
| libllama / libllama-common, bytes | 6,302,576 / 7,292,480 | 6,306,672 / 7,292,864 |
| CLI / server implementation libraries, bytes | 369,960 / 8,255,360 | 369,960 / 8,255,360 |
| Nine shared libraries combined, bytes | 28,327,488 | 28,304,152 |
| CLI, server, benchmark and those libraries, one CLI name, MiB | 28.55 | 28.53 |

Set MODEL to Qwen2.5 0.5B with SHA-256 `c5396e06af294bd101b30dce59131a76d2b773e76950acc870eda801d3ab0515`. Set BIN to the build's bin directory and CLI to llama-cli or ravi. Use suitable physical CPUs on other hosts.

```sh
/usr/bin/time -f %M taskset -c 1-4 "$BIN/$CLI" -m "$MODEL" --offline -c 1024 -t 4 -n 40 --temp 0 --seed 42 -st -p 'Write a story about a green boat.' --output /tmp/ravi-transcript.txt
taskset -c 1-4 "$BIN/llama-bench" -m "$MODEL" -p 128 -n 64 -t 4 -ngl 0 -r 2 -o json
```

| Median of six paired runs, alternating which build went first | Stage 22 | Ravi |
| --- | ---: | ---: |
| Prompt processing, 128 tokens, tokens/s | 234.03 | 237.81 |
| Generation, 64 tokens, tokens/s | 49.12 | 48.11 |
| CLI prompt / generation, tokens/s | 196.05 / 47.40 | 198.75 / 47.85 |
| CLI peak RSS, KiB | 511,148 | 510,838 |
| Idle CPU ticks over three seconds at stdin, separate observation | 0 | 0 |

All 12 pinned and six initial unpinned transcripts matched. The first three unpinned pairs measured 239.82 / 236.39 prompt and 51.90 / 48.79 generation tokens/s. Fixed-affinity generation ranged from 46.65 to 49.56 on Stage 22 and 44.57 to 49.23 on Ravi. The pinned benchmark median decreased 2.1% while terminal generation increased 0.9%. These samples do not establish a speedup or rule out a small regression. Zero idle ticks is below procfs timer resolution. Most savings are in source storage because Stage 22 already compiled CPU-only.

## Validation and limits

- All 77 registered tests passed across runs. Initial failures included a missing dummy model argument in the new option check, system Jinja2 3.1.2 raising on infinity, and remote metadata timing out. Added the dummy path, reran the unchanged Python reference with Jinja2 3.1.6 and populated the test cache with actual ranged GGUF headers. All 11 quantization selection models passed. The external vocabulary checkout initially contained Git LFS pointers. Fetched and SHA-256 verified all 11 entries at revision `ccd0227b9ceac6cdf491742b7e35549e322e0d8b` before rerunning. The existing argument test's ggml.ai HTTP checks intermittently stalled. The final Stage 22 subset passed 26/26 in 2.50 seconds.
- Generated context tests passed on 156 synthetic models. Multimodal tests reported 91 OK, eight TODO and one uncovered. The device-only MoE cache test reported all 14 cases unsupported on CPU. The standalone CPU backend run passed 1,431 cases for ADD, MUL, RMS_NORM, SOFT_MAX and ROPE. This does not cover every kernel or real model.
- Verified all 15 removed CMake switches fail, the default cache lists only ggml-cpu, and an opt-in dynamic build loads a CPU module. Checked the build tree, linked dependencies and an installed inference file trace with a sentinel GGML_BACKEND_PATH. No accelerator module, GPU runtime, driver access, SDK discovery or sentinel load was observed.
- Loopback HTTP checks passed for /health, /v1/models, the embedded page, streamed /completion, and /v1/chat/completions with strict JSON schema and a required get_weather call. Checked the returned city and tool arguments. No tool was executed.
- All eight optional native Afsun scenarios passed on a private mock Unix endpoint. English produced 160 bytes in 40 chunks and Persian including ZWNJ produced 13 bytes in six chunks. No next request arrived during acknowledgement holds. Producer CPU ticks were zero during each one-second hold. Tested grant protocol, denial, interruption, focus and inference revocation, SIGINT, SIGTERM and close. No desktop input, real approval or permission changes occurred.
- Cross-compiled the native CLI and tests with GNU AArch64 13, Linux armv8-a, GGML_NATIVE=OFF, GGML_OPENMP=OFF and LLAMA_OPENSSL=OFF. QEMU user-mode cortex-a72 passed test-quantize-fns, test-afsun, device listing and an eight-token Stories15M Q4_0 terminal run. No physical ARM, SVE, AMX or ARM throughput validation.

For the full suite, install the conversion requirements and Jinja2 3.1.6 in an isolated Python environment. Use Git LFS for the additional repository. The tests can download data and create about 1.4 GiB of temporary models. Run from the checkout root with MODEL set as above.

```sh
cmake --preset ravi
cmake --build build-ravi -j 6
PYTHONPATH="$PWD/tools/conversion/gguf-py" LLAMACPP_TEST_MODELFILE="$MODEL" OMP_NUM_THREADS=4 ctest --test-dir build-ravi -j 3 --timeout 600 --output-on-failure
build-ravi/bin/test-backend-ops test -b CPU -o 'RMS_NORM,SOFT_MAX,ROPE,ADD,MUL' -j 2
build-ravi/bin/test-afsun "$PWD/build-ravi/bin/ravi" "$MODEL"
```

For offline checks use the local tokenizer, grammar, chat, sampling and adapter tests. The argument parser test contacts an external HTTP site. See [Stage 22 reproduction](afsun.md#reproduce) for the subset. The [owner's Stage 22 physical results](afsun.md#owner-reported-stage-22-physical-validation) are separate from these automated checks. Repeat the [physical validation checklist](afsun.md#physical-validation-gate) only after owner review.
