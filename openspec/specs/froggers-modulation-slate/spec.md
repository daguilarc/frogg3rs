# froggers-modulation-slate Specification

## Purpose
The fixed fifteen-source modulation slate plus Target/Back cell, app-owned registration (not Sheaf's fixed-count standard-modulator aggregate), a two-level drill-in cap, external-audio sources that stay present-but-inert when unavailable, and the two context-sensitive randomize affordances (Randomize All, Randomize Page).
## Requirements
### Requirement: Fifteen modulation sources plus a Target/Back cell
The app SHALL expose exactly fifteen modulation sources, filling the framework's fifteen modulator slots, with a sixteenth grid cell reserved for Target/Back. The slate SHALL be, **in this order**:

| Slot | Source |
|---|---|
| 1st–6th | Random S&H 1 through Random S&H 6 |
| 7th–9th | VCO 1, VCO 2, VCO 3 audio output |
| 10th–12th | VCO 1, VCO 2, VCO 3 envelope follower |
| 13th | Noise |
| 14th–15th | External audio — audio rate, then envelope follower |
| 16th cell | Target / Back |

The two external-audio sources SHALL be last before Target/Back, because they are the only sources that can become unavailable.

#### Scenario: Slate is complete and ordered
- **WHEN** the modulation detail grid is opened for any parameter
- **THEN** fifteen modulation source cells are present in exactly the order above
- **THEN** the sixteenth cell is Target/Back

### Requirement: The app owns modulator registration
The app SHALL register all fifteen modulation sources itself rather than delegating to the framework's standard-modulator aggregate, whose random count is fixed and cannot supply six sample-and-hold sources. Reusable framework pieces — the noise processor and the standard visualizers — SHALL still be used directly rather than reimplemented.

#### Scenario: No standard-modulator aggregate
- **WHEN** the app's modulator registration is inspected
- **THEN** the framework's standard-modulator aggregate is not used
- **THEN** its fixed-rate random walks and constant source do not appear in the slate

#### Scenario: Framework visualizers are still reused
- **WHEN** the noise and smooth-random sources are rendered
- **THEN** they use the framework's own noise and ganged-random visualizers
- **THEN** no equivalent is reimplemented in the app

### Requirement: Depth cells inherit source color and visualizer
Each modulation depth cell SHALL render in its modulation source's color and SHALL display that source's visualizer as an underlay, without per-cell app code.

#### Scenario: Stepped Random S&H cells show their loop visualizer
- **WHEN** the detail grid is open
- **THEN** each stepped Random S&H source's depth cell shows that source's remembered-loop visualizer
- **THEN** the depth cell's ring uses that source's color

#### Scenario: The smooth source keeps the framework visualizer
- **WHEN** the detail grid is open
- **THEN** the smooth Random S&H source's depth cell shows the framework's ganged-random visualizer
- **THEN** it is visually distinguishable from the stepped sources

### Requirement: Modulation drill-in is capped at two levels
The app SHALL permit drilling from a top-level parameter into its modulation depth grid, and from a depth cell into that depth parameter's own modulation — and SHALL refuse any deeper drill-in. The cap SHALL be enforced by the app, because the underlying framework provides no depth limit and no level stack.

#### Scenario: Second level is permitted
- **WHEN** the operator drills into a modulation depth cell from the detail grid
- **THEN** that depth parameter's own modulation view opens

#### Scenario: Third level is refused
- **WHEN** the operator attempts to drill in from a depth cell at the second level
- **THEN** no further modulation view opens
- **THEN** the current level remains the active editing context

#### Scenario: Target/Back exits to the parameter grid
- **WHEN** the operator activates Target/Back from any modulation level
- **THEN** the page's parameter grid is restored
- **THEN** no intermediate modulation level is re-entered

Note: a one-level pop is deliberately **not** provided. The framework's deselect returns to the parameter grid, and the call that would re-open an intermediate level is not part of its public surface, so synthesizing a pop would mean working around a private API. Full exit from any level is the accepted behavior (design D5).

### Requirement: External-audio sources stay present but inert when unavailable
The two external-audio modulation sources SHALL connect only on the operator's
affirmative act, and declining SHALL be a real and default choice.

When no external audio input is routed, the two external-audio modulation
sources SHALL be marked **not connected**. They SHALL remain present in the
slate, SHALL be inert, SHALL render as disconnected, and SHALL NOT be
randomized. They SHALL NOT be hidden, and the slate SHALL NOT change size.

**Availability is defined by the host's affirmative routed signal, and a
host-opened device is not enough.** The app SHALL request one audio input
channel and SHALL derive the sources' connected state exclusively from the
host's routed signal — which reports routed only when the operator
affirmatively selected an input (device selection in the standalone and
browser; explicit bus routing in a DAW) — never from a channel or device
merely existing. A platform-default device the host opened unasked SHALL
derive not-routed and SHALL NOT connect the sources. The connected state SHALL
be written once per routing transition, from the host's change notification,
never recomputed per sample from channel presence.

**The external-input mode can also leave them disconnected.** A routed input
SHALL connect the two sources only while the host's external-input mode is Mod.
In None and in Pass the sources SHALL be marked not connected exactly as when no
input is routed: present, inert, rendered as disconnected, never randomized, the
slate unchanged in size and order (app-external-pass-through, R3).

**Requesting an input channel SHALL NOT open an input device.** A host SHALL
NOT open a capture device on the strength of an application's requested
channel count. It SHALL open one only when the operator has selected a device,
and SHALL then open the channels the application requested.

**Declining input SHALL be a real choice, and SHALL be the default.** Every
host that presents an input selection SHALL offer an explicit no-input option,
SHALL start on it, and SHALL treat any other selection as the operator's
affirmative act. A host SHALL NOT present "whatever the system provides" as an
input choice at all: an unnamed device that resolves to a real microphone is
indistinguishable from a choice nobody made. Output device selection is
unaffected and keeps its system-default entry.

**A persisted input selection SHALL NOT survive a change in what it means.**
When a host reads stored state written before declining became expressible, it
SHALL treat any input device name it finds as unset and start declined, because
a name recorded when there was no way to say no is not evidence that anyone
said yes. Stored output device selections are unaffected.

**A disconnected source SHALL render as a disabled control, not as nothing.**
While not connected, the two external-audio cells SHALL hold their grid
positions and SHALL draw a visibly de-emphasised encoder — carrying no value
readout and no modulation or gesture indicators, so it reads as present and
unavailable rather than as adjustable.

The de-emphasis SHALL be an explicit neutral colour rather than a dimming of
the source's own. A disconnected source publishes no colour, so there is
nothing to dim: scaling its published value leaves the cell drawn exactly as a
connected one would be. The disabled cell is drained of hue while a connected
cell carries its source's, which is what distinguishes them on screen.

A disabled cell draws no value arc, and that is not an omission: the arc is a
per-voice layer and a disconnected source publishes no voices. It SHALL NOT be
given a synthesised voice to draw one, which would report a value it does not
have.

They SHALL carry no press or drag action and no depth parameter while
disconnected, so there is no edit to accept. Visibility is a rendering choice
and SHALL NOT make a disconnected source reachable: nothing about the disabled
rendering may create an action, a parameter, or a randomization candidate.

The rendering SHALL be the surface's own choice rather than a change to the
shared encoder drawing, so that no other application's disconnected cells
change appearance.

#### Scenario: Disconnection is the inert state, not a removal
- **WHEN** no input is routed
- **THEN** both sources are marked not connected
- **THEN** their grid cells are still present, carrying no depth parameter
- **THEN** those cells carry no press or drag action

#### Scenario: A disconnected cell is drawn, and drawn as unavailable
- **WHEN** the modulation view shows a source that is not connected
- **THEN** that cell emits draw commands rather than none
- **AND** it is visibly de-emphasised against a connected cell in the same view,
  drawn in a neutral colour where the connected cell carries its source's
- **AND** it shows no value readout

#### Scenario: Drawing it does not make it reachable
- **WHEN** a disconnected cell is pressed or dragged
- **THEN** no action is dispatched and no depth parameter is created

#### Scenario: A host-opened default device does not count as routed
- **WHEN** the host has opened a platform-default input device without any operator selection
- **THEN** the routed signal reports not routed
- **THEN** both external-audio sources stay disconnected and contribute no modulation

#### Scenario: Requesting a channel opens no device
- **WHEN** an application requesting one input channel starts
- **THEN** the host has no input device open
- **THEN** the input diagnostic reports the requested count with zero active

#### Scenario: An upgraded install starts declined
- **WHEN** a host loads stored state written before no-input was a choice
- **AND** that state names an input device
- **THEN** the input selection reads as no input and no device is opened
- **THEN** the stored output device selection is still honored

#### Scenario: The operator can decline input, and starts declined
- **WHEN** a host that selects input devices is opened for the first time
- **THEN** the input selection reads as no input
- **THEN** both external-audio sources are disconnected
- **WHEN** the operator selects an actual device
- **THEN** that device is opened with the requested input channels
- **THEN** the routed signal reports routed
- **WHEN** the operator selects no input again
- **THEN** the input device is closed and the routed signal reports not routed

#### Scenario: Routing connects the sources in place
- **WHEN** the operator affirmatively routes an input and the host's routed signal reports routed
- **THEN** both sources are marked connected
- **THEN** their depth parameters materialize on next use, in the same cell positions

#### Scenario: Pass leaves both external sources disconnected
- **WHEN** an input is routed and the external-input mode is Pass, then Mod, then None
- **THEN** both sources are not connected in Pass, connected in Mod, and not connected in None
- Check: `app/FroggersHeadlessTests.cpp`, `external_input_mode_decides_connected_and_pass_while_routed`.

### Requirement: Randomization uses the framework's authority
The framework's own randomization entry point SHALL remain the sole mutator of randomized modulation-depth values. The app SHALL NOT implement a parallel randomization mutator, and SHALL NOT introduce a per-source randomizability flag beside the connection state the framework already consults. The app SHALL, however, choose the target set passed to a randomization call and the aggregate reach of that call.

#### Scenario: One randomization authority
- **WHEN** the app is inspected for randomization logic
- **THEN** every randomized modulation-depth value is written by the framework's mutator
- **THEN** the app's role is limited to selecting which targets and how much reach are passed into that call, never writing a randomized value itself

### Requirement: Two randomize affordances
The app SHALL provide exactly two randomize affordances: **Randomize All** (global) and **Randomize Page** (per-page). Randomize All, pressed while a parameter page is active, SHALL randomize every page parameter value in every bank, SHALL randomize the local Crispy control of at most two banks — chosen as distinct banks, with a count that is zero on about half of presses — SHALL leave the global Crunchy control untouched, SHALL select first-level modulation depths over its coverage population (see "Parameter coverage and source counts are separate draws"), and SHALL NOT descend to the second level. Randomize All, pressed in a modulation view at any drill level, SHALL randomize the selected parameter's depths and, below the existing maximum drill level, SHALL also randomize the next-level depths of those of its depths that actually modulate, without changing the current view or its level; the one rule applies at every drilled level, so Randomize All is never identical to Randomize Page there. Randomize All SHALL draw one density quartile per press, which governs only how many targets receive routes (see that requirement); Randomize Page SHALL NOT select or consume a density quartile. Randomize Page SHALL always randomize exactly what is displayed: on a parameter page, that bank's values including that bank's own Crispy, with no depths; on a modulation detail grid, that grid's depths only, its source count keeping the zero-floor geometric law. Randomize All pressed while a parameter page or the LooP page is active SHALL also randomize the volume, Speed, Crispy and Pull of every loop, recorded or empty, and the first-level modulation depths of Speed, Crispy and Pull, the way it does any page parameter; the limit of two on local Crispy controls counts the six page banks only. Randomize Page on the LooP page SHALL randomize volume, Speed, Crispy and Pull. No randomize affordance SHALL start or stop a take, or alter loop audio.

#### Scenario: The global press moves at most two banks' Crispy
- **WHEN** Randomize All is pressed while a parameter page is active
- **THEN** the number of banks whose local Crispy control changed is zero, one or two, never more
- **AND** the global Crunchy control is unchanged
- **WHEN** Randomize All is pressed many times
- **THEN** no Crispy changes on about half of those presses
- **AND** every one of the six banks is reached across the run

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

### Requirement: Parameter coverage and source counts are separate draws
Randomize All SHALL select one independent fair quartile q in 0..3 per press. On a parameter page, its coverage population SHALL be the 84 ordinary parameters across all six banks together with the Speed, Crispy and Pull of each of the four loops, 96 targets in all, excluding the six banks' Crispy and Crunchy controls (each loop's own Crispy is a target). For T targets it SHALL select floor((q*(T+1)+r)/4) distinct targets, where r is independently uniform in 0..T. It SHALL clear previous depths for every target in scope, including unselected ones. Quartiles SHALL NOT determine source count per selected target.

Conditional on target selection and N>0 connected sources, source count c in 1..N SHALL have weight 2^(-abs(c-min(2,N))), normalized over that finite range. The mode SHALL therefore be two whenever N>=2. Counts at successive steps away from the mode SHALL halve in weight. N=0 SHALL create no routes. Selected sources SHALL be distinct and connected. Source count SHALL be independent per target, of coverage quartile and of independent depth magnitude/sign draws.

In a modulation view, the selected parameter SHALL receive the same source-count law, with a one-source minimum when connected sources exist, so a drilled-in Randomize All press is never a no-op on it. Below the drill cap, the quartile SHALL choose coverage among its actually modulating depth parameters; unselected descendants SHALL be cleared. The view and cap SHALL be preserved. Randomize Page SHALL retain its existing sparse zero-floor count/value laws.

#### Scenario: Dense coverage does not make dense source counts common
- **WHEN** the same independently scripted two-source draw is used in each quartile
- **THEN** the number of modulated parameters varies with coverage and every selected parameter still receives two sources
- Check: `app/FroggersModulationTests.cpp`, `quartile_controls_target_coverage_not_sources_per_target`

#### Scenario: Every target count is equally likely across the four quartiles
- **WHEN** every quartile and every within-quartile draw is enumerated for any population of 0 to 84 targets
- **THEN** each selected-target count from zero to the population occurs equally often, so integer boundary counts may fall in adjacent quartiles without reselecting the quartile
- Check: `app/FroggersModulationTests.cpp`, `coverage_quartiles_have_uniform_marginals_for_every_target_population`

#### Scenario: Source counts retain their two-sided geometric law
- **WHEN** every sampler entropy ticket is enumerated for each connected-source count from one through fifteen
- **THEN** two has maximum multiplicity when available and weights halve at each step away from it
- Check: `app/FroggersModulationTests.cpp`, `modal_source_count_has_exact_geometric_ticket_weights`

#### Scenario: Drilled coverage remains within the current view
- **WHEN** Randomize All is pressed at any supported drill level
- **THEN** source counts retain their independent law, deeper target coverage follows the quartile, and no further level is reached beyond the cap
- Check: `app/FroggersModulationTests.cpp`, `randomize_all_coverage_respects_every_drill_level_and_cap`

#### Scenario: Repeated presses preserve working audio
- **WHEN** 200 Randomize All draws each process one second of actual app audio
- **THEN** output remains finite, within full scale and audibly nonzero on both channels
- Check: `app/FroggersAudioRoutingTests.cpp`, `randomize_all_storm_test_never_blows_out_or_permanently_silences`

### Requirement: Randomized depths are geometric, and depth storage is allocated once
For every route a Randomize All press selects and each scene pole, the requested nominal base modulation depth, after its depth curve and before further modulation, SHALL be D=S*2^(-G) for bipolar targets, where G is an independent geometric random variable on nonnegative integers with P(G=k)=2^(-(k+1)) and S is an independent fair sign in {-1,+1}. For one-way targets, including drilled Crispy/Crunchy depths and their descendants, D SHALL instead equal positive 2^(-G), without a sign draw. These draws SHALL be independent of the coverage quartile, the source count and other route/scene draws, and SHALL describe the effective depth after the existing depth curve, not the raw knob coordinate. The app SHALL convert into the framework coordinate and use its absolute edit API for unheld nominal commands, retaining the existing randomize mutator while a gesture is selected, without changing the DSP depth curve. Existing held-gesture semantics SHALL take precedence over immediate scene-center assignment, so a selected route is not a guarantee of a non-neutral depth, badge or audible change. Randomize Page, top-level value randomization and Crispy's separate behavior SHALL retain their current laws.

Each press SHALL clear depths within its existing scope before selecting the new set, keeping the same selected source membership in both scene poles and drawing independent depth values per pole through the framework mutator. Depth storage for a source SHALL be allocated once, on first use, rather than reallocated on each press; storage for a source the current roll did not pick SHALL be released as part of the press, so that repeated randomization presses do not accumulate depth parameters no current source assignment accounts for, while storage still used by a route, value or gesture SHALL remain protected. A press SHALL preserve detectable partial-allocation reporting and SHALL NOT deliberately truncate a selected count to make a denser draw fit.

The app SHALL set the group's depth-storage low watermark to the same constant that sizes its launch batch, the most depths one press can create (every parameter carrying a depth for every source), so that the framework's own low-water request, made at every allocation on the audio thread and provisioned at the next message tick, keeps available storage above one press before the next tick's presses; and a patch SHALL get its own storage before it applies, at startup and running (the framework's requirement). Under that, a press SHALL NOT draw fewer routes than it drew, and a patch SHALL NOT open with a depth missing, through any path a player reaches: a page press after a drill session that has grown live depths past the launch storage, a relaunch or session restore that opens a patch saved from such a session, a Load of it while running, or a press in the same tick as a patch that fits.

A parameter the coverage draw leaves unselected SHALL carry no modulation depth and SHALL therefore show no modulation badge, so that a randomized bank reads as a set of deliberate choices rather than as everything touched at once. Randomize Page SHALL keep the zero floor at every level, because its contract is to randomize exactly what is displayed and a floor is not part of that.

#### Scenario: Some parameters come out of a page randomize untouched
- **WHEN** Randomize All is pressed while a parameter page is active
- **THEN** every target the coverage draw left unselected carries no modulation depth, and every selected target carries two sources when the scripted source-count draw is two
- Check: `app/FroggersModulationTests.cpp`, `quartile_controls_target_coverage_not_sources_per_target`

#### Scenario: A drilled-in Randomize All always moves something
- **WHEN** Randomize All is pressed while a modulation detail grid is active and a source is connected
- **THEN** the selected parameter carries at least one source, on every press
- Check: `app/FroggersModulationTests.cpp`, `randomize_all_coverage_respects_every_drill_level_and_cap`

#### Scenario: A drilled-in Randomize Page keeps the zero floor
- **WHEN** Randomize Page is pressed while a modulation detail grid is active
- **THEN** the draw is geometric from zero: every source count from zero to fifteen is reachable, with no sources on about half of presses
- Check: `app/FroggersModulationTests.cpp`, `randomize_page_retains_geometric_counts_without_a_quartile_draw`

#### Scenario: Selected All depths follow the geometric magnitude law
- **WHEN** Randomize All selects a route for ordinary unheld scene writes
- **THEN** each scene pole independently requests magnitude 1, 1/2, 1/4, ... of full effective depth with probabilities 1/2, 1/4, 1/8, ... and a fair independent sign for bipolar targets
- **AND** changing the coverage quartile does not change that depth law, and conversion through the existing framework curve preserves those effective magnitudes rather than applying the curve twice
- Check: `app/FroggersModulationTests.cpp`, `geometric_depth_prefix_probabilities_signs_and_threshold_are_exact`; `app/FroggersModulationTests.cpp`, `geometric_all_writes_independent_route_scene_and_kind_coordinates`

#### Scenario: One-way descendants take positive amounts only
- **WHEN** Randomize All reaches drilled one-way depths and their descendants
- **THEN** their requested magnitudes follow the same geometric law with positive sign only
- Check: `app/FroggersModulationTests.cpp`, `geometric_all_drilled_one_way_descendants_inherit_positive_only_depth_law`

#### Scenario: A held gesture keeps precedence over scene centers
- **WHEN** Randomize All selects routes while a gesture is held
- **THEN** the held gesture is armed instead of the scene centers being assigned
- Check: `app/FroggersModulationTests.cpp`, `randomize_all_does_not_override_a_held_gestures_scene_centers`

#### Scenario: Fifty re-rolls hold the working set a single re-roll needs
- **WHEN** the app is driven at its registered defaults and Randomize All is pressed fifty times at four blocks per press, pressing the densest coverage face on every third press and the sparsest on the rest
- **THEN** after every press the live local depth count equals the union of the routes assigned by this press and by the previous one, never an accumulation of unused draws
- **AND** every selected target carries a route from every connected source, so a dead draw cannot satisfy the bound, and a release that is skipped or delayed fails on the second sparse press
- Check: `app/FroggersAudioRoutingTests.cpp`, `randomize_storm_holds_its_depth_working_set`

#### Scenario: The release keeps what the roll is using and takes what it is not
- **WHEN** one modulation depth on a parameter carries a non-neutral value and another on the same parameter is left at its neutral default, and a randomize is pressed twenty-five times on a different bank
- **THEN** the depth carrying a value is still the same parameter afterwards, and the one left neutral has been collected
- **AND** both halves are asserted, so a release that stopped running fails on the neutral depth and a release whose gate loosened fails on the armed one
- **AND** the storm is scoped to a different bank than the armed depth, because a randomize covering that bank would re-roll the depth itself and say nothing about what the release may take
- Check: `app/FroggersAudioRoutingTests.cpp`'s `release_keeps_an_armed_depth_and_takes_a_neutral_one`. Passing; red with the release removed, on the neutral half.

#### Scenario: A page press after a long drill session draws whole
- **WHEN** the player drills into each parameter, presses Randomize All at level 1, opens each level-2 view and presses Randomize All there, and returns, until live depths exceed the launch storage, and then presses Randomize All on a parameter page
- **THEN** no parameter gets fewer routes than it drew
- Check: `app/FroggersAudioRoutingTests.cpp: page_randomize_reports_no_partial_draw_after_a_drill_session_grows_depths_past_launch_storage`; red at the framework's default watermark

#### Scenario: A relaunch opens a patch saved from that session whole
- **WHEN** a fresh instance starts on data paths whose last-opened patch was saved from the session above
- **THEN** every depth the patch carries is live before the first audio block
- Check: `app/FroggersAudioRoutingTests.cpp: a_relaunch_on_the_same_data_paths_opens_a_grown_patch_whole_before_the_first_block`

#### Scenario: A Load of that patch while running is whole immediately
- **WHEN** a running instance loads, or a host restores, the same patch
- **THEN** its storage is already provisioned before the load message is pushed, so every depth the patch carries is live on the same block that applies it, with no deferral
- Check: `app/FroggersAudioRoutingTests.cpp: a_running_load_of_a_grown_patch_applies_whole_with_storage_already_provisioned` (running Load); `app/vst/FroggersVstHostTests.cpp: state_information_restore_reopens_a_patch_grown_past_launch_storage_whole` (DAW restore)

#### Scenario: A press in the same tick as a patch that fits draws whole
- **WHEN** a patch that fits on its own is loaded in the same message tick as a Randomize All is pressed
- **THEN** the press draws whole and the patch applies
- Check: `app/FroggersAudioRoutingTests.cpp: a_small_patch_loaded_in_the_same_block_as_a_randomize_all_press_leaves_the_press_whole`

### Requirement: The encoder grid owns its own colour language

The encoder grid SHALL define its own colours, including the colour that marks
a cell unavailable, rather than drawing them from the runtime configuration
pages' palette.

The two are separate visual systems addressed to different readers. A
configuration page is a form, read as text against a panel. The encoder grid is
an instrument surface, read as a field of illuminated cells at a glance. A
colour that reads as correctly de-emphasised in one is not the colour that reads
that way in the other, and a shared constant would make one of them wrong to
serve consistency no viewer experiences.

Where the two SHOULD agree, that is a palette decision taken once for both and
applied deliberately — not an import added at whichever site was being edited
when the mismatch was noticed.

#### Scenario: A disabled cell is not bound to the page palette
- **WHEN** the configuration pages' disabled colours change
- **THEN** the encoder grid's disabled cell colour is unaffected

#### Scenario: Neither palette is the other's source
- **WHEN** either surface's disabled colour is chosen
- **THEN** it is chosen for that surface's own reading conditions

