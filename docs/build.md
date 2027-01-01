# Build Ravi

Ravi is supported on Linux x86_64. It provides the inference engine, CLI and headless HTTP server; no embedded web frontend is built or packaged. The release build uses the x86-64-v1 baseline (SSE2) and loads the best compatible CPU backend variant at runtime. It does not configure GPU SDKs or accelerator backends.

## Requirements

Install CMake 3.23 or newer, Ninja, a C/C++17 compiler, binutils, and OpenSSL development files. Node.js and npm are not needed. On Ubuntu or Debian:

```sh
sudo apt-get install build-essential cmake ninja-build libssl-dev
```

The standard runtime uses GGML's persistent CPU workers and does not require an OpenMP runtime. Optional OpenMP builds need the matching OpenMP runtime. Ravi does not bundle the system C library, C++ runtime, optional OpenMP runtime, or OpenSSL.

## Development build

The standard portable development and release presets enable tools, server, regression tests, Afsun output, and all dynamically dispatched CPU variants. They use GGML's non-OpenMP persistent worker implementation. `ravi-local` uses the build host's CPU instructions and builds one CPU backend, also with persistent workers. Runtime CPU feature dispatch is unchanged.

Both `performance` and `human` compute policies work in the standard executable. `performance` keeps the persistent backend's normal defaults; `human` selects blocking waits (`--poll 0 --poll-batch 0`) unless explicitly overridden. `ravi-human` remains as a compatibility alias. The optional `ravi-openmp` preset builds a separate development executable under `build/openmp`; it supports `performance` and rejects `human`. It is not a release package variant.

```sh
cmake --preset ravi-local
cmake --build --preset ravi-local --parallel
ctest --test-dir build/local -L quick --output-on-failure
```

To test the optional OpenMP backend:

```sh
cmake --preset ravi-openmp
cmake --build --preset ravi-openmp --parallel --target ravi test-configuration test-afsun
ctest --test-dir build/openmp -R '^(test-configuration|test-afsun)$' --output-on-failure
```

Use the portable build when testing CPU dispatch variants:

```sh
cmake --preset ravi
cmake --build --preset ravi --parallel
ctest --test-dir build/release -L standard --output-on-failure
```

The Standard group uses generated and local test data. It does not fetch models or optional vocabulary fixtures. For ordinary model inference, pass a model already available on disk:

```sh
build/release/bin/ravi -m model.gguf --offline
build/release/bin/ravi -m model.gguf --output afsun --hesitation pause --compute-policy human --poll 0 --poll-batch 0
build/release/bin/llama-server -m model.gguf --host 127.0.0.1 --port 8080
```

For optional inference, Afsun, and performance validation, `scripts/get-ravi-test-model.sh` downloads one pinned Qwen2.5 0.5B Q2_K GGUF fixture and verifies its SHA-256. It runs only when invoked and writes into an ignored build directory by default. The fixture follows the [Qwen model license](https://huggingface.co/Qwen/Qwen2.5-0.5B-Instruct-GGUF/blob/9217f5db79a29953eb74d5343926648285ec7e67/LICENSE).

Read [Afsun output and authorization](afsun.md) before enabling keyboard output. Automated tests use a private mock socket and do not inject desktop input.

## Vocabulary test fixtures

The 49 vocabulary and tokenizer test files are stored under the ignored `test-fixtures/vocab` directory. They total about 74 MiB and are not needed to build or run Ravi. The tracked manifest at `tests/fixtures/vocab/manifest.tsv` records each file's source commit and SHA-256. The original model and tokenizer licenses were not independently verified, so these files are local-only and must not be redistributed.

Restore the bundle from a preserved local copy. The directory must contain the files listed in the manifest; each file is checked against its SHA-256 before copying. This command does not use the network or Git history:

```sh
scripts/restore-ravi-vocab-fixtures.sh /path/to/local/vocab-bundle
```

Full config checks every manifest file and checksum, then registers every vocabulary test. It fails during configuration if a fixture is missing or changed. Run Full tests explicitly:

```sh
cmake --preset ravi-full
cmake --build --preset ravi-full --parallel
ctest --test-dir build/release -L full --output-on-failure
```

The Full group also includes tests that need optional Python packages, a downloaded Stories model, or remote metadata. CTest reports any missing dependency or failed request as a failure. Ravi builds never restore fixtures or download model weights implicitly.

Previous environment-dependent test results are historical. Conversion-only tests were removed with the model preparation tools; current registrations are defined in `tests/CMakeLists.txt`.

Tokenizer regression tests use the same local vocabulary bundle. Set `RAVI_TEST_VOCAB_DIR` when it is stored elsewhere. Keep fixture files local: their licensing has not been independently verified, and they must not be committed or redistributed.

## Architecture map

See [the source map](architecture.md) for the current inference, CPU, tokenizer, sampling, CLI, server, Afsun, and test locations.

## Release runtime packages

The Linux x86_64 alpha release builds the CLI and server once, then creates a relocatable archive and Debian package from the same compiled files:

```sh
cmake --fresh --preset ravi-release
cmake --build --preset ravi-release --parallel --target ravi llama-server
scripts/package-ravi-runtime.sh build/release dist 0.4.0-alpha.1
cd dist && sha256sum --check SHA256SUMS
```

The packages contain `ravi`, `llama-server`, their bundled Ravi shared-library dependencies, compatible CPU dispatch modules, runtime templates and grammars, user documentation, and license notices. They contain no models, test fixtures, model preparation tools, Python environments, development tools, or GPU libraries. The archive is relocatable; keep its `bin` directory together. The Debian package installs versioned runtime files under `/usr/lib/ravi/` and symlinks the two executables under `/usr/bin/`. Ravi does not own files under `/etc` or a user's home directory, and package removal leaves existing configuration untouched. No service is installed or started.

Native Afsun text streaming is available through `ravi --output afsun` when the separate Afsun application is running its native Unix socket text endpoint. Afsun performs authorization and requires manual physical approval; Ravi's package does not install or start Afsun.

The Debian `Depends` field is generated by `dpkg-shlibdeps` from the packaged ELF files. The standard package checks every executable and CPU dispatch module for resolved dependencies and verifies that no OpenMP or GPU runtime is present, alongside checks for absolute build paths.

The project tests and package workflow run on Linux x86_64 only. There are no Windows, macOS, ARM, or accelerator release packages.
