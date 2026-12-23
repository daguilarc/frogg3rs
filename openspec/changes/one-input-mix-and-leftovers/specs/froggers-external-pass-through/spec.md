## ADDED Requirements

### Requirement: The input is one mono mix on every host
On every host, the external input SHALL be the average of the channels the chosen device or bus supplies, up to its first two. A device that supplies one channel SHALL be heard at its own level and SHALL NOT be reported as falling short.

#### Scenario: Either input of an interface is heard
- **WHEN** a signal arrives on the second of two channels alone
- **THEN** it is heard at half its level, as the plugin hears it
- **AND** the same signal on both channels is heard at its own level
- Check: `External/Sheaf/projects/synth/tests/audio_input_tests.cpp`, `TestMonoSampleMixesEveryActiveChannel`; `app/FroggersHeadlessTests.cpp`, `froggers_config_requests_two_input_channels_and_mixes_them`; `app/vst/FroggersVstHostTests.cpp`, `input_bus_stereo_mod_reads_the_mono_downmix_and_the_cycle_returns_to_none`.

#### Scenario: A one-channel microphone is complete
- **WHEN** a live microphone supplies one channel
- **THEN** its level is unchanged and the Audio I/O status reads "Input requested 1 / active 1" with no shortfall
- Check: `External/Sheaf/projects/synth/tests/audio_input_tests.cpp`, `TestMonoSampleMixesEveryActiveChannel`; `External/Sheaf/projects/synth/tests/browser_audio_device_tests.cpp`, `TestAMixingAppHasNoShortfallFromOneChannel`; `External/Sheaf/projects/synth/tests/runtime_main_component_tests.cpp`, `TestAudioStatusSentenceNamesTheChoice`.
