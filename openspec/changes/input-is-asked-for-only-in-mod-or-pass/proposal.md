# The microphone is asked for only in Mod or Pass

Status: approved for implementation on 2026-12-22 (R1 to R3).

## Why

The desktop app asked for the saved microphone and opened it at every launch, before you had said what the input was for. macOS put up a prompt and the whole app waited on it with no window. Seen in the real app on 2026-12-22, in the build before today's changes and in the one after. In the browser and on the phone a microphone could be asked for and opened with "Use input as" never touched, because it started at Mod.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-22 | On the app opening the saved microphone as it starts: "that's fucking stupid for it to do at launch before setting audio input to pass" |
| R2 | 2026-12-22 | "i have been asking repeatedly for weeks to make it so that froggers only asks for mic access when the external audio input is set to receive something (pass or mod) so this shouldnt be unique for desktop" |
| R3 | 2026-12-22 | "well how could you pick a device without selecting an input mode first" |

These replace the part of R14 of `app-external-pass-through` that said "starting at Mod each launch".

## What Changes

- "Use input as" starts at None on the desktop, in the browser and on the phone, each launch.
- In None the Audio I/O page has no input rows and says nothing about input, nothing asks for the microphone, and none is open.
- Choosing Mod or Pass shows the Input device row beneath it and opens the device chosen last time, asking for access if the platform requires it. In a browser that has not been given access, choosing Mod or Pass is what asks.
- Going back to None closes the device and keeps the choice of device.

The app tells its host whether it wants input, and every host acts on that one answer. An app that never says so wants it, as before.

## Limits

The plugin has no microphone of its own and already starts at None. "Use input as" is still not saved between launches.

## Impact

`AppContext.hpp`, `RuntimePages.hpp`, `runtime/Runtime.hpp`, `runtime/JuceRuntimeMainServices.hpp`, `BrowserRuntime.hpp`, `BrowserRuntimeMainServices.hpp` and `browser/src/main.ts` in Sheaf, `app/FroggersAppCore.hpp` and `app/Froggers.hpp`, their tests, `MANUAL.md` and `openspec/story.md`.
