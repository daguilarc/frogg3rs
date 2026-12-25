## ADDED Requirements

### Requirement: Random Hold rerolls the knob that is pressed
While Random Hold is on, pressing an encoder SHALL give its knob a new random value and replace the modulation below it, and SHALL NOT open a modulation view or record a loop. A view's last cell SHALL still go back. What a controller's press does SHALL be settled by whether Random Hold was on when it was made. A knob that takes no modulation SHALL get only a value.

#### Scenario: A knob with modulation below it
- **WHEN** Random Hold is on and a page knob is pressed
- **THEN** the knob has a new value and no modulation from before the press remains at any level
- Check: `app/FroggersModulationTests.cpp`, `random_hold_press_sets_the_levels_drawn_and_leaves_nothing_stale`.

#### Scenario: A Loop knob
- **WHEN** Random Hold is on and a Loop knob is pressed on the LooP page
- **THEN** its value changes and no recording starts
- Check: `app/FroggersSurfaceTests.cpp`, `a_loop_knob_is_randomized_and_not_recorded_while_random_hold_is_on`.

#### Scenario: A depth in its view
- **WHEN** Random Hold is on and a depth is pressed in a modulation view
- **THEN** that depth and the levels under it are redrawn, no more than three levels deep from the knob, and the view stays open
- Check: `app/FroggersModulationTests.cpp`, `random_hold_press_on_a_depth_fills_only_the_levels_under_it`.

#### Scenario: An open view
- **WHEN** Random Hold is on with a view open, an input connects, and the last cell is pressed
- **THEN** the view stays open through the first and goes up one level at the second, and no value changes
- Check: `app/FroggersModulationTests.cpp`, `views_reopen_and_go_back_while_random_hold_is_on`; `app/FroggersSurfaceTests.cpp`, `page_buttons_randomize_their_page_while_random_hold_is_on`.

### Requirement: Knobs turn while Random Hold is on
While Random Hold is on, turning a knob, from the screen or a controller, SHALL move it as it does with Random Hold off.

#### Scenario: Switched on from the Twister
- **WHEN** Crispy's push switches Random Hold on under Shift, Shift is let go, and a page knob and Crunchy are turned
- **THEN** each moves as far as the same turn moves it with Random Hold off
- Check: `app/FroggersMidiCatalogTests.cpp`, `knobs_turn_while_random_hold_is_on`.

### Requirement: Two levels of modulation are the most likely
The number of modulation levels a press leaves with non-zero depths SHALL be 1, 2 or 3, with 2 the most likely and a geometric mean of 2. Depth sizes SHALL follow the law Randomize All uses.

#### Scenario: Many presses
- **WHEN** a page knob is pressed many times with Random Hold on
- **THEN** 1, 2 and 3 levels occur in the ratio 7 to 19 to 12
- Check: `app/FroggersModulationTests.cpp`, `random_hold_level_tickets_have_a_geometric_mean_of_two`, `random_hold_press_sets_the_levels_drawn_and_leaves_nothing_stale`.

### Requirement: A gesture records the result and not the button
A press made with Random Hold on while a gesture records SHALL put the new settings in the gesture. No gesture or patch SHALL store whether Random Hold is on.

#### Scenario: One press while recording
- **WHEN** a gesture records, Random Hold is on, a knob is pressed, and recording stops
- **THEN** the knob returns to its own setting, and raising the gesture takes it to the new one
- Check: `app/FroggersMidiCatalogTests.cpp`, `a_random_hold_press_is_recorded_and_the_button_is_not`.

#### Scenario: The knob already has modulation three levels deep
- **WHEN** the same press is recorded on it
- **THEN** the gesture silences every depth the knob had, at every level, however many levels the press draws
- Check: `app/FroggersMidiCatalogTests.cpp`, `a_recorded_random_hold_press_silences_the_patchs_deeper_modulation`.

### Requirement: The Random Hold button shows that it is on
The surface SHALL have one Random Hold button beside Randomize Page and Randomize All: in their row on a wide surface, in their column on a narrow one. Each press SHALL switch it on or off, and its background and text colours SHALL be swapped while it is on.

#### Scenario: Pressing the button
- **WHEN** Random Hold is pressed on screen, then pressed again
- **THEN** it turns on with its colours swapped, then off with its colours back
- Check: `app/FroggersSurfaceTests.cpp`, `random_hold_button_sits_with_randomize_and_swaps_its_colours`.

### Requirement: A page button randomizes its page while Random Hold is on
While Random Hold is on, pressing a page's own button SHALL randomize that page's values as Randomize Page does, SHALL replace the modulation of its knobs with a first level drawn as Randomize All draws it, over that page alone, and SHALL NOT change the page or view shown. A Loop knob SHALL get no modulation, and Crunchy SHALL stay as it is. Page Previous and Page Next SHALL change pages as they do with it off.

#### Scenario: Another page's button
- **WHEN** Random Hold is on and the button of a page that is not shown is pressed
- **THEN** that page's knob values change, a random share of its knobs have modulation on the first level only, none from before the press remains, and the page shown, the other pages and Crunchy stay
- Check: `app/FroggersSurfaceTests.cpp`, `page_buttons_randomize_their_page_while_random_hold_is_on`.

#### Scenario: A view open on the page
- **WHEN** Random Hold is on, a view three levels deep is open, and its page's button is pressed
- **THEN** the view stays open at that level, and its last cell still goes up one level
- Check: `app/FroggersSurfaceTests.cpp`, `page_buttons_randomize_their_page_while_random_hold_is_on`.

#### Scenario: While a gesture records
- **WHEN** a gesture records and the button of a page whose knob has modulation three levels deep is pressed
- **THEN** the gesture silences every depth the knob had, at every level
- Check: `app/FroggersMidiCatalogTests.cpp`, `a_recorded_random_hold_press_silences_the_patchs_deeper_modulation`.

#### Scenario: An arrow
- **WHEN** Random Hold is on and Page Next is pressed
- **THEN** the next page is shown and no knob value changes
- Check: `app/FroggersSurfaceTests.cpp`, `page_buttons_randomize_their_page_while_random_hold_is_on`.

### Requirement: A controller can hold or switch Random Hold
Any button SHALL be mappable to hold it on while down, or to switch it. In the Faderfox UC4 preset, pushing encoder 7 SHALL switch it on, and pushing it again SHALL switch it off; letting go SHALL change nothing.

#### Scenario: Encoder 7 of the UC4
- **WHEN** encoder 7 is pushed and let go and a Twister encoder is pushed, then encoder 7 is pushed again and the same Twister encoder is pushed again
- **THEN** the first push randomizes the knob and opens nothing, and the second opens its view
- Check: `app/FroggersMidiCatalogTests.cpp`, `uc4_encoder_7_switches_random_hold`.

#### Scenario: Letting go right after a push
- **WHEN** a button mapped to Hold Random is let go just after a Twister encoder is pushed, or first pressed just after it
- **THEN** the first randomizes its knob and the second opens its view
- Check: `app/FroggersMidiCatalogTests.cpp`, `a_push_does_what_random_hold_said_when_it_was_made`.

#### Scenario: The row goes while the button is down
- **WHEN** a row is removed while its button mapped to Hold Random is down
- **THEN** Random Hold is off
- Check: `app/FroggersMidiCatalogTests.cpp`, `held_buttons_cannot_stick`.
