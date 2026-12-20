# Design

## Signal path

Instrument (oscillators through reverb) at engine rate -> existing decimator -> **record tap** -> loops -> **sum** -> limiter -> existing full-scale clamp -> Record and device output.

- Loops run at the device rate, not the four-times engine rate.
- The tap is before the sum, so a loop never records another loop. Record captures everything heard.
- The existing limiter is ahead of the decimator, so the sum needs its own. With every loop empty the sum and its limiter are bypassed and output is bit-identical to today's.
- Buffers are allocated in prepare, never on the audio thread.

## Recording

Presses reach the audio thread as the existing encoder-press command. On the LooP page at the top level, a press on slots 0 to 3 goes to that loop instead of the modulation drill-in. One interception covers the screen and every controller.

States: empty -> recording -> playing <-> layering.

- **Closing** picks the nearest whole number of beats, at least one. If that point is past, the tail is dropped; if it is ahead, recording continues to it. At 15 seconds the loop closes on the most whole beats that fit, which at 30 BPM is seven, 14 seconds long.
- The beat count is fixed at closing, and a crossfade joins the seam.
- **Layering** writes at the playhead, so the current Speed and Crispy are imprinted. Volume is not: it only changes what is heard. Each pass keeps the old sound at -1 dB, and a saturator bounds what is written. A stopped playhead writes nothing.
- Recording a first take needs the transport running and otherwise shows the existing "Press Play before recording." notice. Stop closes a take in progress.

## Volume

The Loop knob is the loop's volume, from silent to full, full by default, slewed so turning it does not click. It is an ordinary parameter, randomized like any other, except that nothing modulates it: its press records instead of opening modulation.

Full is ×1, the level that was recorded, and the instrument's own limiter has already bounded that. Layering's saturator and the limiter after the sum both use the instrument's ceiling, so loops cannot make the output louder than the instrument can be alone.

## Speed, Pull and tempo

Per loop, with `B` beats, length `L` seconds at ×1, and Speed `s`, which can be negative:

- natural tempo `N = 60 * B / L`
- tempo it asks for when leading `A = N * |s|`, limited to 30..300

Pull `c` runs from -1 (lead) to +1 (follow). Lead `w = max(0, -c)`, follow `f = max(0, c)`; a loop with no audio has both at 0.

- **Tempo:** `bpm = base + sum(w * (A - base)) / max(1, sum(w))`, limited to 30..300. `base` is the BPM slider.
- **Playback rate:** `s * (1 + f * (bpm / N - 1))`, limited to ×4 either way. Following uses `N`, not `A`, so Speed still works on a following loop and ×2 stays locked to the beat.

Speed by knob position, where 0 is fully left and 1 fully right:

| Knob | Speed |
|---|---|
| 1 | ×4 |
| 0.5 | ×1 |
| 0.25 | stopped |
| 0.125 | ×1 reverse |
| 0 | ×4 reverse |

It is linear between 0.5 and 0.125 and exponential outside that. A stopped loop is silent, with no held offset. A leading loop swept through the stop pulls the tempo down to 30 BPM and back up.

| Case | Result |
|---|---|
| One loop fully left | It sets the tempo exactly |
| Four fully left, asking 120, 120, 120, 240 | 150 |
| All right | All fit the slider's BPM |
| All centre | Loops and BPM ignore each other |

There is no loop in the arithmetic: `A` depends on Speed, never on `bpm`. Modulation can still feed back, because the random sources run off the tempo; the limits bound it.

## The bent clock

Sheaf's clock fixes one rate per block. Froggers keeps an offset on top of it: each sample adds `(bpm / base - 1)` times the clock's own step. The envelope gate, stepped random sources and loops read clock plus offset. Where Swing applies (`app/dsp/Swing.hpp`: the gate and the stepped sources, not the loops), it is given the bent position.

- The rate is always positive, so the clock never runs backwards and no beat fires twice.
- While no loop has ever led, the offset is exactly 0 and existing behaviour is unchanged.
- Random S&H 6 recomputes its rate once per block today and takes the tempo at the block's start.
- When the tempo comes from outside (MIDI clock or the DAW), lead is treated as 0.
- MIDI clock sent to other gear follows a smoothed copy of the tempo.

A fast wobble barely moves a beat: a 100 Hz sine swinging 30..300 moves it by about a millisecond. The audible result is in following loops, whose playback rate is frequency-modulated by it.

## Crispy on a loop

Crispy turns the loop into grains. One knob sets how short they are, how far their starting points scatter and how much their loudness varies.

The recording is 256 steps long. The knob sets `k` scrambled bits. `F(x)` is the instrument's existing Crispy function at `k` bits, keyed by column (0 to 3) so each loop differs. `n` counts grains.

- **Length:** the loop is cut into `G = 2^(k-1)` grains of `S = 256 / G` steps, so lengths are halves, quarters and so on of the loop and grains keep time with it.
- **Start:** `F((n mod G) * S + floor(n / G) mod S)`. The first term is the grain's own place in the loop and the second moves it on one step per pass. Over 256 grains every step of the recording is a start exactly once. At low `k` grains stay near their places; at 8 they come from anywhere.
- **Loudness:** `1 - F(51 * n mod 2^k) / 255`, times the Loop knob. It is never above the knob, so a loop turned down to silent stays silent. The factor 51 keeps loudness from following position: for `k` from 5 to 8, in every column, the correlation of loudness with start, and with the grain before, stays within 0.25.
- At zero there are no grains: the loop plays whole, at the knob's volume.
- `k = 1` scrambles nothing, so the knob maps zero to `k = 0` and the rest of its travel evenly to 2..8.
- New settings take effect at the next grain. Grains are crossfaded over 5 ms or a quarter of the grain, whichever is shorter.
- With Speed reversed, starts are measured backwards from the end, mirroring the forward case.

### Grains turn at the end of the recording

A grain that runs into the end of the recording it is travelling towards turns around: the end when moving forward, the start when moving backward. Its rate slews through zero to the opposite direction over a quarter of the grain's length. So a forward loop is sent backward partway, and a reversed loop forward.

- While it slows it passes the end by at most a sixteenth of the grain. The loop is joined there, so it reads on across the seam and comes back.
- A grain is at most half the loop, so it turns at most once.
- A grain's length is distance travelled, so a stopped loop holds its place in the grain.
- With Crispy at zero nothing turns.

### Values

Run over 256 grains for every `k` and column. Times are for an 8-beat loop; the shortest grain of a 15-second loop is 117 ms.

| k | Grain | Grains that turn | Quietest grain, relative to the knob |
|---|---|---|---|
| 0 | whole loop | none | 0 dB |
| 2 | 4 beats | 50% | -0.1 dB |
| 3 | 2 beats | 25% | -0.2 dB |
| 4 | 1 beat | 12% | -0.5 dB |
| 5 | 1/2 beat | 6% | -1.1 dB |
| 6 | 1/4 beat | 3% | -2.5 dB |
| 7 | 1/8 beat | 1% | -6 dB |
| 8 | 1/16 beat | 0.4% | silent |

At full Crispy the grains average about 5 dB below the knob.

## Keeping CPU bounded

Diego, 2026-12-19 (R20): "make sure we are guarding against cpu blowups". The rule is that the worst block decides, not the average one, and no knob, modulation or Randomize press can raise the work per sample past a fixed amount.

| Danger | Guard |
|---|---|
| Grains piling up when Crispy or Speed is modulated fast | Each loop has exactly two readers: the grain playing and the one fading out. A grain that falls due while both are busy waits for the fade to end. Four loops make at most eight stereo reads a sample. |
| Very short grains on a short loop | The same rule: fades cannot overlap more than two deep, however short the grain. |
| Fast playback needing more filtering | The playback rate, after Speed and Pull together, is limited to ×4 either way. Reading costs the same at every rate: half-rate and quarter-rate copies of the loop are kept up to date as it is written, and the reader uses the copy that suits the rate, with a four-point interpolator. |
| Layering at high rates | At most four written samples per output sample, from the same limit, each updating the two copies. |
| Clearing, starting or closing a take | None of them touches the whole buffer. Clear marks the loop empty, and a new take overwrites as it goes. |
| Allocation and first-touch page faults | All memory is allocated and touched before audio needs it, in parts on the message thread, as Record already does for its buffer. |
| Drawing the waveform | The audio thread updates one of 256 stored peaks as it writes. The screen draws those and never scans the audio. |
| Loops doing nothing | An empty loop skips audio work entirely. A stopped or silent one keeps its place without reading. |
| Scramble, pitch and level maths at audio rate | The scramble orders are tables built at launch (9 settings, 4 columns, 256 steps). Speed's curve is a table too, so no power or exponential runs per sample. |
| Denormals in a fading layered loop | Written samples below the smallest normal float become 0, as `GuardOutputSample()` does at the output. |
| Randomize All giving loops modulation | Bounded by the same source counts as any parameter. Its cost is part of the worst case measured below. |

**Worst case, measured rather than assumed.** All four loops full length and playing at ×4, full Crispy, Pull fully right, Speed, Crispy and Pull each modulated by an oscillator at audio rate, one loop leading the tempo, all four layering, over a Randomize All patch. Record the slowest block, not the mean, on desktop at 48 and 96 kHz and in the browser. The limit comes from task 1.3 and is written down before the loop code is.

If the worst case is over the limit, give up in this order, and say so: the quarter-rate copy, then the second stereo reader during fades. Never drop a loop or let the output glitch.

Where this comes from:
- Mutable Instruments Clouds keeps a fixed array of 64 grains, starts a new one only when a slot is free, and shortens grains at high pitch so none reads too much ([source](https://github.com/pichenettes/eurorack/blob/master/clouds/dsp/granular_sample_player.h)).
- SooperLooper gives each loop its length in seconds when the loop is created, and has a set crossfade length ([source](https://github.com/essej/sooperlooper/blob/HEAD/src/looper.cpp)).
- Ross Bencina, "Real-time audio programming 101": judge audio code by its worst case, never allocate in the callback, and note that zeroing a long delay line there can itself cause a glitch ([article](http://www.rossbencina.com/code/real-time-audio-programming-101-time-waits-for-nothing)).

## Transport

Stop silences loops within the existing bound and holds their playheads; Play resumes them. Freeze stops the transport but keeps loops playing at the tempo in force. Reset All returns LooP knobs to default and keeps the audio.

## Risks

- **CPU.** The 16 parameters and their depths may cost more than playback. Neither is measured. The first task measures the baseline and a parameters-only build.
- **Turnaround on short grains.** A quarter of a 117 ms grain is 29 ms, and a short loop has much shorter grains: 2 seconds gives 16 ms grains and 4 ms turns. Listen before settling the fraction.
- **Aliasing.** Playback above ×1 needs filtering that follows the rate. The half-rate and quarter-rate copies cover it up to the ×4 limit.
- **Saved plugin state** may outgrow its fixed 256 KB, and that failure is silent today.
- **Screen space.** The band above the knobs has a fixed height, and four Clear buttons must fit it on a phone.

## Precedents

- Count to Five: speed on one control over about two octaves each way that also sets direction (community one-page manual).
- Blooper: layers fade only while recording; effects can be imprinted while layering; its scrambler jumps on a rhythmic grid (Chase Bliss manuals).
