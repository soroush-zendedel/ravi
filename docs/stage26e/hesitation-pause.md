# Stage 26E — The Art of Hesitation

Stage 26E adds a cooperative `pause` mode to the Stage 26D token uncertainty
controller. It waits before sampling the pending next token. It is not a
factuality, knowledge, or hallucination detector.

## Owner observations from Stage 26D

For the owner's same question about the blue sky, the owner reported:

| Mode or tolerance | Owner-reported result |
|---|---|
| Observe | 102 generated tokens; maximum uncertainty 0.876306 |
| Stop, 0.90 | 48 generated tokens; normal completion |
| Stop, 0.10 | Zero generated tokens |
| Stop, 0.30 | Two generated tokens |
| Stop, 0.66 | 16 generated tokens, then stop at uncertainty 0.766060 |

These are owner observations from separate runs. They are not deterministic
comparisons and do not establish factual correctness or a general relationship
between uncertainty and answer quality.

## State and generation boundary

The unit-temperature raw-logit score remains
`1 - max_i(softmax(logits)_i)`. When Pause sees a score above the active
tolerance, the sampler has copied the raw logits into its existing candidate
buffer but has not applied the sampling chain, advanced sampler state, drawn a
token, accepted a token, decoded another token, or delivered output.

The pending score and raw distribution remain in the existing sampler. The
managed terminal runtime blocks on terminal input using `poll(2)` with a
250 ms cancellation check. It does not busy wait or start another worker.
After the uncertainty condition and any independent user-pause condition have
both cleared, the existing sampler chain is applied once to the retained
distribution. No model call or prefill is repeated. Context, KV cache, token
order, and sampler state stay in place during the wait.

The initial tolerance is experimentally defaulted to `0.66`; each live
adjustment changes it by `0.05`, clamped to 0..1. The active tolerance is
runtime session state, separate from the saved
profile's initial tolerance. Increasing or decreasing it does not persist a
profile edit. The active value is carried across turns in the same terminal
session.

## Terminal controls

When Pause is reached, Ravi writes controls and status to stderr, separate
from generated output:

- `+` then Enter: increase active tolerance by 0.05, capped at 1.
- `-` then Enter: decrease active tolerance by 0.05, floored at 0.
- `p` then Enter: toggle a separate user-pause condition.
- `q` then Enter: cancel the session.

The display gives the current pause reason, pending uncertainty, active
tolerance, and minimum tolerance required to continue. Equal tolerance
permits the pending distribution. If the uncertainty condition clears while
the user pause remains active, Ravi continues waiting. Clearing the user
pause cannot bypass a still-active uncertainty condition.

Pause is available only for Ravi's interactive managed terminal runtime. It
requires a TTY and the non-OpenMP Human compute policy, with both polling
levels at zero. This keeps persistent workers in their existing blocking
wait mode during the session pause. Ravi rejects the mode if those runtime
capabilities are unavailable. Afsun Pause is rejected because this stage provides no safe
live tolerance control for a real Afsun session. Existing Afsun authorization,
manual pause, and revocation behavior are unchanged. The TUI's shared
Inference settings expose `pause`; saving a profile does not start a session.

## State transitions

```text
next-token raw logits
        |
        +-- uncertainty <= active tolerance -----------------> sample once
        |
        +-- uncertainty > active tolerance --> retain logits and score
                                                   |
                                  +/- adjusts session tolerance
                                  p toggles independent user pause
                                  q or Ctrl+C cancels
                                                   |
                            uncertainty permitted AND user pause clear
                                                   |
                                     apply sampler chain once
                                     accept and deliver normally
```

Off, Observe, and Stop keep their Stage 26D behavior. Off performs no
uncertainty calculation; Observe measures and samples normally; Stop ends
before sampling a distribution over tolerance. Pause adds a waiting boundary
at the same point. A non-finite or unavailable raw distribution remains an
explicit error in Stop and Pause modes.

## Validation

The following focused local checks were run:

- Built `ravi`, `test-configuration`, and `test-sampling` in `build/local`.
- `test-sampling` passed strict threshold-boundary checks, including equality,
  the next representable higher float, and NaN.
- `test-configuration` passed Pause parsing and invalid Afsun-Pause
  combination checks.
- A PTY Qwen2.5-0.5B smoke run paused at uncertainty `0.651377`. It retained
  the pending token while a separate user pause was active, then resumed after
  the user pause cleared and completed normally. Its visible answer matched
  the same-seed uninterrupted Human-policy run. After the uncertainty
  condition cleared, the separate user pause held output for one second and
  process CPU time advanced by 0 ticks. The displayed pending score remained
  unchanged during the wait. Lowering tolerance while pending and then
  raising it again also preserved the same score and resumed output.
- Entering `q` at the pending boundary returned structured reason
  `user_cancellation`.
- The existing `test-afsun` CTest passed, retaining coverage of its independent
  operator pause and cancellation paths; no Afsun implementation or protocol
  code changed.
- Off and Observe produced identical visible output in a local greedy smoke
  pair; Stop at tolerance 0 produced no answer text. Pause without a TTY was
  rejected with an actionable message.

Exact owner commands, from the repository root, using the existing local
model:

```sh
MODEL="$HOME/Desktop/tts-bench/models/qwen2.5-0.5b/qwen2.5-0.5b.gguf"

# Deterministic baseline
build/local/bin/ravi -m "$MODEL" \
  -p 'List four colors as a comma-separated list.' \
  -n 24 --single-turn --simple-io --no-display-prompt \
  --temp 0 --seed 42 --compute-policy human --hesitation off

# Pause at the first uncertainty boundary. At the prompt, try p, then + until
# the active tolerance permits the shown score; use p again to release the
# separate user pause.
build/local/bin/ravi -m "$MODEL" \
  -p 'List four colors as a comma-separated list.' \
  -n 24 --single-turn --simple-io --no-display-prompt \
  --temp 0 --seed 42 --compute-policy human \
  --hesitation pause --hesitation-tolerance 0
```

Compare visible generated text from the two commands. For a cancellation
check, repeat the Pause command and enter `q` at the pause prompt. To check a
saved profile, set `--hesitation pause` in the TUI's Inference settings, start
a terminal session explicitly, and verify that temporary tolerance changes
are not written back to the profile.

## Future Afsun control boundary

Live Afsun Pause remains deferred. A future control must adjust the active
session tolerance through an explicit, authenticated operator action, show
the pending uncertainty and current tolerance separately from generated
text, and preserve Afsun's authorization liveness, manual pause, revocation,
and cancellation state independently. It must never send control text as
keyboard output or resume automatically after authorization is revoked.
