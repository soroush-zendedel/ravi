# Stage 25C — One Ravi

## Runtime choice

The standard local, portable development, and release presets now compile
GGML's existing non-OpenMP persistent CPU worker implementation. Performance
and Human are runtime policies in the same executable and TUI. Performance
uses the persistent backend's normal defaults; Human requests `--poll 0` and
`--poll-batch 0` when the user has not explicitly set those values. The
optional `ravi-openmp` preset remains for development comparison and does not
produce a second release package. The legacy `ravi-human` preset remains as
an alias.

This choice gives one user-facing runtime with explicit worker counts and CPU
placement plus an efficient blocking wait policy for human-paced delivery. It
does not add a scheduler or change GGML kernels. The persistent-worker
Performance policy is not claimed to match the throughput of the former
OpenMP build.

## Focused four-thread comparison

Both policies used the standard `build/local/bin/ravi` executable and the
existing `test-afsun --producer-cpu-signature` harness. The workload used the
Stage 24 Qwen2.5-0.5B model (SHA-256
`c5396e06af294bd101b30dce59131a76d2b773e76950acc870eda801d3ab0515`), the
same 37-token templated prompt, context and batch size 1024, four threads,
CPUs 0–3 (one logical CPU on each of four physical cores), seed 42,
temperature 0, 40-token limit, and private mock Afsun endpoint. Each row is a
single run. These measurements describe this host and workload only.

| Policy | Scenario | Prefill (ms) | 39 decode calls (s) | Decode tokens/s | Generation span (s) | Peak RSS (MiB) |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Performance | Immediate ACK | 191.8 | 0.772 | 50.5 | 0.801 | 466.4 |
| Human | Immediate ACK | 199.3 | 0.772 | 50.5 | 0.801 | 466.2 |
| Performance | 100 ms delayed ACK | 194.4 | 0.766 | 50.9 | 4.706 | 466.4 |
| Human | 100 ms delayed ACK | 192.5 | 0.798 | 48.9 | 4.743 | 466.2 |
| Performance | 3 s pause after token 4 | 194.4 | 0.803 | 48.6 | 3.838 | 466.2 |
| Human | 3 s pause after token 4 | 197.3 | 0.760 | 51.3 | 3.793 | 466.2 |

The delayed-ACK interval outside decode calls was approximately 3.94 seconds
for both policies. In the 100 ms sampled `/proc` traces, the calling
computation thread accumulated about 0.80 CPU-seconds during those delivery
waits for each policy. Each of the three secondary computation workers
accumulated about 3.95 CPU-seconds with Performance and about 0.77
CPU-seconds with Human. The extra pool TID had no sampled CPU time. These are
nearest-sample estimates at 10 ms clock-tick resolution; phase labels between
producer events are inferred, not continuous CPU accounting. In this run,
Human reduced secondary-worker CPU accrued during ACK waits by about 80%,
while immediate-ACK decode throughput was equal at the shown precision.

The paused scenario held the mock producer for 3.003 seconds. Generation,
decode, sampling, and output progress counters stayed unchanged during the
pause in both policies; each run resumed and completed. Resume-to-next-sample
was 18.9 ms for Performance and 19.1 ms for Human. Nearest 10 ms worker CPU
estimates over the paused interval were about 0.34 seconds per secondary
worker for Performance and about 0.06 seconds for Human. Boundary sampling
can include nearby work; these are not controlled wake-latency or energy
measurements.

All six runs completed 40 chunks and 167 visible bytes and had the same
content-free FNV-1a digest, `7588353146148333555`. No generated text is stored
in the traces. Prefill and decode timings varied slightly across these single
runs, so they do not establish a throughput winner between policies.

Stage 24 evidence remains in [The Sleeping Engine](../stage24b/sleeping-engine.md).
That comparison found OpenMP ahead of poll-0 workers by about 5% at two
threads and 9.5% at six threads in single runs, while the four-thread results
were close. Those historical results remain relevant: this runtime decision
does not assert that persistent workers are faster for every configuration.

## Trace and reproduction

The six CSVs under `traces/` use the Stage 24A CPU-signature format at a
100 ms retained sample period. They include monotonic time, phase, token
index, thread ID, sampled logical CPU, exact producer events, and point-sampled
CPU counters. They contain no prompt, generated text, token IDs, or
authorization data. CPU placement is a sample, not a claim of continuous
placement. The 100 ms ACK pacing and three-second pause are test-harness
events; phase intervals between producer events are inferred.

```sh
MODEL="$HOME/Desktop/tts-bench/models/qwen2.5-0.5b/qwen2.5-0.5b.gguf"
HARNESS="$PWD/build/local/bin/test-afsun"
RAVI="$PWD/build/local/bin/ravi"

cmake --preset ravi-local
cmake --build --preset ravi-local --parallel 4 --target ravi test-configuration test-afsun

for policy in persistent-performance persistent-human; do
  for mode in native paced paused; do
    log="/tmp/ravi-25c-${policy}-${mode}.log"
    "$HARNESS" --producer-cpu-signature "$RAVI" "$MODEL" 4 "$mode" "$policy" >"$log" 2>&1
    python3 scripts/extract-cpu-signature.py "$log" "${log%.log}.csv" --period-ms 100
  done
done
```

The harness uses a private mock Afsun endpoint, pins the child process to CPUs
0–3, checks ACK and completion boundaries, validates UTF-8 chunks in memory,
and compares a content-free digest. It checks unchanged progress during the
intentional pause and successful resumed completion. No physical input was
used.

## Owner report and packaging

The owner reported successful physical validation of the current TUI and
saved-profile workflow using the non-OpenMP Human-capable build. This report
does not add physical timing, CPU-placement, or energy observations.

For this release, the owner also reported successful physical testing of the
unified standard Ravi runtime and its TUI, with no observed issues. Earlier
owner reports remain distinct: live Afsun typing-speed changes and
pause/resume/revocation behavior are recorded in the
[Stage 23B Afsun record](../afsun.md#owner-reported-stage-23b-physical-validation),
profile persistence in the [Stage 25 guide](../stage25/configuration-manager.md),
and the observed CPU activity change with typing speed in the
[Explicit Compute record](../stage24c/explicit-compute.md#validation-and-owner-observation).
None of those owner reports supplies physical timing or energy measurements.

The portable release preset continues to build one runtime for one archive
and one Debian package. All dynamically dispatched CPU backend modules come
from that same `GGML_OPENMP=OFF` build. The package script checks every staged
ELF with `ldd` and rejects OpenMP runtime dependencies; `dpkg-shlibdeps`
continues to derive Debian dependencies from the actual packaged ELF files.
GitHub Actions retains a focused optional OpenMP compatibility build for
configuration and Afsun tests, without a second package pipeline.
