## Rulings

| id | date | owner's words |
|----|------|---------------|
| R1 | 2026-12-18 | "why is the freeze knob backwards"; "what do other apps do" |
| R2 | 2026-12-18 | "why does fb drive get quieter turning to the right, and why does crush have no audible change"; later "hmm i guess fb drive is audible more so when diffusion s way down" |
| R3 | 2026-12-18 | "pong is fucking idiotic, it's just standard panning right to left. why the fuck would that be ping-pong delay" |
| R4 | 2026-12-18 | "fb tone also doesn't seem to have any audible change"; "systematic debugging and draft an openspec change to fix your fuckups" |
| R5 | 2026-12-19 | "give it instructions to implement your openspec proposal while following the omni rule and not eating shit out of its own butt, it may want to use lean" (implement this change as written) |
| R6 | 2026-12-16 | "50% of the way to a hard clip, then i approve" (the feedback loop's curve; D2 leaves that curve alone) |
| R7 | 2026-12-19 | "Change both as designed" (the Delay and Reverb pages both take 0.0125), given before the cost to the Delay page's Send was measured. Shown that cost: "why are you asking me? why did we let this happen? this is so stupid". The level is back at 0.05; that was the implementer's decision, not a ruling |
| R8 | 2026-12-19 | "oh yeah ok sounds good", then "Message it" (relayed from a side chat: fix the endless repeats with Shift part way up, as its own item: task 2.1, D5). On its side effect, repeats fading sooner with Shift half way up and Feedback above about 0.69: "huh? why do i need to rule on this?" (it follows from the fix; the manual describes it) |
| R9 | 2026-12-19 | "use lean as needed" (relayed from a side chat; the whole change, wherever a claim is pure arithmetic and must hold for every input) |
| R10 | 2026-12-19 | "commit and push once the tests and review pass" |
| R11 | 2026-12-19 | "Freeze still gets very quiet at the top. what the fuck" (D6's hold, after the first version shipped) |
| R12 | 2026-12-19 | "would this fix not be better than the 5% thing on the button"; "the top of the knob =/= the button, right? [...] BEYOND the knob's scope, where it is a full permanent freeze so the top of the knob needs a ceiling?" (the knob stops short of permanent, the button holds for good) |

To listen for, not questions: how strong Feedback drive is on the first repeat (D2), how slowly the Freeze knob's top fades (D6), and
that D3 also strengthens three Drive page knobs in the native app.

## Causes

All measured on `f9feaeaf` with scratch programs that include `app/dsp/Delay.hpp` directly, or run the whole app through
`synth_rig::SynthRig`; the programs are deleted. Unless noted: 48 kHz, Send and Wet/dry at their tops, Delay time knob 0.7, a
110 Hz saw restarting its decay every 0.5 s, the delay's wet output. "Before" names what introduced the fault.

| Knob | Cause | Measured | Before |
|---|---|---|---|
| Feedback tone, Crush | Both sit on the feedback path, after the wet output is taken, so the first and loudest repeat skips them. At Feedback 0 they do nothing. | Feedback 0: bit-identical output across both knobs. Feedback 0.3: Tone's full travel moves the energy above 3 kHz by 0.3 dB | `ce3182e8`; the numbers are the same before and after the Shift, Reverse and PONG changes |
| Tone, Crush, SRR 1, SRR 2, native only | Their coefficients are per sample, and the native engine runs at four times the device rate. `74d57970` corrected Reverb's damping for that and missed these. | At 192 kHz Tone's floor is about 3.2 kHz, not 805 Hz; Crush's top holds at 1.9 kHz, not 480 Hz | `74d57970` |
| Feedback drive, quieter | The wet/dry mix gives up dry level in proportion to the repeats' level until they reach 0.05. Quiet repeats growing take more dry away than they add. | Drive 0 to centre, level 0.2, Feedback 0.5, Wet 1: wet +1.1 dB, output -0.5 dB (worst pitch -1.1); with Diffusion 0.5, -0.95 dB (worst -1.9). 13 and 15 of 16 pitches get quieter; with the mix's gains held still, 1 and 5 | `814a7033` |
| Feedback drive, weak | The loop's 0.98 limit leaves the top half little to do once Feedback is up, and the first repeat never carried the drive. | Feedback 0.8, centre to top: +3.4 dB now, +8.9 dB before the limit, when the loop could sustain itself | `620e5e89`, on purpose |
| Ping-pong | It mutes the right side's input but its first echo on the right waits for a pass through Feedback. At Feedback 0 nothing ever reaches the right. Half way up, both sides are identical after the first repeat. | Held sound at the top, left minus right: no right at all at Feedback 0, 6.4 dB at 0.5, 0.9 dB at 0.9 | `f9feaeaf` |
| Freeze | It fades the input out in step with the feedback it adds, so what you play gets quieter at once while the longer repeats are heard only after you stop. The delays surveyed (Ableton, FabFilter, Bitwig, Reason) use an on/off freeze, which has no such middle. | Feedback 0.5: -3.0 dB at 0.5, -5.1 dB at 0.75 | `8b26ea88` |
| Shift | Its equal-power blend returns up to 1.41 times its input when the two copies line up, inside the loop, and nothing counts it. This breaks the promoted "a repeat always dies away". | Shift 0.5, Delay time knob 0.3, 12 s after a burst: gone at Feedback 0.70, still at 0.25 at 0.72, 0.67 at 0.8. The predicted threshold is 1 / 1.414 = 0.707 | `2dd611bf` |
| Diffusion | A linear blend of two copies that do not line up. | -3.2 dB half way on noise, -4.0 dB on held notes | before this page's recent changes |

## Decisions

Formulas are the prototype's. With every one on, the loop died away at all 810 settings the spec delta names (worst
3.1e-7), and the DSP suite gave 210 of 215: the five failures are the tests named in `tasks.md`.

**D1. Tone and Crush on the delayed sound.** After Shift and before anything reads `dL`/`dR`:
`dL = fbToneL(crushL(dL))`, the same for the right, and the old in-loop calls go. Wet output and loop both read the result.
Both are exact bypasses at their defaults. At Feedback 0: Tone -4.7 dB above 3 kHz at half and -12.0 dB at 0; Crush changes
the output by -14.8 dB at half and 0.1 dB at its top, relative to the output.

**D2. Feedback drive.**
- The loop's `FeedbackLoopTerm` keeps its curve (R6).
- The wet output, after Diffusion and before the wet limiter, with `g` the drive gain and `Sat` the Pade saturator: for
  `g <= 1` unchanged; for `g > 1`, `b = (g - 1) / 3` and `(1 - b) * x + b * Sat(g * x) / Sat(g)`. For any `x` up to full
  scale the result is at least `x` in size, so it cannot turn a repeat down (`WetDriveAndFreeze.lean`). Averaged over the spec's pitches and levels the
  output rises 7.7 dB from centre to top at Feedback 0, where today it does not move.
- `kWetAuthorityFullLevel` stays at 0.05. Lowering it to 0.0125 was built, measured and dropped. With Wet/dry at the top it
  made the Delay page dip by up to about 9 dB as Send rises (about 4 dB at 0.05) and Reverb up to about 4 dB quieter at low Send.
  Feedback drive's largest step down improved from 1.13 to 0.35 dB at Delay time knob 0.7, and not at 0.1 or 0.3. At 0.05 the
  largest step down over the spec's pitches, levels and mixes is 1.4 dB, at Delay time knob 0.1. The spec's bound is 1.2 dB at 0.7.

**D3. One hertz at every rate.** Tone: `alpha' = 1 - (1 - alpha)^(48000 / rate)`, as Reverb's damping already does. The
reducers: `freq' = freq * 48000 / rate` when `freq < 1`, and the exact bypass when `freq >= 1`. At 192 kHz this brings Tone's
floor and Crush to within about 1.3 dB of the browser's. Drive's Tone must move with Feedback tone, because the spec requires
one shared mapping, and the manual says SRR 1 and 2 share Crush's.

**D4. Ping-pong.** With `q` the knob, `t` Shift's peak gain (D5), `k` the effective feedback and `Loop` the loop term:
- left line: `in + (1 - q) * Loop(dL) + q * k * Loop(dR)`
- right line: `sqrt(1 - q^2) * in + (1 - q) * Loop(dR) + q * clamp(dL / t, -1, 1)`

At the top the pair of crossings costs one Feedback each way round, so the repeats fade over time as they do at 0. Measured
at the top: left and right within 0.1 dB on held sounds at Feedback 0, 0.5 and 0.9, and the sum between 0.0 and 1.4 dB above
PONG 0. This replaces the promoted "no repeat is louder than at PONG 0", which is what kept the right side starved. At 0 the
lines must stay bit-identical to today's: keep each write one expression, as the comment there explains.

**D5. Shift counts toward 0.98.** `t = cos(a) + sin(a)`, with `a` the angle Shift's blend uses; 1 at either end and 1.414 half
way. With Freeze at 0, the loop uses `min(k, 0.98 / t)` in place of `k`, and Feedback drive's gain limit becomes
`0.98 / (k * t)`. Where Freeze has taken `k` above 0.98, or the latch is down, `k / t` takes its place. The wet output keeps
the equal-power blend. Cost: with Shift half way and Feedback above 0.69, repeats fade faster than Feedback alone says.

Claim for Lean, every quantity a rational: let `c = 0.98`, `0 <= q <= 1`, `0 <= A <= c` (one loop term's gain, Shift's `t`
included), `0 <= k <= c`. If `|L| <= c * m` and `|R| <= m`, then
`(1 - q) * A * |L| + q * k * A * |R| <= c * (c * m)` and `q * |L| + (1 - q) * A * |R| <= c * m`.
So each pass leaves the pair at most 0.98 times what it was, at every Ping-pong setting. Proved in `PingPong.lean`.

**D6. Freeze: the knob lengthens, the button holds (R11, R12).**
- **The loop.** From 0.75 up it moves, in step with `u = (freeze - 0.75) / 0.25`, from the processed repeat to the line's own sound,
  read on whole samples ahead of Reverse, Shift, Crush, Feedback tone and the saturator, and held within full scale. Through the
  old loop a loud held sound lost 3 to 15 dB in 8 s (delay times 0.6 to 0.01 s), and all of it with Feedback drive at 0.2; Reverse
  at half cost about 15 dB. Those controls now shape only what is heard of a held sound. Ping-pong still crosses it.
- **The knob's ceiling.** Feedback rises from its own value to `c = max(0.985, 2 ^ (-seconds / 30))`, with `seconds` the Delay time,
  so at the top a held sound loses 6 dB every 30 s at Delay times up to about 0.65 s, and less above. It is never permanent.
- **The knob's input.** Its gain is 1 up to 0.75, then `sqrt((1 - k * k) / (1 - k0 * k0))`, with `k` the feedback Freeze has reached
  and `k0` what it was at 0.75 (`WetDriveAndFreeze.lean`: always within 0 and 1). Repeats of gain `k` settle at a power of
  `1 / (1 - k * k)`, so steady playing stays level, and slowly replaces what is held, where a plain fade to nothing let it sag.
- **The button** goes past the ceiling: it returns everything, takes in nothing and loops the line's own sound alone, wherever the
  knob is, closing over 5 ms so the cut is not caught as a click. This replaces its old gain of 1.05 through the saturator, which
  crept up, dipped with Reverse, and died with Feedback drive below its centre.
- Shift's own fade keeps today's `1 - freeze`, and is closed while the button is down.

**D7. Diffusion.** `cos` and `sin` of a quarter turn times the knob, with exact branches at 0 and 1. Worst dip: -0.5 dB on
noise, -1.2 dB on held notes.

## What the whole app shows

Default patch through the browser-rate engine, transport running, Send and Wet/dry at their tops, the instrument's output
over 8 s, with every fix on. The routing suite passed 70 of 70 in that build.

- **Feedback drive, top half:** centre to top rises 4.8 to 6.1 dB at Feedback 0.3, 0.5 and 0.8. Today it moves between
  +0.02 and +1.5 dB (+0.6 to +1.5 dB with Diffusion half up). That is a large change by ear and nobody has ruled on it.
- **Feedback drive, bottom half, is only partly fixed.** At Diffusion 0 the output still falls up to 0.6 dB from the bottom to
  the centre (Delay time knob 0.5, Feedback 0.5), exactly as today. The wet/dry follower is already at its top on this loud
  sound, so D2's lower level does not act; in the scratch split, what remained was repeats cancelling the dry sound.
- **Diffusion is only partly fixed, and the rest is the notes themselves.** Half way up, with Delay time knob 0.5 and 0.7 and
  Feedback 0.3, 0.5 and 0.8, the output is 0.5 to 1.5 dB below Diffusion 0 (1.7 to 3.4 dB before). The dry sound is not the
  cause: it is as loud at every setting, and it lines up with the wet about as well half way as at 0, often better. The wet itself drops.
  The smeared copy alone is as loud as the plain one, but at some pitches it partly cancels it and at others it adds to it.
  Half way, on the default patch's notes, the two correlate at -0.43 and the blend loses 2.5 dB; the same audio a major third
  higher gains 1.1 dB and a fifth higher 1.4 dB. No fixed blend of the two can hold level at every pitch, so nothing more is
  changed for it. At Diffusion's top, with Delay time knob 0.7 and Feedback 0.8, the output is 3.5 dB down, as before this
  change; the wet limiter turns down 0.45 there against 0.20 at Diffusion 0.
- **Ping-pong** at the top: left minus right is 0.5 to 1.5 dB. Today it is 4.6 to 11.0 dB.
