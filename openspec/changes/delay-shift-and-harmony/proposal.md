# Delay Shift and Harmony

**Status:** reviewed, approved (R12 in design.md) and built; waiting on Diego's listening test (task 5.3). Written against `origin/main` `a4df4cbb`.

## Why

Diego wants Froggers to have an 11th-harmonic feedback loop: repeats that climb by 11/8 on every pass, as in the
stasis-corruption-helix visualizer. No Delay setting does this today. A fixed delay time resonates but returns each
repeat at its own pitch, and Mod depth bends pitch up and back by equal amounts, so it never settles on an interval.

All fourteen Delay slots are taken. Mod depth and Mod rate are the pair to reuse: both already act by moving the delay
time, which is also how a pitch shift works, and the same kind of movement is available by modulating Delay time.

## What changes

- Slot 6, **Mod depth** becomes **Shift** (`Shft`, default 0): how much of the repeat is pitch-shifted.
- Slot 11, **Mod rate** becomes **Harmony** (`Harm`, default 0.5 = 11/8): the ratio, continuous from
  1 (no shift) to 7/4.
- The shift acts on the repeat after Reverse blend and feeds the feedback loop, so at full Shift each repeat, reversed or
  not, climbs by the ratio again. The blend is equal power, so the level holds across the knob.
- Freeze holds the sound at its current pitch instead of letting it keep climbing.
- The sine LFO on the delay time is removed.
- The manual, quick dictionary and story follow the new names.

## What is lost

- The steady sine chorus/vibrato on the repeats. No modulation source is a plain slow sine, so modulating Delay time is
  not an exact replacement. Harmony just above its floor is a slight detune, which covers the thickening but not the vibrato.
- Saved patches load by parameter name, so their Mod depth and Mod rate values are ignored and Shift starts at 0.
- Plugin automation addresses knobs by slot, so an old automation lane for Mod depth or Mod rate would drive Shift or
  Harmony. No such projects exist, so the slot IDs stay as they are (R8).

## Non-goals

- No new knob, page, modulation source or transport button.
- No downward shift and no MIDI-tracked ratio.
- No anti-alias filter in the shift.
- No change to the Filter comb, the Reverb's Mod, the firmware, or the delay line's 2 s length.

## Impact

`app/dsp/Delay.hpp`, `app/FroggersParameters.hpp`, `app/FroggersAppCore.hpp`, `app/FroggersUiSurface.hpp`, a comment in
`app/dsp/Reverb.hpp` that cites the removed LFO, their tests,
the two delay-capacity checks, `MANUAL.md`, `QUICK_DICT.md`, `openspec/story.md`.
