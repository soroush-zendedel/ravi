# Stage 24A — CPU Signature

## Scope and setup

This is an investigation of the existing Linux x86_64 CPU path. No inference
scheduler, Afsun code, or system scheduling settings were changed. The
test-only signature mode is opt-in and ordinary `test-afsun` runs do not start
the `/proc` sampler.

The baseline starts at clean `main` after Tea Break (`0e62f94`, tag
`v0.2.0-alpha.1`). The local Release build was reused and rebuilt only for
`ravi` and `test-afsun`; it has `GGML_OPENMP=ON`, `GGML_NATIVE=ON`, and native
Afsun enabled. The model is the supplied Qwen2.5 0.5B GGUF, SHA-256
`c5396e06af294bd101b30dce59131a76d2b773e76950acc870eda801d3ab0515`.

## Current execution path

1. The CLI reads the prompt and applies the model chat template. Ravi
   tokenizes the resulting prompt on the caller thread; tokenization does not
   use the ggml graph worker pool.
2. `afsun-chat.cpp::generate()` divides prompt tokens into `llama_n_batch()`
   chunks and calls `llama_process(DECODE)` for each chunk. In this run the
   templated prompt was 37 tokens and fit in one graph batch.
3. `llama_context::graph_compute()` selects the batch thread setting when the
   current ubatch has more than one token. A one-token response decode uses
   the generation thread setting. `--threads` and `--threads-batch` can
   therefore choose independent counts; the corresponding CPU masks and
   strictness options can differ too.
4. After the prompt graph, the caller accepts prompt tokens into the sampler.
   For each response step, the caller samples a token, accepts it, parses its
   bytes, synchronously sends visible output through Afsun, then decodes the
   token before the next sample. The first response token uses the prompt
   graph's logits, so a 40-token answer has 39 one-token response decode
   calls.
5. Afsun writes one bounded chunk and waits for its acceptance and completion
   before returning. Pause is observed at `output.check()` after an active
   graph completes and before the next sampling or decode operation. Resume
   continues with the same context, KV cache, and sampler state.

Tokenization, sampling, parser work, Afsun socket reads/writes, and pause
waiting run on the caller thread. The caller is also compute worker 0 when a
CPU graph runs. Other ggml workers participate in graph operations and
barriers. Ravi does not have a separate generation producer and transport
thread in this path. The existing abort callback can service terminal Afsun
control while a graph is active; pause itself waits for that graph to finish
and is enforced at the next producer boundary.

This local build uses OpenMP. The common layer retains separate batch and
generation threadpool parameter objects. When all parameters match, one pool
is shared. When they differ, it creates a batch pool and a distinct
generation pool; the latter starts paused until its first graph. In this
OpenMP build, the pool objects supply graph state and OpenMP teams perform
the work. The sampled secondary OpenMP worker TIDs persisted across the
per-token graph calls in these runs. In the non-OpenMP ggml path, the same
pool abstraction owns persistent worker threads that use a hybrid poll and
condition-variable wait loop.

The caller participates directly in graph computation. It has a worker index
and may process graph operations alongside the secondary worker TIDs.
Measured compute-thread counts below include the caller when it accrued CPU
time during the graph interval.

## Thread count and affinity controls

Existing CLI controls are sufficient to request the baseline configurations:

| Control | Existing behavior |
| --- | --- |
| `-t, --threads N` | Generation and one-token decode thread count |
| `-tb, --threads-batch N` | Prompt/batched graph thread count; defaults to `-t` |
| `-Cr, --cpu-range lo-hi` / `-C, --cpu-mask M` | Generation pool allowed CPU set |
| `-Crb, --cpu-range-batch lo-hi` / `-Cb, --cpu-mask-batch M` | Batch pool allowed CPU set |
| `--cpu-strict 1` / `--cpu-strict-batch 1` | Assign each worker a single selected CPU instead of letting all workers share the mask |
| `--poll 0...100` / `--poll-batch 0...100` | Hybrid polling level in the non-OpenMP ggml worker loop |
| `--prio` / `--prio-batch` | Per-pool scheduling priority request |

The default mask is inherited and non-strict. A non-strict mask permits a
thread to run on any CPU in the mask, so migration within that set is allowed.
Strict mode assigns worker masks in turn. This build's OpenMP master returns
to its process mask outside graph regions; the strict one-CPU mask was visible
for the master during sampled graph work. The single-thread OpenMP path does
not enter the OpenMP parallel branch that applies a worker mask, so the
one-thread measurement used process-local affinity on the Ravi child as well
as the Ravi mask option. No global affinity or scheduler setting was changed.

`--poll` is carried into ggml pool parameters, but this build executes graph
teams through OpenMP. Its worker idle/wait behavior is controlled by the
OpenMP runtime, not by ggml's custom non-OpenMP polling loop. No `OMP_*`,
`GOMP_*`, or `KMP_*` override was set for these runs.

## Hardware

The host reports an Intel Core i5-10500T, six physical cores and twelve online
logical CPUs. Ravi's effective affinity was CPUs 0–11. SMT sibling pairs are
`0/6`, `1/7`, `2/8`, `3/9`, `4/10`, and `5/11`; CPU IDs 0–5 are one logical
CPU from each physical core. All baseline configurations selected from 0–5,
so they did not intentionally schedule two workers on one core's SMT pair.
The host exposes one NUMA node.

Reported CPU flags include SSE4.2, AVX, AVX2, FMA, F16C, and BMI2. AVX-512 is
not present. The local native build uses host CPU features. Reported frequency
range was 800–3800 MHz; frequency policy was left untouched and may contribute
to run-to-run variation.

## Controlled baseline

Each run used the same local model, 37-token templated prompt, context 1024,
batch limit 1024, seed 42, temperature 0, and 40-token generation limit. The
mock Afsun endpoint acknowledged output immediately. CPU placement was
restricted on the Ravi child to the listed physical-core CPUs, and the CLI
strict mask assigned the compute workers across that same range. This
preserves the Afsun producer path while removing intentional human-paced
waiting from the baseline.

| Compute threads | Selected CPUs | Prompt prefill (ms) | 39 response decode calls (s) | Decode throughput (tokens/s) | Per-thread CPU in prefill + generation (s) | Peak RSS (MiB) |
| ---: | --- | ---: | ---: | ---: | --- | ---: |
| 1 | 0 | 612.0 | 1.869 | 20.9 | 2.49 | 464.4 |
| 2 | 0–1 | 310.7 | 1.030 | 37.9 | 1.36, 1.37 | 464.2 |
| 4 | 0–3 | 184.6 | 0.714 | 54.6 | 0.92 × 4 | 465.8 |
| 6 | 0–5 | 143.5 | 0.697 | 55.9 | 0.86–0.87 × 6 | 466.0 |

Prefill time is the trace interval from `prefill_begin` through the completed
prompt graph. Decode throughput is 39 response graph calls divided by their
summed measured call durations; it excludes sampling and output delivery.
The recorded `generation_begin` to `generation_end` spans were 1.898, 1.061,
0.744, and 0.727 seconds for 1, 2, 4, and 6 threads. Peak RSS is the Ravi
child's `wait4()` high-water mark and includes model loading. Per-thread CPU
times use `/proc` counters at 100 ticks/second, sampled every 5 ms and
bracketed around prefill through generation; they are approximate to about a
tick at each boundary.

In these runs the number of TIDs accruing compute CPU matched the requested
count, including the caller. During sampled compute intervals, strict
placement showed the active TIDs on the selected distinct CPU IDs. No sampled
CPU migration was seen inside those single-CPU masks. CPU placement outside
the sampled points and between graph regions is not established by this
sampling. Four threads nearly matched six-thread decode throughput in this
one short workload; six threads shortened this run's prompt prefill. These
single observations do not predict other models, prompts, templates,
configurations, or machines.

## Immediate delivery, human-paced delivery, and pause

The same four-thread workload was repeated with immediate mock ACKs, a fixed
100 ms ACK hold for each output chunk, and immediate ACKs plus a three-second
pause after chunk 4. All three runs generated 40 tokens in 40 chunks, with
167 visible bytes. The pause run reached a safe boundary after 4 generated
tokens; no decode was in flight at the boundary.

| Mock mode | Prompt prefill (ms) | Response decode calls (s) | Generation span (s) | Per-thread CPU during response generation (s) |
| --- | ---: | ---: | ---: | --- |
| Immediate ACK | 184.6 | 0.714 | 0.744 | 0.74 × 4 |
| 100 ms per ACK | 182.2 | 0.754 | 4.699 | 0.78, 1.25, 1.25, 1.25 |
| Three-second pause | 184.3 | 0.735 | 3.767 | 0.76, 0.78, 0.78, 0.78 |

The ACK hold intervals summed to 4.017 seconds in the paced run. Secondary
worker counters accumulated about 0.71 CPU-seconds each across those windows,
compared with about 0.19–0.21 seconds in the immediate-ACK trace using the
same nearest-sample boundary method. The difference is approximately half a
CPU-second per secondary worker across the paced waits. This is consistent
with OpenMP runtime active waiting between graph regions; it shows that the
current OpenMP build does not fully block its compute workers during repeated
human-paced ACK waits. Boundary samples can include neighboring graph work,
and `/proc` counters have 10 ms tick resolution, so these are approximate
worker-idle measurements rather than exact spin-cycle accounting.

During the 3.003-second pause, the caller had no sampled tick increase.
Three secondary workers each had one 10 ms tick increase about 10 ms after
the pause boundary, with no further tick increases through resume. This points
to brief post-graph runtime activity followed by idle workers during the
remaining hold. It is not a claim of zero CPU use at sub-tick resolution.

## CPU signature trace

The checked-in [CSV trace](cpu-signature-4-paused.csv) is from the four-thread
pause run. It combines exact producer event timestamps with `/proc` thread
samples retained at 25 ms intervals. Event rows mark sampling and graph
computation starts/ends, ACK wait boundaries, and pause/resume boundaries.
CPU rows record the TID, the logical CPU last reported for that thread at the
sample instant, its sampled allowed mask, and cumulative user/system ticks.
The CSV leaves event-row CPU placement blank because no CPU was sampled at
that exact event timestamp. Its CPU samples are observations at those
instants, not continuous placement claims. The phase attached to a sample is
inferred from the most recent producer event.

## Reproduction

Use the existing local model and Linux x86_64 build. The test-only mode sets
the Ravi child process affinity and requests the matching strict CPU range;
the test harness's sampler remains outside the child's affinity mask.

```sh
MODEL="$HOME/Desktop/tts-bench/models/qwen2.5-0.5b/qwen2.5-0.5b.gguf"
BIN="$PWD/build/local/bin"

cmake --build build/local --parallel 4 --target ravi test-afsun
for n in 1 2 4 6; do
  "$BIN/test-afsun" --producer-cpu-signature "$BIN/ravi" "$MODEL" "$n" native \
    > "/tmp/ravi-cpu-signature-${n}-native.log"
done
"$BIN/test-afsun" --producer-cpu-signature "$BIN/ravi" "$MODEL" 4 paced \
  > /tmp/ravi-cpu-signature-4-paced.log
"$BIN/test-afsun" --producer-cpu-signature "$BIN/ravi" "$MODEL" 4 paused \
  > /tmp/ravi-cpu-signature-4-paused.log
python3 scripts/extract-cpu-signature.py \
  /tmp/ravi-cpu-signature-4-paused.log \
  docs/stage24a/cpu-signature-4-paused.csv
```

The harness emits only trace metadata and byte counts. It does not print the
prompt, generated text, token IDs, or approval codes. All runs use a private
mock Unix socket and inject no desktop input.

## Scheduling limitations

- OpenMP runtime workers accrue measurable CPU during repeated 100 ms ACK
  holds. The same workers become effectively idle for the long paused interval
  after a short post-graph tick. Idle policy is currently outside ggml's
  `--poll` control in this build.
- The default CLI settings use the same thread count and affinity for prefill
  and decode. Separate settings exist but require explicit user choices.
- In OpenMP mode, the master affinity is applied inside graph work and the
  runtime restores its broader process mask outside that region. The
  single-thread path does not apply the ggml worker mask itself.
- Thread count is an upper bound for each graph. Operator plans can use fewer
  threads; the measured Qwen2.5 workload used the configured team in the
  sampled compute regions.
- The entire prompt is not a single unbounded graph when it exceeds the
  configured batch/ubatch size. Afsun pause waits for the active graph to
  finish, then stops before scheduling the next graph, sample, or visible
  output chunk as appropriate.

## Stage 24B proposal

Keep autoregressive state transitions serial for each session: decode token
`k`, sample token `k+1`, then decode that token before sampling `k+2`. Do not
pipeline dependent token steps or split model layers across independently
scheduled CPUs.

The smallest next step is an explicit per-context CPU execution plan that
maps directly onto the existing batch and generation pool settings:

- Preserve one pool when prefill and decode parameters match; create and
  retain separate prefill and decode pools only when thread count, affinity,
  or wait behavior differs.
- Make the selected worker count, CPU mask, and wait policy observable in
  content-free diagnostics. Report requested and effective graph team size
  separately.
- For the Linux CPU build, evaluate the existing non-OpenMP ggml persistent
  worker path with a blocking wait policy (`--poll 0`) against this OpenMP
  baseline. This reuses existing worker/barrier code and adds no runtime
  dependency. Keep the OpenMP path only if its measured latency/throughput
  benefit justifies its extra idle CPU during delivery waits.
- Keep Afsun's output ACK and pause gates in the producer. Do not submit a
  second visible chunk or start a dependent decode while delivery is blocked.
- For future overlap, first schedule independent sessions or independent
  non-model work across the same worker capacity. Separate sessions can
  overlap graph calls because their model/KV/sampler state is independent,
  subject to an explicit shared CPU budget and fairness policy. Same-session
  autoregressive steps remain ordered.

The expected gain is more predictable worker placement and substantially less
worker CPU during transport waits, with separate prefill/decode resource
choices. Costs include worker wake latency, graph barriers, queueing and
fairness across sessions, cancellation ownership, and coordination between
each session's backpressure state and shared worker capacity. The measured
four-versus-six-thread result also cautions against raising thread counts
without workload-specific evidence.

No Stage 24B scheduler change is included here. This branch stops at the
architecture decision gate.
