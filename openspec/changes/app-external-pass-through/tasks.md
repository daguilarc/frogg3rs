# Tasks — draft order for the owner's review (omni-rule §5.8)

Total estimate: not stated yet. It depends on Q2–Q4 and on the upsampler measurement in task 2.

## 0. Android as an installable PWA (R5, R12; design "Step 0 as ruled")

Consumer: Android users, who get the same engine as the browser and an offline home-screen app; and
anyone shipping Android, who today has only manual operator checks. Loss if skipped: Pass mode would
need a second, native Android implementation.

- [x] 0.1 Spike. WebView: failed on cross-origin isolation (A7; run notes below). Chrome: isolated,
  boots, Playwright `_android` drives it (design "Step 0 as ruled").
  **Run 2026-12-08** (emulator `frogg3rs-api35`, API 35, google_apis arm64, Android System WebView
  124.0.6367.219; packaged site from `make -C app/browser build package` at 3a8e7f74; spike APK
  built by hand with aapt2/d8 in the session scratchpad, assets served from
  `https://appassets.androidplatform.net/` with COOP/COEP set in `shouldInterceptRequest`, plus the
  same for the service worker through `ServiceWorkerController`):
  - Web MIDI: `requestMIDIAccess({sysex:true})` **resolved** after `onPermissionRequest` granted
    `android.webkit.resource.MIDI_SYSEX`. No ports listed (no device attached), so port names are
    still unmeasured.
  - Playwright `_android` (playwright-core 1.60.0): **attached** to the WebView and evaluated in it.
  - Audio: **not measurable.** `crossOriginIsolated` was `false` and `SharedArrayBuffer` undefined
    in both runs (headers alone; headers plus coi-serviceworker). The app does not boot: "SharedArrayBuffer
    transfer requires self.crossOriginIsolated". The screen-off scenario cannot run until this is
    resolved. Two runs failed the same way; see design A7.
- [x] 0.2 Write the MODIFIED `froggers-android-host` requirements as a PWA, each restated in full,
  and the `froggers-web-host` requirements for the manifest and offline cache.
  - Done 2026-12-09: `specs/froggers-android-host/spec.md` (the eight native-app requirements
    REMOVED with reasons; two PWA requirements ADDED, citing `android-device.spec.mjs`) and
    `specs/froggers-web-host/spec.md` (site links MODIFIED for the Android link; install-and-offline
    ADDED). `make -C app test`: spec checks OK.
- [x] 0.3 Add the web app manifest and icons to `app/browser/site/`, and extend
  `coi-serviceworker.js` with an offline copy.
  - Revised while building: network first, cache as the fallback, one cache
    (`frogg3rs-offline-v1`), not a build-id-keyed cache served first. Network first means an online
    load always gets the current build with no version logic. Cost: files an older build used stay
    cached (about 1.7 MB a build) until the browser evicts them.
  - Check: `app/browser/e2e/offline.spec.mjs` under the `pages` project (no isolation headers, as on
    GitHub Pages): one online visit, then offline reload boots isolated with no boot error.
  - Run 2026-12-08 in installed Google Chrome (`channel: "chrome"` through a local, uncommitted
    config override: this Mac has no Playwright-managed browsers, and installing them needs
    approval). Red against the original worker: "page.reload: net::ERR_FAILED" (that run waited a
    fixed 5 s in place of the cache wait, which cannot pass with no cache). Green on the new worker.
    `--project=pages --project=desktop`: "34 passed", 1 skipped.
- [x] 0.4 Playwright `_android` specs on `frogg3rs-api35`, Chrome:
  - the app boots cross-origin isolated;
  - installed and offline (airplane mode), it boots;
  - audio keeps advancing through the two-minute screen-off idle scenario (measures Q6).
  - Built as `app/browser/e2e/android-device.spec.mjs`, project `android-device` (skips with no adb
    device). Revised while building: "offline" is the site made unreachable by removing the
    `adb reverse` (airplane mode does not cut adb's tunnel), and the page is a Chrome tab, not the
    installed app (installing needs a tap on Chrome's own Install UI). Same worker and cache either
    way.
  - Run 2026-12-08, emulator with audio on and media volume 0, Chrome 124.0.6367.219: "3 passed".
    Screen-off: "frames written: 5753344 over 120.276s, ratio 0.9966" against the 0.99 bar written
    before the run. Controls: with Chrome stopped the counter moved 41344 frames in 20 s (about
    0.04 of real time), so a stall fails the bar; the offline test against the original worker failed
    ("locator.waitFor: Timeout 45000ms exceeded").
  - Not covered here: Web MIDI port names with a Twister attached, the microphone prompt, and the
    recording download. They stay operator steps in 0.2's rewritten requirements.
- [x] 0.5 Retire the JUCE Android build: `app/android/` and `android-app.yml`. Before removing any
  file, enumerate everything that mentions it (omni-rule §6; the 13 mentions found by the opening
  sweep are the start). `check_android_sources_match.py` and `midi-test-device/` are candidates to
  keep or retarget.
  - Done 2026-12-09: removed `app/android/{Frogg3rs.jucer,build-android.sh,sign-apk.sh,java/}`,
    the Android source-match check and its Makefile target, `.github/workflows/android-app.yml`;
    `midi-test-device/` kept for emulator MIDI tests; the Android footer link now points at the
    manual's install steps. Every mention found by the opening sweep was resolved.
- [x] 0.6 A preview deployment of a branch so Diego can install it on a phone before merge (R7).
  - Done 2026-12-09 per R13: `pages.yml` takes a preview-branch dispatch input that lets a branch
    deploy; the github-pages environment's branch policy must also allow the branch (a repository
    setting, changed only with Diego's go-ahead), and main is redeployed after the test.
- [x] 0.7 Run every rewritten android-host check on the emulator, and record the literal output.

## 0b. Rulings

  - Run 2026-12-09 on the final build: `android-device` project "3 passed", screen-off ratio 0.9997;
    with no adb the project skips ("3 skipped"), as it must in CI.
- [x] 0b.1 Record Diego's answers to design Q3–Q4 in `rulings.md` (Q1 is R3, Q2 is R11).
  - Consumer: every later task.
  - Loss if skipped: each task builds on a guess.
  - Done: Q2 R11, Q3 and D-items R16, Q4 R14, A2 R15, D7 R18/R19.
- [x] 0b.2 Write the MODIFIED requirements for `froggers-modulation-slate`, `froggers-vst-host`,
  `froggers-web-host` and `froggers-android-host`, each restated in full.
  - Done 2026-12-09: modulation slate MODIFIED (restated in full, mode added); web and Android host
    as in 0.2; the plugin spec states no two-way IN: requirement, so this change's own capability
    carries the three-way one.
- [x] 0b.3 Diego reviews this task order. Recorded as R6.

## 1. Invariant first

- [x] 1.1 Add the routing test (R15): a fixed patch with no routes from the external sources, rendered
  in None and in Mod, once with a full-scale input and once with silence.
  - Assertion: the two outputs are equal sample for sample, in each mode.
  - Show it red against a copy that adds the input to `chainIn`.
  - Done 2026-12-08: `input_never_reaches_output_in_none_or_mod_without_external_routes` in
    `app/FroggersAudioRoutingTests.cpp`. Red against a copy of `FroggersAppCore.hpp` that added the
    input sample to both output channels ("0/1 tests passed", requirement at the
    `channels ==` comparison); green on the restored tree, whole suite "65/65 tests passed".
    Mod is set with `SetExternalAudioConnected(true)`, since SynthRig wires no routed-input
    signal; task 3.1 replaces that with the real mode.

## 2. Measurement before the upsampler is chosen

- [x] 2.1 Measure the per-host-frame cost of candidate upsamplers (polyphase FIR and halfband
  cascade) at kFactor in the desktop standalone and the plugin, the oversampled hosts left after step
  0. Record what was tapped and under which settings.
  - Consumer: standalone and plugin users playing live input.
  - Measured 2026-12-08 (Apple M2, clang -O2, scratch program over `dsp::FirInterpolator<4, 287>`
    with Sheaf's four-to-one decimator coefficients, Push plus four Phase calls per host frame, 2M
    frames): 202.6 ns per host frame, 0.97% of a 48 kHz frame period. Only the polyphase FIR was
    built: it shares the output decimator's low-pass (one filter for both rate boundaries, §9.3), and
    its cost and rejection below left nothing for a halfband cascade to win.
- [x] 2.2 Measure the image rejection each candidate actually gets. Write the threshold into task 4.
  - Same program: per-phase DC gain 0.999997 to 1.000002; worst image over tones 100 Hz to 20 kHz
    at 48 kHz host rate -89.3 dB (at 20 kHz; analysis-window leakage may limit that figure). Threshold
    for 4.1: images below -85 dB, phase gains within 1e-4 of 1.

## 3. Mode plumbing

- [x] 3.1 Add a three-way external-input mode to the app core: None, Mod, Pass. Apply it once per
  block through the same pending-atomic path as `pendingExternalAudioRouted_`.
- [x] 3.2 In Pass, mark External Audio and External Audio EF not-connected (D6, R3). Test: in Pass
  with a routed input, both are inert and Randomize All never draws either; switching back to Mod
  reconnects them.
  - Done 2026-12-08 with 3.1: `ExternalInputMode` and `SetExternalInputMode()` in
    `app/FroggersAppCore.hpp`, applied in `ProcessFrame()` beside the routed signal; connected is
    routed && Mod, and `PassActive()` is routed && Pass. Default mode is Mod, so a host that never
    sets one behaves as before. Test `external_input_mode_decides_connected_and_pass_while_routed`
    (`app/FroggersHeadlessTests.cpp`): red against a copy whose connected ignored the mode
    (requirement `!connected()` failed), green restored; headless suite exit 0. "Randomize All never
    draws either" is the existing `disconnected_external_audio_never_receives_randomized_depth`,
    which holds for any disconnected source.
- [x] 3.3 VST: IN: becomes three-way and is persisted in plugin state. Old saved state with On loads
  as Mod. Test that round trip.
  - Done 2026-12-08: IN: cycles None / Mod / Pass (`app/vst/FroggersPluginProcessor.cpp`), saved
    under a new `inputMode` key; `inputSelection` is still written as 0 or 1 for older plugins. A
    state with no `inputMode` restores any non-zero `inputSelection` as Mod, so the old 2 and 3
    (second channel, Sum) never become Pass. Test
    `state_information_round_trips_pass_and_restores_a_legacy_selection_as_mod`: red against a copy
    restoring the legacy index as-is ("requirement failed: le..." at the legacy assertion), green
    restored. Two existing tests asserted the two-way list and were updated to the three-way cycle.
    Plugin suite (`app/vst/build-vst`, local CMake build): "67" passed, exit 0.
- [x] 3.4 Standalone, browser and phone control on the Audio I/O page (R14, R17), through the S tasks:
  - [x] S1 Sheaf change `app-input-mode-row`: proposal paired with this change, base 3867baf6
    (`filter-page-redesign`, PR #29).
    - Done: `External/Sheaf/openspec/changes/app-input-mode-row/` on branch `app-input-mode-row` from 3867baf6.
  - [x] S2 Sheaf: an optional app-supplied choice row on the Audio page, shown under Input device
    only when an app supplies one, with the operator's choice delivered to the app beside the
    routed-input signal. JUCE and browser runtimes, with Sheaf's own tests. Apps that supply none
    render as today (a Sheaf test asserts the page's nodes are unchanged for such an app).
    - Done: `HasAudioPageSection` and the post-refresh graft; `TestAppAudioPageSectionSurvivesRefreshAndRoutesToTheApp` red without the graft, Sheaf `make test` exit 0.
  - [x] S3 frogg3rs supplies None / Mod / Pass and maps it to the 3.1 mode; pin moves to S2's head.
    - Done in the tree: `FroggersApp::AudioPageSection`; `audio_page_input_mode_row_selects_the_engine_mode` red when the row did not set the mode; `input-mode-row.spec.mjs` passes. The pin moves when Sheaf is committed.
  - [x] S4 Push the Sheaf branch and open its PR only after the frogg3rs suite is green on the pin. Pushed `app-input-mode-row` (11267511) to daguilarc/Sheaf; PR jvictor0/Sheaf#30.

## 4. Pass signal path

- [x] 4.1 Input conditioning (D3) and the upsampler chosen in task 2.
  - `app/dsp/ExternalInput.hpp`: `ExternalInputConditioner` (10 Hz DC blocker, R21), `FirInterpolator<4, 287>`
    on the oversampled build, nothing on the host-rate build. Both reset when Pass turns on.
  - Tests `pass_input_interpolator_has_unity_gain_and_rejects_images` (red on a zero-order-hold copy,
    "rejectionDb < -85.0") and `pass_input_conditioner_keeps_the_input_level_and_blocks_dc` (red on
    the former 5x stage); DSP suite "194" passed, exit 0.
  - Not compensated: the interpolator delays the input by about 36 host samples (0.75 ms at 48 kHz),
    which the plugin's reported latency does not include.
- [x] 4.1a Remove the 5x input stage (R21), hold the Drive and Filter pages to 6 dB of gain in Pass (D8)
  and draw the input in the scope (D9). Tests `pass_drive_and_filter_pages_do_not_turn_the_input_up`
  (red without the limit: 54 dB) and `scope_draws_the_external_input_in_pass_only` (red with nothing
  written to the trace).
- [x] 4.2 Compute `chainIn` in Pass per D2 and Q2.
  - Revised while building: the drafted "Test 2" (silent input in Pass equals Mod output) contradicts
    D2, which drops Guitar's gate: in Pass a silent input makes the chain input zero, so the VCOs are
    heard only through the ring term. Test 1 is built as: transport stopped (VCO envelopes idle),
    Pass with a full-scale input is heard (peak 0.729 against 0 for silence), and in None and Mod the
    same loud and silent renders are identical. Test
    `pass_puts_the_input_through_the_chain_with_the_transport_stopped`: red against a copy that never
    mixes the input in; routing suite "66" passed, exit 0.
- [x] 4.3 Transport behaviour per Q3 (R16): the input is processed while stopped (covered by the 4.2
  test, which never starts the transport), and the stop teardown skips the delay/reverb reset while
  Pass is active. The tail-kept-on-stop half has no test of its own.

## 6. Feedback guard (R18, D7)

Consumer: anyone who picks Pass on a phone or laptop with its own mic and speaker. Loss if skipped:
a howl through Drive, Delay and Reverb at the limiter's level.

- [x] 6.1 Measure, with the guard absent (2026-12-09; closed loop in the routing rig: each 128-frame
  block's input is the previous block's left output times the loop gain, Pass, default patch,
  transport running, started by a 0.01 click; plucks and strums by a Karplus-Strong scratch program,
  peaks normalized to 1.0, through `dsp::SingleEnvelopeFollower` at 48 kHz):
  - Loop, unguarded, last-second output: -3.57 / -3.94 / -4.25 dBFS at loop gain 1 / 2 / 4; |out| >
    0.5 first at 42 / 26 / 18 ms. Follower first above 0.5 at 78 / 47 / 35 ms, then above it 100% of
    the last second, never below 0.68.
  - Single plucks (110 and 330 Hz, every 250 ms), six-string strums (every 500 and 125 ms) and one
    long-sustain strum: longest run above 0.5 is 0 ms in every case (above 0.3: 49 ms at most).
  - Superseded instrument: an order-2 LMS predictor gave 22-26 dB prediction gain on the loop and up
    to 17.8 dB on plucks; dropped (D7).
- [x] 6.2 Assertions, written from 6.1 before the guard is built. Guard: follower above 0.5 for 50 ms
  ducks the conditioned input to silence over 10 ms; it restores over 500 ms after 1 s below 0.5.
  - Closed loop at gain 4 with the guard: last-second output at or below -24 dBFS (20 dB under
    6.1's -4.25).
  - Strums and plucks as in 6.1 through the guard: it never ducks.
  - Red once each: the loop test with the guard's gain forced to 1; the strum test with the threshold
    at 0.
  - Run 2026-12-09, guard as described: the loop test FAILS, last second -17.50 dBFS. A 100 ms trace
    shows why: the guard silences the howl within about 0.2 s, but each release after 1 s quiet lets
    the loop rebuild, a 100-200 ms burst near -10 dBFS every 1.5 s. Contradicted belief: that a
    ducked loop stays quiet once released. Nothing in the room changes, so it re-howls. The release
    rule is the owner's call (latch until Pass is chosen again, or retry less often each time).
  - Revised for R19 before the next run: each trip doubles the quiet time needed before the input
    is restored (1 s, 2 s, 4 s ... capped at 32 s; back to 1 s when Pass turns on again). Loop
    assertions replaced, since back-off accepts rarer bursts: over a 30 s loop at gain 4, average
    output at or below -24 dBFS (20 dB under the unguarded -4.25), and the last 10 s at or below
    -40 dBFS.
  - Run 2026-12-09 with back-off: `feedback_guard_stops_a_closed_mic_to_speaker_loop_in_pass`
    (`app/FroggersAudioRoutingTests.cpp`): "average -28.5006 dBFS, last 10 s -200 dBFS", pass; red with
    the guard's gain forced to 1 ("average -4.28032 dBFS, last 10 s -4.29396 dBFS").
    `feedback_guard_never_ducks_plucks_or_strums` (`app/FroggersDspParityTests.cpp`): pass; red with
    the threshold at 0. DSP suite "195" passed, exit 0.

## 5. Docs and sweep

- [x] 5.1 README.md, MANUAL.md and QUICK_DICT.md under the config.yaml doc-task rules.
- [x] 5.2 Hygiene sweep: grep-enumerate `External Audio`, `IN:`, `kModSlotExternalAudio` and `15
  sources` across app/, openspec/specs and the docs. Fix every statement this change makes false.
