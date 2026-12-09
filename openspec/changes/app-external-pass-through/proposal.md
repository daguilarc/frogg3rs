# External audio pass-through mode (app)

> Status: execution approved in the drafted order (R6 in `rulings.md`). Q2–Q7 in `design.md` are
> still open and gate the tasks that depend on them.

## Why

The firmware puts external audio in the signal path: Froggers Guitar mixes the limited dry input
with a ring mod of that input against the three VCOs (`src/core/FroggersEngine.hpp`,
`MixExternalAndOsc`, 7:5 dry:ring). The app never does this. It offers the input only as two
modulation sources, External Audio and External Audio EF (`app/FroggersModulation.hpp`, slots
13–14 zero-based, the 14th and 15th in the slate). README.md says so directly ("the app never puts
the input in the signal path").

Diego wants a third external-audio mode in the app, alongside the current two, that processes the
input through the instrument as Guitar does (R1).

Who loses without it: an app user with a guitar or other line source can steer parameters from it,
but cannot hear it through Drive, Filter, Delay and Reverb. Today that needs the Field running the
Guitar firmware.

## What Changes

- **Step 0 (R5, R12): Android runs the browser build as an installable PWA in Chrome**, replacing the
  native JUCE build. The site gains a web app manifest, and its service worker caches the site so the
  installed app runs offline. This lets Playwright test Android on the emulator (R4) and gives Pass
  mode one browser implementation instead of two. A WebView shell was tried first and failed (design
  A7).
- The external-input choice gets a third value. The plugin's **IN:** button today switches between
  **None** and **On** (MANUAL.md, plugin section). It would become **None / Mod / Pass**, where Mod
  is today's On. The standalone and browser hosts need the same three-way choice; today they have
  only "input device selected or not".
- In **Pass**, the routed input enters the chain at the point where the VCO mix enters it now
  (`RouteEnvelopeBank` → `RouteDriveBank` in `app/FroggersAppCore.hpp`). Following Guitar, it is
  summed dry with a ring mod of the input against the enveloped VCO mix. The design gives the
  options for the levels.
- In **Pass**, both External Audio and External Audio EF (the 14th and 15th sources) are muted: they
  are marked not-connected through the same mechanism that marks them unrouted today (R3). The slate
  keeps fifteen sources in the same order, so patches and slot indices do not move.
- The Audio page's Ringmod 1–3 knobs (internal 20 Hz–5 kHz carrier, `app/dsp/Vco.hpp`) are
  either kept or given Pass-mode roles. This is open: design Q2.
- In **None** and **Mod**, the input never reaches the audio chain (R15; the invariant in design.md).
- Docs: README.md's paragraph, MANUAL.md's input sections, QUICK_DICT.md if a control is added.
  Each follows the config.yaml doc-task rules.

## Capabilities

### New Capabilities

- `froggers-external-pass-through`: the three-way external-input mode and the Pass signal path.

### Modified Capabilities

To be written once Q2–Q4 are ruled. Each needs its full requirement restated:

- `froggers-modulation-slate`: "External-audio sources stay present but inert when unavailable"
  derives connectedness only from the routed signal. Pass mode adds a second reason to be inert.
- `froggers-vst-host`: the IN: choice becomes three-way and is persisted in plugin state.
- `froggers-web-host`, `froggers-android-host`: the mode control and its microphone-feedback
  posture.

## Impact

- Step 0: `app/android/` (the JUCE project is replaced by a WebView shell), `.github/workflows/android-app.yml`,
  `app/browser/` packaging and new Playwright `_android` specs.
- Pass mode, app only: `app/FroggersAppCore.hpp`, `app/FroggersModulation.hpp`, `app/FroggersParameters.hpp`
  (only if Q2 relabels knobs), `app/vst/FroggersPluginProcessor.*` / `FroggersPluginEditor.*`, the
  browser/standalone input UI, and `app/FroggersAudioRoutingTests.cpp` /
  `FroggersModulationTests.cpp`.
- A new DSP piece for the oversampled build: an input upsampler (design D4).
- The firmware (`src/`) is frozen and untouched.
- External/Sheaf is read-only unless the mode control needs a framework hook (design Q4).

## Non-goals

Stereo pass-through. Latency compensation in DAWs beyond what the plugin already reports. Changing
the firmware. Removing a slate slot. Any change to None/Mod behaviour.
