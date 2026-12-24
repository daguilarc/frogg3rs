## MODIFIED Requirements

### Requirement: The surface owns its own mobile topology

A mobile-only difference in what the surface emits SHALL be expressed as data
consumed by the surface's existing emission code — a row table, a block
weight, or a nested arrangement — selected by the width a host reports, rather
than as a shell-side CSS or DOM rearrangement. A shell that moves, clips, or
duplicates controls THIS SURFACE emits makes the rendered tree disagree with
the surface that produced it, and the surface's own tests can no longer tell
what a viewer sees.

<!-- RESTATES-EXCEPT
exactly one node exists for each of Randomize Page, Randomize All
  keeps: Reset Page and Reset All
-->

Blocks emitted by the RUNTIME rather than by this surface — Sheaf's sidebar is
the only one — are placed by the runtime at a slot this surface declares,
because this surface's tree cannot contain them. The slot SHALL be a node this
surface emits, so the arrangement stays readable from the surface's tree,
rather than a hardcoded offset or a specific control's node id.

The narrow topology SHALL be free to differ in the outer arrangement — blocks
stacked in a column rather than split side by side — and in a block's internal
arrangement, not only in the order of rows within one block. A narrow topology
that leaves a surface-emitted block narrower than the root it is laid out in
SHALL be treated as an incomplete topology.

The surface SHALL be narrow when a host reports a width greater than 0 and at
most 720 px, and wide otherwise. Only the browser host and the Android host
SHALL report a width. No desktop standalone or plugin path SHALL report one.

#### Scenario: No duplicate controls at any width
- **WHEN** the surface renders at any viewport width
- **THEN** exactly one node exists for each of Randomize Page, Randomize All,
  Random Hold, Reset Page and Reset All
- **AND** the container carrying them is the only one: the wide layout's two
  rows and the narrow layout's column never both exist
- Check: the one-node-per-button assertion in `narrow_layout_stacks_chrome_above_the_grid`, `app/FroggersSurfaceTests.cpp` — pass (confirmed via the full `make -C app test` runs recorded when F1/F2/F3 were committed).

#### Scenario: Other hosts are unaffected
- **WHEN** the standalone, VST, or AU host builds the surface
- **THEN** no width is reported, the surface is wide, and the desktop layout is
  emitted, with the desktop split weights
- Check: `a_width_above_the_narrow_limit_keeps_the_desktop_layout` in `app/FroggersSurfaceTests.cpp` — pass (confirmed via the full `make -C app test` runs recorded when F1/F2/F3 were committed).

#### Scenario: A narrow topology leaves no surface block short of the viewport
- **WHEN** a host reports a width of 720 px or less
- **THEN** every block this surface emits spans the root width less the
  surface's own margins
- Check: `narrow_layout_stacks_chrome_above_the_grid` in `app/FroggersSurfaceTests.cpp` — pass (confirmed via the full `make -C app test` runs recorded when F1/F2/F3 were committed).

#### Scenario: The runtime sidebar is placed from a surface-emitted box
- **WHEN** the runtime places Sheaf's runtime sidebar at a phone-width viewport
- **THEN** its position is the slot node the surface emits under its own
  narrow button column, not from a fixed offset
- Check: `narrow_sidebar_slot_sits_under_the_buttons` in `app/FroggersSurfaceTests.cpp` — pass (confirmed via the full `make -C app test` runs recorded when F1/F2/F3 were committed).

#### Scenario: The reported width chooses the topology
- **WHEN** a host reports 720 px, then 721 px
- **THEN** the first emits the narrow topology and the second the desktop one
- Check: `a_width_above_the_narrow_limit_keeps_the_desktop_layout` in `app/FroggersSurfaceTests.cpp` — pass (confirmed via the full `make -C app test` runs recorded when F1/F2/F3 were committed).
