## MODIFIED Requirements

### Requirement: The add row offers this app's presets and Custom, and nothing else
The Controllers page's add row SHALL offer, in this order, MIDI Fighter Twister, Akai APC40 mkII (Generic), Akai APC40 mkII (Ableton), Launchpad X, Launchpad Pro MK3, Launchpad Mini MK3, Faderfox UC4, The DiegoStack and Custom, and SHALL offer no preset for a device this app ships no preset for. The app's MIDI catalog SHALL tell the library to add no library device of its own to that list.

<!-- RESTATES-EXCEPT
the add row's Preset selector lists the six device presets above
  keeps: above, in that order, then Custom
-->

#### Scenario: The Preset selector lists eight presets and Custom
- **WHEN** the Controllers page is opened with nothing connected
- **THEN** the add row's Preset selector lists the seven device presets and The DiegoStack above, in that order, then Custom
- **AND** it lists no WRLD.Bldr entry
- Check: `app/FroggersControllersPageTests.cpp`, `real_catalog_registers_exactly_one_descriptor_per_device_default`

#### Scenario: A WRLD.Bldr port is an unrecognised port
- **WHEN** a WRLD.Bldr is connected
- **THEN** its ports are listed under "Other inputs" and "Other outputs", like any port no preset recognizes
- Check: operator step: connect a WRLD.Bldr and open the Controllers page
