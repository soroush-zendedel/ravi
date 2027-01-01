# Stage 27A — One Step at a Time

Manual generation is an opt-in terminal mode for the local Linux x86_64 CPU runtime. The default is `--generation-mode auto`. Stage 27A follows the decision boundary in `investigation/stage27-manual-inference` at `2bd8255`.

## Try it on the owner's machine

Run from `~/ravi` with the existing Human build and local GGUF.

```sh
cd ~/ravi
MODEL="$HOME/Desktop/tts-bench/models/qwen2.5-0.5b/qwen2.5-0.5b.gguf"
run_colors() {
    build/human/bin/ravi --offline -m "$MODEL" \
        -p 'List four colors as a comma-separated list.' \
        --single-turn --simple-io --no-display-prompt \
        -c 1024 -t 2 -tb 2 -n 12 --temp 0 --seed 42 \
        --compute-policy human --poll 0 --poll-batch 0 "$@"
}

run_colors
run_colors --generation-mode manual
run_colors --generation-mode manual --hesitation pause --hesitation-tolerance 0
```

1. Compare the first two runs. The second should show zero generated tokens after the prompt. Wait several seconds, then tap Space once. Look for the count to advance to one and stay there. Use Enter for the next step. Continue until the same token limit or natural end. Compare the generated text, allowing for status messages on stderr.
2. In the third run, press `p` during the uncertainty wait. Raise tolerance with `+` until uncertainty clears. Space should still be discarded. Press `p` again. Check that the count stays at zero until a new step. Lower tolerance with `-` at a later wait to block the current distribution again. Cancel with `q`.
3. Run `build/human/bin/ravi tui`. Select the local model and a terminal profile. Set Human under Compute settings and `manual` under Inference settings → Generation mode. Check the resolved value and its source. Start a session, submit a prompt, step, cancel and check the session result. Reopen the profile and verify that only the saved settings persist. An explicit `--generation-mode auto` overrides a saved manual selection.

### Controls during a response

| Key | Effect |
| --- | --- |
| Space or Enter | Request one selection at a displayed step wait. |
| `p` | Toggle operator pause. Clearing it supplies no permit. |
| `+` or `-` | In hesitation Pause only, change the active tolerance by 0.05 within 0–1. Equality permits a step. |
| `q`, Ctrl+C or Ctrl+D | Cancel the session. Closing the input also terminates the wait. |

These are single keys. Do not append Enter to another command. Normal prompt editing resumes between completed turns. Readiness, blockers, discarded input, committed count and final steps consumed are reported on stderr. For a separate view, redirect stderr to a file and watch it with `tail -f` in another terminal. The normal CLI banner, prompt and timing display still apply. Status does not enter the generated message or transcript.

A terminal supplies bytes and cannot distinguish a physical key press from system key repeat. Tap once and release. Only one step can be taken per readiness window. Extra bytes already available in a burst, during prompt evaluation or during the active step are discarded. A repeat arriving **after** a fresh wait opens can act as a new request.

## What a step authorizes

- Prompt processing needs no step. Its final logits are already the input to the first decision. The [common sampler](../../src/common/sampling.cpp) synchronizes and prepares that row once, including any Stage 26 score. Stop and invalid distributions retain their existing behavior. Pause retains the same score through operator and tolerance changes.
- [The gate](../../src/common/manual-step.h) holds at most one provisional request for the current opportunity. A blocking condition discards it even when cleared in the same input burst. The [managed slot](../../src/server/server-context.cpp) drains available commands, spends the permit just before selection and checks controls again before acceptance. No RNG draw, grammar application or additional inference occurs while waiting. Grammar rejection and retry belong to one selection.
- Each accepted non-EOG ID counts once, including hidden and non-visible pieces. Existing UTF-8 assembly, parser, stop and special-token rules still apply. One token can yield no text or multiple characters. The same permit covers the ordinary continuation decode of that ID into KV **only if generation continues**. The next row requires a fresh permit.
- An EOG decision consumes one step without incrementing the manual generated count. A limit after N positive selections needs N−1 response decodes. Natural EOG after N generated tokens needs N+1 selections and N response decodes. The terminal's ordinary usage bookkeeping includes EOG. Manual results report confirmed non-EOG commits and consumed permits separately.
- Pause and cancellation are cooperative. An active kernel may finish before the next check. A pause after selection holds that exact choice. Resume can finish an already authorized operation. Cancellation abandons unfinished work and keeps the confirmed count. No controls or credit survive into another turn. Active tolerance can carry across turns of the same session as in Stage 26.

## Runtime limits

Manual mode needs a local decoder-only text model, one managed slot and non-OpenMP Human workers with both effective polling levels at zero. Remote servers, backend sampling, speculative decoding, media and context shifting are rejected. Terminal manual generation remains unchanged. Manual Afsun generation uses the native text producer and the same permit gate. A private per-run credential on the existing local CLI server prevents unrelated requests from taking the terminal slot. No public HTTP stepping API is added.

The slot uses blocking `poll` with a 250 ms cancellation check. It keeps the existing stream start marker and SSE keepalives. No new worker, background generation or deliberation is involved. Asynchronous terminal rendering may trail commitment. End-to-end CLI timing includes the operator's wait. It is unsuitable as an inference benchmark.

## Focused validation

```sh
cd ~/ravi
MODEL="$HOME/Desktop/tts-bench/models/qwen2.5-0.5b/qwen2.5-0.5b.gguf"
cmake --build build/human -j 4 --target ravi test-sampling test-configuration test-afsun
ctest --test-dir build/human --output-on-failure -R '^(test-sampling|test-configuration)$'
build/human/bin/test-afsun --settings-and-results
python3 -B tests/test-manual-inference.py build/human/bin/ravi "$MODEL"

# With an existing OpenMP build
cmake --build build/openmp -j 4 --target test-sampling test-configuration test-afsun
ctest --test-dir build/openmp --output-on-failure -R '^(test-sampling|test-configuration)$'
build/openmp/bin/test-afsun --settings-and-results
```

The Human build passed the focused sampling and configuration checks and the Afsun settings, protocol and deadline tests. The OpenMP build passed configuration checks that preserve Human-policy rejection and the Afsun settings-only check. The settings-only invocation uses the existing test host without opening an Afsun socket. The opt-in Python PTY check uses the standard library, local Qwen2.5-0.5B vocabulary and synthetic prompts. It reads verbose logs in temporary files. No downloads are needed.

| Local Human observation | Result |
| --- | --- |
| Greedy, seed 42 | Automatic and stepped IDs both `16 13 3731 198 17 13 8697 198 18 13 7840 198`. 12 permits and 11 continuation decodes. |
| Temperature 0.7, seed 42 | Both `6033 11 21958 11 25462 11 7840 151645`. The last ID was EOG. Eight permits and seven commits. |
| Idle before first and second selections | Each one-second hold measured zero additional process CPU ticks in `/proc/PID/stat`. Sampled ID and response decode counts stayed at 0 and 1 respectively. The tick measurement is coarse and cannot exclude short wakeups. |
| Input and cancellation | Prefill and burst input discarded. A separate probe sent four spaces at the first response decode and saw one commit through cancellation. Stacked pauses, lowered tolerance, `q`, SIGINT, cancellation after one token, fresh-turn reset and terminal mode restoration passed. |
| Output and stopping | A grammar forced 🪷 over three non-EOG steps plus EOG. No partial character appeared. First-selection EOG, zero and one token limits, 255 prompt tokens in a 256-position context, hesitation Stop and automatic Pause resume passed. |

These results cover the local model and simulated terminal. Physical terminal ergonomics and owner TUI validation remain open. The checks did not exercise a full transport outage or long-duration waits.

## Stage 27B-B — native Afsun stepping

Manual Afsun requests all four native text features in one `open`: `pause_resume`, `producer_controls`, `producer_status`, and `manual_step_v1`. Afsun must grant all four. Missing or partial support ends the session before the focus delay, prefill or output; Ravi does not retry legacy or switch to automatic generation. Automatic Afsun keeps its previous feature negotiation and legacy fallback.

At a ready boundary Ravi reports `producer_status` with the configured tolerance, optional uncertainty, the existing producer state, and a `manual` object. For example:

```json
{"v":1,"op":"producer_status","session":"SESSION","tolerance":0.66,"state":"paused","manual":{"phase":"waiting","committed":6,"ready_id":7}}
```

`waiting` and `blocked` map to producer state `paused`; `generating` and `output` map to `generating`; `idle` maps to `idle`. Every manual-session snapshot includes `manual`. `committed` counts selected non-EOG tokens, including tokens that produce no visible bytes. `ready_id` is a fresh positive unsigned 64-bit ID and appears only in `waiting`. `last_id` and `result` appear together after a request is resolved; `result` is `accepted` or `discarded`. `tolerance_enabled` appears as `true` only for hesitation Pause sessions. Status requests retain their accepted ACK. Afsun asks for one selection with:

```json
{"v":1,"ok":true,"event":"producer_control","control":{"type":"token_step","ready_id":7}}
```

The ID authorizes one sampler selection. It does not authorize text completion or another selection. Ravi reports the selection, then sends visible text through the existing one-chunk acceptance and completion path before decoding the continuation and advertising another ID. Pause, tolerance and cancellation invalidate a pending opportunity; tolerance or operator resume never supplies a permit. Requests received while busy or with a stale ID are discarded, and queued events cannot become future generation credit.

The owner should have the Stage 27B-A Afsun build running with its authorized external text producer available. In a second terminal, run:

```sh
cd ~/ravi
MODEL="$HOME/Desktop/tts-bench/models/qwen2.5-0.5b/qwen2.5-0.5b.gguf"
build/human/bin/ravi --offline -m "$MODEL" \
    -p 'List four colors as a comma-separated list.' \
    --output afsun --generation-mode manual --compute-policy human \
    --poll 0 --poll-batch 0 -c 1024 -t 2 -tb 2 -n 12 --temp 0 --seed 42
build/human/bin/ravi tui
```

Approve the displayed device, layout and code in Afsun, then focus an empty editor during Ravi's focus interval. Confirm that text stays unchanged while `waiting` is shown, one physical step advances one committed token, and another readiness ID appears only after the output chunk completes. Try physical pause followed by resume and verify the old ID no longer works. For hesitation Pause, lower tolerance and confirm `blocked` with no selection; restore tolerance and confirm a new ID still needs a physical step. Check cancellation and revocation while waiting. In the TUI command, select Human compute, Afsun output and Manual generation. Reopen the profile after the run: output and generation settings may persist, but readiness and permits must not.

For a local exact-token check, set `RAVI_AFSUN_TRACE_TOKEN_IDS=1` for one automatic and one manual run with identical prompt, seed and sampling settings; compare the `AFSUN_TOKEN_ID` lines. Token IDs go to stderr only when this variable is explicitly enabled. `RAVI_AFSUN_TRACE=1` remains the separate content-free state and backpressure trace.

The focused adapter tests cover mock negotiation, complete and partial capability grants, no legacy fallback in manual mode, a token-step request during status acknowledgement, status disposition and bounded tolerance updates. The local Qwen2.5-0.5B check matched all 12 IDs for seed 42 and the prompt above. A one-second manual wait used 0 process CPU ticks; `/proc` reported 100 ticks per second, so this measurement resolves only 10 ms increments. The owner-reported physical observations below are separate from these focused checks.

### Owner-reported physical observations

The owner reports that physical dial stepping works, generation stops at the
configured hesitation threshold, increasing tolerance clears the hesitation
blocker, and Ravi still waits for a fresh manual generation permit. These are
owner-reported observations, separate from the mock token-ID and process-tick
measurements above. No physical disconnect, rapid-spin or extended-idle
validation is claimed here.
