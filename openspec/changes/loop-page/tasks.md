# Tasks

Approved by Diego on 2026-12-19 in this order (R16 in `proposal.md`). Task 1.4 still needs his eye before section 3. No time estimate is given: build and suite times have not been measured for this change.

Before starting, read `omni-rule.md` in the Desktop folder and the rulings table in this change's `proposal.md`.

## 1. Measure first
- [x] 1.1 Sweep the files this change touches for stale names and dead code.
- [x] 1.2 Measure block processing time and plugin state size on today's tree, on desktop and in the browser.
- [x] 1.3 Repeat with 16 extra parameters and no loop code. Report both and set the CPU limit for later tasks from them. If the state exceeds 256 KB, stop and report. Write the worst-case benchmark from "Keeping CPU bounded" in `design.md` here too, so every later task runs it. (Done on 2026-12-20; the benchmark's playing loops were added with task 5.1, `FroggersCpuBenchmark.cpp`'s loops scenario.)
- [x] 1.4 Mock up the page at desktop and phone sizes, with Clear in the band. Diego approves the picture. (Approved 2026-12-20, R21, with a typed ∞ on the LooP button; show the ∞ version zoomed at both sizes before section 3.)

## 1b. Higher sample rates (R24, R25)
- [x] 1b.1 Measure 48, 96 and 192 kHz on a quiet machine, and record it under "Higher sample rates" in `design.md`.
- [x] 1b.2 Research how instruments, effects and loopers handle high rates, with sources. Diego picks the method. (Option A, then B, R26.)
- [x] 1b.3 Option A: above 48 kHz the engine runs at the device rate divided by the smallest power of two that brings it to 48 kHz or below, with halfband filters at the edges and the plugin reporting their latency. The 48 kHz output stays byte-identical to today's, and every rate stays inside the limit. Prove in Lean that the chosen divisor is the smallest one that works (`EngineRateDivider.lean`, proved 2026-12-20). (Done 2026-12-20: `synth::EngineRateConverter` in Sheaf branch `loop-page`; results under "Higher sample rates" in `design.md`.)
- [x] 1b.4 Option B: a setting to run the engine at the device rate, the default, or at A (R49), on the Audio I/O page of the desktop app and browser (R27). The plugin has none (R28). Wording decided by R48: "Engine rate", with "Match device", the default (R49), and "Up to 48 kHz". Checks: `specs/froggers-engine-rate/spec.md`. (Done 2026-12-21 (R49 default): `TestAudioPageOffersEngineRateOnlyWhenTheAppOffersIt`, `TestEngineRateChoiceRoundTripsAndDefaultsToTheDevice`, `TestBrowserEngineRateChoiceReprepares`, `an_engine_rate_change_keeps_the_loops`, `the_plugin_always_reduces_the_engine_rate`, and the browser e2e `engine-rate-row.spec.mjs`; the desktop switch is an operator step.)

## 2. One loop, heard
- [x] 2.1 Add the LooP bank, its 16 parameters and the raised capacity. (Done 2026-12-20: `kMaxParameters` 112; checks in `app/FroggersLoopTests.cpp`.)
- [x] 2.2 Record, close on the beat, play, record again and clear, with the press routed on the audio thread. (Done 2026-12-20 in `app/dsp/LoopBank.hpp`; the press reaches the loops once task 3.1 selects the LooP page.)
- [x] 2.3 Volume, Speed with rate-following filtering, and the limiter after the sum. (Built and checked 2026-12-20, proved in `LoopSpeed.lean`; stop band width 0.21 to 0.29 approved by feel, R43.)
- [x] 2.4 Crispy on grain length, start and loudness, with grains turning at the end of the recording. Prove in Lean that every step is a start once per 256 grains and that no grain is louder than the knob. (Done 2026-12-20; proved in `LoopGrains.lean`.)
- [x] 2.5 Stop, Freeze, Reset and Randomize behaviour. (Done 2026-12-20.)

## 3. The page
- [x] 3.1 LooP button, yellow page, waveform and playhead, and Clear. (Done 2026-12-20; checks in `app/FroggersSurfaceTests.cpp`. Clear became a double press on 2026-12-21, R40.)
- [x] 3.2 Controller catalog entry for LooP. A double press on a Loop knob clears it, from the screen and any controller, replacing the Clear buttons, their catalog entries and the Shift + press (R40). V and + in the band, pressed by the page-previous and page-next actions on the LooP page (R39). The LooP button toggles back to the page before it (R41). The page-tabs row is compact at every size (R42). (Done 2026-12-21.)
- [x] 3.3 Plugin: button, host parameters and saved state. (Done 2026-12-20: ids `loop.slot0` to `loop.slot15`, after every earlier id.)

## 4. Pull and the bent clock
- [x] 4.1 The bent clock with no loop leading. Show output is bit-identical to the tree before it. (Done 2026-12-21: a 1200-block render of the default patch from `main` and from this tree is byte-identical, sha256 4229d5b7...; `dsp::BentClock`, proved in `LoopClock.lean`.)
- [x] 4.2 Follow, then lead, then several leading at once. (Done 2026-12-21.)
- [x] 4.3 Leading switched off under external tempo. (Done 2026-12-21.)
- [x] 4.4 Smoothed tempo for outgoing MIDI clock. (Done 2026-12-21: `MasterClock::SetOutputBend` in Sheaf.)
- [x] 4.5 A Speed knob in the stop band lights red on a colour controller (R44). Sheaf gains a controller-only colour for a parameter. (Built 2026-12-21: `Parameter::SetControllerColor` in Sheaf, read by the Twister and WRLD BLDR outputs; proved red exactly when stopped in `LoopSpeed.lean`.)
- [x] 4.6 Shift and Crunchy's push press L∞P on the Twister (R46). Sheaf lets an encoder push carry an app action under Shift. (Done 2026-12-21: each check shown failing first; the manual's Shift diagram regenerated with installed Chrome, since Playwright's own browser is not installed.)
- [x] 4.7 Loops record during Freeze (R47): a take starts and closes as with the transport running, and Freeze no longer closes a take. (Done 2026-12-21: three checks, each shown failing before the change; MANUAL.md and QUICK_DICT.md updated.)

## 5. Finish
- [x] 5.1 Re-run 1.2 against the limit from 1.3. Include the slowest block of the worst case, on desktop and in the browser. (Measured 2026-12-21, in design.md: the browser and desktop 96 kHz are within their limits; desktop 48 kHz is 2.6 points over its 50%, almost all of it the parameter matrix, not the loop code. R45 made every limit the deadline itself (100% of a block), as DAWs do; the slowest block measured with loops is the Randomize All press at 192 kHz, 73.5%.)
- [x] 5.2 Document LooP in MANUAL.md and QUICK_DICT.md for a first-time reader. The manual must say that Speed's stop band has red bars, that modulation skips the band, and that a loop stopped by hand stays stopped under modulation (R35). Someone who wrote none of it checks each sentence is needed and true. (Done 2026-12-21: the review in 5.3 read every sentence; it found five false or unclear, all corrected.)
- [x] 5.3 One review by a context that did not build it, then fixes. (Done 2026-12-21. Fixed, each with a check written first and shown failing: a press after a refused press or a clear was taken as a double press; grains kept reading the unfiltered recording when sped up mid-grain; a take counted the slider's beats, not the bent clock's; Play did not start the bent clock on the master clock; the copies near the seam held an earlier take's audio; the Loop knob took modulation from other routes; the loop limiter's 1 ms attack left the last-guard clamp hard-clipping about 14% of samples under four full loops, now instant, proved in `LoopLimiter.lean`. Two formal data races fixed. Weak tests strengthened, two missing scenario tests added, every scenario's check named. One edge accepted, in design.md, "Recording".)
- [x] 5.4 Diego plays it. (2026-12-21, in the browser with a MIDI Fighter Twister: "ok so far so good", then R46 and R47 from playing it; "oh ok it works now" after Restore on his saved Twister row.)
- [x] 5.5 After loop-page merges, vendor `External/Sheaf/projects/synth` into Frogg3rs as a plain copy, like `External/libDaisy`, in place of the submodule (R37; plain copy chosen in the vendoring session). Do it as its own change. Keep file bytes and line endings, because `formal/requirements.json` holds sha256 fingerprints. Remove the submodule entry, drop `submodules:` from the six CI checkout steps, and reword the "submodule pin" wording in `app/Makefile` and `app/check_citations_resolve.py`. (Done 2026-12-21 as the vendor-sheaf change; Sheaf's two repository-root files its browser tests read came too.)
