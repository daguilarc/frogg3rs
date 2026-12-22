# froggers-loop-page Specification

## Purpose
TBD - created by archiving change loop-page. Update Purpose after archive.
## Requirements
### Requirement: A LooP button opens a page of four loops
The transport row SHALL show a LooP button beside Record, or beside Freeze where Record is absent, with the two o's replaced by the typed character ∞. It SHALL select the LooP page through the same selection authority as the page buttons, and pressed again while the LooP page shows, SHALL return to the page shown before it (R41). In the MIDI Fighter Twister preset, pushing Crunchy's encoder while Shift is held SHALL press the LooP button, and pushing it with Shift released SHALL do what it did before (R46). The page arrows SHALL NOT visit it. The page SHALL hold four columns, one per loop, with Loop, Speed, Crispy and Pull from top to bottom, all in Crunchy's yellow. The Loop knobs SHALL read LOOP 1 to LOOP 4. Each knob below SHALL read its row name followed by its loop number with no space, from SPEED1, CRISPY1 and PULL1 to SPEED4, CRISPY4 and PULL4.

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

### Requirement: Loops run whichever page is shown
Loops SHALL keep playing, recording and pulling the tempo whichever page is shown. Leaving the LooP page SHALL change nothing about them; only the transport does, as "Loops obey the transport" says.

#### Scenario: Leaving the page changes nothing
- **WHEN** one loop is playing and another is recording, and another page is selected
- **THEN** the loop keeps playing and the take keeps recording
- Check: `leaving_the_page_changes_nothing`

### Requirement: Pressing a Loop knob records
Pressing a Loop knob SHALL start a take when its loop is empty, close the take when recording, and on a recorded loop silence it and start a new take that replaces it. It SHALL NOT open modulation, from the screen or any controller. A take SHALL close on the nearest whole beat, at least one, and SHALL close by itself at 15 seconds at the latest, on the most whole beats that fit. A take SHALL hold the instrument's output without any loop, or with "+" chosen, the instrument and the other loops as they are heard; never its own loop (R39). Starting a take with the transport stopped and Freeze off SHALL be refused with the notice Record shows. During Freeze a take SHALL start and close as it does with the transport running, on the beats of the tempo in force (R47).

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

### Requirement: Turning a Loop knob sets the loop's volume
Turning a Loop knob SHALL set how loud its loop plays, from silent fully left to the level it was recorded at fully right, full by default, without clicks. Nothing SHALL raise a loop above that level. The loops and the instrument together SHALL never leave the app louder than that maximum. It SHALL take no modulation. It SHALL NOT alter the recorded audio, the beat count or the tempo. The knob's ring SHALL show the volume, and on screen the knob SHALL show the waveform, the grain playing and the moving playhead.

#### Scenario: Loops never exceed the instrument's maximum
- **WHEN** four loops recorded from the instrument at its loudest play at full volume over it
- **THEN** no output sample exceeds the largest the instrument can put out alone
- Check: `loops_never_exceed_the_instruments_maximum`

#### Scenario: Down is silent whatever Crispy does
- **WHEN** a Loop knob is fully left and its Crispy is at each of its steps
- **THEN** that loop adds nothing to the output
- Check: `down_is_silent_whatever_crispy_does`, `a_loop_knob_ignores_modulation_from_any_route`

### Requirement: Speed sets rate and direction
Speed SHALL play the loop at ×1 at centre and up to ×4 fully right. Turned left it SHALL slow the loop, stop it in a band around a quarter of the knob's travel, and then reverse it up to ×4 fully left, without a jump anywhere. Red bars on the on-screen knob SHALL mark the band's edges. On a controller that lights its knobs in colour, a Speed knob's light SHALL be red while that knob sits in the band and its page colour otherwise. A stopped loop SHALL be silent and SHALL NOT lead the tempo. Modulation SHALL NOT dwell in the band: with the knob outside it, the band SHALL count as one point for modulation. With the knob in the band, the loop SHALL stay stopped whatever modulation does. Playback above ×1 SHALL be filtered against aliasing. Speed, Crispy and Pull SHALL accept the same modulation sources and levels as any page parameter, evaluated at the modulation matrix's rate.

#### Scenario: Centre is the recording
- **WHEN** Speed is at centre, Crispy at zero and Pull at centre
- **THEN** away from the seam the loop plays the recorded samples unchanged
- Check: `a_closed_loop_plays_the_recording_on_the_beat`

#### Scenario: Modulation passes through the stop
- **WHEN** Speed sits outside the stop band and an oscillator sweeps it from forward to reverse
- **THEN** the playback rate passes through zero without holding there
- Check: `modulation_passes_through_the_stop`

#### Scenario: A hand-stopped loop ignores modulation
- **WHEN** Speed is turned into the stop band while an oscillator modulates it
- **THEN** the loop stays silent and stopped
- Check: `a_hand_stopped_loop_ignores_modulation`

#### Scenario: A controller shows a parked Speed knob in red
- **WHEN** a Speed knob on the LooP page is turned into the stop band, then out of it
- **THEN** that knob's colour sent to a colour controller such as the MIDI Fighter Twister is red while it is in the band and yellow again once it is out, and no other knob's colour changes
- Check: `a_speed_knob_in_the_stop_band_is_red_on_a_controller`, `twister_output_shows_a_parameters_controller_colour_and_the_screen_keeps_its_own`

#### Scenario: Parking a leader in the stop band
- **WHEN** a loop leading the tempo fully has its Speed turned into the stop band
- **THEN** the loop falls silent and the tempo returns to the BPM slider
- Check: `parking_a_leader_in_the_stop_band`, `a_leading_loop_sets_the_tempo_and_the_slider_shows_it`

### Requirement: Crispy granulates the loop
Above zero, a column's Crispy SHALL play its loop as grains and SHALL set three things. Grain length SHALL halve at each step, from half the loop to a 128th of it. Each grain's starting point SHALL be its own place in the loop, moved on a little each pass and scrambled by the instrument's scramble function, so that grains stay near their places at low settings and come from anywhere at full. Each grain's loudness SHALL be scrambled by the same function, varying more as Crispy rises, and SHALL NOT exceed the Loop knob's volume. Both SHALL be keyed by column. At zero the loop SHALL play whole at the knob's volume. Grains SHALL be crossfaded. It SHALL NOT affect another column, and no other Crispy nor Crunchy SHALL affect it.

#### Scenario: Grains keep time
- **WHEN** an 8-beat loop plays at Speed ×1 with Crispy at each step above zero
- **THEN** grains begin every 4, 2, 1, 1/2, 1/4, 1/8 and 1/16 of a beat
- Check: `grains_keep_time`

#### Scenario: Every place is a starting point once
- **WHEN** 256 consecutive grains play at any one step above zero, in any column
- **THEN** they start at 256 different points of the recording
- Check: `every_place_is_a_starting_point_once`

#### Scenario: Grains are never louder than the knob
- **WHEN** 256 consecutive grains play at full Crispy
- **THEN** their loudness runs from silent to the knob's volume and never above it
- Check: `grains_are_never_louder_than_the_knob`

#### Scenario: No dead travel
- **WHEN** Crispy moves from zero to its first step
- **THEN** the loop plays as two grains whose starting points change from pass to pass
- Check: `no_dead_travel`

### Requirement: Grains turn at the end of the recording
WHILE Crispy is above zero, a grain that reaches the end of the recording it is travelling towards SHALL slew through a stop to the opposite direction and finish that way. This SHALL apply equally to loops Speed plays forward, at the end, and in reverse, at the start. A grain SHALL turn at most once.

#### Scenario: Long grains turn often and short ones rarely
- **WHEN** 256 consecutive grains play at the first step above zero, then at the last
- **THEN** 127 of them turn at the first step and 1 at the last
- Check: `long_grains_turn_often_and_short_ones_rarely`

#### Scenario: A reversed loop is sent forward partway
- **WHEN** Speed is at ×1 reverse and a grain reaches the start of the recording
- **THEN** it slews towards forward without a jump in playback position at the turn, and a grain with more than an eighth of its length still to play when it turns finishes going forward (design.md: the slowdown takes a quarter of the grain, half of it before the stop, so one with exactly an eighth ends at the stop)
- Check: `a_reversed_loop_is_sent_forward_partway`

#### Scenario: Crispy off never turns
- **WHEN** Crispy is at zero
- **THEN** the loop only plays in Speed's direction
- Check: `crispy_off_never_turns`

### Requirement: Pull lets a loop follow or lead the tempo
At centre, Pull SHALL leave loop and tempo independent. Turned right it SHALL move the loop's playback rate towards the one that fits its beats to the tempo, with Speed still multiplying it. Turned left it SHALL move the tempo towards the one at which the loop, at its current Speed, lasts exactly its beats. Crispy SHALL NOT change the tempo. WHEN several loops lead, the tempo SHALL be `base + sum(w * (A - base)) / max(1, sum(w))`, where `base` is the BPM slider, `w` is each loop's lead from 0 to 1 and `A` the tempo it asks for. The tempo SHALL stay within 30 to 300 BPM. An empty loop SHALL neither lead nor follow. The BPM slider SHALL keep its own value, and its text SHALL also show the resulting tempo while a loop leads.

#### Scenario: One leader is followed exactly
- **WHEN** an 8-beat, 4-second loop leads fully and its Speed is raised to ×1.25
- **THEN** the tempo is 150 BPM
- Check: `one_leader_is_followed_exactly`

#### Scenario: Four leaders average
- **WHEN** four loops lead fully and ask for 120, 120, 120 and 240 BPM
- **THEN** the tempo is 150 BPM
- Check: `four_leaders_average`

#### Scenario: A follower keeps its beats
- **WHEN** one loop leads fully and another follows fully at Speed ×1
- **THEN** with Crispy at zero the follower completes each pass in exactly its own beat count
- Check: `a_follower_keeps_its_beats`

#### Scenario: A follower past ×4 plays at half time
- **WHEN** a loop recorded at 60 BPM follows fully at 300 BPM
- **THEN** its rate is halved until it is at most ×4, and each pass starts on the beat
- Check: `a_follower_past_x4_plays_at_half_time`

#### Scenario: Stop during a take keeps whole beats
- **WHEN** Stop is pressed during a take
- **THEN** the loop keeps the whole beats recorded, and a take shorter than one beat is discarded
- Check: `stop_during_a_take_keeps_whole_beats`, `a_take_shorter_than_a_beat_is_discarded`

#### Scenario: A sample rate change keeps the loops
- **WHEN** the audio device reopens at a different sample rate
- **THEN** every loop is kept and plays at its original pitch, and the correction counts towards the ×4 limit
- Check: `a_sample_rate_change_keeps_the_loops`

#### Scenario: An outside tempo wins
- **WHEN** the tempo comes from external MIDI clock or the DAW
- **THEN** leading has no effect and following works
- Check: `an_outside_tempo_wins`

### Requirement: Loops have a fixed CPU ceiling
No knob, modulation, Randomize press or loop length SHALL raise the work done per output sample past a fixed amount. Each loop SHALL read from at most two places at once, and a grain that falls due while both are in use SHALL wait. The playback rate SHALL be limited to ×4 in either direction. The audio thread SHALL NOT allocate, wait, or go over a whole loop in one block, including when a loop is recorded, closed, cleared or drawn. An empty loop SHALL add no audio work.

#### Scenario: The worst case fits
- **WHEN** four full loops play at ×4 with full Crispy, with Speed, Crispy and Pull modulated at audio rate over a Randomize All patch
- **THEN** the slowest block stays within the limit measured and written down before the loop code was built, on desktop and in the browser
- Check: none automated; measured by hand with `app/FroggersCpuBenchmark.cpp` (its loops scenario), results in design.md

#### Scenario: Modulated Crispy cannot pile up grains
- **WHEN** an audio-rate source modulates Crispy and Speed at full depth on a short loop
- **THEN** no loop ever reads from more than two places at once
- Check: `modulated_crispy_cannot_pile_up_grains`

#### Scenario: Clearing is immediate at any length
- **WHEN** a full 15-second loop is cleared, and one is started in its place
- **THEN** neither block takes longer than an ordinary one
- Check: `clearing_is_immediate_at_any_length`

### Requirement: The tempo can bend every sample
The envelope gate, the stepped random sources and the loops SHALL read one clock whose rate can change every sample. It SHALL never run backwards. While no loop has led since the transport started, its position SHALL be identical to the master clock's. MIDI clock the app sends SHALL follow a smoothed copy.

#### Scenario: LooP unused changes nothing
- **WHEN** a patch runs with every loop empty
- **THEN** the output is bit-identical to the same build without LooP's audio path
- Check: `every_loop_empty_adds_exactly_nothing`; the whole-build comparison is a byte comparison with `main` made by hand (design.md)

#### Scenario: Play starts on the master clock
- **WHEN** a loop has led the tempo, stops leading, and Stop then Play are pressed before the clock has settled
- **THEN** from Play the bent clock is the master clock exactly
- Check: `play_starts_the_bent_clock_on_the_master_clock`

#### Scenario: Fast modulation fires each beat once
- **WHEN** an audio-rate source modulates a leading loop's Pull at full depth
- **THEN** the clock position increases every sample and no quarter note fires twice or is skipped
- Check: `fast_modulation_fires_each_beat_once`

### Requirement: Loops obey the transport
Stop SHALL close any take, silence every loop within the bound Stop guarantees and hold the playheads; Play SHALL resume them. Freeze SHALL keep loops playing and SHALL let them record, and a take recording when Freeze is pressed SHALL keep recording (R47). Reset SHALL return LooP knobs to default without erasing audio. Loop audio SHALL NOT be saved in a patch.

#### Scenario: Stop then Play
- **WHEN** Stop is pressed with four loops playing, then Play
- **THEN** all output falls silent within the bound, then the loops resume where they stopped
- Check: `stop_then_play`

#### Scenario: Loops record during Freeze
- **WHEN** Freeze is on at 120 BPM, a Loop knob is pressed, and pressed again 2.1 seconds later
- **THEN** the take starts at the first press and the loop has 4 beats, 2.0 seconds long; after Stop, a press on an empty loop is refused with the notice Record shows
- Check: `a_loop_records_during_freeze_and_stop_still_refuses`

#### Scenario: Freeze during a take keeps recording
- **WHEN** a take has run 1.1 seconds at 120 BPM, Freeze is pressed, and the knob is pressed again 1.0 second later
- **THEN** the take was still recording through Freeze and the loop has 4 beats
- Check: `freeze_during_a_take_keeps_recording`, `freeze_during_a_take_keeps_recording_in_the_app`

### Requirement: A double press clears a loop
Two presses of a Loop knob within 0.3 seconds SHALL leave that loop empty, from any state, whether they come from a mouse, a finger or a controller (R40). The first press SHALL act at once, as a single press does. Clearing SHALL empty only its own loop.

#### Scenario: Clear is local
- **WHEN** loop 2 is double-pressed while four loops play
- **THEN** loop 2 is silent and empty and the other three continue unchanged
- Check: `clear_is_local`

#### Scenario: A single press still records at once
- **WHEN** an empty loop's knob is pressed once
- **THEN** the take starts at that press, not after the double-press window
- Check: `presses_further_apart_are_two_single_presses`, `a_loop_knob_press_records_and_a_speed_press_opens_modulation`, `a_late_press_after_a_refusal_or_a_clear_starts_a_take`

### Requirement: V and + choose what a take hears
On the LooP page the two buttons where the page arrows are on other pages SHALL read "V" and "+". V SHALL make takes hold the instrument alone; + SHALL make them hold the instrument and the other loops as heard. The page-previous and page-next actions of any controller SHALL press V and + on the LooP page, with no change to their mappings (R39). The choice SHALL apply to takes started after it.

#### Scenario: + resamples the other loops
- **WHEN** + is chosen, loop 1 plays, the instrument is silent and loop 2 records
- **THEN** loop 2 holds loop 1's sound
- Check: `plus_resamples_the_other_loops`

### Requirement: LooP parameters are host parameters in the plugin
The plugin SHALL expose Loop, Speed, Crispy and Pull for each loop as host parameters with stable ids, and SHALL keep the ids of every existing parameter. Its saved state SHALL include LooP's knobs.

#### Scenario: A session round-trips
- **WHEN** a host saves and restores a session with every LooP knob off its default and the default modulation present
- **THEN** every LooP knob and every other parameter reads back its saved value
- Check: `a_session_round_trips_every_loop_knob`

