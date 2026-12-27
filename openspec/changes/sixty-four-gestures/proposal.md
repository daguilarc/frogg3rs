# Sixty-four gestures, and presets that play them

## Why

A player gets eight gestures, reached only by building rows by hand. The Launchpad presets leave the whole 8x8 grid dead, the Faderfox UC4 has no preset, and three controllers have to be set up one at a time.

## Rulings

| Id | Date | Diego's words, or the option chosen |
|---|---|---|
| R1 | 2026-12-22 | "Raise Frogg3rs from 8 gestures to 64 ... in the desktop app, plugin and browser. There are no saved existing patches, so we don't care about old patches having continuity here. that's not a thing that matters." |
| R2 | 2026-12-22 | Launchpad Mini: "a clear button on the main grid, when held, goes into "assign gesture" mode and whatever knobs and shit that is moved while the button is held becomes that written gesture. when released, the gesture is written. when pressed again, the gesture is repeated. in this preset, gestures are binary on/off ... just for this device. stop/solo/mute button, when held, toggles a "clear" mode which deletes the gesture of the next button that is pressed while this button is held. the arrow buttons at the end of each row toggle through the gestures of each row, which loops back from the end to the beginning in the sequence." |
| R3 | 2026-12-22 | UC4: "its shift button triggers gesture recording for the horizontal fader next to it. the green buttons below the vertical faders toggle gesture recording for each fader above them. the edit button ... when held, lets the user clear a gesture bank bu holding that button and then the other corresponding write button". Shift and Edit send no MIDI, so R5 replaces them |
| R4 | 2026-12-22 | "one big beautiful preset called The DiegoStack will stack all three ... into one preset with all three devices connected at the same time" |
| R5 | 2026-12-22 | UC4 stand-ins, chosen: "Encoder pushes 8 and 5". Push 8 records the horizontal fader, push 5 is held to clear |
| R6 | 2026-12-22 | 64 pads and 9 faders, chosen: "Share the bottom pads". The vertical faders share the bottom row column for column, the horizontal fader shares the last pad of the row above |
| R7 | 2026-12-22 | More than 16 gestures on one knob, chosen: "First 15, then +N" |
| R8 | 2026-12-22 | One neutral square colour, "Color::Grey is suggested"; the number is "the plain index from 0" |
| R9 | 2026-12-22 | "Don't commit or push without my yes" and "Install nothing without asking" |
| R10 | 2026-12-22 | "a standard fresh context omni audit of a plan or code is not shit from your own butt" |
| R11 | 2026-12-22 | On one press of Randomize while a gesture records capturing the whole result: "then yes, i agree", then "very helpful, as long as this is explained clearly in the comments then i approve" (said in a side chat and relayed by that session). Hold Gesture Select keeps its two-press rule, which was not discussed |
| R12 | 2026-12-23 | On a knob keeping modulation badges for depths only a gesture sets: "shouldnt they only show up WHEN THAT GESTURE IS INVOKED?" |
| R13 | 2026-12-23 | "two crispy knobs per press should be the geometric mean, not a hard limit i think, separately that should be the geometric mean for the loop page" |
| R14 | 2026-12-23 | "reset should stop loops if they're playing but not delete them", then, on how a stopped loop starts again, "the speed knob, why would this be different at all from before?" and "it also has to move the speed knob into the stop notch" |
| R15 | 2026-12-24 | "if i rolled the dice a level down, i should be resetting that at the level above it", then, naming the button, "i meant reset page": Reset Page in a modulation view also clears the level below. On rerolls from the page keeping second-level depths: "yes that makes sense" |
| R16 | 2026-12-24 | On the UC4 record buttons ignoring a hold ("i was holding them, that's right"): "i'd like for a hold to work on those encoders too". Refines R3 and R5: a tap still starts and stops; a press during which a knob is turned ends its recording when let go. The green buttons are the same job, so they do it too |
| R17 | 2026-12-26 | "oh ui'm dumb the horizontal slider on the faderfox was supposed to be for scene slider not another gesture, please change the preset to that (and on diegostack). then the only preset encoder push can be encoder 8 as random hold (toggle)". The horizontal fader blends scenes, encoder 8 switches Random Hold (random-hold R16) and no other push but 5 (R18) has a job. Replaces R3, R5, R6 and R16 where they concern the horizontal fader and encoder push 8 |
| R18 | 2026-12-26 | "bring back encoder 5 for deleting gestures (hold not toggle, right?)". It deletes while held, as in R5 |

R1 rules out the original brief's first step, loading 8-gesture patches with their gestures, and its fixture.

## What Changes

- 64 gestures.
- A knob's modulation badges show the modulation at work now: a gesture's while it is up, not while it is off.
- Randomize All moves about two of the six pages' Crispy and, drawn separately, about two of the four loops', with no fixed limit.
- Reset stops recorded loops by moving their Speed into the stop band, and keeps the recordings.
- A patch stores a gesture on a knob only when the knob has something in it. Loading a patch clears every gesture it does not contain.
- The plugin's starting state grows its buffer until the patch fits, instead of silently leaving the host with none.
- Knob squares are one colour, numbered from 0. A knob in more than 16 gestures shows 15 and a count.
- Four new button jobs, offered on every controller: Gesture Pad, Record Gesture, Hold Gesture Clear, Step Gesture Row.
- The Launchpad Mini MK3 preset plays gestures on its grid. A Faderfox UC4 preset. The DiegoStack.
- The CPU benchmark runs again. It passed one input channel to an app that asks for two, and aborted.

## Limits

- The Launchpad Mini's right column was Page 1 to 6. The arrows need it, so that preset no longer selects pages. Its top row is unchanged. Launchpad X and Pro MK3 are unchanged.
- The Mini's bottom right button is both that row's arrow and Stop/Solo/Mute. It clears, so the bottom row has no arrow.
- The new button jobs act on knobs. Moving the scene blend, tempo or swing while a pad is held does not become part of the gesture.
- Randomize All's new held steps for the stepped random sources are not knobs, so they are not recorded and stay.
- How far each gesture is pushed, including which pads are on, is not in the patch, as before.
- An 8-gesture patch opens with its sound and without its gestures (R1).
- No UC4 was connected when the preset was made. Its addresses come from the manual's factory table. On 2026-12-24 it worked on one, once setup 01 was reset to factory settings.
- On-screen gesture controls stay out of scope.

## Impact

Sheaf: `ParameterModulation`, `MidiController`, `MidiConfigViewModel`, `MidiConfigBlocks`, `ControllerWizard`, `MidiAppCatalog.hpp`, `ControllersPageUI.hpp`, `EncoderDraw.hpp`. App: `FroggersParameters.hpp`, `FroggersMidiCatalog.hpp`, `FroggersCpuBenchmark.cpp`, the plugin processor. Their tests, `MANUAL.md`, `README.md`, `openspec/story.md`.
