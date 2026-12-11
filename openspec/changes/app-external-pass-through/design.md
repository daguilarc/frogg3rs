# Design — external audio pass-through (speculative)

Base: origin/main 3a8e7f74. The citations below are pointers to re-derive, not proof (omni-rule §3).

## Step 0 as ruled — Android as an installable PWA (R12)

The WebView shell below failed (A7) and is kept for the record. R12 replaces it with a PWA:

- **Install.** The site gets a web app manifest (name, icons, `display: fullscreen`, start URL on the
  app page), so Chrome on Android offers Install and the app gets a home-screen icon.
- **Offline.** `app/browser/site/coi-serviceworker.js` stays the only service worker. It gains a
  cache of the packaged site, keyed by the package build id, and serves from the cache first while
  still adding COOP/COEP. After install the app opens and plays with no connection; a new build is
  fetched the next time the phone is online.
- **Evidence (2026-12-08, emulator frogg3rs-api35, Chrome 124.0.6367.219, site served from this
  worktree on localhost through `adb reverse`):** `crossOriginIsolated` true, `SharedArrayBuffer`
  present, the app rendered its knobs. `requestMIDIAccess({sysex:true})` raised Chrome's permission
  prompt (no answer within 8 s, as expected without a tap).
- **Open under the PWA:** screen-off audio with no foreground service (Chrome must keep an audible
  installed app alive: measure with the two-minute idle scenario); a preview deployment so a branch
  can be tried on a phone before merge (R7), since Pages deploys only `main`; existing APK users
  must uninstall and install the PWA.

## Superseded — Android app as a WebView host of the browser build (R4, R5)

**Need.** Today the Android app is a native JUCE build (`app/android/Frogg3rs.jucer`,
`build-android.sh`). Every check in `openspec/specs/froggers-android-host/spec.md` is a manual
operator step. If Android loads the same WASM site the browser ships, the existing Playwright
suites (`app/browser/e2e/`) could drive it on the `frogg3rs-api35` emulator through Playwright's
experimental `_android` API. That API works over adb and covers Android WebView. It also means one
fewer DSP build to keep in parity.

**Shape.** A thin Java/Kotlin shell. It keeps the current package name, the signing key, and
`PlaybackService` (foreground service with a wake lock). It hosts a `WebView` that loads the
packaged site from local assets, so the app works offline. WebView debugging is turned on only in
debug builds, so Playwright can attach to it.

**What each current Android requirement needs from the shell.** None of these is verified yet:

| Requirement (android-host spec) | WebView-side mechanism | Risk |
|---|---|---|
| Opens straight into Frogg3rs | Load the site's app page, not the catalog | Low |
| Audio and MIDI keep running with the screen off | Keep the foreground service. It is unknown whether Chromium keeps the AudioWorklet and Web MIDI alive while the activity is paused | **High: must be measured with the existing two-minute idle scenario** |
| Twister preset pairs | Web MIDI inside WebView. A Blink intent lists WebView as supported but without the permission prompt, which is unconfirmed. Port names come from Chromium, not JUCE, so the alias test's names may change | **High** |
| Microphone asked when an input is chosen | `WebChromeClient.onPermissionRequest` bridged to `RECORD_AUDIO`, plus the `microphone` service type | Medium |
| Record saves where the user chooses | The browser build downloads a WAV. That needs a `DownloadListener` → Android save screen bridge | Medium |
| Only the app surface; bars hidden | Immersive mode in the activity; CSS safe-area for the cutout | Low |
| Signed APK with the registered key | Unchanged signing; `android-app.yml` drops Projucer | Low |

Also open:

- **Cross-origin isolation.** The site uses `coi-serviceworker.js` to get cross-origin isolation.
  Serving assets through `WebViewAssetLoader` could set the COOP/COEP headers directly instead.
  Unverified.
- **Latency.** The browser build runs at host rate (`FROGGERS_BROWSER_HOST_RATE` in
  `build-browser.sh`) with AudioWorklet buffering. Its round-trip latency against the JUCE/AAudio
  build is unmeasured, and Pass mode (below) is the feature most sensitive to it.

**Effect on Pass.** Android would inherit the browser's host-rate engine, so D4's upsampler would
no longer apply on Android. It would apply only to the oversampled desktop standalone and the
plugin.

## Map: what enters, transforms, exits (today)

Per host frame, in `FroggersAppCore::ProcessBlock`:

1. `block.InputView()` → `SampleOrSilence(0, frame)`. This is one mono host-rate sample, channel 0
   only (`numAudioInputs == 1`).
2. While the transport runs, that sample goes to `modulation_.Step(..., externalAudioSample)` and
   becomes:
   - `externalAudioSource_ = NormalizeBipolarToUnit(x)` (slot 13);
   - `externalAudioEf_.Process(x)` (slot 14).

   Both are gated by `ExternalAudioConnected()`, which `pendingExternalAudioRouted_` drives once per
   routing change.
3. `RouteAudioSample()` runs VCOs → `RouteEnvelopeBank` (`dsp::MixOscVoices`, per-voice ADSR and
   balance) → Drive → Filter → Delay (stereo) → Reverb → `SanitizeOutputSample`. The input sample
   never reaches it.
4. With `kEngineFactor = RateSeparatedParameters::kFactor` (every host except
   `FROGGERS_BROWSER_HOST_RATE`), `renderEngineFrame` runs kFactor times per host frame. Each time it
   is handed the **same** host-rate input sample: a zero-order hold. That is harmless for a
   modulation source. It is not harmless for audio (D4).

The Guitar firmware, for contrast (`src/core/FroggersEngine.hpp`, `ProcessSample`):

- `extIn = m_extInputLimiter.Process(input)`;
- an envelope follower and gate decide `hasExternal`;
- if the gate is open, `chainIn = 7/12 · extIn + 5/12 · extIn · (v1+v2+v3)/3`;
- otherwise `chainIn = OLVL · VCO mix`;
- then the frog block → output FX.

## Invariant (None and Mod), as ruled by R15

In None and Mod the input never reaches the audio chain. No bit-identity check against origin/main
(R15 replaces it, so A2 is moot).

Check: a routing test renders a fixed patch with no routes from the external sources twice, once
with a full-scale input and once with silence, in None and in Mod. Assertion: the outputs are equal
sample for sample. Show it red once against a copy that adds the input to the chain input.

## Decisions proposed (each needs a ruling before execution)

- **D1. The mode lives where IN: lives now.** It is host input state persisted with the instance,
  like the VST's IN: choice, not a patch parameter. If it were in a patch, loading a patch could turn
  a live microphone into the output path: a feedback hazard README.md already calls out. Pass never
  turns on implicitly, and the routed-signal consent rule still applies on top of it.

- **D2. Entry point.** Pass replaces `chainIn`, so input goes through Drive, Filter, Delay and Reverb,
  matching Guitar, which feeds the frog block.

  The ring term uses the **post-envelope** VCO mix (the `MixOscVoices` result). The Envelope page then
  shapes how much ring is heard, and voices that are gated off contribute nothing.

  Guitar has a gate that falls back to VCO-only when the input is silent. The app does not need it:
  the VCO envelopes already decide when VCOs sound, and in Pass the dry term is just silence when the
  input is silent.

- **D3. Input conditioning (R21).** A DC blocker alone, once per host frame, before upsampling. The
  input keeps its own level. Guitar's input stage (`TanhSaturator<true>` at `x_extInputLimiterDrive`)
  is not copied: normalized, its drive of 5 raises a quiet input by 13.7 dB, and it held the default
  patch's Pass output 10.9 dB above the input.

- **D4. Rate.** The oversampled build needs an interpolating upsampler for the input. Zero-order hold
  images the input spectrum into everything Drive folds. `HalfbandDecimator.hpp` only decimates, so
  this is new DSP.

  Its cost must be measured on the slowest oversampled host before it is approved. After step 0,
  Android runs the host-rate browser build, so that host is the desktop standalone or the plugin. That figure
  does not exist yet and gets its own task. The browser host-rate build (`kEngineFactor == 1`) needs
  no upsampler.

- **D5. Transport.** Today External Audio moves only while the transport runs. Pass as an effect
  arguably should process whenever input arrives, but delay and reverb are cleared on stop
  (`clearDelayReverb`). This is open: Q3.

- **D6. Both external sources are muted in Pass (R3).** External Audio and External Audio EF are
  marked not-connected while the mode is Pass, by the same metadata write that marks them unrouted
  today. Their connected state becomes `routed && mode == Mod`, written once per change of either
  input, on the audio thread, through the existing pending-atomic path. No slot is removed. Inert
  sources are already never randomized, and they already render as disconnected.

- **D7. Feedback guard (R18), revised 2026-12-09 after task 6.1's first measurements.** Pass with a
  built-in mic and speaker is a mic -> speaker -> mic loop; the browser captures with
  `echoCancellation: false`, so nothing else stops it.
  - **Measured (6.1):** the unguarded loop through the default patch reaches |out| > 0.5 within 18-42
    ms and holds about -4 dBFS. Its raw input energy sits at -3 to +8.5 dB, against -15.7 dB at most
    for plucked strings peaking at 0.5. An order-2 predictor's prediction gain on the loop was only
    22-26 dB against up to 17.8 dB for plucks, because Drive saturates the howl; too thin a margin to
    earn its complexity, so it is dropped.
  - **Design:** the raw input's level from the existing `dsp::SingleEnvelopeFollower`, held above a
    threshold for a hold time, ducks the conditioned input; it comes back once the level has stayed
    below the threshold for a release time, which doubles with each trip (R19: 1 s up to 32 s,
    back to 1 s when Pass turns on again), so a loop that rebuilds is retried less and less often. Threshold and times come from 6.1's follower
    measurements. A sustained loud note may be ducked; R18 accepts that.
  - **Thread:** audio thread, the only place the input samples exist. Cost per host sample: one
    follower step, one compare, one gain step; no allocation, no lock. The message thread would add a
    cross-thread level hand-off and react a UI tick (about 30 ms) later, which is more machinery.
  - **Reuse checked:** Sheaf has no follower, gate or ducker (`grep` over
    `External/Sheaf/projects/synth/include`); the app's `SingleEnvelopeFollower` is reused.

- **D8. Page gain limit (R22).** In Pass, `dsp::PassLevelLimit` scales the Filter page's output down so
  its level stays within 6 dB of the chain input's; it never turns anything up. Measured at the
  browser's rate before it: the Drive page alone lifts a -66 dBFS hiss by up to 59 dB, and a
  randomized patch plays a -36 dBFS strum at -11 (median of 16); with it, -62 and -29. It sits ahead
  of Delay and Reverb so their tails are not cut. Consequence: a distorted note fades with the string
  instead of sustaining, and a ringing comb fades over about 0.1 s once the input stops.

- **D9. Input trace (R22).** The VCO scope gains a fourth, white trace: the input as it enters the
  chain, after the feedback guard, so a muted input shows flat. Connected only while Pass is active.

## Open questions for Diego

- **Q1.** Resolved by R3: see D6.

- **Q2. Resolved by R11: option (a).** Kept below for the record.
  Ringmod 1–3. These are not Guitar's ring mod. They ring each VCO against an internal
  20 Hz–5 kHz carrier (`dsp::Vco::RingModPhaseIncrement`). Options:
  - (a) Keep them as they are. The Pass ring term is a fixed 5/12 against the enveloped VCO mix, as
    in Guitar.
  - (b) In Pass, relabel the three knobs (same stored identities) as **Input gain**, **Dry** and
    **Ring**. This makes Guitar's fixed 7:5 playable. The cost is that one stored value means two
    different things depending on the mode. A patch saved in Pass and loaded in Mod plays a
    different ring amount, and the labels change under the user's hands.
  - (c) In Pass, Ringmod N becomes "input × VCO N" depth per voice. The same identity cost applies,
    but each knob keeps the meaning "ring this voice".

  Recommendation: (a) first, with fixed Guitar weights. Then decide (b) or (c) after listening.

- **Q3. Resolved by R16: full level while stopped, no cap; no delay/reverb clear on stop in Pass.**
  Transport. In Pass, does input flow while stopped? If yes, delay/reverb clearing on stop
  needs a Pass exception.
  - 2026-12-08, Diego: "i guess input can still flow while transport is stopped, but it could be
    capped at like 50% or something? i dont know". Not yet a ruling.
  - Research, 2026-12-08 (web search; no source states a general rule):
    - Ableton Live sends an armed track's input through its devices whenever monitoring is on; in
      Auto that is whenever the track is not playing clips, transport running or not
      (help.ableton.com/hc/en-us/articles/360006569179).
    - Cakewalk users report effects processing live input with the transport stopped
      (discuss.cakewalk.com/topic/42975).
    - Source Nexus Mute-On makes stop behaviour a per-state setting
      (support.source-elements.com).
    - u-he Hive 2 resets its effects when playback starts, so tails do not leak into a bounce
      (kvraudio.com forum, p=8735806).
    - The Guitar firmware this mode copies has no transport gate on its input.
  - Recommendation: full level while stopped, no cap. Effect plugins conventionally process input
    whether or not the host transport runs. A cap would make the level jump when Play is pressed.
    Only the transport-driven modulation stops, as it already does. Delay and reverb are not
    cleared on stop in Pass.

- **Q5. Resolved by R12: a PWA in Chrome.** Kept below for the record.
  WebView or Trusted Web Activity?
  - A TWA runs in Chrome itself, where Web MIDI is documented. It needs a hosted HTTPS origin and
    gives less control over the foreground service.
  - A WebView with local assets works offline and keeps the service.

  Recommendation: WebView, if the Web MIDI spike (task 0.1) passes.

- **Q6. Partly moot after R12** (no WebView). Still open for screen-off audio in the PWA.
  Fallback if a high-risk row fails. If screen-off audio or Twister MIDI fails in a WebView,
  is it acceptable to drop that requirement, or does the native build stay?

- **Q7. Resolved.** The SDK, adb and emulator were installed under R8/R9; the pinned
  playwright-core 1.60.0 already exports `_android` and drives Chrome on the emulator.

- **Q4. Resolved by R14: the Audio I/O page**, next to Input device, for standalone, browser and
  phone. The plugin keeps its IN: button. Kept below for the record.
  - The page is Sheaf's (`External/Sheaf/projects/synth/include/synth/RuntimePages.hpp`, with JUCE
    and browser runtimes). An app can set only its title (`audioPageTitle`), so the row needs a Sheaf
    edit. R17 approves it on the existing Sheaf PR pattern, observed 2026-12-08 with `gh pr list` on
    jvictor0/Sheaf:
    - a Sheaf OpenSpec change under `External/Sheaf/openspec/changes/<name>/`, whose proposal opens
      "Paired with frogg3rs `app-external-pass-through`, whose task list is the one task list for
      both trees (the S tasks). Base: <sha> (`<branch>`, PR #N)";
    - a branch on the daguilarc/Sheaf fork stacked on the newest open PR's head (today #29,
      `filter-page-redesign`, 3867baf6, which is also frogg3rs's current pin), with a PR to
      jvictor0/Sheaf `main`;
    - frogg3rs moves its `External/Sheaf` pin to that branch's head in its own commit, and Sheaf is
      pushed only once the frogg3rs suite is green against it.
  Standalone and browser control. Today these hosts have only device selection. Where does
  the three-way choice go: the Audio I/O page, or an IN: button like the plugin's? If it needs a new
  Sheaf `AppContext` hook, that is a dependency edit and needs its own approval.

## Audit against omni-rule (R6, 2026-12-08, on origin/main 3a8e7f74)

Code citations in this file and proposal.md were re-opened and hold, except D3 (fixed above). Open
findings, each an open question:

- **A1. No local Android toolchain.** This Mac has no Android SDK, no `adb`, no `emulator`, and
  `~/.android/avd` is empty, so `frogg3rs-api35` no longer exists. Task 0.1 cannot run its three
  measurements here. Installing the SDK, emulator and a system image needs Diego's approval
  (CLAUDE.md). Blocks execution of 0.1, 0.2 and 0.6. Playwright itself needs no install: the pinned
  `playwright-core` 1.60.0 in the primary checkout exports `_android`.
- **A2. Moot after R15.** The invariant contradicts step 0. "Every output sample bit-identical to origin/main in
  None and Mod" cannot hold on Android once step 0 replaces the oversampled JUCE engine with the
  host-rate browser build. Should the invariant be scoped to the app core per host build (desktop,
  plugin, browser), with Android's change owned by step 0's own requirements? Blocks delivery of
  task 1.1's claim, not its execution.
- **A3. No time estimate** (§5.5). It depends on Q2–Q4 and task 2.1. Blocks neither.
- **A4. The hygiene sweep runs last** (task 5.2); §6 opens a change with it. Blocks neither; do it
  before step 0 code.
- **A5. Task 4.2 test 1 has an unpinned assertion** ("Dry at full (or the Guitar weights …)"). It
  stays open until Q2 is ruled (§4: write the assertion first). Blocks execution of 4.2.
- **A6. Download URL for R7.** `android-app.yml` runs on push only for `main` and the
  `frogg3rs_android` tag; on a branch it runs through `workflow_dispatch`, which uploads the APKs as
  run artifacts (zip download, GitHub sign-in required). The release job is guarded to the tag, so a
  branch dispatch cannot publish a release. Today that workflow builds the JUCE APK; once step 0
  lands it must build the WebView shell instead.
- **A7. WebView did not give cross-origin isolation (task 0.1 run).** Contradicted belief: that the
  WebView shell could host the site as-is, with COOP/COEP set by the shell or by coi-serviceworker.
  On WebView 124 neither made the page cross-origin isolated, and the browser build needs
  `SharedArrayBuffer`. Not yet tested: a current WebView (the google_apis image cannot update it), and
  a Trusted Web Activity, which runs in Chrome. Blocks execution of step 0 as designed. It turns Q5
  and Q6 into the next decision.
- **A8. Pre-existing: the browser host-rate routing build fails 5 tests on origin/main.**
  `froggers_browser_host_rate_routing_tests` built against the unmodified `FroggersAppCore.hpp`
  (3a8e7f74) fails the same five as with this change (`finiteness_recovery_resets_only_the_poisoned_
  unit_and_audio_recovers`, `gate_period_tracks_tempo_change`, `filter_tracking_follows_actual_
  current_vco_and_balance_caches`, `filter_randomize_all_heavy_drive_uses_the_real_audio_and_
  modulation_path`, `every_filter_target_consumes_its_actual_internal_audio_rate_modulation`). That
  binary is not in `make test`. Blocks neither; who owns the host-rate build should know.
