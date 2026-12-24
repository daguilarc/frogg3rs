## MODIFIED Requirements

### Requirement: A LooP button opens a page of four loops
The transport row SHALL show a LooP button beside Record, or beside Freeze where Record is absent, with the two o's replaced by the typed character ∞. It SHALL select the LooP page through the same selection authority as the page buttons, and pressed again while the LooP page shows, SHALL return to the page shown before it (R41). In the MIDI Fighter Twister preset, pushing Crunchy's encoder while Shift is held SHALL press the LooP button, and pushing it with Shift released SHALL do what it did before (R46). While Random Hold is on the LooP button does what `froggers-random-hold` says instead. The page arrows SHALL NOT visit it. The page SHALL hold four columns, one per loop, with Loop, Speed, Crispy and Pull from top to bottom, all in Crunchy's yellow. The Loop knobs SHALL read LOOP 1 to LOOP 4. Each knob below SHALL read its row name followed by its loop number with no space, from SPEED1, CRISPY1 and PULL1 to SPEED4, CRISPY4 and PULL4.

#### Scenario: Opening and leaving
- **WHEN** the LooP button is pressed, then a page button
- **THEN** the LooP page shows with no page button highlighted, then that page shows
- Check: `opening_and_leaving_the_loop_page`

#### Scenario: The LooP button toggles
- **WHEN** the Audio page shows and the LooP button is pressed twice
- **THEN** the LooP page shows, then the Audio page again
- Check: `opening_and_leaving_the_loop_page`

#### Scenario: Shift and Crunchy's push on a Twister press LooP
- **WHEN** a Twister with the preset holds Shift and pushes Crunchy's encoder twice, then releases Shift and pushes it once more
- **THEN** the LooP page shows, then the page before it, and the last push does what Crunchy's push does without Shift, leaving the page alone
- Check: `twister_shift_and_crunchys_push_press_the_loop_button`, `an_encoder_push_sends_its_shifted_app_action_only_while_shift_is_held`, `an_encoder_push_may_carry_only_an_app_action_under_shift`

#### Scenario: A Twister row saved before R46 gains the push on Restore
- **WHEN** a Twister row was saved before Crunchy's push gained L∞P, and Restore is pressed on it
- **THEN** the row first shows it no longer matches its preset, then Crunchy's push carries L∞P under Shift
- Check: `twister_row_saved_before_the_shifted_push_gains_it_on_restore`

### Requirement: Pressing a Loop knob records
Pressing a Loop knob SHALL start a take when its loop is empty, close the take when recording, and on a recorded loop silence it and start a new take that replaces it. While Random Hold is on it SHALL do neither, and do what `froggers-random-hold` says. It SHALL NOT open modulation, from the screen or any controller. A take SHALL close on the nearest whole beat, at least one, and SHALL close by itself at 15 seconds at the latest, on the most whole beats that fit. A take SHALL hold the instrument's output without any loop, or with "+" chosen, the instrument and the other loops as they are heard; never its own loop (R39). Starting a take with the transport stopped and Freeze off SHALL be refused with the notice Record shows. During Freeze a take SHALL start and close as it does with the transport running, on the beats of the tempo in force (R47).

#### Scenario: A take counts the beats you hear
- **WHEN** the BPM slider reads 120, a loop leads the tempo to 150, and another take is closed after four beats at 150
- **THEN** the new loop has 4 beats
- Check: `a_take_counts_the_beats_of_the_bent_clock`

#### Scenario: A late press drops the tail
- **WHEN** the BPM is 120 and a take is closed after 2.1 seconds
- **THEN** the loop is 2.0 seconds long and 4 beats
- Check: `a_late_press_drops_the_tail`

#### Scenario: An early press waits for the beat
- **WHEN** the BPM is 120 and a take is closed after 1.9 seconds
- **THEN** recording continues to 2.0 seconds and the loop is 4 beats
- Check: `an_early_press_waits_for_the_beat`

#### Scenario: The limit closes on a beat
- **WHEN** the BPM is 30 and a take is never closed
- **THEN** it closes by itself with 7 beats, 14 seconds long
- Check: `the_limit_closes_on_a_beat`

#### Scenario: Loops do not record each other
- **WHEN** loop 1 is playing, the instrument is silent and loop 2 records
- **THEN** loop 2 is silent
- Check: `loops_do_not_record_each_other`

#### Scenario: Recording again replaces the loop
- **WHEN** a recorded loop's knob is pressed, then pressed again after 4 beats
- **THEN** the old loop is silent from the first press, and the loop then plays the new 4-beat take
- Check: `recording_again_replaces_the_loop`, `a_second_take_plays_none_of_the_first_at_any_speed`
