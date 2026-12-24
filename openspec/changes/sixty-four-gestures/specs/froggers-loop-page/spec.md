## MODIFIED Requirements

### Requirement: Loops obey the transport
Stop SHALL close any take, silence every loop within the bound Stop guarantees and hold the playheads; Play SHALL resume them. Freeze SHALL keep loops playing and SHALL let them record, and a take recording when Freeze is pressed SHALL keep recording (R47). Reset All outside a modulation view, and Reset Page on the LooP page, SHALL return the LooP knobs to default without erasing audio, except that the Speed of each loop holding a recording, or a take whose end is already chosen, SHALL go into its stop band, so that the loop stops and turning Speed out of the band starts it again. A take still open SHALL be left recording. A gesture SHALL move every LooP knob, the Loop knob and its volume included, and a Speed that a gesture takes into or out of the stop band SHALL stop or start the loop as a turn by hand does. Loop audio SHALL NOT be saved in a patch.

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

#### Scenario: Reset stops the loops and keeps them
- **WHEN** a recorded loop is playing beside an empty one, and Reset Page on the LooP page or Reset All is pressed
- **THEN** the recorded loop stops with its Speed in the stop band in both scenes and its recording kept, the empty loop's Speed is at centre, and turning the first loop's Speed back to centre plays it again
- Check: `app/FroggersSurfaceTests.cpp`, `reset_stops_recorded_loops_and_keeps_them`

#### Scenario: A gesture moves the Loop and Speed knobs
- **WHEN** a gesture holding a Loop knob at a quarter and a Speed knob in the stop band is turned fully on, then off
- **THEN** the loop's volume is a quarter and its Speed is in the band while the gesture is on, and both are back at their own settings when it is off
- Check: `app/FroggersSurfaceTests.cpp`, `a_gesture_moves_loop_volume_and_parks_speed`
