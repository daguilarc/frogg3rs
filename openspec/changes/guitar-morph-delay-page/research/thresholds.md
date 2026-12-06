# Thresholds: TIME smoothing and click baseline (task 1, 2026-12-06)

Read first: `/Users/diegoaguilar-canabal/Desktop/omni-rule.md` (read in full). Rulings: `../rulings.md` (not restated).
Consumer: the guitarist turning TIME/GRAN live (smooth bend vs click). Decision: the two numbers Claude writes into tasks 3.2 and 3.4.
No source file edited. Harness (a one-off program, since removed): it fed noise and sine signals through `FroggersEngine::ProcessBlock` and printed the largest and 99.9th-percentile sample-to-sample step. Tree HEAD `f90a8e8d` (repo-map was taken at `f467b34a`; the engine file read here is today's).

## 1.1 Sourced practice for delay-time smoothing

| # | Source (URL) | Number | What is smoothed | Type |
|---|---|---|---|---|
| 1 | Electro-Smith/Daisy `MultiEffect.cpp` (https://raw.githubusercontent.com/electro-smith/DaisyExamples/master/pod/MultiEffect/MultiEffect.cpp) | `fonepole(currentDelay, delayTarget, .00007f)` per sample | `currentDelay`, the delay length in samples fed to `SetDelay` every sample | one-pole, per-sample |
| 2 | DaisySP `dsp.h` (https://raw.githubusercontent.com/electro-smith/DaisySP/master/Source/Utility/dsp.h) | `out += coeff*(in-out)`; comment: `coeff = 1.0 / (time * sample_rate)`, time in seconds | defines the coefficient-to-time relation | one-pole |
| 3 | Daisy forum (https://community.daisy.audio/t/fonepole-coeff-affecting-pitch-of-delay/1657) | `.00007` (poster 1), `1/MAX_DELAY` ~5.2e-7 (poster 1), "a value around .0001f" (reply, 2022); 48 kHz | `currentDelay`; thread title says the coefficient affects pitch of the delay | one-pole; no glide time stated |
| 4 | KVR "Delay implementation" (https://www.kvraudio.com/forum/viewtopic.php?p=5359611 and ?p=5359658) | earlevel: one-pole LP at "a very low Fc (long time constant)", no number; metamatic reports "about 5Hz"; karrikuh: two identical one-poles in series ("a single 1-pole might not be enough") | the delay-time control, giving a "smooth, continuous, mechanical (tape deck)" pitch change | one-pole (x1 or x2). Forum posts, secondary |
| 5 | Faust `smoothdelay.dsp` (https://sources.debian.org/src/faust/0.9.46-2/examples/smoothdelay.dsp) | `interp` slider default 10 ms, range 1-100 ms | delay time via `sdelay`; comment: "doesn't click and doesn't transpose" | NOT a pitch glide (`sdelay` body in `music.lib` not shown; the comment says no transposition) |

Derived by me, not stated by any source: at 48 kHz, coefficient 7e-5 gives time constant 1/(7e-5 * 48000) = 0.298 s; 1e-4 gives 0.208 s; 5 Hz cutoff gives 1/(2*pi*5) = 31.8 ms.

Sourced bracket for a tape-style glide one-pole on delay time: 32 ms (forum, 5 Hz) to 298 ms (Electro-Smith example). Sources 1-3 smooth the delay length in samples (read-pointer age) with a single one-pole; none documents a slew-rate limit (ms per ms). Nothing found documents a manufacturer number.

Negative or useless results (no number): DaisySP `delayline.h` (https://raw.githubusercontent.com/electro-smith/DaisySP/master/Source/Utility/delayline.h) does not smooth, caller must; `synfx-dsp` delay.rs does not smooth; Mutable `clouds/dsp/granular_processor.cc` has no delay-time smoothing (only a freeze one-pole 0.0005); Eventide forum p=114349 has no numbers (350 ms to 700 ms example only); search snippet (not opened) says ValhallaUberMod docs mention slews above 100 ms smoothing.
Pages that failed: `valhalladsp.com/2021/09/20/...` (403), `valhalladsp.com/2012/03/08/valhallaubermod-the-warp-parameters/` and `?p=1056` (403), `DaisySP/Source/Effects/delayline.h` (404), `DaisySP/Source/Utility/port.h` (404), `stmlib/dsp/delay_line.h` (404), Dobrian Max cookbook (TLS certificate error). Not reached: Cytomic, musicdsp, Mutable stmlib one-pole docs, any manufacturer manual.

Design consequence (analysis, not sourced): with a one-pole on age, the initial age slew rate is |dT|/tau. Read rate = 1 - d(age)/dt. For a 1 s TIME jump and tau = 0.3 s the initial rate is 1 - 3.3 = -2.3 (reverse read), for tau = 0.032 s it is far worse. A one-pole alone therefore does not bound the pitch bend for large jumps; a test should assert the observable (max |d age/dt|, hence read rate, and no output step above baseline), and the constant is a ruling, not a measurement.

## 1.2 Click baseline on today's tree

Tap: output sample of `FroggersEngine::ProcessBlock` (whole Guitar chain, `FROGGERS_VARIANT_GUITAR=1`), 48 kHz, 48-sample blocks, 96000 samples per signal (2 s), engine fresh per signal, default knobs (`SetAllParamsTracking`, no knob changes), external input driven so the gate is open. Noise: `std::mt19937` seed 12345, `uniform_real_distribution<float>(-0.5, 0.5)`, 2400 samples on / 2400 off starting on. Windows: all (n>=1) and steady (n>=24000). Percentile: sorted |step|, ceil(0.999*N)-th.

Command (run from repo root; the harness file is no longer in the tree):
```
clang++ -std=c++17 -O2 -DFROGGERS_VARIANT_GUITAR=1 -DFROGGERS_TEST_INSTRUMENTATION -Isrc/core openspec/changes/guitar-morph-delay-page/research/clickbaseline.cpp -o $SCRATCH/clickbaseline && $SCRATCH/clickbaseline
```
Literal output:
```
mode=default knobs
seed=12345 fs=48000 N=96000 block=48
sine440 A=0.5              window=all(from n=1) samples=95999 maxStep=1.999601 p99.9=0.210127 outPeak=1.0039 n(step>0.5)=49
sine440 A=0.5              window=steady(n>=24000) samples=72000 maxStep=1.999601 p99.9=0.205770 outPeak=1.0039 n(step>0.5)=28
   analytic max step of pure sine = 0.028798
sine440 A=1.0              window=all(from n=1) samples=95999 maxStep=1.999764 p99.9=0.421438 outPeak=1.0039 n(step>0.5)=77
sine440 A=1.0              window=steady(n>=24000) samples=72000 maxStep=1.999764 p99.9=0.405287 outPeak=1.0039 n(step>0.5)=48
   analytic max step of pure sine = 0.057596
silence (osc only)         window=all(from n=1) samples=95999 maxStep=0.007260 p99.9=0.004213 outPeak=0.0989 n(step>0.5)=0
silence (osc only)         window=steady(n>=24000) samples=72000 maxStep=0.004272 p99.9=0.004216 outPeak=0.0989 n(step>0.5)=0
noise bursts 50/50 A=0.5   window=all(from n=1) samples=95999 maxStep=1.999238 p99.9=1.873782 outPeak=1.0039 n(step>0.5)=25261
noise bursts 50/50 A=0.5   window=steady(n>=24000) samples=72000 maxStep=1.999238 p99.9=1.870255 outPeak=1.0039 n(step>0.5)=18852
```
Analytic cross-check: 2*pi*440/48000 = 0.057596 per unit amplitude: 0.028798 at A=0.5, 0.057596 at A=1.0 (the harness printed it on the line "analytic max step").

Findings (open questions):
1. The default Guitar chain is not near-transparent. Max step is ~2.0 (rail to rail; output peak 1.0039) for every external-input signal, 70x the analytic sine step. For the sine the p99.9 is 0.21 / 0.42 (7x the analytic step); 49 / 77 steps exceed 0.5 over 96000 samples. Oscillators alone (silence input) give max step 0.0073, so the large steps come from the external-input path at defaults; I did not locate the stage. Blocks execution of 3.2/3.4 as written? Yes if they assert "max step <= baseline": 2.0 is the physical limit, so a max-step check on the full chain cannot fail. A threshold from these numbers would pass whatever the delay does.
2. Recommended basis for the assertions (not measured here): test the new DSP in `src/core` on its own (clean 440 Hz input, delay reader isolated, so the analytic 0.0288/0.0576 applies), and compare a knob-moving run against a stationary run of the same code at the same input, asserting the extra step above the stationary maximum. That number does not exist yet and is a task for 3.2/3.4 to measure first, per omni 4 "Write the assertion first".
3. Two figures for the TIME constant remain a ruling: sourced bracket 32 ms to 298 ms.
4. Harness caveat: values are float32 engine outputs; the noise burst p99.9 (1.87) shows the chain behaves as a heavy distortion on noise at defaults, so this is the baseline of the shipped chain, not of a clean signal.

## Update 2026-12-06

The rail-to-rail steps in 1.2 were `DigitalReorganizer` wrapping +0.996 to -1.0 (uint8 code 256 -> 0). Fixed on this branch; the same probe now shows 1 step > 0.5 in 96,000 samples (the external-gate onset at n = 500).
