# Stage 24B — The Sleeping Engine

## Scope and setup

This is a focused comparison of Ravi's existing graph execution paths. No
inference scheduler or production inference code changed. Stage 24A's OpenMP
build remains the control at `build/local`; the comparison build is isolated
at `build/stage24b-no-openmp` with `GGML_OPENMP=OFF`. Both build only the
`ravi` and `test-afsun` targets for this work. `ldd` confirms libgomp in the
control and no libgomp in the comparison binary.

All runs use the Stage 24A local Qwen2.5-0.5B GGUF (SHA-256
`c5396e06af294bd101b30dce59131a76d2b773e76950acc870eda801d3ab0515`), the
same 37-token templated prompt, context and batch size 1024, seed 42,
temperature 0, and 40-token generation limit. The private mock Afsun endpoint
is used throughout. Four computational threads, including the calling
thread, are constrained to CPUs 0–3, one logical CPU from each of the host's
four distinct physical cores. These are local results for this
host/model/configuration, not a platform-wide claim.

The three strategies are:

| Strategy | Per-process setting | Meaning in this build |
| --- | --- | --- |
| OpenMP default | `OMP_WAIT_POLICY` unset | libgomp's default active wait behavior; its environment report showed a 300000 spin count |
| OpenMP passive | `OMP_WAIT_POLICY=PASSIVE` | libgomp's passive wait setting; its environment report showed spin count 0 |
| GGML persistent workers | `--poll 0 --poll-batch 0` | Non-OpenMP persistent worker pool; zero polling rounds before the worker condition-variable wait |

`--poll` is parsed from 0 through 100 and controls the non-OpenMP graph
worker's polling rounds. The OpenMP graph path does not use this polling
loop. `--poll-batch 0` is also set in the comparison to avoid polling in the
batch worker wait path. These are child-process-local settings; no host-wide
environment or scheduler setting was changed.

## Four-thread results

All runs produced 40 tokens, 40 chunks, 167 visible bytes, and the same
content-free FNV-1a output digest (`7588353146148333555`). Prefill is the
measured `prefill_begin` to `prefill_end` interval. Decode time below sums the
39 response graph calls, excluding the prompt graph; throughput is 39 divided
by that sum. Each strategy/mode is one run except native, which has repeat
runs to check timing spread. Ranges in native rows are the observed minimum
and maximum across those runs.

| Strategy | Mode | Prefill (ms) | 39 decode calls (s) | Decode tok/s | Generation span (s) | ACK wait (s) | Peak RSS (MiB) |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| OpenMP default | Immediate ACK, 2 runs | 197.6–198.2 | 0.748–0.757 | 51.5–52.1 | 0.776–0.788 | — | 466.3–466.4 |
| OpenMP passive | Immediate ACK, 3 runs | 197.9–199.8 | 0.782–0.852 | 45.8–49.8 | 0.809–0.882 | — | 466.4 |
| GGML poll 0 | Immediate ACK, 2 runs | 184.0–187.4 | 0.745–0.768 | 50.8–52.3 | 0.773–0.797 | — | 465.8–466.3 |
| OpenMP default | 100 ms ACK delay | 192.4 | 0.774 | 50.4 | 4.719 | 4.017 | 466.1 |
| OpenMP passive | 100 ms ACK delay | 193.8 | 0.849 | 45.9 | 4.788 | 4.015 | 466.1 |
| GGML poll 0 | 100 ms ACK delay | 184.7 | 0.775 | 50.3 | 4.718 | 4.016 | 466.0 |
| OpenMP default | 3 s pause after token 4 | 189.0 | 0.705 | 55.4 | 3.735 | — | 466.1 |
| OpenMP passive | 3 s pause after token 4 | 192.8 | 0.856 | 45.6 | 3.887 | — | 466.4 |
| GGML poll 0 | 3 s pause after token 4 | 193.5 | 0.753 | 51.8 | 3.785 | — | 465.9 |

The native repeats do not show a throughput advantage for passive OpenMP.
Its three results were 45.8, 49.8, and 48.4 tokens/s, compared with 51.5
and 52.1 for default OpenMP and 52.3 and 50.8 for GGML poll 0. Given
the small sample and short decode workload, this is suggestive rather than a
stable performance estimate. Prefill is consistently shorter in the
non-OpenMP observations by about 10–15 ms, but the workload is too short to
separate that difference from run conditions confidently.

Because poll 0 kept four-thread throughput close to default OpenMP while
reducing wait CPU, the immediate-ACK run was extended to two and six workers.

| Workers | Strategy | Prefill (ms) | 39 decode calls (s) | Decode tok/s | Generation span (s) | Peak RSS (MiB) |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 2 | OpenMP default | 319.8 | 1.068 | 36.5 | 1.097 | 464.7 |
| 2 | OpenMP passive | 333.1 | 1.077 | 36.2 | 1.105 | 464.9 |
| 2 | GGML poll 0 | 321.4 | 1.124 | 34.7 | 1.158 | 464.3 |
| 6 | OpenMP default | 139.9 | 0.675 | 57.8 | 0.703 | 466.2 |
| 6 | OpenMP passive | 140.8 | 0.761 | 51.3 | 0.786 | 466.0 |
| 6 | GGML poll 0 | 142.1 | 0.746 | 52.3 | 0.777 | 465.8 |

At two workers, poll 0 was about 5% slower than the OpenMP observations; at
six workers it was about 9.5% slower than default OpenMP and close to passive
OpenMP. Each of these extension points is a single run, so treat those
differences as a reason for more measurement only if the owner wants a
performance gate, not as a final ranking.

The sampled TIDs showed the configured compute team in all three paths.
During sampled compute, each computational TID had a single-CPU allowed mask
and the four compute threads occupied distinct CPUs 0–3. No migration was
seen at the sample instants. The threads persisted across graph calls. Sampling cannot establish
continuous CPU placement between samples. Peak RSS is the child's `wait4`
high-water mark and is effectively unchanged across paths.

Approximate per-thread CPU accrued over the generation interval, from the
nearest `/proc` samples around generation begin/end (10 ms tick resolution):

| Mode | OpenMP default: caller / each worker | OpenMP passive: caller / each worker | GGML poll 0: caller / each worker |
| --- | --- | --- | --- |
| Immediate ACK | 0.80 / 0.79 s | 0.84 / 0.77 s | 0.78 / 0.74 s |
| 100 ms ACK delay | 0.80 / 1.28 s | 0.81 / 0.76 s | 0.81 / 0.76 s |
| 3 s pause | 0.73 / 0.74–0.75 s | 0.84 / 0.78–0.79 s | 0.78 / 0.75 s |

The test process has one additional pool TID with no sampled CPU in these
intervals; it is not included as a computational worker. Per-thread numbers
are rounded estimates, not accounting-grade measurements.

Per-process user/system CPU time for the paced runs (including model load,
initialization, and test-side process lifetime) was 5.72/0.08 s for default
OpenMP, 4.04/0.20 s for passive OpenMP, and 4.13/0.07 s for GGML poll 0. The
four-second ACK waits are included in these totals. This supports lower worker
CPU use while waiting with passive OpenMP and the condition-variable path;
the process totals alone do not attribute every tick to a compute worker.
The `/proc` traces do: during delivery waits, secondary OpenMP-default workers
accumulated about 0.63–0.68 CPU-s each across 4.017 seconds of ACK waits.
The nearest-sample comparison in the immediate run was about 0.17–0.19 s per
worker across its much shorter ACK windows, so default OpenMP appears to spend
roughly 0.45–0.50 additional CPU-s per secondary worker on paced waits.
Passive OpenMP and GGML poll 0 accumulated about 0.14–0.19 CPU-s per
secondary worker over their paced waits, at the resolution of the sampled
`/proc` counters. Boundary samples can include nearby graph work; tick
resolution is 10 ms.

During the intentional 3.003-second pauses, generation/decode/sample/output
counters remained unchanged in every strategy. The traces showed zero or one
10 ms tick (0–0.01 CPU-s) on each observed generation thread during each
pause, followed by successful continuation. Resume-to-next-sample-start was
18.5 ms for default OpenMP, 21.0 ms for passive OpenMP, and 19.0 ms for GGML
poll 0. These are
single-run wall measurements with a 5 ms sampler and event-boundary timing,
not a controlled scheduler wake-latency distribution.

## Correctness and ordinary terminal path

The existing model-backed `test-afsun` suite passed on the OpenMP build and
the isolated non-OpenMP build. It exercises output equality, typing-speed
override, output backpressure, pause during prefill, pause/resume, SIGINT,
SIGTERM, and authorization revocation. It observed no premature close,
deadlock, or worker leak. In the repeat OpenMP run, cancellation/revocation
event-to-process-exit times were 34–43 ms. The suite's one-second idle holds
reported zero producer CPU ticks on the passing runs. One earlier run hit the
existing zero-tick assertion by one tick; the successful repeat passed all
cases. That is retained as a sampling-resolution edge rather than hidden as a
product failure.

Separate direct CLI runs with the same deterministic prompt and settings
produced identical generated output bytes in both builds, confirming the
ordinary terminal path remains usable. Only the final throughput statistic
differed, as expected from measured runtime. No physical input devices were
accessed.

## Traces and reproduction

The six checked-in CSVs use the Stage 24A format at a 100 ms sample retention
period: one paced and one paused trace per strategy. Event rows contain exact
monotonic producer timestamps for decode, sampling, ACK, and pause boundaries.
Thread CPU/last-CPU rows are point samples from `/proc`; the phase attached to
each is inferred from the most recent producer event. Empty CPU fields on
event rows mean placement was not sampled at that exact event. They do not
claim continuous CPU placement. The traces contain no prompt, output text,
token IDs, or authorization data.

```sh
MODEL="$HOME/Desktop/tts-bench/models/qwen2.5-0.5b/qwen2.5-0.5b.gguf"
OMP="$PWD/build/local/bin"
NOOMP="$PWD/build/stage24b-no-openmp/bin"

# Build only the harness and CLI targets. Keep the OpenMP control separate.
cmake --build build/local --parallel 4 --target ravi test-afsun
cmake -S . -B build/stage24b-no-openmp \
  -DGGML_OPENMP=OFF -DGGML_NATIVE=ON -DLLAMA_AFSUN=ON \
  -DLLAMA_BUILD_TESTS=ON -DLLAMA_BUILD_TOOLS=ON \
  -DLLAMA_BUILD_SERVER=ON -DLLAMA_BUILD_EXAMPLES=OFF
cmake --build build/stage24b-no-openmp --parallel 4 --target ravi test-afsun

# The harness pins only its Ravi child and keeps output in the private mock.
"$OMP/test-afsun" --producer-cpu-signature "$OMP/ravi" "$MODEL" 4 native openmp-default
"$OMP/test-afsun" --producer-cpu-signature "$OMP/ravi" "$MODEL" 4 native openmp-passive
"$NOOMP/test-afsun" --producer-cpu-signature "$NOOMP/ravi" "$MODEL" 4 native ggml-poll0
"$OMP/test-afsun" --producer-cpu-signature "$OMP/ravi" "$MODEL" 4 paced openmp-default
"$OMP/test-afsun" --producer-cpu-signature "$OMP/ravi" "$MODEL" 4 paced openmp-passive
"$NOOMP/test-afsun" --producer-cpu-signature "$NOOMP/ravi" "$MODEL" 4 paced ggml-poll0
"$OMP/test-afsun" --producer-cpu-signature "$OMP/ravi" "$MODEL" 4 paused openmp-default
"$OMP/test-afsun" --producer-cpu-signature "$OMP/ravi" "$MODEL" 4 paused openmp-passive
"$NOOMP/test-afsun" --producer-cpu-signature "$NOOMP/ravi" "$MODEL" 4 paused ggml-poll0

# The harness may write each invocation to a distinct /tmp log before extraction.
python3 scripts/extract-cpu-signature.py /tmp/one-run.log /tmp/one-run.csv --period-ms 100

# Model-backed correctness and cancellation checks on both binaries.
"$OMP/test-afsun" "$OMP/ravi" "$MODEL"
"$NOOMP/test-afsun" "$NOOMP/ravi" "$MODEL"
```

Ordinary terminal output was checked separately with both CLI binaries using
the same deterministic prompt and `-t 4 -tb 4 --cpu-range 0-3 --cpu-strict
1 -n 40 --temp 0 --seed 42` settings. The generated output bytes matched;
only the final throughput statistic differed. Output text is intentionally
not included in the report.

## Decision

The existing non-OpenMP persistent worker implementation meets the observed
goals for this scenario without a new scheduler: persistent workers, explicit
thread count, strict CPU masks, and near-blocking behavior under Afsun ACK
waits and pause are already available. It matches default OpenMP decode
throughput within this experiment's spread and sharply lowers sampled
secondary-worker CPU accumulation during 100 ms delivery waits. Passive
OpenMP also sharply reduces wait CPU, with somewhat lower native throughput
in these short runs.

For the Linux CPU-only configuration in this test, GGML poll 0 is the
strongest candidate for a future opt-in or default policy decision, subject
to owner review and more representative wake-latency measurements. It is not
enough evidence to remove OpenMP or change the default build. OpenMP remains
useful as an existing build option and may behave differently on other
runtimes and workloads.

The smallest Stage 24B implementation, if approved, should expose a clear
per-process wait policy and preserve the current persistent pool path. Keep
prefill/decode pool selection explicit only where their counts or CPU masks
differ; otherwise reuse one pool. Report requested and effective worker
counts and the selected affinity. Preserve serial per-session autoregressive
dependencies and the existing Afsun safe boundary. A condition-variable wake
can add small latency; distinct prefill/decode pools add memory, worker
ownership, and teardown complexity. Future overlap should first consider
independent sessions, with an explicit shared CPU budget and fairness rule,
not dependent layers or tokens within a session.

No scheduler, default-build, or OpenMP-support change is made in this stage.
This report and traces stop at the owner architecture decision gate.
