# Tasks

The review is done and Diego has approved this order (R12 in design.md).

## 1. Measure in C++ before fixing numbers

Figures here come from C++, not from the prototype table. If a measurement exceeds a cap written in the spec, stop and
report it. Do not raise the cap.

- [x] 1.1 Capture the current delay's output with Mod depth at 0, over the settings the "Shift at zero" check will sweep,
  while the LFO is still in the code. Follow `stereo_delay_cross_feed_reproduces_its_captured_output_exactly`.
- [x] 1.2 Prototype the shifter outside the shipping path, with the fade rules in design.md. Run everything below at 44.1,
  48 and 96 kHz (the browser's rates) and at 176.4, 192 and 384 kHz (the Mac app's and plugin's).
- [x] 1.3 Re-measure the repeat sequence and the short-delay table. Report the pitch error in cents for a 440 Hz tone at each
  Harmony landmark and midway between them, and for the Reverse scenario's burst.
- [x] 1.4 Measure the shift stage's largest sample-to-sample step on a 100 Hz sine, in every case the click scenario names,
  with and without the crossfade, and with and without the 5 ms limit on Shift's movement.
- [x] 1.5 Measure folded content and the residue of reading between samples, at 48 and 192 kHz. Report the smallest Harmony
  setting whose sweep still moves at 384 kHz.
- [x] 1.6 Measure the per-sample cost against the current Delay, at the browser's rate and at the Mac app's.
- [x] 1.7 Write the measured tolerances into the spec's scenarios, replacing every "recorded by task 1" there.
  Results are in measurements.md.

## 2. DSP

- [x] 2.1 Add the shifter and its buffers to `app/dsp/Delay.hpp` after the Reverse blend, one set of heads for both channels,
  with the fade rules in design.md. Use watched buffers, and follow `DelayDiffuser` for sizing at each sample rate, reset and
  finiteness. Do not share `DelayReverser`'s fade code: it recomputes its length every sample.
- [x] 2.2 Blend with `dsp::EqualPowerWetDry` and no floor, with exact output at both ends and the 5 ms limit on Shift's
  movement.
- [x] 2.3 Remove the LFO: `lfoPhase`, `lfoInc`, `SetModRate`, `dmod` and the modulation term in the read time. Correct the
  comment in `app/dsp/Reverb.hpp` that cites `SetModRate`.
- [x] 2.4 Tests for each added scenario, each shown failing once against a deliberately broken copy. Add the shifter's
  buffers to `finiteness_recovery_resets_every_watched_buffer`.

## 3. Parameters and surface

- [x] 3.1 Rename slots 6 and 11 in `app/FroggersParameters.hpp`, `app/FroggersUiSurface.hpp`, `DelayParams` and
  `MapRowsToDelayParams`, and the routing in `app/FroggersAppCore.hpp`.
- [x] 3.2 Update tests that set or name Mod depth or Mod rate: the slot labels and the no-smear setup in
  `app/FroggersSurfaceTests.cpp`, and every `dmod` and `SetModRate` use in `app/FroggersDspParityTests.cpp`.
- [x] 3.3 In `app/check_delay_capacity_parameters_are_swept.py`, drop Mod depth. In
  `app/check_delay_capacity_break_proofs.py`, remove the two breaks that only the modulation term makes possible, add the
  base-time break that the 384 kHz runs now catch, restate the break whose text
  contains it, and update the stored hashes for `Process` and `SetSampleRate` after reading the edit.

## 4. Documents

- [x] 4.1 `MANUAL.md` and `QUICK_DICT.md`: describe Shift and Harmony for a first-time reader. State that:
  - Harmony does nothing at Shift 0, and where 11/8 and the other landmarks sit.
  - At Harmony's floor nothing climbs, but Shift still adds a copy up to 50 ms late.
  - Full Freeze holds the pitch, and Shift and Harmony do nothing while it does.
  - Low notes drift from the ratio at any Delay time, by up to most of a semitone for bass notes at Harmony's centre and more
    at its top. Below about 100 ms every note is pulled.
  - Shift's grit is stronger in the browser than in the Mac app and plugin.
- [x] 4.2 `MANUAL.md`: the Reverse entry says repeats are fully reversed; say that they alternate.
- [x] 4.3 `openspec/story.md`: LCH-02, DLY-06, DLY-07 and DLY-11.
- [x] 4.4 Twister diagrams: nothing to regenerate. They label the side buttons, not these knobs, and the drift check rebuilds
  the labels from the code and finds them unchanged.

## 5. Verify

- [x] 5.1 Case-insensitive grep for Mod depth, Mod rate, `ModDp`, `MdRt`, `dmod` and `SetModRate`. Remaining hits are only
  Reverb's own control, modulation depth in general, and archived changes.
- [x] 5.2 `make test` in `app/`.
- [ ] 5.3 Diego listens, in the PWA and in the Mac app: Shift up at a long and a short Delay time, across Harmony's travel,
  with Reverse, with Crunchy up, and with Freeze.
