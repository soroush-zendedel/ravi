# Native Afsun producer backpressure investigation

## Finding

The native producer did **not** generate the whole response ahead of delivery
in the measured Qwen2.5-0.5B runs, including a run matching the owner's
`--output afsun -n 1024` defaults. No sampling or decode call began while a
submitted text chunk awaited its completion acknowledgement. Withholding
completion held both generation counters and pending output sizes constant.

In the owner-profile run only 16 tokens had been generated at pause. The
counter remained 16 throughout a three-second pause after releasing completion
credit. The same instrumented mock scenario generated 402 tokens after resume,
for 418 generated tokens in total. The response naturally
ended at 418 tokens, below the 1024-token limit. Pending visible output peaked
at 15 bytes, rather than growing to the 2144-byte response. There was no
incorrect queue or scheduling boundary to correct.

The reproduced mechanism is short per-token inference work separated by
completion waits. For the owner profile, response decode calls averaged about
20 ms of elapsed call time; the mock's selected completion delays were about
250 ms each. A visual CPU graph can smooth these brief bursts. Model loading
and prefill occur separately at the beginning, but this short-prompt run's
prefill took only 146 ms: the separate long-prompt experiment must **not** be
used to attribute the owner's observation to a long prefill.

The owner confirmed the native binary path, model path, flags and a short
English prompt requesting a long philosophical story. The fifth test uses
those defaults with a synthetic short request, not the owner's private text.
The exact shape of the physical run's visual CPU graph remains unmeasured.
The trace establishes ongoing generation under these settings; it does not
claim to reconstruct that graph or measure whole-process CPU utilization.

No scheduling correction is indicated. Different templates can retain
unclassified input or generate reasoning/tool content before producing a
visible delta; those cases must not be mistaken for a visible output queue.
No such backlog was observed here.

## Instrumentation and method

Base: `feature/afsun-pause-resume`, commit
`91096d9e2bc7f2ad9df6f72792d62780007ef0d8`, with diagnostic instrumentation.
The generation scheduling and acknowledgement logic were left unchanged.
Only the Linux x86_64 CPU targets `ravi` and `test-afsun` were built.
Afsun was not modified or started; no physical keys were injected.

The existing local Qwen2.5-0.5B GGUF blob was used:
`sha256-c5396e06af294bd101b30dce59131a76d2b773e76950acc870eda801d3ab0515`.
The first four controlled runs used context 1024, four threads, 40 output
tokens, temperature zero and seed 42. Short and long prompts tokenized to 37 and 737 prompt
tokens respectively. The fifth run matches the owner's defaults as detailed
below. Neither prompt nor generated text was logged.

`RAVI_AFSUN_TRACE=1` enables metadata-only `AFSUN_TRACE` JSON lines on stderr.
Instrumentation is in the actual `generate()` loop in
`src/cli/afsun-chat.cpp`, immediately around `common_sampler_sample()` and
`llama_process()`. A shared diagnostic snapshot correlates those counters
with the adapter's ordered submission, acceptance, completion and state
frames. No polling thread, generation queue or scheduling hook was added.

The records include steady-clock nanoseconds, prefill tokens/batches,
sampling calls, generated non-EOG tokens, response decodes, decode-in-flight
state, effective output-token limit, cumulative raw/parser/visible byte
counts, reasoning and incomplete UTF-8 byte counts, pending visible bytes,
in-flight bytes, and submitted/accepted/completed chunks. The effective
output limit is populated at `generation_begin`. Prompt tokens are never
counted as generated tokens. The first response token uses prefill logits;
a run stopped by a 40-token limit therefore requires 39 response decode calls.
A natural EOG stop takes an additional sampling call and preceding decode;
the owner profile recorded 419 sampling calls, 418 non-EOG tokens and 418
response decodes. Effective context, batch size and thread counts are also
recorded in `model_ready`.

`prefill_end` marks the return of the last prompt decode, before a possible
pause wait. `generation_end` marks the final sampling result (EOG or the
configured limit), before converting/submitting its final visible bytes.
`generation_loop_end` and `producer_finished` separately mark loop exit and
final parser/output draining. Thus a blocked final chunk cannot conceal an
already-finished model behind a late “generation ended” marker.

The mock drains the diagnostic pipe independently while withholding text
completion, so a full log pipe cannot masquerade as output backpressure.
It synchronizes on actual trace events, verifies counters during each
blocked interval and after resume, and permits liveness queries independently
of delivery. Tracing is opt-in and synchronous: use a regular file or an
actively drained pipe when reproducing it. Timings include instrumentation
and operating-system scheduling overhead.

## Owner-profile result: short prompt, default settings, `-n 1024`

The owner's model path,
`~/Desktop/tts-bench/models/qwen2.5-0.5b/qwen2.5-0.5b.gguf`, is a symlink to
the same local blob. The child ran `~/ravi/build/local/bin/ravi` with
`-m MODEL --offline --output afsun -n 1024 -p SYNTHETIC_PROMPT`.
No context, thread, temperature or seed overrides were passed. `--offline`
was added for the private test; it does not change local inference.
Actual context was **32768**, batch size **2048**, and both generation and
prefill thread counts **6**. The synthetic short prompt tokenized to 40
prompt tokens. Default sampling was left nondeterministic; this is one
observed response, not a promised output length.

Completion was delayed by 250 ms for the first 16 chunks and every 32nd chunk
thereafter (29 delayed chunks total); other completions were immediate.
The three-second pause followed completion 16. This tests early delivery
and later portions of the full response without turning the investigation
into a long typing-speed benchmark. All 29 blocked intervals had unchanged
generation and queue counters. Actual delays were 250.228–250.810 ms.

Times below are seconds since `prefill_begin`, monotonic origin
`38984783609071` ns. Model/context loading took 0.465773 seconds before the
eight-second focus delay, and is outside this table's time origin.

| Time | Event | Generated tokens | Response decodes | Submitted / completed chunks | Pending visible bytes |
| ---: | --- | ---: | ---: | ---: | ---: |
| 0.145811 | Prefill completed | 0 | 0 | 0 / 0 | 0 |
| 0.146327 | Token 1 sampled | 1 | 0 | 0 / 0 | 0 |
| 0.146412 | Chunk 1 submitted | 1 | 0 | 1 / 0 | 2 |
| 0.146568 | Chunk 1 accepted; completion withheld | 1 | 0 | 1 / 0 | 2 |
| 0.397047 | Chunk 1 completed | 1 | 0 | 1 / 1 | 0 |
| 4.238273 | Chunk 16 accepted; completion withheld | 16 | 15 | 16 / 15 | 2 |
| 4.488710 | Chunk 16 completed | 16 | 15 | 16 / 16 | 0 |
| 4.488742 | Pause observed | 16 | 15 | 16 / 16 | 0 |
| 4.488756 | Producer blocked at safe boundary | 16 | 15 | 16 / 16 | 0 |
| 7.490313 | Resume observed | 16 | 15 | 16 / 16 | 0 |
| 7.511679 | Token 17 sampled | 17 | 16 | 16 / 16 | 0 |
| 7.511751 | Chunk 17 submitted | 17 | 16 | 17 / 16 | 7 |
| 19.056499 | Token 418 sampled | 418 | 417 | 417 / 417 | 0 |
| 19.056631 | Final text chunk submitted | 418 | 417 | 418 / 417 | 1 |
| 19.056797 | Final text completion received | 418 | 417 | 418 / 418 | 0 |
| 19.079099 | EOG sampled: generation ended | 418 | 418 | 418 / 418 | 0 |

At the paused boundary and resume, all relevant counters were identical:
16 samples/non-EOG tokens, 15 response decodes, 16 submitted/accepted/completed
chunks, zero pending/in-flight output, and 73 raw/parser/visible bytes.
`generation_done` was false. The next token was sampled 21.366 ms after
resume, followed by another 401 tokens. The response ended naturally on
EOG, after the last text acknowledgement. This directly rules out “already
finished generation” as the reason for the measured pause inactivity.

Throughout the run there were zero model-compute starts with an uncompleted
chunk. Pending visible output peaked at **15 bytes** and the slot count at
one. Final retained parser history was **2144 bytes**, equal to generated
and visible bytes; history grew only as generation advanced. Reasoning and
incomplete UTF-8 suffix counts were zero. Total response-decode elapsed call
time was 8.356645 seconds and sampling 0.172585 seconds, spread through the
19.079-second timeline. These are instrumented wall durations, not CPU
seconds. The response was not computed during the initial 146-ms prefill.

## Controlled 40-token timelines

All times below are seconds since that run's `prefill_begin`. The trace
also retains absolute monotonic nanoseconds. For the short slow/pause run,
the origin was `38668230105950` ns.

| Time | Actual producer event | Generated tokens | Response decodes | Submitted / completed chunks | Pending visible bytes |
| ---: | --- | ---: | ---: | ---: | ---: |
| 0.228945 | Prefill completed (37 prompt tokens) | 0 | 0 | 0 / 0 | 0 |
| 0.229887 | Token 1 sampled | 1 | 0 | 0 / 0 | 0 |
| 0.229980 | Chunk 1 submitted | 1 | 0 | 1 / 0 | 4 |
| 0.230114 | Chunk 1 accepted; completion withheld | 1 | 0 | 1 / 0 | 4 |
| 0.480552 | Chunk 1 completed | 1 | 0 | 1 / 1 | 0 |
| 1.065421 | Chunk 4 accepted; completion withheld | 4 | 3 | 4 / 3 | 5 |
| 1.315864 | Chunk 4 completed | 4 | 3 | 4 / 4 | 0 |
| 1.315891 | Pause observed | 4 | 3 | 4 / 4 | 0 |
| 1.315936 | Producer blocked at safe boundary | 4 | 3 | 4 / 4 | 0 |
| 4.319131 | Resume observed after three-second hold | 4 | 3 | 4 / 4 | 0 |
| 4.344978 | Token 5 sampled after resumed decode | 5 | 4 | 4 / 4 | 0 |
| 4.345032 | Chunk 5 submitted | 5 | 4 | 5 / 4 | 1 |
| 13.981823 | Token generation ended at token 40 | 40 | 39 | 39 / 39 | 0 |
| 13.981892 | Final chunk submitted | 40 | 39 | 40 / 39 | 5 |
| 14.232520 | Final completion acknowledged | 40 | 39 | 40 / 40 | 0 |

At a `sample_end`/`generation_end` event the just-sampled token has not yet
been converted to a visible delta. This accounts for the final token count
of 40 preceding chunk submission 40. Finishing model computation about
251 ms before the final ACK is the expected one-chunk lead, not a complete
response queued before typing.

The pause was demonstrably mid-generation: `generation_done=false`, token
count 4 rather than 40, and response decode count 3. The mock had already
sent completion 4, so no outstanding ACK could cause that pause. Samples,
decode counts, raw/parser/visible byte counts, and pending/in-flight sizes
were identical at the safe boundary and resume. Token 5 appeared 25.847 ms
after resume. Across these four runs there were **zero** sampling/decode starts
with an uncompleted submitted chunk.

| Case | Prefill tokens / elapsed seconds | Final sample time | Final completion time | Maximum pending visible bytes | Final parser history bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| Short, immediate ACK | 37 / 0.216846 | 1.080081 | 1.080442 | 9 | 167 |
| Short, 250 ms ACK + pause | 37 / 0.228945 | 13.981823 | 14.232520 | 9 | 167 |
| Long, 250 ms ACK + pause | 737 / 3.427465 | 17.265467 | 17.516146 | 12 | 186 |
| Long, pause inside prefill | 737 / 3.419124 | 7.513489 | 7.513719 | 12 | 186 |

Each case produced 40 tokens and 40 completed chunks. Short delayed/paused
output matched short immediate output exactly (167 bytes), and the two long
runs matched exactly (186 bytes), using in-memory comparisons without logging
text. Actual delayed acceptance-to-completion intervals ranged from
250.173 to 250.801 ms. Pending sizes did not grow within any blocked interval.
The visible in-flight slot never exceeded one chunk. Reasoning and incomplete
UTF-8 suffix counts were zero for these particular runs.

The additional long-prompt test exercised a pause **inside actual inference**:

| Time | Event | Model state |
| ---: | --- | --- |
| 0.002408 | Pause observed by CPU callback | Prefill decode still in flight; zero response tokens |
| 3.419124 | Prefill call returned | One permitted prompt decode completed; zero response tokens |
| 3.419136 | Producer reached paused boundary | No decode in flight; no pending output |
| 6.421952 | Resume observed | Counters unchanged across the three-second hold |
| 6.423046 | First response token sampled | Same generation continued |

That test makes the safe-boundary limitation explicit: pause does not
interrupt the CPU kernel or abandon the active prompt decode. No second
decode or sample was scheduled before resume.

## Queue and scheduling findings

- `common_chat_session::feed()` appends to its private `input`, retaining
  parser history. Its cumulative `result.content` and the producer's
  `delivered` prefix also retain already-produced text. Growing history is
  not an unsent-output queue. Here it reached 167/186 bytes only as generation
  advanced after completions, and remained constant during blocked periods.
- `generate()` calls `emit()` after feeding a complete UTF-8 prefix.
  `emit()` calls `afsun_output::write()` synchronously. The next response
  decode is below that call in the same loop, with no independent producer
  task running ahead of it.
- `afsun_output::write()` submits one 1–64-scalar chunk, waits for acceptance,
  then waits for and validates completion before returning or advancing to
  the next chunk. That completion wait is the effective producer backpressure
  boundary. The single pending visible delta includes any current in-flight
  bytes; there is no additional token FIFO. Unsubmitted bytes are
  `pending_output_bytes - in_flight_bytes`.
- All visible bytes in these tests were drained incrementally. There was no
  growing queue behind a blocked consumer, no token computation during the
  intentional pause after the active decode finished, and no catch-up batch
  on resume. The first-token-before-first-ACK and final-token-before-final-ACK
  relationships are necessary, bounded work ahead of delivery.

These observations explain why a long prompt can cause a large initial CPU
burst while subsequent slow typing contains much shorter decode bursts.
They do not establish that every model/template emits one chunk per token.
The existing parser may withhold content for classification and non-visible
reasoning may advance without a text chunk. Traces of another configuration
should be checked for that distinction before changing scheduling.

## Reproduction and validation

Set MODEL to the existing local Qwen2.5-0.5B GGUF. The new test is explicitly
opt-in and requires that local file; ordinary tests fetch no models.

```sh
cmake --build ~/ravi/build/local --parallel 4 --target ravi test-afsun
~/ravi/build/local/bin/test-afsun --producer-backpressure \
    ~/ravi/build/local/bin/ravi "$MODEL" > /tmp/ravi-producer-backpressure.log

# Match the owner's -n 1024 defaults with a synthetic short story request:
~/ravi/build/local/bin/test-afsun --producer-owner-profile \
    ~/ravi/build/local/bin/ravi "$MODEL" > /tmp/ravi-producer-owner-profile.log
```

All five new scenarios passed, including the counter assertions. The four
controlled runs also passed their exact output comparisons. The default
sampling owner-profile run checks counters and ordering without assuming
repeatable text or an exact response length. The existing adapter CTest suite also passed in 79.18 s;
its unchanged protocol paths reuse that validation after the diagnostic-only
timestamp refinements. `git diff --check` passed. No broad benchmark, release
build, package, merge, tag or release was performed.

For a separate owner-run diagnostic against the physical daemon, the same
native binary accepts `RAVI_AFSUN_TRACE=1` with the existing CLI flags. Trace
records contain only event names, counters and timestamps, never prompt/text
contents or token IDs. Other ordinary stderr messages, such as the manual
approval code, remain ordinary stderr messages. The existing joint physical
validation gate still applies.
