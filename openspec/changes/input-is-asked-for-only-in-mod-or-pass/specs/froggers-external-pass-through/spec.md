## MODIFIED Requirements

### Requirement: Three-way external-input mode
The app SHALL offer three external-input modes: **None**, **Mod** (the input feeds only the External
Audio and External Audio EF modulation sources) and **Pass** (the input also enters the audio chain).
The mode SHALL be host input state, not a patch parameter, so loading a patch SHALL NOT change it.
Pass SHALL take effect only while the host's routed-input signal reports an operator-selected input.
The plugin SHALL show it as IN:, cycling None, Mod, Pass, starting at None and saved with the
instance; state saved before the mode existed SHALL restore any input selection as Mod, never Pass.
The standalone, browser and phone apps SHALL show it on the Audio I/O page as "Use input as",
starting at None each launch (not saved between launches).

On those three, an input device SHALL be asked for and open only while the mode is Mod or Pass. In None the Audio I/O page
SHALL offer no input device and SHALL make no claim about input. Choosing Mod or Pass SHALL offer the devices beneath
"Use input as" and SHALL open the device chosen last, if there is one. Choosing None SHALL close the device and keep the
choice.

#### Scenario: Old plugin state restores as Mod
- **WHEN** plugin state saved before the mode existed, with any non-zero input selection, is restored
- **THEN** the mode is Mod
- Check: `app/vst/FroggersVstHostTests.cpp`, `state_information_round_trips_pass_and_restores_a_legacy_selection_as_mod`.

#### Scenario: IN: cycles through the three modes
- **WHEN** the plugin's IN: is tapped three times from None with an input bus enabled
- **THEN** it shows Mod, then Pass, then None
- Check: `app/vst/FroggersVstHostTests.cpp`, `input_bus_stereo_mod_reads_the_mono_downmix_and_the_cycle_returns_to_none`.

#### Scenario: The Audio I/O page selects the mode
- **WHEN** "Use input as" is set to Pass on the Audio I/O page with an input routed
- **THEN** the engine is in Pass
- Check: `app/FroggersHeadlessTests.cpp`, `audio_page_input_mode_row_selects_the_engine_mode`; `app/browser/e2e/input-mode-row.spec.mjs`, `the Audio I/O page offers None, Mod and Pass for the input`.

#### Scenario: Launching with a saved input asks for nothing
- **WHEN** the app launches with a saved input device that is connected
- **THEN** no input device is opened or asked for, "Use input as" reads None and the page offers no input device
- Check: `External/Sheaf/projects/synth/juce/RuntimeShellSessionTests.cpp`, `CheckInputOpensOnlyWhileWanted`; `External/Sheaf/projects/synth/tests/browser_audio_device_tests.cpp`, `TestInputIsAskedForOnlyWhileWanted`; `app/FroggersHeadlessTests.cpp`, `use_input_as_decides_whether_input_is_wanted`.

#### Scenario: Mod or Pass opens the saved input and None closes it
- **WHEN** Mod or Pass is chosen, and then None
- **THEN** the saved device is opened, and then closed, and it is still the chosen device
- Check: `External/Sheaf/projects/synth/juce/RuntimeShellSessionTests.cpp`, `CheckInputOpensOnlyWhileWanted`; `External/Sheaf/projects/synth/tests/browser_audio_device_tests.cpp`, `TestInputIsAskedForOnlyWhileWanted`.

#### Scenario: The device comes after the mode
- **WHEN** the Audio I/O page is read in Mod or Pass
- **THEN** the Input device row is beneath "Use input as"
- Check: `External/Sheaf/projects/synth/tests/portable_ui_tests.cpp`, `TestAudioInputRowsFollowTheAppSection`; `app/browser/e2e/input-mode-row.spec.mjs`, `the input device appears beneath the mode, and only in Mod or Pass`.
