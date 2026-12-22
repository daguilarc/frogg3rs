# froggers-engine-rate Specification

## Purpose
TBD - created by archiving change loop-page. Update Purpose after archive.
## Requirements
### Requirement: The Audio I/O page sets the engine rate: the device's by default, or up to 48 kHz
The desktop app's and the browser's Audio I/O page SHALL show, beneath the device rows, a selector captioned "Engine rate" with two options in this order: "Match device", the default, which runs the engine at the device rate, and "Up to 48 kHz", which above 48 kHz runs the engine at the device rate divided by the smallest power of two that brings it to 48 kHz or below (R26, R27, R48, R49). The choice SHALL be saved with the audio device selection and restored at launch. A configuration with no saved choice SHALL load as "Match device". A change SHALL take effect without a relaunch or a page reload; a change that leaves the engine at the same rate, as every change does at 48 kHz or below, SHALL NOT re-prepare the engine, so the transport keeps running. Otherwise a change SHALL take effect by re-preparing the engine the way a device change does, so loops keep their pitch (R22), and the engine SHALL never be prepared inside the audio callback. The plugin SHALL have no such setting and SHALL always reduce (R28). A Sheaf app that does not set `RuntimeConfig::offerEngineRateReduction` SHALL show no such selector and run the engine at the device rate, as before.

#### Scenario: The selector and its default
- **WHEN** the Audio I/O page is built for an app that sets `offerEngineRateReduction`
- **THEN** it holds a selector with node id `runtime.audio.engine_rate`, caption "Engine rate", option ids `device` and `reduced` labelled "Match device" and "Up to 48 kHz" in that order, with `device` selected
- **AND** for an app that does not set it, the page holds no node with that id
- Check: `External/Sheaf/projects/synth/tests/runtime_main_component_tests.cpp`, `TestAudioPageOffersEngineRateOnlyWhenTheAppOffersIt`

#### Scenario: The choice is saved and an old configuration loads as the default
- **WHEN** an audio device state with "Up to 48 kHz" is written to runtime configuration JSON and read back
- **THEN** it reads back as "Up to 48 kHz", and a state that differs only in this choice compares unequal
- **AND** runtime configuration JSON with no engine-rate key reads as "Match device"
- Check: `External/Sheaf/projects/synth/tests/engine_tests.cpp`, `TestEngineRateChoiceRoundTripsAndDefaultsToTheDevice`

#### Scenario: Up to 48 kHz reduces the engine rate, and switching back matches the device again
- **WHEN** a host is prepared at 96 kHz with no saved choice, "Up to 48 kHz" is chosen, then "Match device"
- **THEN** the engine runs at 96 kHz, then 48 kHz, then 96 kHz, each change applied before the next audio block and never from inside it
- **AND** a loop recorded before the first change plays at the same pitch after each change
- Check: `External/Sheaf/projects/synth/tests/browser_runtime_contract_tests.cpp`, `TestBrowserEngineRateChoiceReprepares`; `app/FroggersLoopTests.cpp`, `an_engine_rate_change_keeps_the_loops`

#### Scenario: At 48 kHz or below the choice re-prepares nothing
- **WHEN** the choice is switched both ways at device rates of 44.1, 48, 96 and 192 kHz
- **THEN** a re-prepare is needed only at 96 and 192 kHz, and only when the choice actually changed
- **AND** a browser host prepared at 48 kHz with blocks running prepares once in all, however often the choice is switched, while recording each choice
- Check: `External/Sheaf/projects/synth/tests/engine_tests.cpp`, `TestEngineRateChoiceReprepareOnlyWhenTheRateChanges`; `External/Sheaf/projects/synth/tests/browser_runtime_contract_tests.cpp`, `TestBrowserEngineRateChoiceAt48kDoesNotReprepare`

#### Scenario: The browser page offers it and keeps it across a reload
- **WHEN** the browser's Audio I/O page is opened, "Up to 48 kHz" is chosen and the page is reloaded
- **THEN** the selector offers "Match device" and "Up to 48 kHz", starts at "Match device", and shows "Up to 48 kHz" after the reload
- Check: `app/browser/e2e/engine-rate-row.spec.mjs`, `the Audio I/O page offers the engine rate and keeps it`

#### Scenario: The desktop switch re-prepares the device
- **WHEN** the standalone opens a 96 kHz device with no saved choice, then "Up to 48 kHz" is chosen
- **THEN** the log line "Audio prepared: 96000 Hz, ... engine at 96000 Hz" appears, then "... engine at 48000 Hz" without a relaunch
- Check: operator step (no automated check opens a JUCE audio device)

#### Scenario: The plugin always reduces
- **WHEN** the plugin is prepared at 96 kHz, then at 192 kHz
- **THEN** its engine runs at 48 kHz both times, and the plugin has no engine-rate state to save or restore
- Check: `app/vst/FroggersVstHostTests.cpp`, `the_plugin_always_reduces_the_engine_rate`

