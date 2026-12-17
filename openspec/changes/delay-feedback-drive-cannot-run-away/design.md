## Rulings

| id | date | owner's words |
|----|------|---------------|
| R1 | 2026-12-16 | "50% of the way to a hard clip, then i approve" (option B plus C, after hearing it rendered at Feedback 0.7 and full) |
| R2 | 2026-12-16 | "Render B plus C" |

R1 supersedes the invariant in the deleted test `stereo_delay_freeze_clamp_does_not_reach_zero_loop_gain_matches_original_at_max_feedback_drive`,
which held Feedback times Feedback drive above 1 at Freeze 0 as an "accidental Stop-sustain" to keep. The sustained
drone that phrase referred to is now produced on purpose by the Freeze latch
(`froggers-transport-and-reset-controls`, "The Freeze button alone reaches the sustained drone"), which this change
leaves alone. That test's other concern, that Freeze at 0 leaves Feedback untouched, is checked exactly by
`stereo_delay_freeze_effective_values_are_bit_exact_at_default_across_full_sweep`.

## Decisions

**D1. The loop.** With `k` the effective feedback after Freeze, `g` Feedback drive's gain (0.25 to 4, 1 at the centre),
and `Sat` the existing `PadeSaturator::Saturate`:

- `g <= 1`: `k * Sat(g * x)`, the existing expression, so the centre and below are bit-identical.
- `g > 1`: `gCap = max(1, min(g, 0.98 / k))`, `m = 0.5 * min((g / gCap - 1) / 3, 1)`, `y = gCap * x`, and the loop term
  is `k * ((1 - m) * Sat(y) + m * clamp(y, -1, 1))`.

While `k * g <= 0.98`, `gCap = g` and `m = 0`: the same as today. Past that, the gain stops at `0.98 / k` and the
remaining ratio `g / gCap` (1 to 4) moves `m` from 0 to 0.5 (R1). With Feedback at its 0.98 cap, `gCap = 1` and the
whole knob above the centre goes to the curve. When Freeze takes `k` to 1 or the latch above 1, `gCap = 1`: Freeze's
own gain is untouched and Feedback drive only shapes the curve.

**D2. 0.98** is Feedback's existing cap in `StereoDelay::Process`. One named constant serves both.

**D3. Why it cannot run away.** Both `Sat` and the clamp never return more than their input in size, so neither does a
blend of them with `m` in [0, 1]. A pass therefore returns at most `k * gCap` times what went in, which is at most 0.98
whenever Feedback alone sets `k`. Proven for exact rationals in `FbLoop.lean` (this folder), Lean core only.

## Measurements behind the choice

Rendered in a scratch copy through the browser-rate engine, Pass mode, transport running, Delay time 0.75, Wet 0.5,
Send full, Feedback drive 0.75, four plucks then silence; RMS at 6 s and 10 s with the input near full scale:

| | Feedback 0.7 | Feedback full |
|---|---|---|
| today | 0.40 / 0.41 (self-sustaining) | 0.55 / 0.55 (self-sustaining) |
| A, divide the gain out | 0.03 / 0.00 | 0.11 / 0.06 |
| A+B, divide only the excess | 0.11 / 0.06 | 0.11 / 0.06 |
| C, curve only | 0.03 / 0.00 | 0.16 / 0.10 |
| B+C, this change (bend at 75% when rendered) | 0.13 / 0.08 | 0.16 / 0.10 |
