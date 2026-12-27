# Random Hold

## Why

A player can reroll a page or the whole patch, but not one knob. Rerolling one knob with its modulation means opening its view, pressing Randomize there, and repeating a level down.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-24 | "next to the Randomize buttons (on the right side, group of 3 in a row on desktop, vertical/below on mobile), we need a new button called Random Hold. this button is a toggle switch. when pressed, its colors should invert like a button being held" |
| R2 | 2026-12-24 | "any encoder pressed WHILE IT IS HELD randomizes the value of the respective knob AND its modulation paths, all three levels deep" |
| R3 | 2026-12-24 | "the geometric mean of non-zero modulation depths should still hold, and the geometric mean of number of modulation levels with non-zero depths should be 2, meaning 1 or 3 levels are still likely but not as likely as 2" |
| R4 | 2026-12-24 | "loop volume knobs do not take modulation so they would only have their knob values randomized" |
| R5 | 2026-12-24 | "the result of this randomization can be recorded as a gesture, but not holding that button in and of itself" |
| R6 | 2026-12-24 | On the button for The DiegoStack: "it probably has to be faderfox and/or launchpad, but i'm open to ideas for the midi fighter twister if it's not full" |
| R7 | 2026-12-24 | "sheaf has the random hold state, i forgot to mention that. i'm just suggesting some refinements to it" |
| R8 | 2026-12-24 | "this will be merged with main once it is proven to work"; "you will rebase from main before merging" |
| R9 | 2026-12-24 | "not flipping through pages with the arrows, but touching a page's selection button should randomize it like a button!" |
| R10 | 2026-12-24 | "who cares if pressing many knobs is more than randomize all?" |
| R11 | 2026-12-24 | After the plan, with its task order, P1 to P6 and the replay fix, was put to him: "ok. build it and follow omni rule, use fresh context subagents and lean as needed, do hygiene before committing and pushing to main" |
| R12 | 2026-12-24 | On a knob's older recorded gesture still sounding, while its fader is up, over a new press: "if you turn the gesture fader down, all of its modulations go away, so whatever. that's not a bug" |
| R13 | 2026-12-24 | "why not just let the knobs turn when the button is on?"; when told a turn while pushing would move the new value slightly: "that's not even a real cost. yes, do it" |
| R14 | 2026-12-24 | On the UC4's encoder 7: "it shouldnt be a push and hold, it should work like shift+crispy" |
| R15 | 2026-12-25 | On a page button under Random Hold also redrawing the page's modulation (P7): "i like random hold plus page button being like randomize all but only for that page, it fills the one big hole in randomization we had" |
| R16 | 2026-12-26 | On the UC4 preset, moving it from encoder 7: "the only preset encoder push can be encoder 8 as random hold (toggle)". The whole ruling is R17 in `sixty-four-gestures/proposal.md` |

## Approved with the plan (R11)

| Id | Decision |
|---|---|
| P1 | Faderfox UC4: hold encoder 7 pushed. Replaced by R14. |
| P2 | Twister: Shift and a push of Crispy's knob switches Random Hold on or off. |
| P3 | Crunchy is rerolled when it is the knob pressed. The other Randomize buttons still never touch it. |
| P4 | In a modulation view, the last cell still goes back. |
| P5 | Knobs do not turn while Random Hold is on, as Sheaf already has it. Replaced by R13. |
| P6 | A page button pressed while it is on does what Randomize Page does on that page: knob values and Crispy, not Crunchy, and no modulation. The page on screen does not change. L∞P does the same for the LooP page. "No modulation" is replaced by P7. |

## Approved after it was built (R15)

| Id | Decision |
|---|---|
| P7 | A page button pressed while it is on also redraws that page's modulation as Randomize All does: a random share of the page's knobs get modulation, on the first level only, and the old modulation on the page is cleared. All page buttons do it, L∞P included, and Loop knobs take none (R4). Crunchy, the page shown and the ordinary Randomize Page button are unchanged. |

## What Changes

- A Random Hold button beside Randomize Page and Randomize All, on Sheaf's existing Hold Random state.
- A press on a knob while it is on rerolls that knob and its modulation.
- A press on a page's button while it is on randomizes that page's knobs and modulation. The arrows still change pages.
- Hold Random is offered as a job on the Controllers page, and the presets get P1 and P2.
