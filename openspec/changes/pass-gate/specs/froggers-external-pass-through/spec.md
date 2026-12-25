## MODIFIED Requirements

### Requirement: Pass routes the input through the chain
In Pass, the input SHALL pass a DC blocker that leaves its level unchanged, SHALL be
raised to the engine rate by an interpolator sharing the output decimator's coefficients on the
oversampled build, and SHALL enter the chain where the VCO mix enters it, as 7/12 of the input dry plus
5/12 of the input times the enveloped VCO mix, then pass through Drive, Filter, Delay and Reverb. It SHALL do so
while a gate is open: the size of the input, smoothed at 5 Hz, opens it above 0.002 and closes it below 0.001, as in
Froggers Guitar. While the gate is closed the enveloped VCO mix SHALL enter the chain alone, as in None and Mod. The
change between the two SHALL fade over 5 ms. The gate SHALL NOT close while the feedback guard mutes the input. An input
sample that is not a finite number SHALL be read as silence. Input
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

### Requirement: The Drive and Filter pages do not turn the input up in Pass
In Pass, the level leaving the Filter page SHALL be held within 6 dB of the level entering the chain,
whatever the Drive and Filter knobs are set to, and SHALL never be raised (R22). Delay and Reverb tails
SHALL be unaffected. The limit SHALL be measured against the
input alone. When the gate closes it SHALL let go only as the VCOs sound, and while none sounds it SHALL stay.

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
