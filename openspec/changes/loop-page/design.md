# Design

## Signal path

Instrument (oscillators through reverb) at engine rate -> existing decimator -> **record tap** -> loops -> **sum** -> limiter -> existing full-scale clamp -> Record and device output.

- Loops run at the device rate, not the four-times engine rate.
- The tap is before the sum, so with V chosen a take holds the instrument alone. With + chosen (R39) a take also holds the other loops as heard, at their volumes and before the limiter, never its own loop, which R34 has already silenced. Record captures everything heard.
- The existing limiter is ahead of the decimator, so the sum needs its own. With every loop empty the sum and its limiter are bypassed and output is bit-identical to today's.
- Buffers are never allocated on the audio thread; see "Keeping CPU bounded". Loops survive the audio device restarting at the same sample rate.

## Recording

Presses reach the audio thread as the existing encoder-press command. On the LooP page at the top level, a press on slots 0 to 3 goes to that loop instead of the modulation drill-in. One interception covers the screen and every controller.

States: empty -> recording -> playing -> recording again (R33). Recording again silences the old loop at the press and writes over it, so it needs no extra memory (R34). There is no layering (R32). One edge is accepted rather than paid for (found in the review on 2026-12-21): the old loop's 5 ms fade-out reads the same storage the new take is writing, so when the press lands within 5 ms of the old loop's end, the last of that fade reads the first frames of the new take, the live instrument at a falling level, instead of the old loop's start.

- **Closing** picks the nearest whole number of beats, at least one. If that point is past, the tail is dropped; if it is ahead, recording continues to it. At 15 seconds the loop closes on the most whole beats that fit, which at 30 BPM is seven, 14 seconds long.
- The beat count is fixed at closing, and a crossfade joins the seam.
- Recording a take needs the transport running or Freeze on (R47) and otherwise shows the existing "Press Play before recording." notice. Stop closes a take in progress; Freeze does not.

## Volume

The Loop knob is the loop's volume, from silent to full, full by default, slewed so turning it does not click. It is an ordinary parameter, randomized like any other, except that nothing modulates it: its press records instead of opening modulation.

Full is ×1, the level that was recorded, and the instrument's own limiter has already bounded that. The limiter after the sum uses the instrument's ceiling, so loops cannot make the output louder than the instrument can be alone. Its attack is instant (found in the review on 2026-12-21): with the master's 1 ms attack, four full loops over the instrument summed to several times full scale and the last-guard clamp hard-clipped about 14% of samples. With an instant attack its soft curve keeps every sample below full scale for any input, proved in `LoopLimiter.lean`; it releases at the shared rate, so it does not pump.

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
| 0.25, and a band around it | stopped |
| 0.125 | ×1 reverse |
| 0 | ×4 reverse |

It is linear between 0.5 and 0.125, outside the band, and exponential outside that. The stop is a band, so it is easy to land on and stay in (R34); the curve outside is squeezed to meet it without a jump. Its width is set by feel on screen and on the Twister, written down here and approved by Diego before task 2.3 is ticked. Red bars on the on-screen knob mark the band's two edges. A controller ring cannot show them: the MIDI Fighter Twister lights its white ring from one position number and offers no way to light chosen ring LEDs (R44). Instead a Speed knob's colour on a controller turns red while that knob, as set by hand and scene blend, sits in the band. Sheaf gains a colour that a parameter shows on controllers only, so the on-screen knob keeps its yellow. Modulation skips the band (R35): with the knob outside it, modulation treats the band as one point, so a sweep passes through the stop without dwelling. With the knob in the band, the loop stays stopped whatever modulation does. A stopped loop is silent, with no held offset, and asks for no tempo, so a leading loop parked in the band leaves the tempo to the BPM slider and the other leaders.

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
- Once no loop leads, or an outside tempo takes over, the offset slews to the nearest multiple of two quarter notes, because Swing pairs beats. It moves slowly enough that the clock still only goes forward.
- MIDI clock sent to other gear follows the bent position through a smoothed tempo, so it never drifts from the app's beat. It is not swung.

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
- A grain's length is the distance commanded by Speed and Pull, ignoring the slowdown of a turn. So turned grains still end on the beat, and a stopped loop holds its place in the grain.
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
| Fast playback needing more filtering | The playback rate, after Speed and Pull together, is limited to ×4 either way. Reading costs the same at every rate: half-rate and quarter-rate copies of the loop are kept up to date as it is written, time-aligned with the original, and the reader uses the copy that suits a smoothed rate, with a four-point interpolator. Changing copy is a crossfade through the second reader and waits if that reader is busy, so a fast sweep can alias briefly. |
| Clearing, starting or closing a take | None of them touches the whole buffer. A double press marks the loop empty, and a new take overwrites as it goes. |
| Allocation and first-touch page faults | All memory is allocated and touched before audio needs it, in parts on the message thread, as Record already does for its buffer. It starts when the LooP page is first opened, and a take is refused until it is ready, so players who never open LooP do not pay the 40 MB. |
| Drawing the waveform | The audio thread updates one of 256 stored peaks as it writes. The screen draws those and never scans the audio. |
| Loops doing nothing | An empty loop skips audio work entirely. A stopped or silent one keeps its place without reading. |
| Scramble, pitch and level maths at audio rate | The scramble orders are tables built at launch (9 settings, 4 columns, 256 steps). Speed's curve is a table too, so no power or exponential runs per sample. |
| Denormals in a fading loop | Written samples below the smallest normal float become 0, as `GuardOutputSample()` does at the output. |
| Randomize All giving loops modulation | Bounded by the same source counts as any parameter. Its cost is part of the worst case measured below. |

**Worst case, measured rather than assumed.** All four loops full length and playing at ×4, full Crispy, Pull fully right, Speed, Crispy and Pull each modulated by an oscillator at audio rate, one loop leading the tempo, one recording again, over a Randomize All patch. Record the slowest block, not the mean, on desktop at 48 and 96 kHz and in the browser. The limit comes from task 1.3 and is written down before the loop code is.

### Measured on 2026-12-20, and the limit

`app/FroggersCpuBenchmark.cpp` on an Apple M2, seeded, the larger of two passes. Figures are shares of the time one block is allowed. "+16" is a scratch build with LooP's 16 parameters, randomized as P6 says, and no loop code. The heavy patch is the worst of eight Randomize All draws with modulation coverage forced to its densest quarter. The browser column is the shipped WebAssembly settings run in Node, which shares Chrome's engine; it is not a run inside a browser's audio thread.

| Slowest block | Today | +16 | Limit with loops |
|---|---|---|---|
| Desktop 48 kHz, heavy patch | 43.9% | 46.5% | 50% |
| Desktop 48 kHz, the block that randomizes | 46.8% | 50.7% | 55% |
| Desktop 96 kHz, heavy patch | 86.4% | 92.5% | 97% |
| Desktop 96 kHz, the block that randomizes | 92.5% | 99.3% | 100%, see below |
| Browser 48 kHz, heavy patch | 21.1% | 22.9% | 30% |
| Browser 48 kHz, the block that randomizes | 31.2% | 34.3% | 42% |

- 96 kHz sets the limit: 4.5% of a block there is 0.47 microseconds a sample for all four loops.
- At 96 kHz the block that randomizes is full before any loop plays. Loops cannot fit in it unless that press first gets cheaper.
- The default patch takes 198,575 bytes of the plugin's starting state today and 230,447 with LooP, under its fixed 262,144.

If the worst case is over the limit, give up in this order, and say so: the quarter-rate copy, then the second stereo reader during fades. Never drop a loop or let the output glitch.

### Measured with loops, on 2026-12-21 (task 5.1)

`app/FroggersCpuBenchmark.cpp`'s loops scenario: four 15-second loops at ×4 with full Crispy, loop 1 leading and the rest following fully, Speed, Crispy and Pull each modulated at full depth by a VCO's audio, loop 4 recording again, over the densest Randomize All patch; the slowest of four seeds, each block's fastest of three runs. Apple M2, nothing else running.

| Slowest block | Limit | No loops playing | Loops scenario |
|---|---|---|---|
| Desktop 48 kHz, heavy patch | 100% (R45; was 50%) | 48.5% | 52.6% |
| Desktop 48 kHz, the block that randomizes | 100% (R45; was 55%) | 52.8% | 55.0% |
| Desktop 96 kHz, heavy patch | 100% (R45; was 97%) | 50.9% | 58.6% |
| Desktop 192 kHz, heavy patch | 100% (R45) | 53.0% | 61.0% |
| Browser 48 kHz, heavy patch | 100% (R45; was 30%) | 23.0% | 27.9% |
| Browser 48 kHz, the block that randomizes | 100% (R45; was 42%) | 34.7% | 35.7% |

- The browser figures are the shipped WebAssembly settings run in Node, which shares Chrome's engine, at the 128 frames an audio worklet asks for. Both are within their limits.
- Desktop 48 kHz is over its limit by 2.6 points. Run side by side the same day, `main` takes 43.5% to 45.4% on the heavy patch and this tree 47.7% to 48.5% with no loop playing: the 16 LooP parameters in the matrix and the bent clock cost about 3 points before any loop plays, against the 2.6 measured for "+16" on 2026-12-20.
- A profile of the loops scenario puts the loop code itself (`LoopBank::PlaybackRate`, `PlayReaders`) under 1% of samples. The rest of what loops add is the parameter matrix evaluating twelve more audio-rate modulation routes. Giving up the quarter-rate copy or the second reader, the fallbacks above, would save almost none of it, so neither was given up.
- R45 replaces every limit from task 1.3 with the deadline itself. Those limits were margins set in planning, not anything a listener hears. DAWs measure load as this benchmark does, as processing time over playback time, set no percentage of their own, and expect dropouts only above 100% ([Ableton, "Live's CPU Meter"](https://help.ableton.com/hc/articles/360019151379)). On a slower machine the remedy is theirs too: a larger buffer. The slowest block measured with loops is the Randomize All press at 192 kHz, 73.5% (61.2% at 96 kHz, 55.0% at 48 kHz).

Where this comes from:
- Mutable Instruments Clouds keeps a fixed array of 64 grains, starts a new one only when a slot is free, and shortens grains at high pitch so none reads too much ([source](https://github.com/pichenettes/eurorack/blob/master/clouds/dsp/granular_sample_player.h)).
- SooperLooper gives each loop its length in seconds when the loop is created, and has a set crossfade length ([source](https://github.com/essej/sooperlooper/blob/HEAD/src/looper.cpp)).
- Ross Bencina, "Real-time audio programming 101": judge audio code by its worst case, never allocate in the callback, and note that zeroing a long delay line there can itself cause a glitch ([article](http://www.rossbencina.com/code/real-time-audio-programming-101-time-waits-for-nothing)).

## Reaching LooP from the Twister (R46)

The Twister has no spare button: its six side buttons all carry two jobs already. So in its preset, pushing Crunchy's encoder (encoder 16) while Shift is held presses L∞P, the way Crunchy's turn under Shift moves the scene blend. Sheaf let a turn carry a job under Shift but refused one on a push. It now accepts one kind on a push, an app action, sent when the push goes down while Shift is held; a push with no shifted job, or with Shift released, sends its ordinary push as before. The scene blend and tempo stay turn-only, since a push has no amount to give them. The Controllers page still edits the shifted job of turns only, so this one is set by the preset and kept by Restore.

## Transport

Stop silences loops within the existing bound and holds their playheads; Play resumes them. Freeze stops the transport but keeps loops playing at the tempo in force, and loops record during it as they do while the transport runs, counting the beats of that tempo (R47). A take recording when Freeze is pressed keeps recording; one recording when Stop is pressed, or when Freeze is released without the transport running, closes on whole beats. Reset All returns LooP knobs to default and keeps the audio.

## Decided on 2026-12-20 (R22)

| Case | Decision |
|---|---|
| Stop is pressed during a take | Keep the whole beats recorded. Discard a take shorter than one beat. Freeze was here too until R47: a take now keeps recording through Freeze. |
| The audio device changes sample rate | Keep the loops and play them at the right pitch. The correction counts towards the ×4 limit. |
| A following loop would need more than ×4 (recorded at 60 BPM, followed at 300) | Halve its rate until it fits, so it stays on the beat at half time. "A follower keeps its beats" changes to match. |

## Higher sample rates (R24, R25)

All of Frogg3rs, desktop, plugin and browser, must stay safe at device and host rates above 48 kHz. Measured on 2026-12-20 with `app/FroggersCpuBenchmark.cpp` on an Apple M2, the larger of two passes. macOS indexing was still busy on other cores, but the 48 and 96 kHz figures agree with the earlier quiet run within one point.

| Slowest block, today's tree | Default patch | Heavy patch | The block that randomizes |
|---|---|---|---|
| 48 kHz | 30.8% | 44.2% | 46.3% |
| 96 kHz | 61.2% | 85.4% | 92.1% |
| 192 kHz | 121.6% | 174.6% | 182.6% |

More than 100% cannot keep up: at 192 kHz today's build fails even on the default patch, so the work per second must stop growing with the rate.

Diego chose option A, then option B (R26), with B's default the device's rate (R49). In both, at 48 kHz the output SHALL stay byte-identical to the tree before it.

Where the converter sits. On desktop and in the plugin the engine already runs at four times the device rate inside, with a 287-tap decimator back to the device rate (`kEngineFactor` in `app/FroggersAppCore.hpp`). The browser runs at the device rate. The master clock and MIDI live in `synth::Engine`, which takes its rate from `Prepare`. So the converter wraps the engine from outside: the host prepares it at the reduced rate and converts input and output around each call. At 96 kHz the engine then does exactly what it does at 48 kHz today. Three hosts call the engine: Sheaf's desktop runtime (`runtime/Runtime.hpp`), the browser host, and `app/vst/FroggersPluginProcessor.cpp`. The plugin adds the converter's latency to what it reports.

Built on 2026-12-20 as `synth::EngineRateConverter` in Sheaf's `include/synth/DspEngineRate.hpp`, offered by `RuntimeConfig::offerEngineRateReduction` and switched on by the player's "Up to 48 kHz" choice (Frogg3rs sets the offer; other Sheaf apps are unchanged) and always on in the plugin (R28). The filter is a linear-phase Kaiser lowpass of 72 × N − 1 taps cut at 22 kHz, the same as the app's 4:1 decimator when N is 4. The converter adds 72 samples of output latency at 96 kHz and 146 at 192 kHz, about 0.75 ms; the plugin reports it on top of the app's own. The interpolator can overshoot sharp edges, so its output is clamped to full scale, keeping the shared ceiling (R19). Rates above 384 kHz stay at a divider of 8.

| Slowest block, through the converter | Default patch | Heavy patch | The block that randomizes |
|---|---|---|---|
| 48 kHz | 30.9% | 45.0% | 46.7% |
| 96 kHz | 33.3% | 47.4% | 54.1% |
| 192 kHz | 35.0% | 50.8% | 63.1% |

At 44.1 and 48 kHz a fixed-seed render through the converter is byte-identical to calling the engine directly (`froggers_engine_rate_converter_is_byte_identical_at_48k_and_below`).

What others do (research on 2026-12-20; the first two were read at the source, the rest are forum reports):
- VCV Rack sets its engine rate apart from the device rate and converts between them, at slightly more CPU and latency and slightly less fidelity. It says engine CPU is almost exactly proportional to the engine rate ([menu bar](https://vcvrack.com/manual/MenuBar), [Core](https://vcvrack.com/manual/Core)). It is the only product found that does this, and there it is a setting.
- JUCE's oversampling class changes rate by factors of 2, 4, 8 and 16 through halfband filter stages, and reports the latency a plugin passes to its host ([docs](https://docs.juce.com/master/classdsp_1_1Oversampling.html)).
- Most products let the work grow with the rate and warn that it costs more ([Cherry Audio](https://cherryaudio.kayako.com/article/691-oversampling-and-cpu-performance-with-cherry-audio-products)). No product was found that lowers its rate or quality by itself at high rates.
- How loopers keep loops across a rate change was not found in any primary source.

| Option | Effect |
|---|---|
| A. Automatic. Above 48 kHz the engine runs at the device rate divided by the smallest power of two that brings it to 48 kHz or below, with halfband filters at the edges | Safe at every rate with no setting. 96 kHz loses the sound of a 96 kHz engine. The plugin reports a few samples of latency. A 48 to 96 kHz change leaves loops untouched. |
| B. A setting, like VCV Rack's, whose default is option A | Same as A, and a player with CPU to spare can run the engine at the device rate. |
| C. Leave the work growing with the rate | Not allowed by R24: 192 kHz cannot keep up today. |

## The engine-rate setting (task 1b.4, R48, R49)

The Audio I/O page shows a selector captioned "Engine rate" beneath the device rows, with "Match device" first and the default, and "Up to 48 kHz" (option A) as the opt-in. This is VCV Rack's arrangement: its engine sample rate defaults to Auto, the audio device's rate (`float sampleRate = 0;` in `src/settings.cpp` of VCVRack/Rack v2, resolved in `src/engine/Engine.cpp` to the rate the audio device suggests), with fixed rates offered in the menu. The caption says engine rate because the device row above already names a rate. The runtime owns the row because it owns device setup: Sheaf's Audio page builds it for any app that sets `RuntimeConfig::offerEngineRateReduction`, saves it in the runtime configuration beside the device names, and applies it by re-preparing the engine as a device change does, never from inside the audio callback, and not at all when the rate would not change. At the default, the work grows with the device rate as it does in most products: at 192 kHz the block that randomizes measured 182.6% of its deadline (table above), so a player there chooses "Up to 48 kHz". The CPU limits (R45) are measured on the "Up to 48 kHz" path above 48 kHz. The plugin has no setting and always reduces (R28).

## Risks

- **CPU.** At 96 kHz the 16 parameters alone take about half of what was left. See the measured table.
- **Turnaround on short grains.** A quarter of a 117 ms grain is 29 ms, and a short loop has much shorter grains: 2 seconds gives 16 ms grains and 4 ms turns. Listen before settling the fraction.
- **Aliasing.** Playback above ×1 needs filtering that follows the rate. The half-rate and quarter-rate copies cover it up to the ×4 limit.
- **Saved plugin state.** Only the state built when the plugin is created has a fixed 256 KB; later saves and restores grow. LooP fits, as measured above, with 31,697 bytes to spare before the session extras.
- **Screen space.** The band above the knobs holds V and + on the LooP page, where the arrows are on the other pages.

## Precedents

- Count to Five: speed on one control over about two octaves each way that also sets direction (community one-page manual).
- Blooper: layers fade only while recording; effects can be imprinted while layering; its scrambler jumps on a rhythmic grid (Chase Bliss manuals).
