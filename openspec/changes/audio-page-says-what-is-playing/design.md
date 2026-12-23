# Design

## The concept and its copies

Two concepts, each implemented in `Runtime` (desktop) and again in `BrowserRuntimeMainServices` with `BrowserAudioDevices.hpp` (browser):

1. Putting the saved audio devices back at launch.
2. The status sentence: `Input requested N / active M`, then what was chosen or what went wrong.

| Difference | Class | Evidence |
|---|---|---|
| The desktop opens the saved output at launch, the browser only shows it | INCIDENTAL | No ruling. The browser lists a device by name only where it already has permission for it |
| The desktop opens the saved input at launch, the browser waits for Retry Input | FORCED | `froggers-browser-package`: with the page opened and nothing done, "no permission request has been raised" |
| JavaScript routes the output, not C++ | FORCED | `setSinkId` belongs to the page |
| The desktop names the chosen device, the browser always says "Using System Default" | INCIDENTAL | Fixed text in `BrowserRuntimeMainServices::DispatchAudio`, from when the browser listed no devices |
| The counts and the joining dash are written twice, with the same result | INCIDENTAL | `Runtime::ComposeAudioStatus` and `ComposeBrowserAudioStatusLine` |
| The browser adds microphone states such as "microphone permission denied" | FORCED | Browser permission states |

What must be the same: the sentence, for the same facts.

## D1. One place for the sentence

`RuntimePages.hpp` gains, beside `BuildNegotiatedDeviceLine`:

- the whole line from requested count, active count and detail;
- the detail for a choice, from input or output and the device name: "Audio: USB Out", "Audio: System Default", "Audio In: USB Mic", "Audio In: No Input";
- the detail for a saved device that is missing: "audio device not found: X" and "audio input device not found: X", the desktop's words today.

The parameter is input or output. Deleted: `ComposeBrowserAudioStatusLine`, the body of `Runtime::ComposeAudioStatus`, the fixed "Using System Default", and the sentences written out in `Runtime`.

The browser's device line names the output in use instead of a fixed "System Default".

## D2. Putting the output back

When the submitted device list first holds the saved output, or holds it again after an absence, the services note that it needs routing. `ConsumePendingAudioRequest` returns the player's own request first; only when there is none does it return the saved output. So nothing the player asked for is overwritten. Picking any output clears the note.

`main.ts` asks for a pending request after each device list it submits, not only after an action. It does not wait for the result there: a device list is also submitted from inside the microphone permission step, and waiting would make that step wait for itself.

A refused route already returns the choice to System Default. That stays, and the status now says so.

## Limits

- Where the browser lists outputs without names, as before any permission, the saved output cannot be found. The page then shows System Default, which is what plays, and claims nothing is missing.
- Which browsers name outputs after a reload was not measured. Task 3.2 records it.

## Existing tests this changes

The expected text "Using System Default" in `browser_audio_device_tests.cpp` (two cases) and `audio-input.spec.ts` (three), and "Audio In: System Default" in `RuntimeShellSessionTests.cpp` (two). Each is corrected to name the choice that case makes; none is loosened.

## What must not change

- A page left alone asks for no permission: `listing does not start capture` in `app/browser/e2e/audio-devices.spec.mjs`.
- A failed input on the desktop leaves the output playing: the failed-input cases in `RuntimeShellSessionTests.cpp`.
- An app with no inputs shows no input counts: `TestBrowserServicesExposeNegotiatedDefaultAudio`.
- Routing never touches the audio thread.
