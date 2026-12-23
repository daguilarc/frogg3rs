## ADDED Requirements

### Requirement: The saved output plays again after a reload
WHEN the browser build starts with a saved output and the browser lists that output by name, THE app SHALL route sound to it without the player choosing it again. WHEN the browser lists named outputs and the saved one is not among them, THE status SHALL name the missing output. THE app SHALL NOT request the microphone on the player's behalf, whatever input is saved.

#### Scenario: The saved output is routed
- **WHEN** a configuration naming "USB Out" is loaded and a device list holding "USB Out" is submitted
- **THEN** the next pending request is that output, exactly once
- **AND** a saved input that is also listed raises no request
- Check: `External/Sheaf/projects/synth/tests/browser_audio_device_tests.cpp`, `TestSavedOutputIsRequestedWhenItsDeviceIsListed`.

#### Scenario: The player's own choice comes first
- **WHEN** the player picks an input in the same moment the saved output is first listed
- **THEN** the first pending request is the player's input and the second is the saved output
- Check: `External/Sheaf/projects/synth/tests/browser_audio_device_tests.cpp`, `TestSavedOutputWaitsBehindThePlayersRequest`.

#### Scenario: The page acts on it without a click on the selector
- **WHEN** the page submits a device list and the runtime reports a pending output
- **THEN** the audio context is asked to use that device
- Check: `External/Sheaf/projects/synth/browser/tests/activation-lease.spec.ts`, `routes a saved output once its device is listed`.

#### Scenario: A missing output is named
- **WHEN** a configuration naming "USB Out" is loaded and the submitted list holds only "Speakers"
- **THEN** the status names "USB Out" as not found
- **AND** when the submitted outputs have no names, the status claims nothing is missing
- Check: `External/Sheaf/projects/synth/tests/browser_audio_device_tests.cpp`, `TestMissingSavedOutputIsNamed`.

### Requirement: The Audio I/O status names the choice in effect
On every host with an Audio I/O page, THE status SHALL be built in one place from the same facts, SHALL name the device the player chose, and SHALL say "No Input" when no input is chosen.

#### Scenario: Both apps say the same thing
- **WHEN** the player picks an input named "USB Mic" that supplies the one channel asked for
- **THEN** the desktop and the browser both show "Input requested 1 / active 1 - Audio In: USB Mic"
- **AND** after choosing No Input both show "Audio In: No Input" after the counts, except that the browser shows its microphone state while it has one
- Check: `External/Sheaf/projects/synth/tests/runtime_main_component_tests.cpp`, `TestAudioStatusSentenceNamesTheChoice`.

#### Scenario: An output that is not in use is not named as the choice
- **WHEN** the browser refuses the output the player picked
- **THEN** the status names System Default
- **AND** when a picked output is unplugged, the status names it only as not found
- Check: `External/Sheaf/projects/synth/tests/browser_audio_device_tests.cpp`, `TestStatusStopsNamingAnOutputThatIsNotInUse`.
