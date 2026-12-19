Consumer for every step: the owner playing the Delay page, on the GitHub page and in the native app. Rulings are in
`design.md`; read that table first and never ask again what a row records. Thresholds are in the spec delta; do not change
one to make a run pass.

## 1. Before code

- [x] 1.1 Read `omni-rule.md` in full. Confirm the tree is in sync with `origin/main` and `make test` passes on it.
  Without this, a failure found later cannot be told from one that was there before.
- [x] 1.2 Sweep: case-insensitive grep over the whole tree for every name and claim this change touches (`SetPong`,
  `CrossFeedPair`, `SetCrush`, `SetFeedbackTone`, `FeedbackLoopTerm`, `ToneAlphaFromKnob`, `SampleRateReducer`,
  `kWetAuthorityFullLevel`, `freezeEff`, `ApplyDiffusion`, "never louder", "feedback tap"). Keep the output as the list of
  comments and docs to fix.
- [x] 1.3 Lean, core library only, exact rationals, before the engine code: the claim in design D5. Put the two
  judgments it rests on (Shift's blend peaks at `cos + sin`; reverse, tone and Crush never return more than their largest
  input) in their own named definitions. A proof that fails is a finding about the design, so stop and report it. Under R9, also D2's
  driven wet signal never smaller than the undriven one up to full scale, and D6's input gain within 0 and 1.

## 2. Failing tests first, then the engine

Each step adds its test, shows it red on today's code, then makes the fix and shows it green. The scenario in the spec delta
is the assertion.

- [x] 2.1 Shift counts toward the 0.98 limit (D5). Test `delay_loop_dies_away_with_shift_part_way_up`. Loss if skipped: a
  patch with Shift up drones until Stop.
- [x] 2.2 Ping-pong (D4), after 2.1 because it uses the same limit. Test `delay_ping_pong_bounces_instead_of_panning`;
  update `delay_ping_pong_alternates_repeats_at_its_top` and
  `delay_ping_pong_steers_and_crosses_under_every_other_delay_control` to their changed scenarios.
- [x] 2.3 Engine-rate correction (D3) in one shared place for Tone and one for the reducers. Test
  `tone_and_rate_reducers_hold_their_hertz_at_every_engine_rate`.
- [x] 2.4 Feedback tone and Crush on the delayed sound (D1). Test `delay_tone_and_crush_reach_the_first_repeat`.
- [x] 2.5 Feedback drive on the wet output (D2). Test `delay_feedback_drive_raises_the_page_above_its_centre`. The wet/dry
  follower's full level stays as it is; D2 says why.
- [x] 2.6 Freeze's late fade (D6). Test `delay_freeze_lengthens_before_it_holds`. Update the half-Freeze bound in
  `delay_loop_stays_bounded_at_full_drive_with_shift_raised`: at Freeze 0.5 the input is no longer halved.
- [x] 2.7 Diffusion's equal-power blend (D7), with 0 and 1 still exact. Test
  `delay_diffusion_holds_its_level_across_its_travel`. Then find why the whole app still loses 1.5 to 2.6 dB half way
  (design, "What the whole app shows"): measure, with the dry sound muted and not, before calling Diffusion fixed. If the
  cause lies outside this design, report it and change nothing for it.
- [x] 2.8 `stereo_delay_right_tap_lag_moves_with_delay_time_and_spread_only` fails with 2.4 and with 2.5: it turns Tone,
  Crush and Drive and expects the first echo untouched. Keep what it proves, that only Delay time and Spread move the read,
  by measuring it in a way a filter's own group delay cannot shift. Do not just widen its 0.05.
- [x] 2.9 Broken copies: each new test red on a copy without its own fix and with every other fix in place.

## 3. Docs, gates, review

- [x] 3.1 `MANUAL.md`, `QUICK_DICT.md` and `openspec/story.md` (DLY-05, DLY-08, DLY-09, DLY-10, DLY-12, DLY-13), present tense,
  for a first-time reader; plus every comment from 1.2 that the change makes false.
- [x] 3.2 Re-pin the process-body hash in `app/check_delay_capacity_break_proofs.py` only after reading the diff, and
  confirm its breaks are still caught.
- [x] 3.3 `make test`, `make test-browser-host-rate` and `openspec validate --all --strict`, all passing.
- [x] 3.4 One review round in a context that wrote none of it, then fixes, with no second round. Then purge scratch.
- [x] 3.5 Tell the owner what changed by ear, knob by knob, then ask before committing or pushing.
