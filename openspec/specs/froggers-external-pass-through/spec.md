# froggers-external-pass-through Specification

## Purpose
TBD - created by archiving change app-external-pass-through. Update Purpose after archive.
## Requirements
### Requirement: Three-way external-input mode
The app SHALL offer three external-input modes: **None**, **Mod** (the input feeds only the External
Audio and External Audio EF modulation sources) and **Pass** (the input also enters the audio chain).
The mode SHALL be host input state, not a patch parameter, so loading a patch SHALL NOT change it.
Pass SHALL take effect only while the host's routed-input signal reports an operator-selected input.
The plugin SHALL show it as IN:, cycling None, Mod, Pass, starting at None and saved with the
instance; state saved before the mode existed SHALL restore any input selection as Mod, never Pass.
The standalone, browser and phone apps SHALL show it on the Audio I/O page as "Use input as",
starting at Mod each launch (R14; not saved between launches).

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

### Requirement: The input stays out of the chain in None and Mod
In None and Mod, the input SHALL NOT reach the audio chain. With no modulation routed from External
Audio or External Audio EF, the output SHALL be the same whatever the input carries (R15).

#### Scenario: A loud input changes nothing in None or Mod without external routes
- **WHEN** a patch with no routes from the external sources is rendered in None and in Mod, once with a full-scale input and once with silence
- **THEN** the two outputs are equal sample for sample
- Check: `app/FroggersAudioRoutingTests.cpp`, `input_never_reaches_output_in_none_or_mod_without_external_routes`.

### Requirement: Pass routes the input through the chain
In Pass, the input SHALL pass a DC blocker that leaves its level unchanged, SHALL be
raised to the engine rate by an interpolator sharing the output decimator's coefficients on the
oversampled build, and SHALL enter the chain where the VCO mix enters it, as 7/12 of the input dry plus
5/12 of the input times the enveloped VCO mix, then pass through Drive, Filter, Delay and Reverb. Input
SHALL be processed whether or not the transport runs, and stopping SHALL NOT clear delay and reverb
while Pass is active (R16).

#### Scenario: Input is heard through the chain with the transport stopped
- **WHEN** the mode is Pass, an input is routed and the transport is stopped
- **THEN** a full-scale input is heard and a silent one gives silence
- Check: `app/FroggersAudioRoutingTests.cpp`, `pass_puts_the_input_through_the_chain_with_the_transport_stopped`.

#### Scenario: The input is conditioned and raised to the engine rate cleanly
- **WHEN** the conditioner and interpolator process test tones
- **THEN** a constant offset decays away, and images of tones up to 20 kHz stay below -85 dB
- Check: `app/FroggersDspParityTests.cpp`, `pass_input_conditioner_keeps_the_input_level_and_blocks_dc` and `pass_input_interpolator_has_unity_gain_and_rejects_images`.

### Requirement: The Drive and Filter pages do not turn the input up in Pass
In Pass, the level leaving the Filter page SHALL be held within 6 dB of the level entering the chain,
whatever the Drive and Filter knobs are set to, and SHALL never be raised (R22). Delay and Reverb tails
SHALL be unaffected.

#### Scenario: Random Drive and Filter settings keep a quiet input quiet
- **WHEN** the mode is Pass and the Drive and Filter knobs are set at random
- **THEN** a hiss-level input and a strum-level input each come out within 12 dB of the level they went in at
- Check: `app/FroggersAudioRoutingTests.cpp`, `pass_drive_and_filter_pages_do_not_turn_the_input_up`.

### Requirement: The scope shows the input in Pass
While Pass is active, the VCO scope SHALL also draw the external input, as a white trace, whether or
not the transport runs; in None and Mod it SHALL NOT.

#### Scenario: The input trace appears only in Pass
- **WHEN** an input is routed and the mode goes from Mod to Pass and back, with the transport stopped
- **THEN** the scope draws the input in Pass and not in Mod
- Check: `app/FroggersVisualizerTests.cpp`, `scope_draws_the_external_input_in_pass_only`.

### Requirement: External modulation sources are muted in Pass
While the mode is Pass, External Audio and External Audio EF SHALL be marked not connected, exactly as
when no input is routed. The slate SHALL keep fifteen sources in the same order.

#### Scenario: Both external sources are inert in Pass
- **WHEN** the mode is Pass and an input is routed
- **THEN** External Audio and External Audio EF are not connected, and Randomize All never selects either
- Check: `app/FroggersHeadlessTests.cpp`, `external_input_mode_decides_connected_and_pass_while_routed`; `app/FroggersModulationTests.cpp`, `disconnected_external_audio_never_receives_randomized_depth`.

