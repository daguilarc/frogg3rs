# LooP: a page of four loops that can lead or follow the tempo

Status: approved for implementation on 2026-12-19 (R16). Nothing is implemented.

## Why

Players can record the whole instrument to a file but cannot capture a phrase and play against it. Tempo is also the one control no modulation source can reach. LooP gives four loops of up to 15 seconds, cut into grains by the instrument's own Crispy function, and lets any of them pull the tempo.

## What changes

A **LooP** button (the two o's drawn as an infinity sign) sits beside Record and opens a special page. It is not one of the six pages and the page arrows do not visit it. Each column is one loop. All 16 knobs are yellow.

| Row | Knob | Press | Turn | Modulation |
|---|---|---|---|---|
| 1 | Loop | Record, close, then layer on/off | Volume; fully right is full, fully left is silent | none |
| 2 | Speed | Opens modulation | Centre ×1, right to ×4; left slows to a stop at a quarter of the travel, then reverses up to ×4 | same levels as other knobs |
| 3 | Crispy | Opens modulation | Granulates the loop: higher means shorter grains, with the place each starts and how loud it is scrambled more | same levels |
| 4 | Pull | Opens modulation | Centre free, right follows the BPM, left leads it | same levels |

- Each Loop knob shows its loop's waveform and playhead. Its ring, on screen and on a controller, shows the volume.
- Crunchy does not affect LooP. It is unchanged on the six pages.
- The envelopes, random sources and loops read a tempo that can change every sample. With no loop leading, it is identical to today's.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-19 | "a special page accessible by a button next to the record button that says "LooP" with the infinity symbol instead of the two os" |
| R2 | 2026-12-19 | "all the encoders are yellow like crunchy is now" |
| R3 | 2026-12-19 | "maybe 10 second loops max", then "let's make it a max of 15 secs on each instead of 10" |
| R4 | 2026-12-19 | "key point of all this is that each loop column would have a crispy knob!" |
| R5 | 2026-12-19 | "not sure we'd have room for a global crunchy here *for the looper* but of course for the other parameters we'd still have cruncny" |
| R6 | 2026-12-19 | "the top knob should record when pressed, instead of going down modulation levels then the knob itself can default to representing the full loop and can be turned to trim the size of the loop, and is itself not modulatable" (turning is replaced by R14; pressing and "not modulatable" stand) |
| R7 | 2026-12-19 | "the one below that can be playback speed which does take 3 levels of modulation, then... crispy" |
| R8 | 2026-12-19 | "the bottom row of knobs here could do something that affect the BPM clock" |
| R9 | 2026-12-19 | "by scrambling the top knob, it is effectively scrambling the grain size of the loop. but this should be specifically in a way the user can't do simply by turning the top knob, which is not just trimming the length of the loop but also scrambling its starting point" (trimming is gone with R14; the scrambled start stands) |
| R10 | 2026-12-19 | "could the trim cutoff have that effect as an overriding but slewed constraint?" (with no trim, the constraint is the end of the recording, per R15) |
| R11 | 2026-12-19 | "i like your modified count to five method actually, but let's have this slewed crispy grain thing also be a way to get reverse, which means that already-reversed loops could be reversed back part of the way through" (replaces an earlier lean towards a forward-only Speed) |
| R12 | 2026-12-19 | "yes" to renaming the bottom knob from Clock to Pull |
| R13 | 2026-12-19 | "no one has saved any patches yet" (so this change does no work to keep old patches loading) |
| R14 | 2026-12-19 | "i changed my mind on the top knob in loop, it should be a volume knob not a trim knob, which means that crispy has to do double duty in fuegoizing both start position and volume so it is effectively a granularizer" |
| R15 | 2026-12-19 | "Rewrite it", to: Crispy sets grain length, start and loudness; grains stay in time with the beat; Crispy only makes grains quieter than the knob; grains turn around at the end of the recording |
| R16 | 2026-12-19 | "i liked your defaults" (every row of the next table), and "give me a handof message for a new session to execute the looper plan" |
| R17 | 2026-12-19 | "why would randomize all skip loop?" (so it does not; see P6) |
| R18 | 2026-12-19 | "it is possible to randomize their volumes and modulation without a loop being recorded there, but it wont actually start playing anything until something is put in that loop bank" |
| R19 | 2026-12-19 | "yes, but loops can't get louder than the maximum volume of the main instrument" (to: should Randomize change the volume knobs too?); "a shared ceiling" for the instrument and all four loops together |
| R20 | 2026-12-19 | "make sure we are guarding against cpu blowups, you'll have to do research on looper VSTs to make sure you are using the tools of the trade" |

## Decided defaults

Proposed by Claude and accepted by Diego on 2026-12-19: "i liked your defaults" (R16).

| Id | Question | Answer |
|---|---|---|
| P1 | What does the bottom row do? | Pull, with the lead / free / follow law in `design.md`. |
| P2 | What happens when several loops lead? | The tempo is their weighted average, kept within 30 to 300 BPM. |
| P4 | How is a loop cleared? | A small Clear button per column in the band above the knobs, also Shift + press on the Loop knob. |
| P5 | Is LooP in the plugin? | Yes. Leading does nothing there while the DAW supplies the tempo. |
| P6 | What do the Randomize buttons do? | Randomize All moves volume, Speed, Crispy and Pull on all four loops, recorded or empty, and the first level of modulation on the three that take it, along with everything it already moves. Randomize Page moves the same four knobs on the LooP page. Neither touches a recording or starts one. (The accepted default left LooP out; R17 to R19 replace it.) |
| P7 | Does Crispy's grain size move the tempo of a leading loop? | No. Pull uses the whole loop's length, so Crispy can cut grains without jerking the BPM. |

## Impact

- **App:** parameter model, audio loop, clock reads, surface, controller catalog, plugin host parameters.
- **Sheaf:** Shift + press for clear needs a shifted job on a knob press, which carries none today. Sending the bent tempo out as MIDI clock needs a separate output tempo. The on-screen Clear button needs none of this.
- **Capacity:** `FroggersParameterModel::kMaxParameters` is 96 and 91 are used; LooP adds 16, so it must rise. The plugin builds its saved state in a fixed 256 KB, so the larger patch must be measured against it.
- **Memory:** 23 MB for four stereo 15-second loops at 48 kHz, and 40 MB with their half-rate and quarter-rate copies.
- **CPU:** the work per sample has a fixed ceiling that no setting can raise; see "Keeping CPU bounded" in `design.md`.

## Not included

- Saving loop audio in patches. Knob settings are saved; the audio is gone when the app closes.
- Changing a loop's beat count while it plays.
- The Daisy firmware under `src/`.
- Recording longer files, which is the separate change `record-to-disk`.
- Swing, which the separate change `swing-slider` has already built. The tempo is bent by loops first and swung after.
