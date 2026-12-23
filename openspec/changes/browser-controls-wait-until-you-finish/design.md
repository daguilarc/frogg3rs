# Design

## The concept and its copies

One concept: when a control's edit is sent, and when the app's own value may replace what the control shows. It is implemented twice, in `PortableComponent` (`External/Sheaf/projects/synth/juce/PortableJuceBackend.hpp`, desktop and plugin) and in `BrowserUiBackend` (`External/Sheaf/projects/synth/browser/src/ui.ts`).

| Rule | Desktop and plugin | Browser | Class |
|---|---|---|---|
| Text is sent | Enter or leaving the field, once per edit | every keystroke | INCIDENTAL: the page has a `change` event that fires on finishing |
| App may move a slider | unless the mouse holds it | unless it has focus, which outlasts the drag | INCIDENTAL |
| App may change a selector | always | unless it has focus | INCIDENTAL, except while a choice is unanswered |
| App may change a text field | unless it has focus | unless it has focus | same |
| An action is answered | at once, same thread | later, by a promise | FORCED: requests queue behind the runtime |

The archived `frogg3rs-controllers-page-user-story` change records that the browser sends text on every keystroke and designs the Rename button around it. It does not rule that it should.

## Verdict: the two renderers stay separate, the rule becomes one

One renderer cannot serve both: one draws JUCE components in C++, the other page elements in TypeScript. So this change makes the browser follow the desktop's rule and pins each rule with a test on the browser side.

## D1. Text

Typing marks the field as a draft. The draft is sent once, on `change` or Enter; Enter also leaves the field, as on the desktop. Before any other control's action is sent, a waiting draft is sent first. That covers a tap that does not take focus from the field, as can happen on a phone: the patch name still arrives before Save.

Typing that is undone sends nothing. A frame that changes the page around a field leaves the field attached, so it keeps its focus and the edit goes on; a field whose own node is gone drops its draft.

The Rename button and the Save button are always enabled, so neither waits on the draft.

## D2. Sliders and selectors

The dispatcher returns the promise `main.ts` already has. A control counts its unanswered actions. The app's value is applied to a slider when it is neither held nor unanswered, and to a selector when nothing is unanswered. A finished text field waits for its answer too, so it does not flash its old text. A selector is written only when its value differs, so an open list is left alone.

An answer that fails also clears the count, so a control can never stay stuck.

## Existing tests this changes

`preserves focused combo boxes across stale frame refreshes` and `preserves focused edits while a stale frame is rendered` protect a fresh choice from a frame built before it. They use focus as the stand-in. They are rewritten to hold the answer back and assert the same protection, then to release it and assert that the control follows. The text half keeps its assertion unchanged.

`dispatches each generic text input event with one separator-appended value` pinned the behaviour this change reverses: it typed "abc" and expected three actions. It is replaced by the first text test, which keeps the separator check on the one action now sent.

Cases that call `fill` on a text field and expect an action at once need the field to be finished first. Task 1.2 lists them.

## Measured on a scratch copy

D1 and D2 were applied to a copy of `ui.ts` outside the repository and run in Chrome. After a drag and a new value of 90, thumb and number both read 90. The refused selector returned to System Default. Typing 74 sent nothing until Enter, then `74` once. Typing 80 and then using a selector sent `80` first. Safari and a real phone were not run; task 3.2 covers them.

## What must not change

- Dragging a knob or slider sends every step as it moves: the drag tests in `ui-backend.spec.ts`.
- The slider's number follows the drag between frames: the tempo readout test in `ui-backend.spec.ts`.
- A patch can be named, saved and loaded in the browser: `app/browser/e2e/controllers-persistence.spec.mjs`.
