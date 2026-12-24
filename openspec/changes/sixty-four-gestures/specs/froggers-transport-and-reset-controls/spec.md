## MODIFIED Requirements

### Requirement: Reset restores the default patch
THE Reset controls SHALL revert to the instrument's fresh-launch
default patch — the values a first launch presents, which are 0 for
most parameters but not all — never to a flat all-zeros state no
launch ever shows. Reset All SHALL be global: every bank's page
parameters, every parameter's modulation depths, every bank's local
Crispy, and the shared global Crunchy all revert to their defaults.
Reset Page SHALL revert the currently shown page's slice of that same
default patch, including that page's Crispy, and SHALL NOT touch other
pages. From a drilled-in modulation grid, reset SHALL revert the
selected parameter's modulation depths to their default-patch values.
The default patch SHALL have a single definition shared by launch,
reset, and New, so the three can never drift apart. One value departs from it:
the Speed of each loop that holds a recording goes into its stop band, which
stops the loop (froggers-loop-page, "Loops obey the transport"). A fresh launch
has no such loop.

Equality with a fresh launch SHALL be evaluated over which parameters and
modulation depths EXIST as well as the values they carry. A depth parameter that
was materialized by an operation and left at a neutral value is not equal to one
that was never materialized.

Equality SHALL further be observable in the instrument's AUDIO OUTPUT, not only
in its stored values. A reset that leaves every stored value correct while the
instrument goes on sounding differently has not restored the default patch. This
clause exists because parameter-level equality and audible behaviour are not
interchangeable evidence: stored equality has held while the instrument
audibly did not decay.

Every Reset SHALL restore each parameter it resets through the framework's whole reset of that parameter, which returns every level below it, SHALL release the depths left neutral in the same block, and SHALL take the knobs and depths it resets out of every gesture in every scene it resets, since gesture membership is patch state.

#### Scenario: Reset All lands exactly on a fresh launch
- **WHEN** the operator has changed parameters, depths, Crispy, and
  Crunchy — including via Randomize All — and presses Reset All
- **AND** no loop holds a recording
- **THEN** the instrument's entire state equals a fresh launch's
  default patch, field for field, in both scene poles
- **THEN** the set of materialized modulation depth parameters equals a fresh
  launch's set, with no extra depths left over from the operations before it
- **THEN** Crispy on every bank and global Crunchy are at their
  default values

#### Scenario: Reset All restores the envelope's decay, not only its values

- **WHEN** the operator presses Randomize All, and then presses Reset All on a
  later block than the randomize landed on
- **THEN** the instrument decays to silence on the same schedule a fresh launch
  does, measured in the audible band rather than as a broadband level
- **THEN** this holds however many blocks separate the two presses, so that a
  reset arriving on the same block as the randomize is not the only case that
  works

#### Scenario: Reset Page restores that page's defaults, not zeros
- **WHEN** the Audio page's parameters have been edited and Reset Page
  is pressed while the Audio page is shown
- **THEN** the Audio page's parameters return to their default-patch
  values — including the non-zero VCO shape defaults and the default
  cross-VCO pitch modulation depths — and the page's Crispy returns to
  its default
- **THEN** every other page's state is untouched

#### Scenario: One definition of the default patch
- **WHEN** the default patch is changed in a future edit
- **THEN** launch, reset, and New all present the changed defaults, because
  all three read the same single definition

#### Scenario: Reset All after a drilled randomize equals a fresh launch, gestures included
- **WHEN** Randomize All is pressed in a modulation view, depths are edited, a gesture button is held while a knob moves, and Reset All is pressed on the rig
- **THEN** every parameter value, every depth's existence and every gesture mask equal a fresh rig's, in both scenes
- Check: `app/FroggersModulationTests.cpp: reset_all_after_drilled_randomize_equals_a_fresh_launch_including_which_depths_exist` and `reset_with_a_gesture_button_held_matches_a_fresh_launch`

#### Scenario: Reset Page in a modulation view clears the level it can randomize
- **WHEN** Randomize All is pressed in a knob's modulation view, which also draws the level below, and then Reset Page in the same view
- **THEN** nothing is set on that knob's depths or on the level below them, and the knob's own value is unchanged
- Check: `app/FroggersModulationTests.cpp`, `reset_page_in_a_view_clears_the_level_below_it`
