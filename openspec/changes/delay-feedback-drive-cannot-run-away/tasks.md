## 1. Tests first

- [x] 1.1 Add the three tests named in the spec delta, with the assertions written there; run them against today's code
  and record which fail.
- [x] 1.2 Delete `stereo_delay_freeze_clamp_does_not_reach_zero_loop_gain_matches_original_at_max_feedback_drive` (design R1).

## 2. Fix

- [x] 2.1 Implement D1 in `StereoDelay::Process` with one named 0.98 constant (D2); correct the comments the change makes false.
- [x] 2.2 The three tests pass; each fails on a copy with option A (gain divided out) or with the curve step removed.
- [x] 2.3 Extend the Lean proof to D1 (`FbLoop.lean` in this folder).

## 3. Docs and gates

- [x] 3.1 MANUAL.md and QUICK_DICT.md describe Feedback drive as it now behaves, for a first-time reader.
- [x] 3.2 Update the break-proof hashes after reading the diff they cover.
- [x] 3.3 `make test`, the browser host-rate tests, and `openspec validate --specs --strict` pass.
