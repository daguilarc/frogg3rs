## Why

Two faults in the Delay page's Reverse blend, both reproduced on the code as it stood (2026-12-17):

- The backward read moves away from the write head at two samples per sample, so one sweep of length T reaches audio
  2T old. The line holds 2 s, so at full Reverse a Delay time above 1 s, or less with Stereo width up (the right channel's
  time is longer), runs the read off the end of the line: it wraps into audio a whole line newer and clicks. Measured: the
  age of the audio read jumps by 95,998 samples of a 96,000-sample line at 0.99 s with full width.
- Each channel had its own reverse sweep, timed by its own delay time. Stereo width gives the right channel a longer time,
  so the two sweeps drift apart, and nothing brings them back when width returns to 0: left and right stayed up to 0.67
  apart on a 0.35 RMS signal, with Feedback at 0 and a mono input.

## What Changes

- One reverse sweep serves both channels, timed from the base Delay time. The right channel reads the same sweep, older by
  its width offset, so at width 0 the two channels read the same audio.
- Each line holds twice the longest delay (plus a few samples), so a sweep one delay time long, its oldest read two delay
  times back, stays inside the line at every Delay time and width. Forward delay still reaches at most 2 s. A reversed
  chunk is one delay time long throughout, as the manual already says.
- If a quick change of Delay time or width would still carry a read past the line, the read holds at the oldest age the
  line serves instead of wrapping.
- The manual and the quick dictionary describe the sweep as it now behaves.

## Impact

`app/dsp/Delay.hpp`, `app/FroggersDspParityTests.cpp`, a comment in `app/FroggersSurfaceTests.cpp`, the
`froggers-sheaf-parameter-model` spec, `MANUAL.md`, `QUICK_DICT.md`, and the break-proof checker
(`app/check_delay_capacity_break_proofs.py`: hashes, and the mutations that name the line's length). Memory: the delay
lines double, 3 MB more in the Mac app and plugin and 0.75 MB more in the browser.
