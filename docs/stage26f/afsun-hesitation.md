# Stage 26F-B — Live Afsun hesitation control

Ravi's Afsun output adapter now supports the existing `pause` hesitation mode.
It requests `pause_resume` and `producer_controls` in one open negotiation when
Pause is selected. The grant and liveness replies must contain the exact
requested capabilities before the session is eligible to emit text. A daemon
that rejects or omits either capability fails before Ravi asks the user to
focus the target editor. Pause never falls back to legacy output. Other modes
retain the existing pause/resume negotiation and fresh-connection legacy
fallback.

The adapter accepts only the authorized
`producer_control` / `inference_tolerance` events with `up` or `down` direction.
It uses the existing Afsun session socket and liveness probe. Event turns are
queued by the existing reader, then applied at safe producer boundaries using
the Stage 26E adjustment rule: 0.05 per event, clamped to 0..1. Values live in
the active session and do not write back to the selected profile.

At a hesitation boundary, Ravi retains the sampler's pending raw distribution
and uncertainty score. It waits without decoding or applying the sampler chain,
continues servicing cancellation, revocation, disconnect, and liveness, and
resumes through the existing pending-distribution path once the score is
permitted. Afsun operator pause remains independent: tolerance changes cannot
clear it, and a running session state cannot bypass an uncertainty pause.
Current uncertainty and active tolerance are reported on stderr and in the
existing final session diagnostics. No diagnostic text is sent as keyboard
input.

Pause keeps the existing Human compute policy and blocking-wait requirements:
the build must support the non-OpenMP persistent-worker runtime, and both
decode and prefill polling must be zero. CLI and profile settings use the
existing `--hesitation` and `--hesitation-tolerance` options; the TUI's
Inference settings resolver already exposes both. `off` remains the default.

## Focused validation

From the repository root, run the existing focused targets in the Human build:

```sh
cmake --build build/human --target ravi test-afsun test-configuration test-sampling -j2
ctest --test-dir build/human --output-on-failure -R '^(test-afsun|test-configuration|test-sampling)$'
```

The mock Afsun test checks combined capability negotiation, safe rejection
without a fallback connection, typed tolerance control delivery while the
operator pause remains active, and independent operator resume handling. The
configuration and sampling tests cover profile-resolved Pause options,
Human-policy gating, and the shared tolerance step/clamp rules. Existing Afsun
mock cases continue to cover legacy negotiation, typing-speed completion,
pause/resume, revocation, cancellation, disconnect, and liveness.

## Physical owner validation

Set `MODEL` to the existing local GGUF used for Stage 26E. Start the local
Afsun daemon normally with producer controls enabled, then run these commands
from the repository root. For the pause command, approve the displayed Ravi
session in Afsun, focus an empty editor within the displayed eight-second
window, and use the Afsun remote dial to send `inference_tolerance` `up` or
`down` events. The dial already limits events to eight per one-second session
window; Ravi applies every accepted event in order.

```sh
MODEL="$HOME/Desktop/tts-bench/models/qwen2.5-0.5b/qwen2.5-0.5b.gguf"

# Deterministic baseline for visible-output comparison
build/human/bin/ravi -m "$MODEL" \
  -p 'List four colors as a comma-separated list.' \
  -n 24 --single-turn --simple-io --no-display-prompt \
  --temp 0 --seed 42 --compute-policy human \
  --output afsun --hesitation off

# Pause at a low initial tolerance; send remote up events until the displayed
# uncertainty is permitted. Compare the visible Afsun output with the baseline.
build/human/bin/ravi -m "$MODEL" \
  -p 'List four colors as a comma-separated list.' \
  -n 24 --single-turn --simple-io --no-display-prompt \
  --temp 0 --seed 42 --compute-policy human \
  --output afsun --hesitation pause --hesitation-tolerance 0
```

To check that operator pause remains independent, send an Afsun pause while
Ravi is waiting on uncertainty, raise tolerance until the score is permitted,
and confirm output remains stopped until Afsun sends running. To check a
decrease, lower tolerance while a pending score is retained and confirm that
the same score remains displayed. To check unsupported-daemon safety, repeat
the Pause command with an Afsun daemon that does not grant `producer_controls`;
Ravi must fail before the focus countdown and must send no text. Repeat with
`--hesitation off` to confirm legacy-compatible behavior.

The protocol contract file `docs/architecture/0022-native-text-streaming.md`
was not present in this checkout. This implementation follows the event shape
and negotiation requirements specified for Stage 26F-B.
