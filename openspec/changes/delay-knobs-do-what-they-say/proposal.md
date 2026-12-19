## Why

The owner played the Delay page on 2026-12-18 and reported that Freeze feels backwards, Feedback drive gets quieter as it
is turned right, Crush and Feedback tone change nothing audible, and PONG is only a pan to the left. Every report
reproduces on `f9feaeaf`. Tracing them found three more faults: Shift part way up makes the repeats sustain forever,
Diffusion part way up costs 3 to 4 dB, and Tone and the rate reducers are about four times weaker in the native app than
in the browser. `design.md` holds the causes and the measurements.

## What Changes

- **Feedback tone and Crush** act on the delayed sound itself, so the first repeat carries them and they work at any
  Feedback. Each further pass still compounds them.
- **Feedback drive** above its centre also drives the repeats you hear, at any Feedback.
- **Ping-pong** sends the second repeat to the right at full level, so one sound at Feedback 0 gives left then right, and
  both sides carry the same level of a held sound at the top.
- **Freeze** keeps new sound at full level for the first three quarters of its travel and fades it out over the last
  quarter. Its top is a very long repeat that fades about 6 dB in 30 s and lets new playing in slowly. The Freeze button goes
  further: it holds what the delay recorded, untouched, until released.
- **Shift** counts toward the loop's 0.98 limit, so repeats always die away.
- **Diffusion** blends at equal power, so it holds its level on noise. On real notes the smeared copy can still cancel or add
  to the plain one; `design.md` has the whole-app figures.
- **Tone (Drive and Delay), Crush, SRR 1 and SRR 2** sound the same at every engine rate. The browser is unchanged at
  48 kHz; the native app's get stronger.

## Impact

`app/dsp/Delay.hpp`, `app/dsp/DspMath.hpp`, `app/dsp/Drive.hpp`, `app/dsp/Reverb.hpp`, `app/dsp/StereoField.hpp`, `app/FroggersAppCore.hpp`, the DSP
and routing tests, `app/check_delay_capacity_break_proofs.py`, `MANUAL.md`, `QUICK_DICT.md`, `openspec/story.md` and the
`froggers-sheaf-parameter-model` spec. Parameter names, slots, defaults and ranges do not move. At the registered defaults
the delay's output is unchanged.
