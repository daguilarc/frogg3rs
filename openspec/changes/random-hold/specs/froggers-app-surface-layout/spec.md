## MODIFIED Requirements

### Requirement: Scope band with global chrome
The surface SHALL present a band containing the VCO scope panels alongside transport and global controls: scene controls and a tempo (BPM) slider positioned immediately beside the scene slider, so the two sliders sit together. On a wide surface **Randomize Page**, **Randomize All** and **Random Hold** SHALL sit in that order in one row below the encoder grid, each as wide as the others, and SHALL NOT appear in this band. Global Crunchy SHALL NOT appear in this band either (corrected 2026-07-27 — operator: "why is there a fucking slider for crunchy between the randomize buttons, i never asked for that. It duplicates bank slot 15"); Crunchy's only control surface is bank slot 15 in the encoder grid (see the "Sixteen-slot encoder grid" requirement below), reachable like any other page parameter and, as a deliberately accepted trade-off, unreachable while a modulation view is open (slot 15 is then Target/Back).

<!-- RESTATES-EXCEPT
transport, Randomize All, scene, and tempo controls are reachable
  keeps: tempo controls are reachable without leaving the main view
exactly two exist: Randomize All in the global chrome band
  keeps: exactly three exist
-->

#### Scenario: Scopes and chrome share the band
- **WHEN** the surface is displayed
- **THEN** the VCO scope panels are visible
- **THEN** transport, scene, and tempo controls are reachable without leaving the main view
- **THEN** no global Crunchy control appears in this band

#### Scenario: Tempo slider sets and displays the master clock tempo
- **WHEN** the operator adjusts the tempo slider
- **THEN** the master clock's tempo is set to the slider's value
- **THEN** the slider displays the active tempo

#### Scenario: External MIDI clock makes the tempo slider read-only
- **WHEN** the host is slaved to an external MIDI clock
- **THEN** the tempo slider becomes read-only and inert, and no longer accepts input
- **THEN** the slider displays the recovered external tempo instead

#### Scenario: Exactly three randomize controls exist in the whole surface
- **WHEN** the entire surface is enumerated for randomize controls
- **THEN** exactly three exist: Randomize Page, Randomize All and Random Hold
- Check: `app/FroggersSurfaceTests.cpp`, `exactly_three_randomize_controls_and_no_retired_controls_anywhere`
- **THEN** no other randomize control appears anywhere
