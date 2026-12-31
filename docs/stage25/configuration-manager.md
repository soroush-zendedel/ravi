# Stage 25A — Configuration manager

Ravi stores persistent settings at `$XDG_CONFIG_HOME/ravi/config.json`, or
`~/.config/ravi/config.json` when `XDG_CONFIG_HOME` is unset or not absolute.
The version 1 JSON document contains `model_directories`, nullable
`selected_profile`, and a `profiles` object. Profile values are stored as
validated Ravi CLI option/value pairs. Saves use a private `0700` directory,
`0600` temporary file, `fsync`, and atomic rename. Invalid or unsupported files
are reported without replacement.

## Commands

```sh
ravi config path
ravi config show
ravi models list
ravi models add-dir ~/models
ravi models remove-dir ~/models
ravi profiles list
ravi profiles show writing
ravi profiles create writing -m ~/models/model.gguf -t 4 --output afsun
ravi profiles edit writing --ctx-size 4096 --temp 0.7
ravi profiles select writing
ravi profiles delete writing
ravi --profile writing -t 4 --output transcript.txt --offline
```

Model discovery is a bounded directory scan of configured roots and the
optional `RAVI_MODEL_DIR`. It reports local `.gguf` files, sizes, valid file
symlinks, split-shard names, and possible projector files. It does not load
models, combine split shards, infer projector pairings, follow nested directory
symlinks, search the home directory, or download files. Unavailable roots and
broken GGUF symlinks are reported as warnings.

Profiles store model and optional projector paths, output destination, compute
policy, thread counts, CPU masks/ranges and strictness, polling, context and
batch sizes, token limit, sampling settings, and supported Afsun device/layout
options. They do not store prompts, generated text, credentials, authorization
grants, or transient session state. Afsun typing speed and device inventory
remain Afsun-owned.

## Resolution and compatibility

Profile-based inference resolves settings in this order: explicit CLI options,
supported environment variables, the explicitly named profile, then existing
defaults. A saved selected profile is shown by the management commands but is
not activated implicitly; legacy invocations therefore cannot unexpectedly
start Afsun output. `RAVI_MODEL_DIR` adds a discovery root only.

The standard Ravi executable uses GGML's non-OpenMP persistent-worker backend,
so both `performance` and `human` policies work in the CLI and TUI without
switching binaries. `performance` preserves that backend's normal defaults;
`human` sets unset `--poll` and `--poll-batch` values to zero for blocking
waits. Explicit values take precedence. The optional `ravi-openmp` development
build supports `performance` and rejects `human` with an actionable error;
stored profiles do not override runtime backend capability.
`--show-compute-config` reports policy, compiled backend, requested prefill and
decode settings, process affinity observed at report time, wait behavior, and
whether the worker pools match. Kernel scheduling remains in control and the
report does not imply exclusive CPU ownership.

## Shared interface and TUI usage

`src/common/configuration.h` exposes load/save, model-directory management and
discovery, profile create/edit/select/delete, and profile application.
Configuration CLI commands and the TUI call this API; inference resolves
profiles using the existing shared argument handlers and validation.

On an interactive terminal, bare `ravi` opens the management TUI. `ravi tui`
opens it explicitly. Noninteractive invocations do not enter the TUI, and
`llama-cli`, parameterized Ravi commands, and headless server commands keep
their existing entry points.

Use Up/Down or Tab to move, Enter to select, Escape to return, and Ctrl+C to
exit safely. The main menu shows the selected profile, model, output, compute
policy, and compiled backend. Its screens cover session launch, local GGUF
selection, profile list/create/select/edit/duplicate/delete, compute and
inference settings, output settings, model-directory management, and
diagnostics. Model browsing is metadata-only. Profile and directory updates
are saved immediately and the screen refreshes from shared configuration.

Start session is explicit. Ravi restores terminal settings before invoking the
same parameterized CLI path with `--profile NAME`. Terminal output uses Ravi's
existing interactive chat. Afsun output uses the existing prompt, manual
authorization, focus delay, and streaming path. When the session returns, Ravi
reopens the TUI. The TUI does not retain or reuse authorization state.

Diagnostics show the CPU backend, logical and physical CPU counts, saved
compute settings, and observed process affinity. In an optional OpenMP build,
the TUI explains that Human needs the standard persistent-worker runtime and
does not substitute another policy.

Owner report: the owner confirmed successful physical validation of the
current TUI and saved-profile workflow using the non-OpenMP Human-capable
build. This records the owner's validation report only; it adds no timing,
CPU-placement, or energy measurements.

## Owner physical validation procedure

On the owner's desktop, run `ravi` in a terminal, select a local model, choose
or create a profile, set output to Afsun, and explicitly choose Start session.
Enter the prompt in Ravi's existing prompt, then complete Afsun's manual
authorization and focus-delay flow. Verify typed output, pause/resume where
available, cancellation, and that the TUI returns only after the session ends.
For revocation, disconnect the authorized device while paused, verify the
session terminates, reconnect, and confirm Ravi does not continue or replay
the session. No authorization grant or physical device state is stored by the
TUI. Development checks use mock/local PTYs and do not inject physical input.
