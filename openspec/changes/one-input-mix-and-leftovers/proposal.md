# One mono input mix on every host, and leftovers removed

Status: approved for implementation on 2026-12-22 (R2, R4).

## Why

The plugin mixes both sides of its input to mono. The desktop app and the browser asked for one channel and used the device's first, so an instrument on the second input of a stereo interface was silent there. The same answer is now given once, in the synth.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-22 | "ok sounds good. your report should take the form of openspec changes to fix what you find" |
| R2 | 2026-12-22 | "answers to your questions are yes. please continue. follow omni rule, use lean and fresh context subagents as needed" |
| R3 | 2026-12-22 | On the browser sending MIDI to the wrong row for up to half a second after a row is deleted: "oh i dont care about that, it's a bug that would come from a user doing something stupid" |
| R4 | 2026-12-22 | "i do want you to fix the three small ones" |
| R5 | 2026-12-22 | "Fix small things first", of three leftovers; the two here are the audio-device callback nothing calls and the plugin spec's "not yet delivered" notes on tests that exist |

The questions R2 answers yes to were: "Should they mix too?", of the desktop and the browser, and "Should they go?", of the Android branches in `FroggersMain.cpp`, `Runtime.hpp` and `Shell.hpp`. R4's three are the twice-written None/Mod/Pass list, the app id typed again in `FroggersMain.cpp`, and the comment in `FroggersTakeRecorder.hpp` that said quitting mid-take deletes the take.

## What Changes

- The app asks for two input channels and averages those that arrive. A one-channel microphone keeps its level and is not reported as falling short.
- The plugin hands over its input channels as they are; its own mixer is deleted.
- A browser that does not report a microphone's channel count is taken to supply one. A source node always says two, and averaging in a channel that is not there would halve the level.
- The native Android branches go. Android runs the browser build.
- The three small ones in R4.
- The engine's audio-device-changed callback, its shadow copy of the device state and the desktop handler behind it go. Nothing ever called it: only the host changes the device after launch.
- Fifteen checks in `froggers-vst-host` that said "not yet delivered" name the tests that were delivered.

## Limits

Only the device's first two inputs are used. An instrument on input 3 or later is not heard, as before.

## Impact

`app/FroggersAppCore.hpp`, `app/Froggers.hpp`, `app/FroggersMain.cpp`, `app/FroggersTakeRecorder.hpp`, the plugin processor, and in Sheaf `AppContext.hpp`, `BrowserAudioDevices.hpp`, `BrowserRuntime.hpp`, `Runtime.hpp`, `Shell.hpp` and `audio.ts`, with their tests; `MANUAL.md` and `openspec/story.md`.
