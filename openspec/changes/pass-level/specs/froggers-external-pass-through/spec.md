## MODIFIED Requirements

### Requirement: Pass routes the input through the chain
In Pass, the input SHALL pass a DC blocker that leaves its level unchanged, SHALL be
raised to the engine rate by an interpolator sharing the output decimator's coefficients on the
oversampled build, and SHALL enter the chain where the VCO mix enters it, as 7/12 of the input dry plus
5/12 of the input times the enveloped VCO mix, then pass through Drive, Filter, Delay and Reverb. It SHALL do so
while a gate is open: the size of the input, smoothed at 5 Hz, opens it above 0.002 and closes it below 0.001, as in
Froggers Guitar. While the gate is closed the enveloped VCO mix SHALL enter the chain alone, as in None and Mod. The
change between the two SHALL fade over 5 ms. The gate SHALL NOT close while the feedback guard mutes the input. An input
sample that is not a finite number SHALL be read as silence. After the DC blocker, the gate and the feedback guard, a
compressor SHALL raise an input whose peaks are under the VCO mix's own at that point, by no more than 12 dB, and SHALL
never lower it. It SHALL NOT raise a phone's own microphone; on a phone, an input SHALL count as its own unless its
listed name says it is USB, wired or Bluetooth. Input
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

#### Scenario: The VCOs play until the input does
- **WHEN** the mode is Pass, the transport runs, and the input is silent, then plays, then is silent again
- **THEN** the output equals Mod's sample for sample until it plays, the input takes the VCOs' place, and the VCOs come back
- Check: `app/FroggersAudioRoutingTests.cpp`, `pass_plays_the_vcos_until_an_input_opens_the_gate`.

#### Scenario: An offset or a broken sample
- **WHEN** the input carries a constant offset, or one sample that is not a number
- **THEN** the VCOs still sound while nothing plays, and an input played afterwards is heard
- Check: `app/FroggersAudioRoutingTests.cpp`, `pass_gate_survives_an_offset_and_a_broken_sample`.

#### Scenario: The gate's levels
- **WHEN** the input's size settles at 0.0019, 0.0021, 0.0011 and 0.0009 in turn, then loud, then muted by the guard
- **THEN** the gate is closed, open, open, closed, open and still open, and never moves faster than its fade
- Check: `app/FroggersDspParityTests.cpp`, `pass_input_gate_opens_and_closes_at_guitars_levels`.

#### Scenario: A note takes over from the VCOs
- **WHEN** the default patch plays in Pass with Delay and Reverb dry, and a note peaking at about 0.3 comes in
- **THEN** its first quarter second is within 4 dB of the VCOs before it
- Check: `app/FroggersAudioRoutingTests.cpp`, `pass_note_is_about_as_loud_as_the_vcos_it_replaces`.

#### Scenario: The boost's bounds
- **WHEN** inputs from very quiet to over full scale settle
- **THEN** the quiet ones are raised by 12 dB, none by more, and none is turned down
- Check: `app/FroggersDspParityTests.cpp`, `pass_boost_reaches_12_db_and_never_turns_the_input_down`.

#### Scenario: A phone's own microphone
- **WHEN** the page reports a phone and the input is listed as "Speakerphone", "iPhone Microphone", "Default" or not at all, and then as "USB audio"
- **THEN** the first are not raised and the last is
- Check: `app/FroggersHeadlessTests.cpp`, `only_a_phones_own_microphone_is_not_boosted`; `app/FroggersAudioRoutingTests.cpp`, `pass_does_not_boost_a_phones_own_microphone`.

### Requirement: The Drive and Filter pages do not turn the input up in Pass
In Pass, the level leaving the Filter page SHALL be held within 6 dB of the level entering the chain,
whatever the Drive and Filter knobs are set to, and SHALL never be raised (R22). Delay and Reverb tails
SHALL be unaffected. The limit SHALL be measured against the
input alone, after its boost, and SHALL hold a sudden peak as it comes. When the gate opens it SHALL NOT go on holding a note
down for the level the VCOs had. When the gate closes it SHALL let go only as the VCOs sound, and while none sounds it SHALL stay.

<!-- RESTATES-EXCEPT
a hiss-level input and a strum-level input each come out
  keeps: come out within 12 dB of the level they went in at
-->

#### Scenario: Random Drive and Filter settings keep a quiet input quiet
- **WHEN** the mode is Pass and the Drive and Filter knobs are set at random
- **THEN** an input just loud enough to open the gate and a strum-level input each come out within 12 dB of the level they went in at
- Check: `app/FroggersAudioRoutingTests.cpp`, `pass_drive_and_filter_pages_do_not_turn_the_input_up`.

#### Scenario: A hiss below the gate
- **WHEN** the mode is Pass, the transport is stopped and the input is a hiss below the gate's level
- **THEN** the output equals that of a silent input
- Check: `app/FroggersAudioRoutingTests.cpp`, `pass_drive_and_filter_pages_do_not_turn_the_input_up`.

#### Scenario: A note starts or ends on a driven patch
- **WHEN** the Drive and Filter knobs are set at random, and a note dies away with the transport stopped, or a soft one starts over sounding VCOs
- **THEN** neither comes out louder than the same note did with no gate
- Check: `app/FroggersAudioRoutingTests.cpp`, `pass_gate_lets_no_burst_out_when_a_note_starts_or_ends`.

#### Scenario: A note starts on a patch that holds it back
- **WHEN** the Drive and Filter knobs are set at random, and a note starts out of silence, or a soft one over the VCOs
- **THEN** the first never spikes past what the limit allows, and the second is within 6 dB of the same note out of silence
- Check: `app/FroggersAudioRoutingTests.cpp`, `pass_note_starts_without_a_spike_and_is_not_held_down_by_the_vcos`.

#### Scenario: The limit lets go
- **WHEN** the limit is turning a page down and its input rises
- **THEN** its gain comes back over tens of milliseconds, and falls at once on a new peak
- Check: `app/FroggersDspParityTests.cpp`, `pass_limit_falls_at_once_and_comes_back_smoothly`.
