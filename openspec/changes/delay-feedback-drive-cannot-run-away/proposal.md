## Why

With an external guitar in Pass mode and the transport running, the Delay page turns into constant clipping once
Feedback drive goes a little past its centre. Feedback drive is a gain in front of the loop's saturator, and nothing
takes it back out, so above the centre it raises the loop's gain as well as its grit. Once Feedback times that gain
passes 1 the loop feeds itself: with Feedback at 0.9 it happens from knob 0.55, and the delay then holds near full
level whether anything is played or not. Measured in the browser build: two seconds after the input stops, the wet
output is still at 0.22 RMS at knob 0.55, 0.45 at 0.6 and 0.58 at 0.75, and the input level makes no difference. The
synths hide it, because they keep feeding the chain; a guitar's long notes and gaps expose it.

## What Changes

- At and below its centre, Feedback drive is unchanged, bit for bit.
- Above the centre it keeps raising the gain into the saturator only while Feedback times that gain stays at or below
  0.98, the same cap Feedback itself already has.
- The rest of its travel sharpens the saturator's curve toward a hard clip, at most halfway there, at full level.
- Freeze is unchanged: its own gain, including the latch's gain above 1, is not capped.
- The spec, the manual and the quick dictionary describe the new behaviour.

## Impact

`app/dsp/Delay.hpp`, `app/FroggersDspParityTests.cpp`, the `froggers-sheaf-parameter-model` spec, `MANUAL.md`,
`QUICK_DICT.md`, and the break-proof hashes over `StereoDelay::Process`.
