# The gate in Pass

## Why

Froggers Guitar plays its plain VCOs when nothing comes into its input. Pass, which copies Guitar, goes silent instead.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-24 | On Pass's 7:5 dry to ring mix, the same as Guitar's: "oh sure whatever, i forgot that we did it this way. the gate is what is missing then" |
| R2 | 2026-12-24 | On the earlier design note that left the gate out: "it wasn't a ruling" |
| R3 | 2026-12-24 | After the plan (Guitar's gate levels, read before the feedback guard; a fade of a few milliseconds; the Drive and Filter limit off while the VCOs play alone (how it comes off is D3); the manual and spec corrected; tests), was put to him: "build it, follow omni rule, fresh context and lean as needed" |

R2 withdraws the paragraph of D2 in the app-external-pass-through design that says the app does not need the gate (`git show cdcbf8f3:openspec/changes/app-external-pass-through/design.md`).

## What Changes

- In Pass, while the input is quiet, the VCOs play through the chain as they do in None and Mod.
- An input too quiet to open the gate is not heard. This is what Guitar does.

## Limits

- Noise above the gate's level holds it open, as on Guitar.
- With a microphone that hears the speakers, the VCOs open the gate themselves and cut in and out. Measured with the output fed back to the input at gains from 0.03 to 1: 5 to 15 times a second. At 0.003 they do not. The feedback guard acts only on a howl.
