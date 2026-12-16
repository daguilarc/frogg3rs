# Design: Shift and Harmony

## Signal path

```
forward tap ─┐
             ├─ Reverse blend ─ SHIFT ─┬─ Crush ─ FB tone ─ saturator ─ Feedback ─> delay line
reverse tap ─┘                         └─ Diffusion ─ wet limiter ─> wet out
```

The shifter takes the tap as it already is, forward, reversed or a blend, and raises it. Per channel:

`out = tap * cos(s * pi/2) + shifted * sin(s * pi/2)`, where `s` follows `Shift * (1 - freezeEff)`

- The blend is equal power (R9), through the existing `dsp::EqualPowerWetDry` with no dry floor. A linear blend would lose
  about 3 dB at mid travel, because the two paths are not correlated.
- `s` moves at most its full travel in 5 ms. The Freeze button's latch is not smoothed, so without this limit pressing it
  would switch the signal in one sample and write that step into a loop that is amplifying.
- `freezeEff` is the value the loop already uses: the Freeze knob, or 1 when the Freeze button is latched. At full Freeze
  the shifter drops out, so the held sound keeps its pitch instead of climbing. Shift and Harmony then do nothing, as Send
  and Feedback already do nothing while the button is latched.
- When `s` is 0 the output branch returns the tap itself, as Reverse blend and Diffusion do at 0. When `s` is 1 it returns
  the shifted signal itself. The shifter runs whenever the delay runs, so raising the knob never plays stale audio. With
  Send at 0 the whole delay, its line included, holds still as it does today.

## The shifter

Each channel gets a short buffer of its own, written with the tap every sample and before it is read. A read head follows
at a varying **age**, counted in samples behind the newest one. One set of heads serves both channels, so left and right
always sweep together and Stereo width at 0 always gives two identical channels.

For ratio `r`, delay time `T` in samples and window `W = min(T/2, 50 ms)`, where `T` is the left channel's. The right
channel's delay is never shorter, so the window fits both.

- Age falls from `W` toward 0 by `r - 1` each sample. That constant slope, a sawtooth, is the pitch ratio.
- **Fade length.** `F = min(5 ms, W / 1.5)`, rounded down to whole samples. 5 ms is Reverse blend's existing value.
- **When a fade starts.** When the age is at most `0.75 * (F + 1)`, or is greater than `W` because the window shrank.
  0.75 is the steepest slope Harmony can ask for. The current slope must not be used: Harmony can rise during a fade.
- **Length is fixed when the fade starts**, at `F`, or at `age / 0.75` rounded down if that is shorter. It is never
  recomputed, and no second fade starts until it ends. The new head starts at `W`.
- The crossfade between heads is linear. Nothing in these rules divides by `r - 1`, so `r = 1` needs no special case.
- Harmony changes only the slope. The age stays continuous, so turning or modulating Harmony does not itself jump.
- **Buffer.** The largest window in samples, rounded down, plus 2: 2402 at 48 kHz, 9602 at 192 kHz.

With these rules the age stays between 0 and the largest window for every ratio and any change of either knob at any
sample. The outgoing head always has at least 0.75 of a sample of age left for each sample of fade left. A fade is also
never shorter than the normal one for the smallest window used. This was proved in Lean on an exact-number model; it says
nothing about float rounding.

`DelayReverser` recomputes its fade length every sample, so its fade code cannot be shared as it stands.

The shifter adds up to `W` to each forward pass, so at full Shift a forward repeat arrives between `T` and `T + 50 ms`.

**Order of repeats.** On the forward tap, for a burst of length `L`, repeats 1 to `N + 1` cannot overlap out of order when
`L + N * W <= T`. A 200 ms burst at 500 ms is safe through repeat 7. At 100 ms and below even a click is safe only through
repeat 3, so later repeats may smear together there.

**Under Reverse.** The backward read takes anywhere from almost 0 to about `2T` per pass, depending on where a sound falls
in its sweep, so the timing and order above do not apply. Each pass also reverses again, so repeats alternate: reversed,
forward, reversed, forward. That is how Reverse works today, and every repeat still climbs.

**Why a separate buffer.** A head reading the delay line directly would bypass Reverse, and would have to make the loop
shorter or longer by half a delay time. Feeding the shifter from the tap avoids both.

## Harmony

`r = 1 + 0.75 * knob`, continuous.

| Knob | 0 | 1/6 | 1/3 | **1/2** | 2/3 | 5/6 | 1 |
|---|---|---|---|---|---|---|---|
| Ratio | 1 | 9/8 | 5/4 | **11/8** | 3/2 | 13/8 | 7/4 |

The centre is exactly 11/8, and harmonics 8 to 14 fall at equal distances along the travel. These are landmarks, not
steps. The value arrives after Crunchy and Crispy like any other knob.

At Delay times of 100 ms and longer, a steady note of 330 Hz or higher comes out within 25 cents of the ratio. Lower notes
drift further, because the sweep's restarts allow only certain pitches and these are coarser for low notes: at 55 Hz, up to
95 cents at the centre and 152 at the top. That is accepted (R13). Below 100 ms the restarts come often enough to pull every
note.

At its floor the ratio is 1, so nothing climbs, but Shift is not inert there: the shifted path is still up to 50 ms late.
Partly raised, Shift then adds a close second copy or a comb sound.

## Aliasing is part of the effect

Reading faster than 1x folds content near the top of the range back down as inharmonic grit, and the feedback loop
compounds it. That is wanted (R5), so nothing filters it out and no check treats it as a defect. Taming it would be a
separate musical control, which this change does not add. FB tone already darkens the loop.

How much is heard depends on the build:

| Build | Delay runs at, on a 48 kHz device | Folded content |
|---|---|---|
| PWA, and Android, which runs the PWA in Chrome | 48 kHz | Audible: 20 kHz at 7/4 lands at 13 kHz |
| Mac app and plugin | 192 kHz | Not audible: nothing folded lands below 24 kHz |

This difference is accepted (R10). The Mac app sounds cleaner and the engine rate does not change. Reading between samples
leaves a residue of its own. In the browser it is strong, about 24 dB below a 10 kHz tone and 11 dB below a 20 kHz one, and
supplies much of the grit. In the Mac app it is faint, 37 dB down at worst. Figures are in measurements.md.

## Prototype measurements

A throwaway Python model of one channel, full Shift, Harmony at centre, loop gain 0.8, 440 Hz burst, Delay time 500 ms.
Strongest frequency per 250 ms slice:

| Case | Sequence (Hz) |
|---|---|
| 200 ms burst | 603, 829, 1141, 1137, 1570, 1573, 2161, 2158 |
| 450 ms burst | 604, 604, 829, 830, 1141, 1141, 1570, 1570, 2160, 2162 |
| Reverse at full | 603, 829, 1141, 1570, 2160 |
| Freeze at full from 1.4 s | 603, 829, 829, 829, 829 |

The climb was in order in these cases. That is not a proof for every input: each pass adds up to `W` of spread, so after
enough passes neighbouring repeats can overlap.

Steady 440 Hz in, 605 Hz wanted:

| Delay time | Jumps per second | Strongest frequency |
|---|---|---|
| 100 ms and longer | 7.3 | 603.7 Hz |
| 50 ms | 16 | 602.2 Hz |
| 20 ms | 46 | 624.8 Hz |
| 10 ms | 120 | 560.3 Hz |
| 5 ms | 296 | 736.3 Hz |

At short delay times the jumps become a tone of their own and pull the pitch. A steady tone also snaps to the nearest
frequency the restarts allow, so a pitch figure means little unless the test tone is named. The pull is accepted as
character, and the manual says so.

The model omits Crush, FB tone, FB drive and the wet limiter, clips where the app uses `PadeSaturator`, and uses a crude
reverse head. These figures justified the design. The C++ figures that replace them are in measurements.md.

## Risks

- **CPU and memory.** One interpolated read and one buffer write per channel, two reads while crossfading, running even at
  Shift 0. About 50 ms of extra buffer per channel. The Mac app and plugin pay this at four times the device rate.
  Measured on an M2: no change at either end of Shift, and about 0.15% of one core more at half.
- **State.** The buffer is new audio memory inside the loop: Stop, fault recovery and sample-rate changes must clear it.
- **Rounding.** At high rates and ratios very close to 1 the per-sample age change can round away to nothing, so the sweep
  stands still. Measured at 384 kHz: below Harmony 0.0013, 1.7 cents from a ratio of 1.

## Rulings

| Id | Date | Owner's words | Meaning |
|---|---|---|---|
| R1 | 2026-12-15 | "write up a spec for shift and interval" | Draft this change. It does not approve implementation. |
| R2 | 2026-12-15 | "i like the sawtooth idea too, can those work with shift and interval?" | The sawtooth sweep is wanted as part of these two controls. |
| R3 | 2026-12-15 | "yes" (remove the sine wobble?) | The delay-time LFO goes. |
| R4 | 2026-12-15 | "no" (should a frozen loop keep climbing?) | Freeze holds its pitch. |
| R5 | 2026-12-15 | "isnt this like the whole point of the effect? why would we bother with anti-aliasing unless it were a separate musical effect we'd want on a knob" | Aliasing is intended. No anti-alias filter. |
| R6 | 2026-12-15 | "it would be a continuous knob anyway, maybe call it Harmony and let it be continuous" | Continuous ratio, named Harmony. The 1 to 7/4 range and linear map are this design's choice. |
| R7 | 2026-12-15 | "can't it just reverse what is already happening" | Shift and Reverse must combine; neither hides the other. |
| R8 | 2026-12-15 | "there are no relevant projects that exist to worry about for finding 1" | The plugin identifies knobs by slot, so an old automation lane for Mod depth or Mod rate would drive Shift or Harmony. No such projects exist, so the IDs stay. |
| R9 | 2026-12-15 | "equal power." | Shift blends with an equal-power law, not a linear one. |
| R10 | 2026-12-15 | "ok, sounds good" (update the draft with the rulings and the other review fixes, and accept the Mac/PWA difference?) | The review fixes go into this draft. Grit from aliasing is heard in the PWA and not in the Mac app or plugin. This does not approve implementation. |
| R11 | 2026-12-15 | "i dont even understand why we would care about this edge case" (repeats that hold instead of fading, with Harmony near its floor, Shift near half and high Feedback?) | Nothing is added for it. Stop does nothing special to Shift. |
| R12 | 2026-12-15 | "Approve, start step 1 in the main session!" | The task order in tasks.md is approved. Implementation starts with task 1. |
| R13 | 2026-12-15 | "Accept the drift" (low notes miss the ratio even at long Delay times: accept it and say so, or lengthen the sweep?) | The sweep stays at 50 ms. The spec and the manual say that low notes drift. |

No open questions for the owner. What remains is the listening test, task 5.3.
