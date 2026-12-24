## MODIFIED Requirements

### Requirement: Two randomize affordances
The app SHALL provide exactly two randomize affordances that act when pressed: **Randomize All** (global) and **Randomize Page** (per-page). **Random Hold**, which changes what a knob or page button does while it is on, is specified in `froggers-random-hold`. Randomize All, pressed while a parameter page is active, SHALL randomize every page parameter value in every bank, SHALL randomize the local Crispy control of a drawn number of distinct banks, the count c in 0..6 having weight 2^(-abs(c-2)), so that two is the likeliest, the average is about two and no count is ruled out, SHALL leave the global Crunchy control untouched, SHALL select first-level modulation depths over its coverage population (see "Parameter coverage and source counts are separate draws"), and SHALL NOT descend to the second level. Randomize All, pressed in a modulation view at any drill level, SHALL randomize the selected parameter's depths and, below the existing maximum drill level, SHALL also randomize the next-level depths of those of its depths that actually modulate, without changing the current view or its level; the one rule applies at every drilled level, so Randomize All is never identical to Randomize Page there. Randomize All SHALL draw one density quartile per press, which governs only how many targets receive routes (see that requirement); Randomize Page SHALL NOT select or consume a density quartile. Randomize Page SHALL always randomize exactly what is displayed: on a parameter page, that bank's values including that bank's own Crispy, with no depths; on a modulation detail grid, that grid's depths only, its source count keeping the zero-floor geometric law. Randomize All pressed while a parameter page or the LooP page is active SHALL also randomize the volume, Speed and Pull of every loop, recorded or empty, the Crispy of a separately drawn number of distinct loops, the count c in 0..4 having weight 2^(-abs(c-2)), and the first-level modulation depths of Speed, Crispy and Pull, the way it does any page parameter. Randomize Page on the LooP page SHALL randomize volume, Speed, Crispy and Pull. No randomize affordance SHALL start or stop a take, or alter loop audio.

#### Scenario: The global press moves about two Crispy
- **WHEN** Randomize All is pressed 2,000 times while a parameter page is active
- **THEN** the number of banks whose local Crispy changed, and separately the number of loops whose Crispy changed, each follow their weights, two being the likeliest count
- **AND** every one of the six banks and four loops is reached across the run
- **AND** the global Crunchy control is unchanged
- Check: `app/FroggersModulationTests.cpp`, `randomize_all_moves_about_two_crispy_and_about_two_of_the_loops`, `crunchy_is_never_randomized_by_either_button_in_any_view`

#### Scenario: The page press still owns its own Crispy
- **WHEN** Randomize Page is pressed on a parameter page
- **THEN** that bank's own Crispy control is randomized
- **AND** no other bank's Crispy control changes

#### Scenario: Crunchy is never randomized
- **WHEN** either randomize affordance is pressed, at any level
- **THEN** the global Crunchy control holds its value

#### Scenario: The global press reaches every loop
- **WHEN** Randomize All is pressed many times from a parameter page
- **THEN** volume, Speed, Crispy and Pull of each of the four loops have each changed, with no loop recorded
- **THEN** Speed, Crispy and Pull have each been given first-level modulation
- **THEN** the empty loops stay silent, and one recorded afterwards plays with the values it was given
- Check: not yet delivered

#### Scenario: Randomizing never disturbs a take
- **WHEN** either affordance is pressed, on any page, with loops recorded and one recording
- **THEN** every recorded sample is unchanged and every loop is still empty, recording or playing as it was
- Check: not yet delivered

#### Scenario: One quartile follows the drilled-in press
- **WHEN** Randomize All is pressed at any supported modulation-view level
- **THEN** the press draws one quartile, the selected parameter keeps its own source-count law, and the quartile chooses coverage among the actually modulating next-level depths
- **THEN** descent stops at the existing drill cap, and neither the selected view nor its level changes
- Check: `app/FroggersModulationTests.cpp`, `randomize_all_coverage_respects_every_drill_level_and_cap`

#### Scenario: Randomize Page retains its own scope
- **WHEN** Randomize Page is pressed on a parameter page, then in a modulation view
- **THEN** on the page only that bank's values change, with no depths; in the view only the selected parameter's depths change, with its source count drawn geometrically from zero and no quartile drawn
- Check: `app/FroggersModulationTests.cpp`, `randomize_page_on_parameter_page_changes_no_depths`; `app/FroggersModulationTests.cpp`, `randomize_page_retains_geometric_counts_without_a_quartile_draw`
