# Stage 24C — Explicit Compute

Ravi exposes the existing GGML CPU execution controls through one shared
compute settings object. CLI parsing, policy resolution, validation, backend
reporting, and future TUI configuration use the same settings and shared
helpers. No inference scheduler was added.

## Policies and build requirements

```sh
# Existing behavior, regardless of whether this build has OpenMP.
ravi --compute-policy performance -m model.gguf -p "Hello"

# Both policies are available in the standard runtime.
ravi --compute-policy human -m model.gguf -p "Hello"
```

`performance` is the default and preserves the existing build backend and
thread wait defaults. In the current standard `ravi`, `ravi-release`, and
`ravi-local` presets, `GGML_OPENMP=OFF`, so both policies use the persistent
GGML worker implementation in one executable. This is a Stage 25C build
decision; the Stage 24 measurements below retain their original backend
labels and results. `ravi-openmp` is an optional development preset. It
supports `performance`; `human` is rejected with an explanation that points
to the standard non-OpenMP runtime. `ravi-human` remains as a compatibility
alias for the standard local configuration.

On the standard non-OpenMP build, `human` sets unset `--poll` and `--poll-batch` values
to zero. In the existing GGML worker implementation, zero polling goes
directly to the blocking work wait. It does not add a worker pool or scheduler.
Explicit poll values take precedence over the policy defaults and are
reported as configured; for example, `--compute-policy human --poll 10`
keeps decode polling at 10 while prefill inherits that value unless
`--poll-batch` is specified. `--poll-batch` currently accepts 0 or 1. Explicit
thread counts, masks/ranges, and strict affinity settings are also preserved.

The existing `--threads` / `-t` controls decode. `--threads-batch` / `-tb`
controls prefill. `--cpu-mask` / `-C`, `--cpu-range` / `-Cr`, and
`--cpu-strict` configure decode placement; the `*-batch` variants configure
prefill. Prefill settings inherit the corresponding decode setting when not
specified. The shared settings resolver preserves a specifically supplied
prefill mask, strictness, priority, and wait value even when `-tb` is omitted.

## Inspecting effective settings

```sh
ravi --show-compute-config
build/human/bin/ravi --compute-policy human --show-compute-config
```

The report lists the policy, compiled CPU backend, resolved prefill/decode
thread counts, requested CPU masks and strictness, decode/prefill wait
behavior, and whether the finalized GGML parameters reuse one worker pool.
It also reports the process affinity returned by `sched_getaffinity` at
inspection time. That is the process's available CPU set, not proof of
exclusive CPU ownership. Requested worker masks are not reported as observed
worker placement. For OpenMP it reports `OMP_WAIT_POLICY` as configured or
unset, and labels GGML poll values as requests that do not control graph
waits. The linked runtime still determines actual OpenMP wait behavior.

The report is on demand and performs no continuous sampling. Normal
inference, the headless server, multimodal paths, Afsun backpressure, pause,
resume, cancellation, and authorization behavior continue to use the same
existing core settings and inference paths.

## Validation and owner observation

Focused tests cover default performance policy, Human support and rejection
by backend, explicit thread/affinity/wait overrides, preservation of
prefill-only options, and invalid poll values. The Stage 24B model-backed
Afsun mock suite remains the targeted pause/resume/backpressure regression.

Owner observation: with one pinned compute thread and GGML poll 0, increasing
Afsun typing speed visibly increased activity on the corresponding CPU. This
is an owner observation, not a precise physical CPU trace, timing result, or
energy measurement.

## Stage 25 interface requirement

The planned configuration manager and TUI should read and modify
`common_params::compute` through the shared policy, validation, and effective
settings helpers. The TUI must not reimplement CLI business logic. See the
[Stage 25 architecture note](../stage25/configuration-manager.md).
