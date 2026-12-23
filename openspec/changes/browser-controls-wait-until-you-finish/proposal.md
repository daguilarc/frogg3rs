# Browser controls act when you finish, and then follow the app

Status: approved for implementation on 2026-12-22 (R2).

## Why

The browser and the desktop draw the same controls from the same tree, but disagree about when an edit counts and when the app may update a control.

- **Half-typed numbers go live.** Type 74 into a CC field in the browser and it commits 7, then 74. If 74 is refused, 7 stays, saved. The desktop commits once, on Enter or on leaving the field. Of 54 edits tried across the shipped presets (every CC and note field, typing 74, 100 and 127), 24 committed a half-typed number and 17 ended in a different mapping than the desktop's. REPRODUCED.
- **A slider stops following.** Drag BPM in the browser and let go. If the tempo then changes from anywhere else, the number moves and the thumb does not, until you click elsewhere. The desktop's thumb follows as soon as you let go. REPRODUCED in the browser, READ ONLY on the desktop.
- **A selector keeps a choice the app took back.** Pick an output the browser then refuses: the app returns to System Default and the selector goes on showing the refused device. REPRODUCED.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-22 | "ok sounds good. your report should take the form of openspec changes to fix what you find" |
| R2 | 2026-12-22 | "answers to your questions are yes. please continue. follow omni rule, use lean and fresh context subagents as needed" |

R1 asks for this document. R2, given on the report that listed this change and its task order, says to continue; it is read as approving the code. The ratified story already decides the first point: step CTL-12 in `openspec/story.md` says a value that draws a warning "is not saved until fixed".

## What Changes

- A text field in the browser takes effect when you press Enter, leave the field, or use another control.
- A slider ignores the app only while you hold it, and a selector only until the app has answered your choice.

## Impact

`External/Sheaf/projects/synth/browser/src/ui.ts`, `External/Sheaf/projects/synth/browser/src/main.ts` and `External/Sheaf/projects/synth/browser/tests/ui-backend.spec.ts`. The desktop, the plugin and the C++ side do not change.
