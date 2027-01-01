# Stage 26F-D — Live Afsun inference feedback

Ravi's Afsun text-session adapter optionally negotiates `producer_status` along
with `pause_resume` and, when Pause hesitation is selected,
`producer_controls`. The status feature is optional: Ravi only uses it when the
authorized grant echoes it. A grant may omit `producer_status`; live tolerance
controls and generation continue without notification feedback. Status is
independent of producer controls and pause/resume.

Status requests use the authorized text-session connection and have this
schema (optional fields are omitted when unavailable):

```json
{"v":1,"op":"producer_status","session":"SESSION","tolerance":0.7,"uncertainty":0.6917,"state":"generating"}
```

Tolerance is the authoritative active value. Uncertainty is included only
while the sampler has a current pending score; resolved scores are not reused.
State is `generating`, `paused`, or `idle`. Ravi omits `generation` because its
meaning is not established. Status requests are newline terminated and limited
to 2048 bytes. Status acknowledgements are matched separately from text
acceptance/completion and liveness replies. The adapter continues to service
pause, control, revocation, and liveness events while awaiting acknowledgement.
It sends no duplicate unchanged snapshot and does not report each token.

The shared initial tolerance default is `0.66`; hesitation mode remains `off`.
This is an experimental owner-preferred starting value, not a universally
optimal or calibrated threshold. Explicit CLI values and saved profile values
continue to take precedence. Live controls still adjust by `0.05` per event.

Tolerance control events remain applied at producer boundaries using the
Stage 26E adjustment rule: 0.05 per event, clamped to 0..1. The sampler's
pending distribution and uncertainty are retained during hesitation pause.
Operator pause remains independent; a tolerance change cannot clear it.
Tolerance changes stay in active session state and do not write to a profile.
Feedback does not alter sampling, context/KV state, thresholds, or typing pace.

Pause keeps the existing Human compute policy and blocking-wait requirements:
the build must support the non-OpenMP persistent-worker runtime, and both
decode and prefill polling must be zero. CLI and profile settings use the
existing `--hesitation` and `--hesitation-tolerance` options; the TUI's
Inference settings resolver exposes both. `off` remains the default.

## Focused validation

From the repository root, run the existing targets in the Human build:

```sh
cmake --build build/human --target ravi test-afsun test-configuration test-sampling -j2
ctest --test-dir build/human --output-on-failure -R '^(test-afsun|test-configuration|test-sampling)$'
```

The mock Afsun tests cover feature request/grant handling, exact status request
fields, pending uncertainty, state feedback, asynchronous state and revocation
while awaiting a status acknowledgement, optional-feature compatibility,
producer controls, and existing output lifecycle behavior. Configuration and
sampling tests cover profile-resolved Pause options, Human-policy gating, and
the shared tolerance adjustment rules. Deterministic generation behavior
remains covered by the existing sampling and Afsun regression cases.

Known limitation: feedback is sent only at safe producer boundaries and keeps
no history. If events arrive while a request is awaiting its acknowledgement,
the adapter services them and the producer applies queued tolerance controls
at its next boundary. Ravi does not assign a generation identifier.

## Physical owner validation

The owner validated remote tolerance adjustment during an authorized Afsun
session and confirmed desktop notifications after producer-status feedback
was acknowledged. This validates the reported interaction path only; it is
not a timing, delivery-latency, or reliability measurement.

Set `MODEL` to the existing local GGUF used for Stage 26E. Start the local
Afsun daemon with producer controls and status support enabled. Approve the
displayed Ravi session and focus an empty editor within the displayed
eight-second window. Use the Afsun remote dial to send `inference_tolerance`
`up`/`down` events and verify the notification follows the confirmed active
tolerance. Compare the visible output with the deterministic baseline.

```sh
MODEL="$HOME/Desktop/tts-bench/models/qwen2.5-0.5b/qwen2.5-0.5b.gguf"

# Deterministic baseline
build/human/bin/ravi -m "$MODEL" \
  -p 'List four colors as a comma-separated list.' \
  -n 24 --single-turn --simple-io --no-display-prompt \
  --temp 0 --seed 42 --compute-policy human \
  --output afsun --hesitation off

# Pause at a low tolerance, then send remote up events until permitted
build/human/bin/ravi -m "$MODEL" \
  -p 'List four colors as a comma-separated list.' \
  -n 24 --single-turn --simple-io --no-display-prompt \
  --temp 0 --seed 42 --compute-policy human \
  --output afsun --hesitation pause --hesitation-tolerance 0
```

To verify independent operator pause, pause from Afsun while Ravi waits on
uncertainty, raise tolerance until the score is permitted, and confirm output
stays stopped until the operator resumes. Lower tolerance during a retained
pending score and confirm the same current score is reported. Repeat against a
daemon that grants producer controls but omits `producer_status`; output and
live tolerance adjustment should continue without status notifications.
Repeat with a daemon that does not grant required `producer_controls`; Ravi
must fail before the focus countdown and send no text. Repeat the baseline
with `--hesitation off` to check compatibility.

No changes were made to Afsun. The protocol contract file
`docs/architecture/0022-native-text-streaming.md` is absent from this checkout;
this work follows the Stage 26F-D contract provided for this change.
