# Stage 26D — Hesitation

Hesitation is an experimental, optional control over uncertainty in the
model's next-token distribution. It is **not** a factuality, knowledge, or
hallucination detector. Stages 26A–26C found that token uncertainty often
arrives too late to prevent an incorrect claim and that confident factual
errors remain undetectable.

## Metric

For raw next-token logits `z` before temperature, penalties, top-k/top-p,
grammar, or other sampler transforms, Ravi computes the unit-temperature
softmax and defines:

```text
uncertainty = 1 - max_i(exp(z_i) / sum_j(exp(z_j)))
```

This is normalized to `[0, 1]`: values nearer one mean the raw distribution
is less concentrated. It is not a probability that the answer is incorrect.
The calculation reuses the full raw-logit pass already used to populate the
sampler candidates and uses constant additional state. It is disabled entirely
in `off` mode. Observe mode does not change sampler order or RNG state.

The score requires finite, full-vocabulary raw logits. Stop mode rejects
unsupported backend sampling and speculative decoding. If a non-finite raw
distribution is seen in stop mode, generation ends as an explicit inference
error; it does not continue with an unverified score.

## Configuration

```sh
ravi --model model.gguf --hesitation observe
ravi --model model.gguf --hesitation stop --hesitation-tolerance 0.35
ravi --profile writing --hesitation stop --hesitation-tolerance 0.35
```

Modes are `off` (default), `observe`, `stop`, and `pause`. The experimental
default tolerance is `0.66`; it applies when a tolerance is not set explicitly.
Tolerance must be finite and between 0 and 1. Higher tolerance permits more
uncertainty. Live session adjustments use a `0.05` step and do not modify a
saved profile. TUI users can edit both fields under **Inference settings**;
profile values use the same CLI validation and resolver.

Stop checks each next-token distribution before sampling. When the score is
strictly greater than tolerance, the generation ends with structured reason
`token_uncertainty_limit`. The candidate is not sampled, accepted, decoded, or
delivered, and Ravi does not resample. Previously accepted output remains.
Observe computes the same metric at the same boundary but always follows the
existing sampler path. Off does not calculate the metric.

The setting works in the local terminal workflow and native Afsun generation.
It is rejected for `--server-base`, backend sampling, and speculative
decoding, where Ravi cannot guarantee the raw-logit gate boundary. HTTP server
requests retain their default behavior; the feature is only enabled by Ravi's
local CLI/TUI settings.

## Diagnostics and cost

Session results report the effective mode and tolerance, maximum observed
uncertainty when available, and scored distribution count. Stop-mode counts
include the rejected distribution; generated-token counts do not include a
rejected token. Diagnostics remain separate from generated text and are not
sent through Afsun as keyboard input.

The implementation adds one online log-sum-exp update per vocabulary entry
while the existing sampler copies raw logits, only when enabled. This is the
estimated work: O(vocabulary size) arithmetic with O(1) additional state and
no extra model execution or allocation.

A short local comparison used the existing Qwen2.5-0.5B GGUF, the same
48-token fixed prompt, greedy sampling, seed 42, and three process runs per
mode. Visible generated text matched in all three pairs. Median reported
decode throughput was 53.4 tokens/s in Off and 50.0 tokens/s in Observe
(about 6.4% lower for this small run). Median whole-process wall time was
1.32 s and 1.12 s respectively because model startup and cache effects
dominated the 48-token workload. These single-machine figures are noisy and
do not isolate metric overhead or establish a general performance cost. The
extra arithmetic estimate above is not a measured runtime cost.

## Limitations

- A concentrated distribution can select a confidently wrong token.
- A diffuse distribution can precede correct wording, punctuation, or a
  tokenization fragment.
- The raw unit-temperature distribution intentionally differs from the
  distribution after temperature and sampling filters.
- A stop can leave an incomplete phrase because already delivered output
  cannot be retracted.
- Thresholds are user choices, not calibrated factual-risk guarantees.

## Stage 26A–26C scientific conclusions

The exploratory stages found no dependable mapping from this token-level
score to whether an answer is true. In the recorded probes, uncertainty could
rise only after an incorrect claim had already begun, while confident factual
errors were not flagged. Conversely, high uncertainty can occur during
otherwise correct wording, punctuation, or tokenization. These are negative
findings for using the score as a factuality, knowledge, or evidence
uncertainty measure. The probes do not establish prevalence or a general
calibration curve. Token uncertainty concerns only concentration of the raw
next-token distribution; factual correctness concerns truth, knowledge
uncertainty concerns what the model knows, and evidence uncertainty concerns
the support available for a claim. The available measurements do not infer
those other quantities.

## Owner physical validation

Use a local model and a private or mock Afsun endpoint. First compare the same
fixed prompt, seed, and sampling settings in `off` and `observe`; the visible
token sequence should match. Then use `stop` with a deliberately tight
tolerance and verify that the rejected token is absent, earlier accepted text
remains, and the session result says `token_uncertainty_limit`. Check pause,
resume, cancellation, and manual Afsun authorization separately. Do not enable
newline or Tab access automatically; review Afsun authorization in the normal
way. These instructions do not imply any physical timing or energy result.
