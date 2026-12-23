# The Controllers page follows the patch that was just loaded

Status: approved for implementation on 2026-12-22 (R2).

## Why

A patch carries its controller rows. After a patch loads, the Controllers page can go on showing the rows it had before, and an edit there is saved from those old rows. One edit then replaces every row of the loaded patch with the previous patch's, and the next Save writes the wrong rows into the patch.

- **Browser, MIDI allowed.** Load patch A, open Controllers, load patch B, which has as many rows and whose ports are also connected. The page still shows A. Set MIDI out to "(none)": B's rows are gone and A's are live. REPRODUCED.
- **Browser, MIDI refused or not supported.** The page shows no rows at all after a load, though the patch has them. REPRODUCED.
- **Desktop, while any control in the window has keyboard focus.** Same loss as the first case. REPRODUCED in the real window (task 1.2).
- **Plugin.** Not affected: it is told of the change and has no focus hold. READ ONLY.

## Ruling

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-22 | "ok sounds good. your report should take the form of openspec changes to fix what you find" |
| R2 | 2026-12-22 | "answers to your questions are yes. please continue. follow omni rule, use lean and fresh context subagents as needed" |
| R3 | 2026-12-22 | "Fix small things first", of three leftovers; the one here is the "Deleted controller" message still showing after another patch is loaded |

R1 asks for this document. R2 answers "Shall I start on the Controllers page change, following the task order in its `tasks.md`?" and approves the code and the task order.

## What Changes

- The Controllers page notices for itself that the rows changed, on every host, before it is next drawn or edited.
- Keyboard focus no longer holds that back. It still holds back a refresh caused only by a port going online or offline, so typing is not disturbed.
- The separate notice each host had to pass to the page is removed.
- The message at the foot of the page starts afresh each time the page is opened.

## Impact

`External/Sheaf/projects/synth`: `include/synth/Engine.hpp`, `include/synth/ControllersPageBinding.hpp`, `runtime/EngineMidiConnections.hpp`, `runtime/Runtime.hpp`, `runtime/JuceRuntimeMainServices.hpp` and their tests. `app/vst`: `FroggersPluginProcessor.hpp`, `FroggersPluginProcessor.cpp`, `FroggersPluginServices.hpp`. No patch, configuration or browser interface format changes.
