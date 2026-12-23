# The Audio I/O page says which device is in use

Status: approved for implementation on 2026-12-22 (R2).

## Why

- **The browser forgets the output but says it did not.** Pick an output, press Back, reload. The page shows that output selected, and nothing asks the browser to play through it, so the sound comes from the default device. Picking it again does nothing, because it is already selected. REPRODUCED in the runtime: the saved device is shown and no request is made. READ ONLY in the page: `setSinkId` is reached only from a request.
- **The browser's status names the wrong device.** After picking "USB Mic" with the microphone live, the status reads "Using System Default", and the line above it always says "System Default". REPRODUCED.
- **The desktop says the opposite of what it did.** Choosing No Input closes the input and the status reads "Audio In: System Default". READ ONLY; two existing tests expect that text.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-22 | "ok sounds good. your report should take the form of openspec changes to fix what you find" |
| R2 | 2026-12-22 | "answers to your questions are yes. please continue. follow omni rule, use lean and fresh context subagents as needed" |

R1 asks for this document. R2, given on the report that listed this change and its task order, says to continue; it is read as approving the code. The ratified story (`openspec/story.md`) already decides the behaviour for the desktop: the page shows the picked output "with its status" (IO-02), there is no "system provides" input choice (IO-03), a missing saved output is named (IO-08), and the audio devices come back "as last saved" (QR-05). WEB-07 asks for a check that a named browser output "is actually used".

## What Changes

- After a reload, the browser plays through the saved output as soon as the browser lists it by name.
- If named outputs are listed and the saved one is not among them, the status says so, as the desktop does.
- Both apps build their status sentence in one place. It names the device chosen, and says "No Input" when that is the choice.
- The browser still never reopens the microphone by itself.

## Impact

`External/Sheaf/projects/synth`: `include/synth/RuntimePages.hpp`, `include/synth/browser/BrowserAudioDevices.hpp`, `include/synth/browser/BrowserRuntimeMainServices.hpp`, `include/synth/browser/BrowserRuntime.hpp`, `runtime/Runtime.hpp`, `browser/src/main.ts` and their tests. The plugin has no Audio I/O page.
