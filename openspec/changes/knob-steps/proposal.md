# Clicks from moving knobs

## Why

In the browser, random patches crackle. Modulation and Fuego move the knobs once per sample, and the browser hands those moves to the sound unsmoothed.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-27 | Asked "Want me to build all three, so you can listen before anything is pushed?", the three being: smooth every knob in the browser at the hardware's speed (0.16 ms), after Fuego; rework Drive XOR and Reverb Grit so silence stays silent and crossing zero doesn't jump; make Reverb Tilt affect only the reverb tail. Answer: "all three yes,, send to the next session "froggers handoff message" for execution" |
| R2 | 2026-12-27 | On Tilt: "it mostly sounds like shit based on this analysis?", "oh it sounds like tilt may just need to be redesigned to be less shitty then?" |
| R3 | 2026-12-27 | On XOR: "why would drive xor cause this, how could it be redesigned not to" |
| R4 | 2026-12-27 | Asked whether to build in the order of `tasks.md`, with the Comb delay glide replacing the XOR and Grit redesign, having been told that the glide and Tilt also change the desktop app and the plugin: "Build with the glide. Smoothing, Comb delay glide and tail-only Tilt; XOR and Grit stay as they are" |
| R5 | 2026-12-27 | After listening to the local browser build: "yep much better, commit and push to main please, rebuild all" |

R1 also sets that Diego listens before anything is pushed. R5 records that they did, and approves the commit and push.

R1's XOR part and R3 rest on a measurement that was labelled wrong (design.md, D2). What was called "XOR at 0" was the Filter page's Comb delay at 0. R4 puts a fix for Comb delay in its place.

## What Changes

- In the browser, every page knob is smoothed at the hardware's speed, after Fuego.
- Comb delay glides to a new time over about 20 ms, on every build.
- Reverb Tilt colours the reverb tail and leaves the dry sound alone, on every build.
- Drive XOR and Reverb Grit stay as they are.

## Limits

- Smoothing at 0.16 ms weakens modulation faster than about 1 kHz in the browser.
- A modulated Comb delay bends pitch where it used to jump, and modulation faster than about 8 Hz moves it less.
- Tilt and Comb delay are shared, so the desktop app and the plugin change too.
