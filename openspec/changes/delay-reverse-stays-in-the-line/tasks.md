## 1. Tests first

- [x] 1.1 Add `delay_reverse_read_never_runs_off_the_end_of_the_line` and
  `delay_reverse_keeps_left_and_right_together_after_width_returns_to_zero`; both fail on the code as it stood.
- [x] 1.2 Add `delay_reverse_read_stays_inside_the_line_while_time_and_width_move`.
- [x] 1.3 Add `delay_reverse_chunk_is_one_full_delay_time_up_to_the_longest` (R3).
- [x] 1.4 From the review: the chunk test also checks the right channel's offset at every sample, and
  `delay_reverse_sweep_restarts_when_the_line_is_cleared_or_the_rate_changes` checks the reset; each fails on a copy
  without the part it covers (no offset on the right channel, none on its crossfade read, no reset).

## 2. Fix

- [x] 2.1 Implement D1-D4 in `app/dsp/Delay.hpp`; move the tests that read `reverserL`/`reverserR` to the shared reverser,
  and the tests that wait one lap to the line's length.
- [x] 2.2 The four tests pass; each fails on a copy without the part of the fix it covers (the line not doubled, the
  overshoot samples removed, the clamp removed, the line not doubled and no clamp; separate sweeps on the code as it stood).
- [x] 2.3 Lean (`SweepBound.lean`): the sweep's reads at steady settings are at most `2W + 7.5` samples old, and with the
  right channel's offset at most `2C + 8`, the oldest the line serves (D2).

## 3. Docs and gates

- [x] 3.1 MANUAL.md and QUICK_DICT.md describe the sweep for a first-time reader; a context that wrote none of it checks them.
- [x] 3.2 An independent review of the diff, then fixes.
- [x] 3.3 Break-proof hashes updated after reading the diff; `make test`, the browser host-rate tests and
  `openspec validate --specs --strict` pass.
