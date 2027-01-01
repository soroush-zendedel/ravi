# Afsun keyboard output for Ravi and llama-cli

This Linux x86_64 fork types one generated assistant response through the Afsun text API. Use a local decoder-only GGUF and a trusted chat template. The normal terminal chat remains the default.

The Ravi alpha package includes the native text-streaming client only. It requires the separate Afsun application to expose its native Unix socket endpoint; Ravi does not install or start that service. Afsun authorization and manual physical approval remain required.

## Build

From the checkout root, with Bash, CMake, Ninja and a C++17 compiler, run

```sh
cmake --preset ravi-local
cmake --build --preset ravi-local --parallel 4 --target ravi test-afsun
ctest --test-dir build/local -R '^test-afsun$' --output-on-failure
```

The preset targets Linux x86_64 and enables the server build option needed by the CLI. The adapter uses libc and the existing common library. Unsupported platforms reject the destination during configuration.

## Use and approve

**Owner validation required.** Text goes to whichever window has focus. Enter or Tab can execute commands or change focus. Start with a blank disposable editor, both permissions off, no held modifiers and a short output limit. Keep shells and sensitive applications out of focus.

```sh
build/release/bin/ravi -m model.gguf --output afsun
build/release/bin/ravi -m model.gguf --offline --output afsun --afsun-layout us -n 16 -p 'Write a short greeting in English.'
build/release/bin/ravi -m model.gguf --offline --output afsun --afsun-device DEVICE_ID --afsun-layout fa -n 32 -p 'Write a greeting in Persian using only Persian letters and spaces.'
```

1. Provide a prompt with `-p`, `-f` or one line of stdin before approval. The model loads without a warmup. No session exists while waiting for the prompt.
2. The CLI requests only text on `$XDG_RUNTIME_DIR/afsun/external.sock` (fallback `$HOME/.cache/afsun/external.sock` when unset). Each omitted override stays absent. Afsun selects its configured defaults, verifies the physical device and enforces all permissions.
3. Compare the code on stderr with the trusted Afsun UI. Verify the requesting client, device, capability and layout. Approve manually within 60 seconds in Afsun or with `afsun external approve DEVICE_ID CODE`. Decline any mismatch.
4. After the grant, focus the editor within eight seconds. Set its layout yourself beforehand. The CLI changes no keyboard, focus or compositor settings. Prompt evaluation starts after this delay.
5. The process exits after one answer. A new run needs fresh approval. SIGINT or SIGTERM cancels. There is no replay, fallback output or automatic device substitution.

`--output` already accepted a transcript filename. Only the exact CLI value `--output afsun` is reserved. Use `--output-file afsun`, `-o afsun` or `--output ./afsun` for that filename. Keyboard and transcript output cannot be combined. Overrides require the keyboard destination.

## Implementation and limits

- `src/common/arg.cpp` and `src/common/common.h` handle CLI selection. `src/cli/CMakeLists.txt` gates Linux support and registers the test. `src/cli/cli.cpp` dispatches before creating the normal CLI context.
- The regular CLI runs an HTTP server thread in `cli-server.h` and reads SSE in `cli-context.cpp`. The server appends results independently in `src/server/server-queue.cpp`. Blocking that reader would allow generation ahead of delivery.
- `src/cli/afsun-chat.cpp` owns the synchronous producer. It uses common model initialization, Jinja chat session, prompt part marks, sampler, common batch and `llama_process`. No server, TCP listener, subprocess, or generated-token queue participates in keyboard mode. The CPU graph abort callback services control frames and signals without aborting for pause alone. The same producer checks before and after decoding and sampling. Cancellation is cooperative at graph and loop boundaries. Tokenization, parsing, sampling, a running kernel and cleanup can delay exit.
- Only appended `common_chat_session` assistant content is emitted. Separately parsed reasoning and tool calls are excluded. Special-token rendering is disabled except for parser-preserved markers. A surfaced preserved control marker or revision of delivered content stops the session. A template that classifies reasoning or markup as plain content can still type it. There is no heuristic removal or guarantee about model-authored text. A model can repeat user input. Test the template privately first.
- This is single-turn local text chat. No remote server, media, raw completion, interactive commands, speculative pipeline, context shifting or continuation. The response is limited by the context, `-n` and a 1 MiB generated-byte cap. A one-line stdin prompt also has a 1 MiB cap. Use a template without extra stop strings. Reverse prompts, special output, JSON schema, reasoning budgets and backend sampling are rejected. User GBNF constraints are supported. Output structured as ordinary content, including JSON, remains literal.
- `plugins/output/afsun/afsun.h` and `plugins/output/afsun/afsun.cpp` implement version 1 LF-delimited JSON. The decoder carries at most three incomplete UTF-8 bytes between pieces. Invalid or truncated text fails. The chat parser retains bounded answer history and may delay a delta until it can classify it. Tokens with no displayable content can advance. Each visible delta drains synchronously in requests of 1-64 Unicode scalars, at most 2048 bytes with LF, with one request outstanding. Both counts must match in order. Only completion releases the producer. Afsun controls Native, Fixed and Natural pacing and live speed edits.
- The adapter polls during approval, focus and acknowledgements, with signal checks at most 100 ms apart during these waits. Deadlines follow the Rust client (5 s pending, 65 s grant, 5 s acceptance, 7 s per scalar plus 10 s completion, 2 s close or partial frame). Negotiated pause suspends only the completion deadline as described below. Short writes, malformed replies, unsupported characters, denied controls, EOF and revocations are terminal. Disconnect discards outstanding work. Successful completion uses close and waits for closed. A prefix may already have reached the backend. Completion confirms backend submission only.
- US covers printable ASCII. Standard Persian supports Afsun's mapped letters, punctuation, digits and ZWNJ. It does not generally accept Latin prose. No transliteration, replacement, normalization or clipboard fallback. LF and Tab require separate permissions. See Afsun `docs/architecture/0022-native-text-streaming.md`, `src/text_client.rs` and `src/daemon/external/text.rs`.

## Stage 23B: cooperative pause/resume

The wire contract is Afsun Stage 23A commit
[`f4df34e74ebb47387b1a46a4be3da780c508c90e`](https://github.com/soroush-zendedel/afsun/blob/f4df34e74ebb47387b1a46a4be3da780c508c90e/docs/architecture/0022-native-text-streaming.md#stage-23a-negotiated-pauseresume-stage-23b-contract).
Ravi requests `features:["pause_resume"]` on open and enables the protocol
only when the physical authorization grant confirms that feature and the
initial `running` state. No new CLI flag is needed. A grant without features
continues in legacy mode, with no asynchronous state or liveness messages.

Published Afsun v0.2.0-beta.3 negotiates pause support through the grant.
Published Afsun v0.3.0-beta.1 adds the producer status and tolerance-control
feedback used by Afsun hesitation. Published Afsun v0.4.0-beta.1 is required
by Ravi v0.5.0-alpha.1's coordinated release workflow and adds native manual
generation support. Older daemons remain compatible with supported
legacy modes: optional producer status is used only when granted, and Pause
requires producer controls to be explicitly granted.
Published Afsun v0.2.0-beta.2 rejects the open feature field. Only an exact
`invalid_request` as the first reply, before any pending approval, permits
one fresh connection with a legacy open. Ravi prints that fallback and asks
for fresh physical approval. It preserves device/layout overrides. It never
retries after a pending code, denial, grant, timeout, malformed reply or
connection loss, and never retries text. This narrowly limited fallback was
explicitly authorized for Stage 23B. Legacy sessions cannot pause; their
finite completion timeout remains unchanged.

Negotiated `session_state` events are consumed in socket order independently
of acceptance, completion and capabilities replies. One adapter owns all
reads: the synchronous producer and, while that producer is inside decode,
CPU worker 0's existing abort callback. No new thread or service is used.
The callback handles revocation, disconnect and liveness but lets a paused
inference operation finish. The producer blocks in `poll` at its next safe
boundary, retaining the same context, KV cache, sampler and generation index.

The maximum inference work in flight is **one already-entered
`llama_process` call**: at most `llama_n_batch(ctx)` prompt tokens during
prefill (possibly several internal microbatches), or one response token
during generation. An already-entered sampling operation may also finish
before its following check. No further decode or sampling operation starts
once pause is observed at a producer boundary. CPU kernels are not
instantaneously interrupted. Token limits and context limits are unchanged;
resume continues the same generation without a new task, model load or
catch-up work.

The loaded model, KV cache, sampler, prompt and bounded parser history stay
in memory throughout pause; pause is not a memory-release mechanism. The
existing 1 MiB generated-text/parser limit, incomplete UTF-8 suffix of at
most three bytes, one pending visible delta bounded by that limit, and one
wire chunk of at most 64 scalars remain in force. The receive buffer is at
most 2048 bytes. No additional token queue accumulates during pause.
Completion still provides the only credit to submit the next chunk.

After observing `paused`, Ravi suspends only the chunk completion deadline.
A transition back to `running` restores the normal `7 * scalar_count + 10`
second completion budget. Acceptance (5 s), approval, partial-frame (2 s)
and close (2 s) deadlines remain bounded. Negotiated sessions send one
`capabilities` query every 15 seconds, with at most one outstanding query,
and terminate if its reply is absent for 10 seconds. This continues during
pause and model execution at callback boundaries. Capabilities replies give
no completion credit and never reset a completion deadline. A silent daemon
is detected within 25 seconds of the last query cycle, plus any currently
uninterruptible CPU operation. EOF and socket errors terminate immediately
when serviced. Blocking waits check signals at most 100 ms apart.

Physical revocation, `stream.cancel`, Ctrl+C, SIGTERM, daemon shutdown and
connection loss all terminate the session. Pending text is discarded by
closing the connection; it is never flushed after cancellation. A queued
resume cannot revive a terminated session. A new run requires new approval.
Normal terminal, HTTP and multimodal inference keep their existing paths.

### Focused owner validation (joint Stage 23A/23B gate)

These are owner commands, not automated hardware tests. Use an already
configured Afsun daemon built from `f4df34e` or a compatible later commit on
`feature/stream-pause-resume`. Verify the checkout before building; do not
replace a running service or change device permissions implicitly:

```sh
git -C ~/afsun branch --show-current
git -C ~/afsun merge-base --is-ancestor f4df34e HEAD
cargo build --manifest-path ~/afsun/Cargo.toml --locked
~/afsun/target/debug/afsun --version
```

After stopping any previous daemon through your established workflow, run
the built binary in a dedicated terminal:

```sh
~/afsun/target/debug/afsun daemon
# In another terminal, configure the intended controller:
~/afsun/target/debug/afsun tui
```

In Afsun's TUI, explicitly bind `stream.toggle_pause` (or separate `stream.pause` and
`stream.resume`) to the intended controller. Keep LF/Tab disabled initially,
use a matching blank disposable editor, and check stop-on-press policy: a
press configured to revoke remains authoritative over a pause action.

```sh
cmake --preset ravi-local -S ~/ravi
cmake --build ~/ravi/build/local --parallel 4 --target ravi test-afsun
ctest --test-dir ~/ravi/build/local -R '^test-afsun$' --output-on-failure --timeout 150

# Replace these values with the existing local model and enrolled device.
MODEL=/absolute/path/to/model.gguf
DEVICE_ID=your_enrolled_device_id
~/ravi/build/local/bin/ravi -m "$MODEL" --offline --output afsun \
    --afsun-device "$DEVICE_ID" --afsun-layout us -c 2048 -n 128 \
    --temp 0 --seed 42 -p 'Write a short story using English letters spaces and punctuation.'

# In a separate terminal, compare the code and all trusted approval details.
~/afsun/target/debug/afsun external status "$DEVICE_ID"
~/afsun/target/debug/afsun external approve "$DEVICE_ID" CODE
~/afsun/target/debug/afsun external status "$DEVICE_ID"
# On a separate cancellation run:
~/afsun/target/debug/afsun external revoke "$DEVICE_ID"
```

Focus the editor within eight seconds after approval. Verify stderr says
`pause/resume mode`. Pause during typing and between chunks, hold for at
least 30 seconds, change speed while paused, then resume multiple times.
Include one pause longer than 458 seconds to exceed the largest legacy
64-scalar completion budget. Check exact order, no missing/duplicated text, no catch-up burst, and retained
session identity. Repeat during a long prompt evaluation. Compare with an
unpaused deterministic run using the same model, prompt, seed and limits.
Repeat with a Persian model/template and matching `--afsun-layout fa`.

On separate newly approved runs, cancel while paused using the bound
`stream.cancel`, physical revocation/stop-on-press, Ctrl+C, daemon shutdown,
and designated device disconnect. Confirm session cleanup, released keys,
no further typing and no reconnect. Repeat ordinary typing with the
published v0.2.0-beta.2 daemon to verify the single legacy fallback and fresh
approval; a pause action must not claim producer support in legacy mode.
Record desktop/editor, layouts, device transport and any delivered prefix.
Do not merge or release until both projects pass this joint physical gate.

## Physical validation gate

Only the owner should proceed with the following checks after reviewing the diff.

- Verify designated device presence, permissions, trusted approval details and denial. Test missing and disconnected devices without changing access policies.
- Confirm US punctuation and Persian letters, digits and ZWNJ in a matching empty editor. Compare actual displayed text with expected characters. Check denied LF and Tab first.
- Check Native, Fixed and Natural speeds, including a live speed edit. Check for missing starts, dropped events and held modifiers.
- Verify cancellation at focus, prompt and mid-response, including revocation, SIGINT, SIGTERM and designated stop-on-press when explicitly enabled. Check unrelated keyboards and mice still work normally. Verify no reconnect or replay.
- Confirm normal close releases the session. Record desktop, application, layout, transport, timing and any delivered prefix separately from simulation.

## Stage 22 validation report

Local baseline `634586a19b685dc304ab12a8f681d69656b27016` imports the selected 1.1.1-dev source (original build 0, upstream commit unknown). It includes upstream attribution, backends, UI inputs and all 137 model fixtures/templates. Local experiments, old builds, results, virtual environment and caches were excluded. The integration is the direct child of this baseline on `feature/afsun-output` (the commit adding this file). To display both IDs, run

```sh
git log -2 --format='%H %s' feature/afsun-output -- docs/afsun.md AGENTS.md
```

The protocol reference was the local Afsun checkout at `b7148f9`. All keyboard tests used a private mock Unix endpoint. No live approval, hardware, pacing, Bluetooth, desktop delivery or application focus testing took place.

### Reproduce

```sh
cmake --build build-cpu -j 6 --target llama-cli test-afsun test-arg-parser test-chat \
    test-chat-peg-parser test-chat-template test-chat-auto-parser test-grammar-integration \
    test-sampling test-unicode test-tokenizer-0 test-grammar-parser test-json-schema-to-grammar
ctest --test-dir build-cpu -R '^test-(arg-parser|chat|chat-peg-parser|chat-template|chat-auto-parser|grammar-integration|sampling|unicode|tokenizer-0-.*|grammar-parser|json-schema-to-grammar|afsun)$' -j3 --output-on-failure --timeout 40
build-cpu/bin/test-afsun "$PWD/build-cpu/bin/llama-cli" "$MODEL"
```

Set MODEL to a local Qwen2.5 0.5B GGUF. The optional model tests spawn only the CLI under test, with a temporary private runtime directory. The regular protocol test needs no model. The upstream argument test includes external HTTP assertions. It stalled on the first attempt and passed on retry. The final CTest run passed 26/26 in 2.99 s (25 upstream tests plus the adapter suite).

`tests/test-afsun.cpp` checks CLI defaults and transcript aliases, manual approval framing, grant defaults and overrides, UTF-8 fragments and invalid input, Persian ZWNJ, JSON escapes, 64-scalar splitting, slow acknowledgements, wrong counts/order, unsupported characters, denial, idle and streaming interruption, malformed and oversized replies, disconnection, truncated UTF-8 and normal close. All eight optional model scenarios passed with empty stdout. The constrained Persian answer matched all 13 bytes including ZWNJ. An unavailable-socket trace showed only AF_UNIX connect, exit 1 and empty stdout. Invalid layout, orphan override, transcript conflict and empty stdin failed closed. The build with LLAMA_AFSUN disabled rejected the destination. The final build has it enabled.

### Measurements

Linux x86_64, GNU 13.3.0, fresh CPU-only Release builds with shared libraries. The local model blob starts with `sha256-c5396e06af29`. Each terminal run used the same options on baseline and feature binaries.

```sh
/usr/bin/time -v build-cpu/bin/llama-cli -m "$MODEL" --offline -c 1024 -t 4 -n 40 --temp 0 --seed 42 -st \
    -p 'Write a story about a green boat.' --output transcript.txt
```

| Metric | Baseline | Feature, terminal |
| --- | ---: | ---: |
| llama-cli bytes | 1,559,304 | 1,559,304 |
| libllama-cli-impl.so bytes | 268,744 | 369,960 |
| libllama-common.so bytes | 7,287,488 | 7,292,512 |
| Median generation tokens/s (3 runs) | 46.3 | 45.2 |
| Range, tokens/s | 45.2-48.1 | 44.5-47.7 |
| Median peak RSS, KiB | 510,804 | 510,764 |
| CPU ticks in 3 s waiting for stdin | 0 | 0 |
| Median SIGINT to exit during generation, ms | 81.32 | 83.07 |

All six transcript files matched byte for byte. SIGINT measurements used three additional runs per binary with a 900-token limit, interrupted after the opening words appeared. The small samples include system noise. Process ticks come from Linux procfs at 100 Hz. Zero ticks means below timer resolution. The normal server result queue has no per-output acknowledgement limit.

The simulated English session produced 160 bytes in 40 chunks with peak RSS 506,544 KiB. From first request to close took 1.815 s including a deliberate 1 s wait, approximately 47.9 inter-chunk intervals/s excluding the hold (39 / 0.815). This excludes loading, authorization, focus and prompt decoding. It measures the mock exchange with inference, not physical typing speed. During each one-second hold after acceptance the producer thread consumed zero measured ticks and no next request arrived. Worker threads can briefly consume CPU after a graph. During two seconds of focus wait the process used zero measured ticks. The bound is one outstanding request, up to 64 scalars, with no producer queue. Parser state and incomplete UTF-8 are accounted for separately above.

| Simulated event | Event to CLI exit, ms |
| --- | ---: |
| Denial with overrides | 45.51 |
| SIGINT awaiting approval | 48.72 |
| Revocation during focus | 43.81 |
| Revocation during long prompt evaluation | 52.60 |
| Physical input after acceptance | 50.53 |
| SIGTERM after acceptance | 45.22 |

These are single observations including process teardown. The long-prompt test waited for CPU activity after the grant before revoking. The numbers are neither latency guarantees nor measurements of physical key release.

### Owner-reported Stage 22 physical validation

The owner separately reported successful native model-to-Afsun typing at `e19b113`, live typing-speed changes, independent use of a personal keyboard and mouse, physical interruption and revocation, and English and Persian layout behavior. These observations apply to Stage 22. Stages 23 and 24 require owner review and physical validation; automated tests do not inject desktop keyboard input.

## Stage 23B validation report

A later [producer backpressure investigation](afsun-backpressure.md) measures
actual sampling/decoding counters separately from output acknowledgements and
CPU-idle observations. It includes opt-in, content-free tracing and focused
slow-delivery tests.

Baseline: clean `main` at `1e9db0403e6f28ba68b29fe66047286790c19552`,
verified against origin before creating `feature/afsun-pause-resume`.
The sibling Afsun checkout was read at `f4df34e` and its v0.2.0-beta.2 tag;
its source and working tree were left unchanged. Only the local Linux
x86_64 CPU targets `ravi` and `test-afsun` were built. No release build,
package generation, model download or live Afsun session was performed.

The final `test-afsun` CTest run passed in **79.18 seconds**. It covers legacy
grants and the single pre-approval rejection fallback, no fallback after
pending approval, negotiated state handling during the CPU callback and
producer boundaries, repeated pauses and exact 64+1 scalar chunk ordering,
terminal cancellation without revival or further text, partial/malformed
frames and bounded framing. Real protocol deadlines cover a 30-second pause
beyond the one-scalar 17-second completion budget, valid paused liveness,
missing liveness, unchanged active completion timeout despite heartbeat
replies, and the 5-second acceptance deadline while paused. Existing UTF-8,
denial, acknowledgement ordering/count, CLI destination and transcript-alias
regressions also passed.

All **13 optional local-GGUF scenarios** passed with Qwen2.5 0.5B (local blob
`sha256-c5396e06af294bd101b30dce59131a76d2b773e76950acc870eda801d3ab0515`).
The repeated-pause answer matched the uninterrupted reference exactly:
167 bytes in 40 chunks. Pausing during long prompt evaluation likewise
matched its reference: 186 bytes in 40 chunks. The Persian constrained answer
matched all 13 bytes including ZWNJ. Denial, approval/focus/inference
cancellation, physical-input error, SIGTERM, and paused SIGINT/revocation
passed; all Afsun-mode subprocesses had empty stdout. The separate ordinary
terminal/transcript smoke run exited successfully and produced the expected
English greeting through the existing terminal path.

To repeat the model scenarios, set MODEL to an existing local Qwen2.5 0.5B
GGUF (the mock endpoint never injects desktop keys):

```sh
~/ravi/build/local/bin/test-afsun ~/ravi/build/local/bin/ravi "$MODEL"
```

Generation-thread CPU was sampled from `/proc/PID/task/PID/stat` on the
producer/main thread at **100 ticks/second**, over two-second observation
windows. For response pauses the mock sent completion *before* pause, so
completion backpressure had already been released. The final run measured
zero ticks in each of five windows: two response pauses, one prompt-evaluation
pause, and the two paused cancellation cases. An earlier run observed one
tick in one window; zero is below procfs resolution, not a claim of zero
control-processing cost. These are generation-thread measurements, not
whole-process CPU measurements. The test log's peak RSS is separately a
whole-process lifetime maximum; pause-specific memory usage was not measured.
Loaded model and generation state retention are preserved by the same live
objects and verified by the resumed-output comparisons.

In the final run, paused SIGINT and revocation took 37.00 ms and 36.70 ms from
mock event to process exit, respectively, including cleanup. These single
local observations are not latency guarantees or physical key-release
measurements. The joint Stage 23A/23B device, desktop, liveness and cleanup
checks above remain required before merging or releasing.

### Owner-reported Stage 23B physical validation

The owner confirmed live typing-speed adjustment, pause and resume, and an
extended pause followed by successful continuation. The owner also
disconnected the physical authorization device while paused; Ravi terminated
after revocation and did not continue automatically when the device was
reconnected. These are owner-reported physical checks. No physical timing
measurements were collected.
