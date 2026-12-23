## ADDED Requirements

### Requirement: The Controllers page shows the live controller rows
On every host, WHEN the live controller rows change for any reason, including a patch load, THE Controllers page SHALL show the changed rows at its next refresh, and an edit made on the page SHALL start from the live rows. Neither keyboard focus nor missing MIDI access SHALL hold this back. A change of port status alone MAY wait until no control has keyboard focus.

#### Scenario: Loading a second patch replaces the rows shown
- **WHEN** a patch with one controller row is loaded, the Controllers page is opened, and a second patch whose one row has another name and other connected ports is loaded
- **THEN** the page shows the second patch's row and not the first's
- **AND** setting that row's MIDI out to "(none)" leaves the second patch's row live, with only its MIDI out changed
- Check: `app/FroggersControllersPageTests.cpp`, `browser_controllers_page_follows_a_loaded_patch`.

#### Scenario: Rows show without MIDI access
- **WHEN** the browser has no MIDI access and a patch with one controller row is loaded
- **THEN** the Controllers page shows that row
- Check: `app/FroggersControllersPageTests.cpp`, `browser_controllers_page_shows_patch_rows_without_midi_access`.

#### Scenario: Keyboard focus does not hold back a row change
- **WHEN** a control on the page has keyboard focus and the live rows change
- **THEN** the page's next refresh shows the changed rows
- **AND** with focus held and only a port's status changed, the page does not refresh until focus is released
- Check: `app/FroggersControllersPageTests.cpp`, `a_row_change_passes_the_focus_hold`.

#### Scenario: A message does not outlast the visit
- **WHEN** a controller row is deleted, another page is opened, a patch is loaded and the Controllers page is opened again
- **THEN** the page shows the patch's rows and no longer says "Deleted controller"
- Check: `app/FroggersControllersPageTests.cpp`, `controllers_page_message_does_not_outlast_the_visit`.

#### Scenario: The plugin's page follows a restored project
- **WHEN** the plugin's editor is open on the Controllers page and the host restores a state holding another controller row
- **THEN** the page shows the restored row
- Check: `app/vst/FroggersVstHostTests.cpp`, `open_controllers_page_follows_a_restored_row`.
