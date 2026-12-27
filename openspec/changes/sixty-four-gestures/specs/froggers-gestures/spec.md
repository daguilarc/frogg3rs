## ADDED Requirements

### Requirement: Sixty-four gestures
The app SHALL have 64 gestures, numbered 0 to 63, on the desktop, in the plugin and in the browser. Each SHALL be mappable and SHALL move the knobs in it.

#### Scenario: The last gesture works
- **WHEN** a knob is recorded into gesture 63 and the gesture's control is raised
- **THEN** the knob moves to the recorded setting
- Check: `app/FroggersMidiCatalogTests.cpp`, `gesture_63_records_and_plays`.

### Requirement: A patch keeps exactly the gestures it was saved with
A patch SHALL store a knob's gesture when the knob is in it in either scene, or when it holds a setting that a later turn could bring back. It SHALL store nothing for any other gesture. Loading a patch SHALL clear every gesture the patch does not contain. A build that predates this format SHALL open the patch with every knob and modulation depth and with no gestures.

#### Scenario: A patch round-trips
- **WHEN** knobs and modulation depths are in several gestures, in one scene or both, and the patch is saved and loaded into an instance with other gestures in use
- **THEN** every setting and membership is the saved one, and no other gesture remains
- Check: `app/FroggersMidiCatalogTests.cpp`, `a_patch_restores_its_gestures_and_clears_the_rest`.

#### Scenario: Unused gestures cost nothing
- **WHEN** a knob is in no gesture
- **THEN** its entry in the patch says nothing about gestures
- Check: `External/Sheaf/projects/synth/tests/parameter_modulation_tests.cpp`, `gestures_are_stored_only_when_they_hold_something`.

### Requirement: Knob squares show gesture numbers
A knob in a gesture SHALL show a square with that gesture's number, counted from 0, in one colour that is readable behind white text and differs from every modulator's. A knob in more than 16 gestures SHALL show the first 15 and one square with a plus sign and the number left out. Gesture squares SHALL NOT cover modulator squares.

#### Scenario: Gesture 63 reads 63
- **WHEN** a knob is in gesture 63
- **THEN** its square reads "63"
- Check: `External/Sheaf/projects/synth/tests/portable_ui_tests.cpp`, `TestGestureBadgesShowTheirOwnNumber`.

#### Scenario: A crowded knob
- **WHEN** a knob is in all 64 gestures and has a modulator
- **THEN** 16 gesture squares are drawn, the last reading "+49", and none overlaps the modulator's
- Check: `External/Sheaf/projects/synth/tests/portable_ui_tests.cpp`, `TestCrowdedGestureBadgesStayInTheirHalf`.

### Requirement: Randomize is recorded in one press
While a gesture records, one press of Randomize All or Randomize Page SHALL put every knob and modulation depth it changes into that gesture at the value it drew, and SHALL leave the settings of the patch, its modulation depths included, as they were. A further press in the same recording SHALL replace the modulation the last one drew, not add to it. A further Randomize All SHALL also take out of the gesture what an earlier press recorded at the levels below. Randomize All with nothing recording SHALL keep the depths the patch has set at those levels.

#### Scenario: A randomized patch as a gesture
- **WHEN** an empty pad is held, Randomize All is pressed once, and the pad is released
- **THEN** every knob and depth has its own setting again, and pressing the pad brings the randomized ones
- Check: `app/FroggersMidiCatalogTests.cpp`, `randomize_all_while_recording_is_captured_in_one_press`.

#### Scenario: Several rounds in one recording
- **WHEN** Randomize All is pressed several times while a gesture records, and again after the recording ends
- **THEN** the gesture holds the depths of its last round only, plus a neutral setting for each other depth that the patch or another gesture sets
- Check: `app/FroggersMidiCatalogTests.cpp`, `randomize_rounds_while_recording_do_not_pile_up`.

#### Scenario: Modulation drawn a level down is replaced too
- **WHEN** Randomize All is pressed in a knob's modulation view and then on the page, in one recording
- **THEN** the gesture holds nothing at the second level afterwards, and the same two presses with nothing recording leave the second level as the first press drew it
- Check: `app/FroggersMidiCatalogTests.cpp`, `randomize_all_replaces_what_the_recording_drew_a_level_down`.

### Requirement: Modulation badges show the modulation at work
A knob SHALL show a modulation badge for a source when, in either scene, the source's depth is away from neutral where the raised gestures take it, or that depth has modulation of its own at work. A depth set only by a gesture SHALL show its badge while that gesture records or is raised at all, and SHALL NOT while it is off. A depth of the patch's own that a gesture silences SHALL NOT show one while that gesture is fully on.

#### Scenario: A gesture's modulation comes and goes
- **WHEN** Randomize All is recorded into a gesture, and the gesture is off, then on
- **THEN** the badges are the patch's own depths while it is off, and the recorded ones, with the patch's own wherever the gesture leaves them alone, while it is on
- Check: `app/FroggersMidiCatalogTests.cpp`, `randomize_rounds_while_recording_do_not_pile_up`.
- Check: `External/Sheaf/projects/synth/tests/parameter_modulation_tests.cpp`, `a_gestures_depth_lights_its_modulator_badge_only_while_the_gesture_is_up`.

### Requirement: The Launchpad Mini MK3 plays gestures on its grid
The Launchpad Mini MK3 preset SHALL give its 64 pads gestures 0 to 63 from the top left. Holding an empty pad SHALL record: every knob moved while it is held, on a controller or on screen, joins the gesture at the setting it is moved to, and releasing the pad SHALL leave the gesture written and off. Pressing a written pad SHALL turn its gesture fully on, or off again. While Stop/Solo/Mute is held, pressing a pad SHALL delete its gesture. The arrow at the end of each of the first seven rows SHALL turn on the next written gesture in that row and turn off the others, returning to the first after the last. An empty pad SHALL be dark.

#### Scenario: Record, release, repeat
- **WHEN** an empty pad is held, a knob is turned, the pad is released, and the pad is pressed again
- **THEN** the knob returns to its own setting on release and goes to the recorded one on the press
- Check: `app/FroggersMidiCatalogTests.cpp`, `launchpad_pad_records_while_held_and_then_switches`.

#### Scenario: Clear
- **WHEN** Stop/Solo/Mute is held and a written pad is pressed
- **THEN** no knob or depth is in that gesture in either scene, and the pad records again when next held
- Check: `app/FroggersMidiCatalogTests.cpp`, `launchpad_stop_solo_mute_deletes_the_next_pad`.

#### Scenario: Stepping a row
- **WHEN** three pads in a row are written and the row's arrow is pressed four times
- **THEN** they come on one at a time in order, and the fourth press turns on the first
- Check: `app/FroggersMidiCatalogTests.cpp`, `launchpad_arrow_steps_its_row_and_wraps`.

### Requirement: The Faderfox UC4 preset records and plays eight gestures and blends scenes
The Faderfox UC4 preset SHALL use the unit's factory setup 01, group 1. Vertical faders 1 to 8 SHALL move gestures 56 to 63, and the horizontal fader SHALL set the scene blend. Each green button SHALL start and stop recording the gesture of the fader above it. A press that starts a recording and during which a knob is turned SHALL end that recording when it is let go; without a turn the recording SHALL go on until the next press. While encoder 5 is held pushed, pressing a green button SHALL delete its gesture. Encoder 8's push SHALL switch Random Hold, and no other encoder push SHALL have a job. While a gesture records, turning a knob SHALL change the gesture and not the knob's own setting, wherever the fader is; when recording stops, the fader's position SHALL apply again.

#### Scenario: Recording with the fader down
- **WHEN** a green button is pressed with its fader at the bottom, a knob is turned, the button is pressed again, and the fader is raised
- **THEN** the knob returns to its own setting when recording stops, and the fader takes it to the recorded one
- Check: `app/FroggersMidiCatalogTests.cpp`, `uc4_button_records_for_its_fader`.

#### Scenario: Recording by holding
- **WHEN** a green button is held, a knob is turned, and the button is let go
- **THEN** recording stops, the knob returns to its own setting, and the fader takes it to the recorded one
- Check: `app/FroggersMidiCatalogTests.cpp`, `uc4_button_held_while_a_knob_turns_stops_on_release`.

#### Scenario: A row saved before holding worked
- **WHEN** a saved row's record button has no release and is held while a knob is turned
- **THEN** recording goes on until the next press
- Check: `app/FroggersMidiCatalogTests.cpp`, `a_record_button_saved_without_a_release_still_taps`.

#### Scenario: The horizontal fader and the encoder pushes
- **WHEN** the horizontal fader is moved, and encoders 1 to 4, 6 and 7 are pushed
- **THEN** the scene blend follows the fader and no gesture moves, and the pushes do nothing
- Check: `app/FroggersMidiCatalogTests.cpp`, `uc4_horizontal_fader_blends_scenes_and_other_pushes_do_nothing`.

#### Scenario: Clearing from the UC4
- **WHEN** encoder 5 is held pushed and a green button is pressed
- **THEN** that button's gesture is deleted and the others are kept
- Check: `app/FroggersMidiCatalogTests.cpp`, `uc4_encoder_5_deletes_while_held`.

### Requirement: The DiegoStack sets up three controllers at once
The preset "The DiegoStack" SHALL add a MIDI Fighter Twister row, a Launchpad Mini MK3 row and a Faderfox UC4 row in one press, each bound to its connected device. A device that already has a row from the same preset SHALL be left as it is.

#### Scenario: All three connected
- **WHEN** the three devices are connected, no row uses them, and The DiegoStack is added
- **THEN** there are three rows, each bound to its own device's ports, and none differs from its preset
- Check: `app/FroggersControllersPageTests.cpp`, `the_diegostack_adds_and_binds_three_rows`.

#### Scenario: A pad and a fader share a gesture
- **WHEN** a knob is turned on the Twister while a bottom-row Launchpad pad is held
- **THEN** the UC4 fader in the same column moves that knob to the recorded setting
- Check: `app/FroggersMidiCatalogTests.cpp`, `stack_pad_and_fader_share_a_gesture`.
