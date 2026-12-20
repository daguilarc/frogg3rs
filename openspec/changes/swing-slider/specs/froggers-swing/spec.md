## ADDED Requirements

### Requirement: Swing delays every second beat
Swing SHALL delay the second quarter note of each pair, counted from the transport's start, by 0% to 50% of a quarter note, for the envelope gate and the stepped random sources. It SHALL NOT change the length of a pair, the smooth random source, loop playback or outgoing MIDI clock. It SHALL work with the app's own tempo, external MIDI clock and the DAW's tempo. A change SHALL take effect at the start of the next pair.

#### Scenario: Hardest swing at 120 BPM
- **WHEN** the BPM is 120 and Swing is 50%
- **THEN** envelopes trigger at 0, 0.75, 1.0 and 1.75 seconds
- Check: `app/FroggersMarblesClockTests.cpp: swing_delays_the_second_of_every_two_quarter_notes` for the times; `app/FroggersAudioRoutingTests.cpp: swing_moves_every_second_note_at_the_output` for the notes heard

#### Scenario: Zero swing is today's sound
- **WHEN** Swing is 0%
- **THEN** the output is bit-identical to the same build without Swing
- Check: none in the gate compares two builds. On 2026-12-19 eight seconds rendered with fixed random seeds, every stepped source routed to pitch, were byte-identical before and after the change; `app/FroggersMarblesClockTests.cpp: swing_delays_the_second_of_every_two_quarter_notes` holds the clock position unchanged at 0%

#### Scenario: No beat is lost or doubled
- **WHEN** Swing is moved continuously across its range while the transport runs for 64 quarter notes
- **THEN** the envelopes trigger exactly 64 times
- Check: `app/FroggersMarblesClockTests.cpp: moving_swing_while_playing_loses_and_doubles_no_beat` on the position the envelopes read; proved for every position in `openspec/changes/swing-slider/SwingLaw.lean`

### Requirement: A Swing slider sits under the BPM slider
The surface SHALL show a Swing slider directly under the BPM slider, the same width, from 0% to 50% in steps of 1%, fully left at launch, with its number in the slider's readout and `SWING %` as its label, the way the BPM slider shows its own. It SHALL stay editable while the tempo is external. It SHALL be mappable to a controller. It SHALL NOT be stored in patches, randomized or changed by Reset. In the plugin it SHALL be a host parameter with a stable id.

#### Scenario: The readout follows Swing
- **WHEN** Swing is set to 33%
- **THEN** the slider reads 33 and its label reads `SWING %`
- Check: `app/FroggersSurfaceTests.cpp: swing_slider_starts_at_zero_and_moves_whatever_sets_the_tempo`

#### Scenario: External tempo leaves Swing editable
- **WHEN** the app follows an external MIDI clock
- **THEN** the BPM control is read-only and the Swing slider still moves
- Check: `app/FroggersSurfaceTests.cpp: swing_slider_starts_at_zero_and_moves_whatever_sets_the_tempo`, `bpm_slider_is_read_only_and_shows_recovered_tempo_while_externally_clocked`
