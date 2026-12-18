## Rulings

| id | date | owner's words |
|----|------|---------------|
| R1 | 2026-12-16 | "yes and fix them, use lean as needed" (both Reverse faults) |
| R2 | 2026-12-17 | "Cap reverse chunks" (option A, over doubling the line), after a survey of other reverse delays: Line 6 DL4 halves its reverse maximum; US patent 9899013 uses reversed chunks of about half the delay time; Boss DD-8 and Strymon TimeLine do not shorten reverse. Superseded by R3 |
| R3 | 2026-12-17 | "Switch to B" (double the line), after "you researched guitar pedals, i asked about DSP apps" and a survey of software only: SWH LADSPA "Reverse Delay (5s max)" allocates twice its longest delay (`size = sample_rate * 5 * 2`) and reverses chunks one delay time long; GVST GRevDly's time knob "sets the size of the chunks that are to be reversed"; no software example caps the chunk |

## Decisions

**D1. One sweep for both channels.** `StereoDelay` keeps one `DelayReverser`. Its sweep is timed from the base time
(`timeL`); the right channel reads at the same pointer, older by `timeR - timeL` in samples. The crossfade gain is shared.
This mirrors `DelayShifter`, which already serves both channels with one set of heads for the same reason.

**D2. The line holds two of the longest delay.** `capacity` stays the forward reach (2 s, `CapacityForSampleRate`), and
the forward bounds keep `timeL` and `timeR` within it as before. Each line is allocated
`2 * capacity + kReverseOvershootSamples + kReverseEdgeSamples` samples (`LineLengthForSampleRate`). The sweep's window is
the base time, `timeL`, uncut: its oldest read at steady settings is `2 * timeL + (timeR - timeL) + overshoot`
= `timeL + timeR + overshoot` samples, at most `2 * capacity + overshoot`, inside the line (`SweepBound.lean`, `line_bound`: at most `2W + 7.5` before the offset, assuming a crossfade lasts at
most `f + 9/8` calls. Float32 sweeps found a crossfade lasting at most `f + 1` calls at the six rates the app runs at,
and at most `f + 1.055` at other rates). So a reversed chunk is one
delay time long at every Delay time, the longest included. The cost is memory: 3 MB more in the Mac app and plugin (two
lines of 384,000 floats at 192 kHz), 0.75 MB more in the browser (two of 96,000 at 48 kHz).

**D3. A read never wraps.** Each read's age is limited to the oldest the line serves. Steady settings never reach the
limit (D2); a sudden change of time or width mid-sweep can, and the read then holds that age until the sweep restarts.

**D4. What a test that needs one lap uses.** A test that waits for the whole line to be rewritten waits
`LineLengthForSampleRate`; a test about how far a forward read reaches uses `CapacityForSampleRate`.
