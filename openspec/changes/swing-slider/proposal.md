# A Swing slider under the BPM slider

Status: approved for implementation on 2026-12-19 (R5).

## Why

The instrument plays every beat exactly evenly. Swing makes every second beat late, which gives the long-short feel of a shuffle without changing the tempo.

## What changes

A **Swing** slider sits directly under the BPM slider, fully left by default. It goes from 0 to 50 and reads as one text, such as "33% SWING". BPM and Scene blend read the same way, "120 BPM" and "1.000 Scene blend":

| SWING % | Feel |
|---|---|
| 0 | Even. Identical to today. |
| 17 | Light |
| 33 | Triplet shuffle: long is twice as long as short |
| 50 | Hardest: long is three times as long as short |

The number is how late the second beat of each pair arrives, as a share of one beat.

**It swings quarter notes.** The envelopes trigger once per quarter note and nothing plays a note between them, so delaying the off-beat eighths would move no note.

- Envelopes and the five stepped random sources swing. The smooth random source, loop playback and outgoing MIDI clock do not.
- On the MIDI Fighter Twister, Shift + turn on the knob left of Crispy moves Swing, beside the existing Shift jobs for BPM and scene blend:

| Bottom row | Knob 13 | Knob 14 | Knob 15 | Knob 16 |
|---|---|---|---|---|
| With Shift held | none | **Swing** | BPM | Scene blend |

- Swing can be mapped to any other controller from the Controllers page.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-19 | "add a swing slider under the bpm slider. by default, it is all the way to the left, zero swing" |
| R2 | 2026-12-19 | "propose a scale from the minimum to the maximum that it will display analogous to bpm" |
| R3 | 2026-12-19 | "this would need a shift button preset added to the midi fighter twister preset, to the left of the bpm and scene slider shift presets" |
| R4 | 2026-12-19 | "swing always implies quarter notes, swung wuarter notes please" |
| R5 | 2026-12-19 | "yes" to building in the order of `tasks.md`, mockup first, and to these defaults: 0% to 50% in steps of 1%; like BPM, not stored in patches, randomized or changed by Reset; a host parameter in the plugin; working under an external clock and the DAW's tempo |
| R6 | 2026-12-19 | "use lean and subagents as needed" |
| R7 | 2026-12-19 | "swing works great. [...] swing is a success!" (after playing the desktop build with the final layout) |
| R8 | 2026-12-19 | "on phone view, sliders need to be closer together, less space between their labels and the sliders, less space between sliders and buttons above and below them" |
| R9 | 2026-12-19 | "there doesnt need to be any horizontal space between the label "scene blend" and the number showing the value of the slider, same for bpm and swing %" and "those two lines can be the same line" |

## Impact

- **App:** clock reads, left column layout, controller catalog, Twister preset, plugin host parameters.
- **Sheaf:** a shifted knob turn that drives an app action, and a slider readout that carries a name after its number.
- **Layout:** on a phone the sliders sit close together and the page gets about 90 px shorter. On a wide screen the left column gains a row. The scope gives up about a third of its height and the scene buttons' row loses its empty space; every other row stays the same.
- **Docs:** MANUAL.md, QUICK_DICT.md and both Twister diagrams.

## Order with LooP

This does not depend on `loop-page` and can ship first. Both change the requirement that says how random sources follow the clock, so whichever is archived second must carry the other's wording. On the LooP page the same knob is the second loop's Pull when Shift is not held.
