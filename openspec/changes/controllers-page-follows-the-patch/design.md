# Design

## The concept and its copies

One concept: telling the Controllers page that the live controller rows are not the ones it last read.

| Path | How it is told today |
|---|---|
| Desktop | `EngineMidiConnections` rebuilt hook, `Runtime::SetMidiProcessorsRebuiltHook`, `JuceRuntimeMainServices` constructor, `ControllersPageBinding::MarkInstrumentRebuilt` |
| Plugin | the same hook, `FroggersPluginProcessor::SetMidiProcessorsRebuiltHook`, `FroggersPluginServices` constructor, `MarkInstrumentRebuilt` |
| Browser | nothing. `BrowserRuntimeMainServices` never calls `MarkInstrumentRebuilt`. The page notices only a changed row count or port status |

What must be the same: after any change to the live rows, the next refresh of the page shows them, and an edit starts from them.

| Difference | Class | Evidence |
|---|---|---|
| The browser sends no notice | INCIDENTAL | Task S6 of the archived `frogg3rs-plugin-controllers-and-patches` change shares the binding across all three hosts and wires the notice for two. No ruling exempts the browser |
| The desktop holds the refresh while a control has focus | INCIDENTAL for row changes | The focus case in `controllers_page_ui_tests.cpp` pins the hold for a port status change only. The plugin and browser have no hold |
| The device list reaches the page by polling on JUCE hosts and by submission in the browser | FORCED | Web MIDI ports belong to JavaScript |

## D1. One construct: a revision the page compares

`Engine::EditInstrument` is the only route that changes the rows once the app runs. It counts each edit, and `Engine::InstrumentRevision()` reports the count, in the same way `RuntimeConfigSaveGeneration()` reports saves. `ControllersPageBinding::Refresh` compares it with the count it last saw. When they differ it re-reads the rows and refreshes the page without the focus hold.

There is no parameter, because nothing differs by host. A host can no longer forget the step, since it has no step.

Deleted: `MarkInstrumentRebuilt`; `SetMidiProcessorsRebuiltHook` and its stored function in `EngineMidiConnections`, `Runtime` and `FroggersPluginProcessor`; the calls that set and clear it in both services classes.

Kept: `Engine::SetMidiProcessorsRebuiltCallback`, which `EngineMidiConnections` needs to reopen ports.

Rejected: wiring the existing notice into the browser. It fixes the browser only, leaves the desktop's focus hold in place, and leaves the next host to remember it.

## Measured on scratch copies

D1 was applied to copies of the two headers outside the repository and run against the real `synth_browser::Runtime<FroggersApp>` with no host notice wired. In all four combinations of MIDI allowed or not and focus held or not, the page showed patch B after the load, and the edit changed B's row only. Unpatched, both browser cases failed, and so did a copy wired as the desktop is with focus held.

The tests live with the app, in `app/FroggersControllersPageTests.cpp`, because they load real patches into the real app through the browser runtime.

## Threads

The count is written and read on the message thread only, as `EditInstrument` and `Refresh` are. The audio thread neither reads it nor waits for it.

## What must not change

- A port going offline while a text field has focus does not rebuild the page: the focus case in `controllers_page_ui_tests.cpp`.
- An edit on the page is committed once and saved: `TestControllerLifecycleActionsUseTheNormalCommitAndSavePath`.
- A rename keeps the row and its sections open: `RenameOfExpandedRowKeepsSectionPresentationOpen` in `viewmodel_tests.cpp`.
- The browser's device discovery: `TestBrowserControllerDiscoveryCacheUsesSignalsAndSuccessfulCommits`.
