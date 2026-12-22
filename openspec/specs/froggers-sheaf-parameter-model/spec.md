# froggers-sheaf-parameter-model Specification

## Purpose
Monophonic Sheaf parameter/bank model for Froggers: one sixteen-slot bank per Froggers page, fixed Crispy/Crunchy slots at indices 14/15, Shape controls registered as ordinary bank parameters, per-bank colors, Sheaf scene state, and a defined non-neutral initial patch — with Sheaf's `ParameterManager` as the sole parameter authority.
## Requirements
### Requirement: Monophonic Sheaf parameter model
All Froggers parameters SHALL be registered through Sheaf's `ParameterManager` into `ParameterGroup`s configured with `numVoices = 1`. Froggers value scaling SHALL be preserved for every ported parameter. No bespoke parameter, inventory, or randomization model SHALL be introduced beside Sheaf's.

#### Scenario: Groups are monophonic
- **WHEN** the app initializes its parameter groups
- **THEN** every group reports `numVoices == 1`
- **THEN** each encoder renders a single value ring rather than stacked per-voice arcs

#### Scenario: Single authority
- **WHEN** the app is inspected for parameter state
- **THEN** exactly one `ParameterManager` and one `BankSlot` exist
- **THEN** no parallel parameter table, page-state, or randomization mutator exists

### Requirement: One sixteen-slot bank per Froggers page

Each existing Froggers page SHALL become exactly one bank of sixteen parameter slots. Pages SHALL NOT be merged. A bank's own parameters SHALL occupy the leading slots; remaining parameter slots MAY be empty, or MAY hold additional named parameters where a bank's slate has been explicitly decided and expanded.

The Drive and Reverb scenarios carry edits beyond the slots this change moves, and they are declared here rather than left to a diff: each bank's count reads "fourteen parameters, complete" rather than leaving the earlier "not nine" phrasing implicit, Reverb's slot 8 and 9 follow the post-archive layout in which Mod is collapsed and Hold carries its own short name, Reverb's renamed slot 7 takes the short name `Dens` on the same rule its neighbours follow -- the word truncated, as `Diffusion` gave `Diff` and `Damping` gives `Damp` -- and Drive's slot 9 description is corrected. That last one is a finding, not a tidy-up: the promoted text describes slot 9 in terms the shipped code does not match, and a specification records what the system does.

Every promoted clause this requirement does not carry forward word for word is named below. The list is checked mechanically: a clause dropped without appearing here fails the build, and an entry here that matches no dropped clause fails it too, so neither the omission nor the stale declaration can sit reading as deliberate.

<!-- RESTATES-EXCEPT
slot 9 is Feedback Drive
  keeps: cannot sustain itself without input
slot 10 is Feedback Tone
  keeps: one-pole lowpass
slot 12 is Ping-pong
  keeps: the repeats of a single input alternate left, right, left
the cross-feed weight Ping-pong sets
  keeps: stays within 0 to 1 inclusive at every knob position
slot 13 is Crush
  keeps: slot 13 is Crush (short name `Crsh`)
-->

Feedback tone and Crush move from the feedback path onto the delayed sound, Feedback drive also drives what is heard, and
Ping-pong's second repeat reaches the right at full level (delay-knobs-do-what-they-say).

#### Scenario: Page identity is preserved
- **WHEN** the banks are enumerated
- **THEN** there is one bank per original Froggers page
- **THEN** each bank contains that page's parameters and no other page's

#### Scenario: Sparse banks are valid
- **WHEN** a bank has fewer parameters than available slots
- **THEN** the unused slots render as empty
- **THEN** the occupied slots keep their positions rather than being renumbered

#### Scenario: The Audio bank holds fourteen parameters, complete
- **WHEN** the Audio bank is enumerated
- **THEN** it holds fourteen named parameters at slot indices 0 through 13, not nine
- **THEN** slots 0-8 are unchanged from the Audio bank's existing nine parameters, without every one of
  the nine necessarily originating as a page row
- **THEN** three of the original nine are the VCO Shape controls rather than page rows
- **THEN** slots 9 through 11 are Ring Mod (short names `RM1`, `RM2`, `RM3`), one per VCO — each VCO's own
  ring modulator carrying an internal carrier generated inside that VCO's own ring-mod stage, never a
  signal from another VCO
- **THEN** each Ring Mod knob's resolved value sets its own VCO's internal carrier frequency across an
  audio-rate range, mapped the same exponential way the Audio bank's existing pitch knobs already map
  pitch, and each VCO's own signal is multiplied by its own carrier's output
- **THEN** the bottom of each Ring Mod knob's travel is a true zero position, gating that VCO's ring-mod
  amount to exactly zero and ramping smoothly out of it, so the knob is continuous and the VCO can be heard
  unmodulated, per the shared ramp the `froggers-vco-topology` delta requires
- **THEN** each Ring Mod knob defaults to a position at or below that zero floor, so the instrument at its
  defaults sounds exactly as it did before Ring Mod existed
- **THEN** slot 13 stays the VCO Balance knob and slot 12, which held PM Rate, becomes the second axis of
  the same control (`Balance Y`, short name `BalY`, default 0.5, at slot 12; `Balance X`, short name
  `BalX`, default 0.5, at slot 13; the names `PM rate` and `VCO balance` no longer exist): a two-knob
  balance over VCO1, VCO2 and VCO3 after the Logic ES2 Triangle, whose two knobs are the X/Y of a point in
  a triangle with the VCOs at its corners; the knobs' centre gives equal thirds, each side crossfades two
  VCOs with the third silent, each corner plays one VCO alone, the weights sum to 1 and each lies in 0 to
  1 inclusive with no floor; the weights are `w3 = y^log2(3)`, `w1 = (1 - w3)(1 - x)`, `w2 = (1 - w3) x`
  with `y` Balance Y and `x` Balance X
- **THEN** there is no phase-modulation rate parameter: phase modulation runs at one fixed rate (2 Hz) set by no
  knob, and the per-VCO phase-modulation depth knobs alone set and remove it

#### Scenario: The Envelope bank holds fourteen parameters in interleaved ADSR order
- **WHEN** the Envelope bank is enumerated
- **THEN** it holds fourteen named parameters at slot indices 0 through 13, not nine
- **THEN** slots 0-3 are Attack VCO1, Decay VCO1, Sustain VCO1, Release VCO1 (short names A1, D1, S1, R1)
- **THEN** slots 4-7 are Attack VCO2, Decay VCO2, Sustain VCO2, Release VCO2 (short names A2, D2, S2, R2)
- **THEN** slots 8-11 are Attack VCO3, Decay VCO3, Sustain VCO3, Release VCO3 (short names A3, D3, S3, R3)
- **THEN** slot 12 is Curve, applying to all three voices' Attack/Decay/Release ramp shape
- **THEN** slot 13 is Grace, a minimum Hold duration so a short gate cannot clip a note before its
  envelope completes Attack and Decay
- **THEN** each voice's Attack ramps to a peak, Decay then falls from that peak to the voice's own
  Sustain target level, and Hold sustains at that level exactly as it does today

#### Scenario: The Filter bank holds fourteen parameters, grouped by stage

- **WHEN** the Filter bank is enumerated
- **THEN** it holds fourteen named parameters at slot indices 0 through 13, grouped by the stage they
  belong to, each saved value applied by parameter name as the "Saved patches survive the regrouping"
  scenario of `froggers-app-surface-layout` states, and the slot order is the main filter at slots 0-4 (Cutoff 1, Res 1, Morph 1, Keytrk 1,
  Mix 1), the comb at slots 5-9 (labels Comb delay, Comb tune, Comb FB, Comb LP, Comb drive; slots 5 and 7 are stored as `Comb offset` and `Comb feedback`) and the peak/notch
  stage at slots 10-13 (Cutoff 2, Res 2, Morph 2, Mix 2); the labels equal the stored names except in slots 5 and 7, and the short names are
  `Cut1`, `Res1`, `Mrph1`, `Key1`, `Mix1`, `CmbDly`, `CmbTun`, `CmbFb`, `CmbLP`, `CmbDrv`, `Cut2`, `Res2`, `Mrph2`, `Mix2`
- **THEN** the main filter stage holds five parameters: cutoff, resonance, a low-pass to band-pass to
  high-pass blend, key tracking and a dry-to-filtered mix; the filter is one `synth::ClassicStateVariableFilter`
  and its cutoff is the one key-tracking construct's output (see the key-tracking requirement below)
- **THEN** the comb stage holds five parameters: Comb delay (`CmbDly`, stored `Comb offset`), a key-tracked tune (`CmbTun`), Comb FB
  (`CmbFb`, stored `Comb feedback`), Comb LP (`CmbLP`), and Comb drive (`CmbDrv`) — a saturation-depth control whose drive factor
  multiplies the in-loop saturator's input while the same factor divides its output, so the loop's
  small-signal gain is unity at every setting, the fed-back term never exceeds the delayed signal it is
  computed from, and the loop's decay argument is preserved at every drive
- **THEN** the resonant peak/notch stage holds four parameters: frequency, resonance, a peak-to-notch blend
  and a dry-to-filtered mix; the filter is a second instance of the same `synth::ClassicStateVariableFilter`
  class the main filter uses
- **THEN** no parameter named Topology, Comb/Peak, Scoop mix, Scoop freq, Scoop width, Scoop depth or Peak
  gain exists, and the names are the ones the change's design.md parameter table lists: `Comb offset`, `Comb feedback`, `Comb LP` and `Comb drive` keep their stored
  names because their meaning is unchanged (the first two display as `Comb delay` and `Comb FB`), every other Filter parameter
  carries a new name
- **THEN** the bank's Crispy and the global Crunchy keep slots 14 and 15

#### Scenario: An old patch restores Comb offset and Comb feedback, and its old Comb delay value sets nothing

- **WHEN** a patch saved before this change, holding `Filter Comb offset`, `Filter Comb feedback` and `Filter Comb delay` (the former tune knob) values, is loaded
- **THEN** `Comb offset` and `Comb feedback` hold the saved values, and the `Filter Comb delay` value sets no parameter, `Comb tune` staying at its registered default
- Check: not yet delivered; execution task E4 adds the case; its liveness control is the same patch with the `Filter Comb offset` value changed, which must change slot 5.

#### Scenario: The Drive bank holds fourteen parameters, complete

- **WHEN** the Drive bank is enumerated
- **THEN** it holds fourteen named parameters at slot indices 0 through 13
- **THEN** slot 0 is Wet/Dry (short name `Wet`), the page's master, and slot 1 is Gain (short name `Gain`), the polynomial waveshaper's own input gain
- **THEN** slots 2-8 carry the remaining seven of the bank's original nine parameters, in their established order
- **THEN** slot 9 is Anti-Alias Brightness (short name `ABrt`), crossfading a clean oversampled shaper path against the grittier path that shipped before it
- **THEN** slot 10 is Feedback (short name `Fb`), the amount of the folder's own output returned to the folder's own input, one oversampled sample later — not to the whole shaping stage, because a loop around the stage oscillates from knob 0.15 upward once Gain leaves its default while the folder leg alone holds a flat, Gain-independent onset. It replaces Link, whose coupling of the Gain knob into the Shape stage's coefficients was measured bit-identical across its whole range at Gain 0 (-240 dB) and otherwise moved the same spectral tilt Fold and Tone already move. Research found no precedent for a fixed, single-purpose control whose only job is coupling one stage's resolved value into another stage's coefficients; the nearest idiom is a macro assignment, which is conventionally user-assignable. `SetLink`, the `link` field and the tests pinning them are deleted with it. The coupling term itself is NOT deleted: `PolynomialDrive::SetCoefs` keeps it at the weight Link's own default carried, as a named constant rather than a knob, so removing the control does not change the voice at that default. The operator holds no stored patches (2026-09-11), so no saved sound keys on the replaced slot
- **THEN** Feedback is a page parameter like any other and carries modulation depths against every registered source, requiring no source of its own — the bank's fixed sixteen physical positions cap the slate at fifteen sources, which it already holds
- **THEN** slot 11 is Fold (short name `Fold`), the drive INTO a fixed sine-folder, so that fold depth rises monotonically across the travel rather than moving against the folder's own small-signal gain
- **THEN** slot 12 is Tone (short name `Tone`), a post-chain one-pole lowpass applied after every other Drive stage
- **THEN** slot 13 is Symmetry (short name `Sym`), a bipolar offset injected at the folder's own input in phase units, bounded to ±0.02 cycles with a centred default, anchored so that silence-in still produces silence-out — the anchor applying to the fed-back value as well as the output, which is what makes silence an exact fixed point of the feedback recursion at every Symmetry setting. It replaces Bias, whose offset was cancelled again before the folder could see it and which measured inert at the default patch

#### Scenario: The Delay bank holds fourteen parameters, complete
- **WHEN** the Delay bank is enumerated
- **THEN** it holds fourteen named parameters at slot indices 0 through 13, not nine
- **THEN** slot 0 is Wet/dry (short name `Wet`), named exactly as the Reverb bank names its own,
  and slot 1 is Send, the page's feed into its wet path
- **THEN** slots 2-5, 7 and 8 carry six of the bank's original nine parameters, in their established order
- **THEN** slot 6 is Shift (short name `Shft`, default 0), the amount of the repeat that is pitch-shifted
- **THEN** slot 9 is Feedback Drive (short name `FbDr`). Inside the loop, at and below its centre default, it is a pre-gain
  applied to the input of the feedback loop's own in-loop saturator, never to that saturator's output. Above the centre it
  raises that pre-gain only while Feedback, the pre-gain and Shift's peak gain together stay at or below 0.98, the cap
  Feedback itself carries; any travel left past that point moves the saturator's curve toward a hard clip, at most halfway
  there, so with Freeze at 0 the loop cannot sustain itself without input. Above the centre it also drives the wet output,
  after the loop's write, so the first repeat carries it at any Feedback
- **THEN** slot 10 is Feedback Tone (short name `FbTn`), a one-pole lowpass on the delayed sound, ahead of both the wet
  output and the in-loop saturator, so every repeat carries it, the first included, and each pass compounds it
- **THEN** slot 11 is Harmony (short name `Harm`, default 0.5), the ratio Shift raises the repeat by
- **THEN** no parameter named Mod depth or Mod rate exists in this bank
- **THEN** slot 4 is Spread (short name `Sprd`, default at its centre), bipolar: at the centre both channels read at
  the Delay time; below it the right channel reads later, so the image leans left, and above it the left channel reads
  later, so it leans right. The later channel's extra time is the distance from the centre, as a fraction of half the
  travel, times 0.35 of the Delay time, never reaching past the forward reach
- **THEN** slot 12 is Ping-pong (short name `PONG`, default 0). At 0 each line feeds only itself. Raising it sends the left
  line's repeat into the right line at full level and the right line's back into the left at Feedback's level, and keeps
  the fresh input off the right line; at its top the repeats of a single input alternate left, right, left
- **THEN** the crossing weight Ping-pong sets stays within 0 to 1 inclusive at every knob position, and no setting of it lets
  the loop return more than 0.98 of what entered it with Freeze at 0
- **THEN** the time offset Spread produces never lengthens a read tap beyond the delay's forward reach
- **THEN** slot 13 is Crush (short name `Crsh`), a sample-rate reducer on the delayed sound, ahead of both the wet output and
  the feedback path, so every repeat carries it, the first included, and the dry signal never does
- Check: `app/FroggersDspParityTests.cpp`, `delay_spread_delays_the_side_its_knob_turns_away_from`, `delay_ping_pong_alternates_repeats_at_its_top`, and the capacity tests named under "Reverse blend reads only audio the line still holds" and in the delay capacity checkers.

#### Scenario: The Reverb bank holds fourteen parameters, complete

- **WHEN** the Reverb bank is enumerated
- **THEN** it holds fourteen named parameters at slot indices 0 through 13
- **THEN** slot 0 is Wet/dry (short name `Wet`) and slot 1 is Send, the page's feed into its tank
- **THEN** slots 2-6 carry Room size, Decay, Pre-delay, Damping and Stereo width, with Damping running one filter per tank line so that damping the tail does not also collapse the stereo image, and Stereo width driving the tank's mid/side output scaling
- **THEN** the tank's L/R cross-feed is a fixed coupling rather than a control, held at the weight the removed Diffusion knob's registered default carried, so retiring that knob does not change the tank at its default
- **THEN** slot 7 is Density (short name `Dens`), the tank's initial echo density, produced by a cascade of allpass sections rather than by cross-feeding the tank's two lines
- Check: DELIVERED for the three clauses above. Slot 7 is Density driving an allpass cascade on the tank's input; the tank's cross-feed is a fixed coupling at the weight the retired knob's default carried; and Damping runs one filter per tank line. They are backed by `reverb_process_reproduces_its_captured_output_exactly`, `reverb_density_travel_raises_the_impulse_responses_echo_density` and `reverb_damping_filter_split_lowers_wet_leg_correlation_at_every_setting` in `app/FroggersDspParityTests.cpp`. The Density and Damping citations directly measure the clauses they back. The cross-feed citation is weaker: `reverb_process_reproduces_its_captured_output_exactly` is a byte-exact regression pin at three Density settings, not a case isolating the cross-feed weight, so it would catch a future regression but does not itself demonstrate the weight is fixed at 0.0 rather than knob-controlled. That structural fact is read directly from source instead: `app/dsp/Reverb.hpp`'s tank cross-wire calls `CrossFeedPair` with a literal zero weight, and the comment immediately above that call states this used to be a knob-controlled blend toward a half-and-half mix as the retired Diffusion knob rose, now fixed regardless of Density's setting. Driving the cross-feed from Stereo width was considered and dropped: no surveyed design ties the two, Dattorro's cross-feed being a fixed figure-eight with no knob and stereo coming from the output tap structure. The fixed-coupling clause follows the same rule this specification already applies to Link, whose coupling term was kept at its own default weight as a named constant when the knob was retired. Every other clause in this scenario describes the bank as it ships. This marker is written because the clauses read identically whether the behaviour exists or is merely wanted, and the scenarios under this requirement carry no `Check:` line by the promoted spec's own convention — which leaves an undelivered clause here indistinguishable from a delivered one.
- **THEN** slot 8 is Mod (short name `Mod`), the collapsed modulation control, and slot 9 is Hold (short name `Hold`)
- **THEN** slot 10 is Tank Drive (short name `TkDv`), a pre-gain applied to the input of the tank feedback path's own in-loop saturator, never to that saturator's output
- **THEN** slot 11 is Grit (short name `Grit`), the tank feedback path routed through a bit-scramble stage ahead of that same in-loop saturator
- **THEN** slot 12 is Tilt (short name `Tilt`), a bipolar post-tank tone shave applied before the existing wet limiter
- **THEN** slot 13 is Tuned (short name `Tund`), the tank's own delay-line lengths driven directly by this parameter's resolved value, with no pitch tracker

### Requirement: Fixed global control slots
Bank slots SHALL be indexed from zero (`0..15`). In every bank, the local **Crispy** control SHALL occupy slot index **14** and the global **Crunchy** control SHALL occupy slot index **15**. These positions SHALL be identical across all banks and SHALL NOT change when the active bank changes. In this requirement "page" and "bank" mean the six pages and their banks; the LooP page has its own layout, defined by `froggers-loop-page`.

#### Scenario: Global controls never move
- **WHEN** the operator switches from one bank to another
- **THEN** Crispy remains at slot index 14
- **THEN** Crunchy remains at slot index 15

#### Scenario: Crunchy is one global control
- **WHEN** Crunchy is adjusted from any bank
- **THEN** the same single global value changes
- **THEN** no per-bank copy of Crunchy exists

### Requirement: Waveform Shape controls are ordinary bank slots
The three VCO waveform **Shape** controls SHALL be registered as ordinary parameters in the Audio bank, not as a separate global axis outside the grid.

#### Scenario: Shape appears on the grid
- **WHEN** the Audio bank is displayed
- **THEN** the three Shape controls occupy ordinary encoder slots
- **THEN** they are addressable, modulatable, and randomizable like any other parameter

### Requirement: Each bank carries its own color
Every bank SHALL have a distinct bank color. That color SHALL be realized by giving every one of that bank's parameters that color; declaring a color on the bank alone, without propagating it to the bank's parameters, SHALL NOT render anything. Because the global Crunchy control is a single shared parameter appearing in all six banks, it SHALL carry one fixed color rather than taking on each bank's color.

#### Scenario: Banks are visually distinguishable
- **WHEN** the operator switches banks
- **THEN** the encoder grid renders in that bank's distinct color
- **THEN** that color is present because it has been applied to every parameter in the bank, not merely declared on the bank

#### Scenario: Crunchy keeps one fixed color across banks
- **WHEN** the operator switches from one bank to another
- **THEN** the global Crunchy control's color does not change to match the newly active bank
- **THEN** Crunchy renders in its own fixed color in every bank

### Requirement: Global Crunchy is one shared parameter, not six copies
The global Crunchy control SHALL be a single shared parameter occupying slot index 15 in all six banks. It SHALL NOT be six independent per-bank copies.

#### Scenario: Adjusting Crunchy from any bank moves the same value
- **WHEN** Crunchy is adjusted while any bank is active
- **THEN** the same single underlying value changes
- **THEN** switching to a different bank shows that same changed value at slot index 15

#### Scenario: Crunchy is published once
- **WHEN** the app's published parameters are enumerated
- **THEN** Crunchy appears once, not once per bank
- **THEN** no per-bank Crunchy duplicate exists

#### Scenario: Drilling into Crunchy targets the same parameter from any bank
- **WHEN** the operator drills into Crunchy's modulation from any bank
- **THEN** the same single Crunchy parameter is the drill-in target
- **THEN** modulation applied from one bank's Crunchy cell affects the identical parameter reachable from every other bank

### Requirement: Scenes
The app SHALL support Sheaf scene state (scene selection and blend) through the Sheaf parameter model.

#### Scenario: Scene blend applies across banks
- **WHEN** the operator changes scene blend
- **THEN** parameter values interpolate between scene endpoints
- **THEN** the change is reflected on the rendered encoder rings

### Requirement: Defined initial patch
The app SHALL ship a defined initial patch: a small, enumerated set of parameters carries non-neutral starting values, and every other parameter starts at its ordinary default.

#### Scenario: Waveform Shape controls start at fixed points
- **WHEN** the app starts for the first time
- **THEN** the first oscillator's Shape control reads its minimum value
- **THEN** the second oscillator's Shape control reads its midpoint value
- **THEN** the third oscillator's Shape control reads its maximum value

#### Scenario: Cross-oscillator modulation depths are present at minimal depth
- **WHEN** the app starts for the first time
- **THEN** a defined set of cross-oscillator modulation depth assignments is already present
- **THEN** each of those assignments sits at the smallest non-zero depth available

#### Scenario: No other parameter departs from its ordinary default
- **WHEN** the app starts for the first time
- **THEN** every parameter outside the enumerated initial-patch set reads its ordinary default value

### Requirement: Bank-slate growth is safe for existing saved patches by construction
A patch saved before a bank's occupied parameter slots grow SHALL continue to load every parameter it
named at its own previously-saved value, whether that growth added new parameters or reassigned existing
parameters to different slot indices within the same bank. Parameter identity for the purpose of saving
and loading SHALL be the parameter's own name, never its bank-slot position, so that slot reassignment
cannot cause one parameter's stored value to be silently applied to a different parameter.

#### Scenario: Reordering an occupied bank's existing slots does not swap values
- **WHEN** a bank's existing named parameters are reassigned to different slot indices within that bank
- **THEN** a patch saved before the reassignment still applies each parameter's stored value to that same
  parameter, not to whatever parameter now occupies its old slot index

#### Scenario: A newly added parameter loads at its ordinary default from an older patch
- **WHEN** a patch saved before a bank gained a new parameter is loaded
- **THEN** the new parameter is not present in that patch's saved data
- **THEN** the new parameter reads its own ordinary default value, exactly as any other parameter absent
  from a loaded patch already does

#### Scenario: Modulation depth assignments follow their own source, not the target's slot
- **WHEN** a bank's target parameter is reassigned to a different slot index
- **THEN** any modulation depth already assigned to that parameter from a given source keeps that same
  source's assignment
- **THEN** this holds because modulation depth is stored per modulation-source index, not per target
  slot index

### Requirement: A newly exposed hardcoded value defaults to the value it replaces
A new parameter SHALL default to the value that was hardcoded before it existed, whenever that parameter's whole purpose is to expose an existing hardcoded literal, so that exposing the literal does not change how the instrument sounds at its own defaults. Where the value being replaced was derived from another parameter at runtime rather than fixed, the new parameter SHALL default to whatever that derivation produces at the other parameter's own default.

#### Scenario: An unlocked literal's default reproduces today's sound
- **WHEN** a parameter is added whose purpose is to expose a value that is hardcoded today
- **THEN** its default value maps to that same hardcoded value
- **THEN** the instrument at its defaults sounds exactly as it did before the parameter existed

#### Scenario: A value derived at runtime defaults to what that derivation produces
- **WHEN** a new parameter replaces a value that was previously computed from another parameter, so no fixed
  default reproduces the old behaviour across that other parameter's whole range
- **THEN** the new parameter defaults to the value that derivation produces at the other parameter's default
- **THEN** the tracking itself is not reproduced, which is the point of decoupling them

### Requirement: Envelope ramps complete in bounded time at every Curve setting
Every envelope stage SHALL complete within a small fixed multiple of its knob-mapped duration at every Curve setting including the maximum, at every supported sample rate. The Curve control SHALL shape a ramp's trajectory, never its reachability: no Curve value may reduce a ramp's per-sample progress below a fixed fraction of its linear step. At Curve's zero default the ramp SHALL be bit-identical to the linear ramp.

#### Scenario: Maximum Curve still completes
- **WHEN** any stage runs at the maximum Curve setting with any knob time, at any supported sample rate
- **THEN** it completes within the fixed multiple of the knob-mapped duration
- **THEN** the observed worst-case multiple is reported by the test that guards this, not assumed

#### Scenario: A pending release is never stranded
- **WHEN** a release is pending while Grace is active and the voice is in any stage, at any Curve setting including the maximum
- **THEN** the voice reaches Release within a bounded time: the bounded completion of its remaining Attack/Decay plus the Grace minimum-hold
- **THEN** Grace's minimum-hold guarantee is preserved unchanged — a short gate still completes Attack and Decay before Release begins (audit-corrected 2026-08-17: the first draft forced Release at Grace expiry from any stage, which would have clipped legitimate notes mid-attack during play, contradicting the approved Grace requirement; transport Stop's immediate release is specified in `froggers-transport-and-reset-controls`, not here)

### Requirement: A randomize draw lands the drawn value
A randomize operation on a parameter's value SHALL result in a commanded value equal to the drawn uniform value, regardless of any live modulation on the parameter at the instant of the draw. Repeated randomize operations SHALL NOT drift the commanded value toward either clamp: the landed values' distribution follows the draw, not the modulation.

#### Scenario: Randomize under audio-rate modulation stays uniform
- **WHEN** a parameter carries full-depth audio-rate modulation and is randomized many times
- **THEN** the commanded values' empirical distribution matches the draw distribution within tolerance
- **THEN** the fraction of draws landing exactly on a clamp boundary stays consistent with the draw, not with accumulation

### Requirement: A wet/dry control cannot remove the instrument

A control that crossfades a dry signal against a processed one SHALL NOT be able
to remove the dry signal entirely. The ceiling SHALL be applied to the mapped
mix value rather than to the knob's range, so the control keeps sweeping its
whole travel and only the value its top end maps to is bounded.

This holds for every such crossfade, not for whichever one was most recently
reported. At the Reverb bank's maximum the dry signal SHALL still make up at
least 30% of that stage's output. The Delay bank's Wet/dry is the same
expression and SHALL carry the same kind of ceiling.

A wet/dry control SHALL NOT attenuate the dry signal in exchange for a processed
signal that cannot exist. Its authority to remove dry signal SHALL scale with
how much signal reaches the processed path: where nothing feeds that path the
control SHALL have no effect, and it SHALL earn its full travel as the path
comes to hold signal. Authority SHALL follow the processed path's measured
level rather than the amount being fed into it, so that a path made loud by
feedback rather than by its feed still grants the control its travel.

Where the feed is switched fully off, the measurement's TARGET SHALL drop at
once rather than tracking the tail the path still holds. The measurement itself
SHALL settle at its ordinary release rate, so the audible result is a fade of
about 100ms rather than a cut. The discontinuity belongs in the target, not in
the output.

Scope of the Filter page's mixes (approved by Diego 2026-11-14): the Filter page's two dry-to-filtered mixes are not crossfades of the instrument against a separate processed signal. The wet leg of each is the instrument itself, filtered, so it counts as the instrument; at the top of such a mix's travel the instrument is still present, as the filtered signal, and neither mix carries a floor. What could silence that wet leg is a filter setting, which the checks of the Filter page's resonance and level requirements cover. Every other crossfade keeps the whole requirement above.

#### Scenario: Full wet still passes dry signal
- **WHEN** the Reverb Wet/dry control is at its maximum
- **THEN** the dry signal's contribution to this stage's output is at least 30%

#### Scenario: The control keeps its full travel
- **WHEN** the Reverb Wet/dry control is swept from minimum to maximum
- **THEN** the resulting mix rises across the whole sweep, reaching its ceiling
  only at the top

#### Scenario: The wettest setting is still audible
- **WHEN** a wet/dry control is at its maximum and its processed path is fed
- **THEN** the output still carries dry signal

#### Scenario: An unfed processed path makes the control inert
- **WHEN** the Delay bank's Send is at zero and Wet/dry is swept to maximum
- **THEN** the output is the dry signal and does not fall silent

#### Scenario: A loud echo earns the control its travel
- **WHEN** the Delay bank's Send is low, Feedback is high, and the echo is loud
- **AND** Wet/dry is at maximum
- **THEN** the control removes dry signal in proportion to that echo, not to Send

#### Scenario: Switching the feed off fades rather than tracking the tail
- **WHEN** Send is turned to zero while echoes are still sounding
- **THEN** the control's authority falls at its release rate rather than
  following the echoes' own decay
- **AND** the output settles to the dry signal

#### Scenario: The patch the instrument ships with stays audible
- **WHEN** the default patch is played with Wet/dry at maximum
- **THEN** the instrument is audible

#### Scenario: A Filter mix at its top passes the instrument filtered
- **WHEN** the main filter's Mix 1, or the peak/notch stage's Mix 2, is at its maximum with the stage's filter at a setting that passes signal
- **THEN** the output of that stage is the filtered instrument, and the dry sample is replaced by it rather than removed
- Check: not yet delivered; execution task E4 adds a full-wet case (the instrument's output at Mix 1 = 1 and Mix 2 = 1 equals the filtered signal at an explicitly live setting).

### Requirement: The pitch range excludes the inaudible end

VCO pitch SHALL map its knob exponentially across a named range whose
ceiling stays in pitched, audible territory — high enough to clear the top
of the piano with headroom, low enough that no part of the knob's travel is
spent above what a listener can hear as a pitch. The floor is unchanged and
launch sits on it. The range has one named definition read by the pitch
mapping, so the ceiling cannot drift back by way of a repeated literal. The
filter-frequency ceilings deliberately keep the full audible span: a filter
opened entirely out of the way is intended behaviour, and their ranges are
not this requirement's.

#### Scenario: The top of the knob is a pitch, not a whistle

- **WHEN** any VCO pitch knob sits at the top of its travel
- **THEN** the oscillator's fundamental is a high but audibly pitched note,
  above the top of the piano yet far below the audibility limit

#### Scenario: The launch chord is preserved

- **WHEN** the instrument launches with the default patch
- **THEN** the three oscillators sound the same fundamentals as before the
  ceiling moved, because the stored defaults are recomputed for the new
  range, and the checks that pin those fundamentals in the audio pass
  unchanged

#### Scenario: One definition of the pitch range

- **WHEN** the pitch range is changed in a future edit
- **THEN** the mapping and every check that pins it move together, because
  all read the same named constants

### Requirement: The damping range excludes the inaudible end

The Reverb bank's Damping control SHALL map geometrically onto the damping
filter's coefficient, with a floor high enough that its darkest setting still
passes audible content.

Turning the control UP SHALL darken the tail: the control's top end maps to the
smallest coefficient, and a smaller coefficient is a lower cutoff.

The floor exists because randomization draws each parameter uniformly across its
travel. Under a geometric mapping, half of all draws land below the range's
geometric mean, so a floor an order of magnitude below audibility makes half of
every randomized reverb a tail with nothing left in its top. The floor SHALL be
chosen so that the geometric mean of the range is a cutoff that still reads as a
reverb tail rather than as mud.

#### Scenario: The darkest setting still passes audible content

- **WHEN** the Damping control is at its maximum
- **THEN** the damping filter's cutoff is above 100 Hz at a 48 kHz sample rate

#### Scenario: Up is darker

- **WHEN** the Damping control is raised
- **THEN** the damping filter's coefficient falls, and its cutoff with it

#### Scenario: The mapping is geometric across its whole travel

- **WHEN** the Damping control is at its midpoint
- **THEN** the resulting coefficient is the geometric mean of the coefficients
  at the control's two ends

### Requirement: Tone controls share one range, and it excludes the inaudible end

The Drive bank's Tone and the Delay bank's Feedback tone SHALL map geometrically
onto the one-pole coefficient of the filter each closes, with a floor high
enough that the darkest setting is still a tone rather than a mute.

Both SHALL resolve their coefficient through ONE shared mapping rather than each
computing the range. They are the same control in two positions — a post-stage
low-pass whose knob top is exact bypass — so two expressions of the range would
be two things to keep in agreement by hand. The Reverb bank's damping filter
SHALL NOT share it: its range is narrower and its knob inverted, because it
darkens a tail rather than shaping a signal and never fully opens.

Turning the control DOWN SHALL darken the driven signal: the control's bottom
end maps to the smallest coefficient, and a smaller coefficient is a lower
cutoff. At the control's top the coefficient SHALL be exactly 1, which makes the
stage an exact identity, so an untouched Tone control removes nothing.

The floor exists for the same reason the Reverb bank's damping floor does:
randomization draws each parameter uniformly across its travel, and under a
geometric mapping half of all draws land below the range's geometric mean. A
floor an order of magnitude below anything musical therefore spends most of the
control's travel, and most randomized patches, behind a filter that removes the
signal rather than shaping it. The floor SHALL be chosen so that the geometric
mean of the range is a cutoff a driven signal can still be heard through.

The coefficient SHALL be corrected for the engine's sample rate, so a knob position is one cutoff in hertz at every rate,
equal to the one the mapping gives at 48 kHz. Every sample-rate reducer -- Crush, SRR 1 and SRR 2 -- SHALL be corrected the
same way, so a knob position is one hold rate in hertz, and SHALL stay an exact bypass at 0.

<!-- RESTATES-EXCEPT
either tone control is at its midpoint
  keeps: either tone control is at its midpoint
-->

#### Scenario: A knob position sounds the same at every engine rate

- **WHEN** Feedback tone, the Drive Tone, Crush, SRR 1 and SRR 2 are each set to 0.25, 0.5, 0.75 and their strongest end at
  engine rates of 44.1, 48, 96 and 192 kHz
- **THEN** each tone's cutoff and each reducer's hold rate in hertz is within 1 % of its value at 48 kHz wherever that hold
  rate is below the engine rate
- **AND** the same comparison on a copy without the correction differs by a factor of about 4 between 48 and 192 kHz
- Check: `app/FroggersDspParityTests.cpp`, `tone_and_rate_reducers_hold_their_hertz_at_every_engine_rate`. The app hands over its engine rate:
  `app/FroggersAudioRoutingTests.cpp`, `tone_and_rate_reducers_are_converted_to_the_engine_rate`.

#### Scenario: The darkest setting is still a tone

- **WHEN** either tone control is at its minimum
- **THEN** the resulting cutoff is above 500 Hz at a 48 kHz sample rate

#### Scenario: An untouched control removes nothing

- **WHEN** either tone control is at its default, fully open
- **THEN** the coefficient is exactly 1 and the stage passes its input unchanged

#### Scenario: The mapping is geometric across its whole travel

- **WHEN** either tone control is at its midpoint at a 48 kHz sample rate
- **THEN** the resulting coefficient is the geometric mean of the coefficients
  at that control's two ends

#### Scenario: Down is darker

- **WHEN** either tone control is lowered
- **THEN** the coefficient falls, and its cutoff with it

#### Scenario: The two controls agree by construction

- **WHEN** the Drive Tone and the Delay Feedback tone are set to the same knob
  position, anywhere across the travel
- **THEN** they resolve to the same coefficient, because they read the same
  mapping rather than each computing the range

### Requirement: Comb knob travel is spent on audible change

The comb feedback knob SHALL spend its travel on audible change rather than crowding it into one end. Comb feedback maps each
half of its bipolar travel so the feedback gap falls geometrically — equal
knob steps multiply the loop's ring time by equal ratios — with the center
still exactly zero and the rails still exactly the loop's maximum magnitude.
Launch, Reset All, and New agree with each other through
the one shared mapping. Comb feedback SHALL default to its center — the
zero-feedback point of its bipolar travel — so the comb does not ring at startup.

<!-- RESTATES-EXCEPT
including the floored comb bed
  keeps: all three present the same knob values and the same output
-->

#### Scenario: Feedback travel is log-linear in ring time

- **WHEN** the comb feedback knob moves outward from center in equal steps
  on either half, with the loop fed then silenced at each step
- **THEN** the measured ring times form equal ratios step to step, within
  tolerance
- **THEN** the center still produces zero feedback and each rail still
  produces the loop's maximum magnitude, numerically identical to before

#### Scenario: Launch, Reset All, and New stay in agreement

- **WHEN** the instrument launches with the default patch, and the state is
  also reached through Reset All and through New
- **THEN** all three present the same knob values and the same output,
  because all three read the one shared mapping

### Requirement: The signal is not folded to mono before it reaches the device

The delay and reverb stages SHALL carry their stereo pairs to the output rather
than summing them mid-chain. Folding to a single channel SHALL happen at the
output, and only where the device itself is mono.

Both stages already compute a stereo pair internally. A stage that computes a
pair and sums it on the next line spends the work and discards the result, and
it renders every control downstream of the sum unable to affect the output.

A control named for a stereo property SHALL be able to change the output. Where
a Width control's effect cancels exactly in a sum, the sum is the defect, not
the control.

#### Scenario: A stereo device receives a stereo image
- **WHEN** the host offers two or more output channels and a Width control is
  away from its centre
- **THEN** the two channels differ

#### Scenario: The Reverb Width control changes the output
- **WHEN** the Reverb bank's Width is swept
- **THEN** the output changes

#### Scenario: The Delay Spread control changes the output
- **WHEN** the Delay bank's Spread is swept
- **THEN** the output changes

### Requirement: A Drive page control's travel spends itself where the control is heard

WHEN a Drive page control is mapped from its knob to the coefficient it drives, THE application SHALL choose the mapping so that comparable knob movements produce comparable audible changes across the control's travel, measured against the band the instrument actually produces rather than against the coefficient's own arithmetic range, and SHALL place the control's floor where it begins to act rather than below it: no more than a hundredth of a control's travel may be indistinguishable from its floor, judged on magnitude spectra so that inaudible phase rotation is not counted as an effect. A control whose stated job is inaudible across most of its travel SHALL be re-mapped, re-defaulted, or re-named to say what it does. Two controls on this page are held to this: the Blend stage's Phase allpass, whose audible effect exists only through how the rotated wet signal sums with the dry path, and the anti-alias control, which SHALL reject aliasing measurably across its travel rather than carry a name its filter cannot deliver.

#### Scenario: Phase moves the blend across its whole travel

- **WHEN** a 220 Hz tone is driven with Drive at 0.5 and Blend at 0.25, and Phase is swept from 0 to 1
- **THEN** the output level changes progressively across the sweep rather than only in its last tenth
- Check: `app/FroggersDspParityTests.cpp`, `drive_phase_sweep_moves_output_meaningfully_across_each_quarter_of_travel`, the Phase-travel case.

#### Scenario: The anti-alias control rejects aliasing

- **WHEN** a tone whose harmonics fold is driven hard, and the anti-alias control is swept from end to end
- **THEN** the loudest inharmonic partial, measured against the fundamental, falls monotonically by at least 15 dB across the sweep
- **AND** the in-band level moves by no more than 3 dB between the ends, so the sweep trades grit for cleanliness rather than trading tone for tone
- **AND** the test tone SHALL NOT divide the sample rate, and SHALL sit inside the range the chosen oversampling factor serves: at a tone dividing the sample rate every fold-image lands on a bin a genuine harmonic occupies, so no measurement can separate them, and above roughly 2 kHz the harmonics that matter have passed the 4x domain's own Nyquist where no decimation filter reaches them
- Check: `app/FroggersDspParityTests.cpp`, `drive_anti_alias_crossfade_falls_monotonically_and_the_old_one_pole_barely_moved_it`, the alias-sweep case, at 1487 Hz, read through a Hann-windowed bin measurement — measured 23.3 dB of travel with the in-band level moving 2.46 dB.

#### Scenario: A quantized control spends no travel on steps that do nothing

- **WHEN** the Bit depth control is swept from its floor
- **THEN** the first hundredth of its travel already scrambles a number of bits an operator can hear, rather than the first fifth resting on counts that are inaudible
- Check: `app/FroggersDspParityTests.cpp`, `drive_bit_depth_first_audible_knob_value_falls_from_0_19_to_a_hundredth`, the knob-threshold case.

#### Scenario: The knob's default reproduces what shipped before it

- **WHEN** the anti-alias control sits at its default
- **THEN** the path is bit-identical to the 2x one-pole oversampler that shipped before this control existed
- Check: `app/FroggersDspParityTests.cpp`, `frog_block_default_knob_values_reproduce_original_output_exactly`, which drives the whole chain at its registered defaults and compares against the pre-existing path. The oversampler parity pin alone does not prove this: it pins the 2x unit's own behaviour, not that the knob's default selects it.

#### Scenario: A control that is inert at a default is documented as such

- **WHEN** Symmetry is read with the folder disengaged
- **THEN** Symmetry's effect on the output is more than 10 dB smaller than with the folder engaged, not bit-identical — the floor that keeps Fuzz from silencing the folder's leg entirely also keeps a small residual of Symmetry's own effect
- **AND** the manual names which control has to be moved for Symmetry to act
- Check: `app/FroggersDspParityTests.cpp`, `drive_symmetry_is_inert_when_the_folder_is_not_engaged`, which measures Symmetry's own audible effect through `ProcessDriveBank` with the folder fully engaged (Fuzz 0.0) against the same sweep with the folder floored to its minimum blend weight (Fuzz 1.0) — measured about 3 dB engaged against about -19 dB disengaged, a real but far smaller effect there, matching the manual's own statement of which control (Fuzz) has to move for Symmetry to act.

### Requirement: An insert effect page's master returns the dry signal at its floor

WHEN an insert effect page carries a wet/dry master, THAT control SHALL crossfade the page's output against its input using a POWER-COMPLEMENTARY law — the two legs' gains SHALL be `cos` and `sin` of a common angle, so that their squares sum to one — and SHALL return the input exactly, sample for sample, at its floor, and it SHALL be named as an effect pedal names it and placed first among that page's parameters. A linear crossfade SHALL NOT be used: it holds level only where its two legs are fully correlated, and no page's wet leg is. Both endpoints SHALL be exact by construction rather than by trusting the trigonometric functions, which do not land on zero at a right angle in single precision. Where a page's wet path is fed through a Send, the master SHALL NOT duck the dry signal in proportion to a wet path that Send has left empty, and that behaviour SHALL be one shared mechanism rather than one implementation per page.

This requirement does NOT ask a page's wet path to be transparent at rest. No page's wet path is: a reverb's wet path is a tank, a delay's is echoes, and a distortion's is a waveshaper. Reverb and Delay read as transparent at rest because their Sends default closed and their wet paths are empty, not because those paths are unity. The property the three pages genuinely share is the one stated above, and each of them meets it by construction of the crossfade.

A page's gain stage SHALL be named Gain and SHALL govern the stage it drives rather than the page as a whole, because a page's bit and rate manglers act at any level and are not gated by gain. Every insert effect page whose wet path is a send-and-return SHALL open with the same two controls in the same order — the master wet/dry first, that page's Send second. A page's wet control SHALL leave a floor of dry signal in place where fully replacing the source destroys what the page is processing, as it does for a reverb and a delay, and SHALL reach fully wet where replacing the source is a sound the page exists to make, as it is for a distortion; wherever that floor applies, both the code and the manual SHALL record why it is there.

#### Scenario: The master returns the dry signal exactly at its floor

- **WHEN** an insert effect page's wet/dry control sits at its floor
- **THEN** that page's output is its input, sample for sample
- Check: `app/FroggersDspParityTests.cpp`'s `drive_blend_phase_authored_zero_blend_is_exact_passthrough`, the dry-at-floor pin for the Drive page, which passes today at -240 dB; `app/dsp/Reverb.hpp`'s mix and `app/dsp/Delay.hpp`'s are the same crossfade expression.

#### Scenario: The master does not lose level partway through its travel

- **WHEN** an insert effect page's wet/dry master is swept from its floor to its top
- **THEN** the page's output level does not dip below its dry level by more than a small margin anywhere on that travel, rather than notching partway and recovering
- **AND** this holds across notes and across the page's own gain settings, not at one tested frequency
- Check: `app/FroggersDspParityTests.cpp`, `drive_blend_travel_holds_level_within_1_3_db_across_gain_and_frequency`, the Drive page's blend-travel case, which measures a worst dip of -1.21989 dB where the linear law it replaced measured -4.10 dB.

#### Scenario: A tone control's level change is documented rather than compensated

- **WHEN** a control that shapes a path's spectrum — a reverb's Damping, a delay's Feedback tone — is swept from end to end
- **THEN** the level it removes is whatever its filter removes, and the manual states both what the control darkens and that it quiets the path it shapes
- **AND** no makeup gain is applied to hide that change, because how much level a lowpass removes depends on where the signal's energy sits: Reverb's Damping costs 9.98 dB across its travel on broadband noise and 0.52 dB on a 110 Hz tone, so a static term set for either one is wrong for the other
- Check: `app/FroggersDspParityTests.cpp`'s `reverb_damping_darkens_and_quiets_the_tank_while_room_size_does_neither`, which pins both the monotone broadband attenuation and the monotone spectral tilt, and carries Room size over the same travel as its positive control.

#### Scenario: The gain stage makes distortion and the manglers do not need it

- **WHEN** Gain sits at its floor and the XOR, Bit depth or either rate reducer is raised
- **THEN** that stage is audible, because it acts on the signal at any gain
- **AND** with every stage at its floor, raising Gain alone is what introduces harmonic distortion
- Check: `app/FroggersDspParityTests.cpp`'s `drive_gain_makes_distortion_and_the_manglers_act_at_any_gain`, which measures XOR, Bit depth and both rate reducers against a bit-identical all-floor reference at Gain 0, and Gain's own THD rise with every mangler at its floor.

#### Scenario: A fed page's master does nothing until the page is fed

- **WHEN** the Delay bank's Send sits at zero and its wet/dry control is raised to its top
- **THEN** the output is the dry signal, neither ducked nor replaced
- **AND** the Reverb bank behaves identically, through the same shared mechanism rather than a second copy of it
- Check: `app/FroggersDspParityTests.cpp`'s `delay_wet_dry_leaves_dry_untouched_while_send_is_closed_and_moves_it_once_fed` pins the Delay bank's dry-until-fed behavior against the renamed control, and `reverb_wet_authority_tracks_whether_send_is_open_and_the_tank_is_fed` pins the identical `wetAuthority` mechanism for Reverb's Send.

#### Scenario: The master's position and name say what it does

- **WHEN** the Drive, Delay and Reverb banks are enumerated
- **THEN** each opens with its wet/dry master at slot 0, and each page that has a Send carries it at slot 1
- **AND** the Drive page's master is named Wet/Dry and its gain stage is named Gain
- Check: `app/check_docs_match_parameter_table.py`, which cross-checks the table against the manual and the quick dictionary.

#### Scenario: The default patch does not arrive wet

- **WHEN** the instrument is loaded with its own default patch
- **THEN** the Drive page's Wet/Dry sits at its registered default rather than at a value a slot-indexed overlay left behind
- Check: `app/FroggersModulationTests.cpp`'s `default_patch_gain_is_20_percent` and `default_patch_wet_dry_reads_its_own_registered_default`; the overlay is `ApplyDriveBankOverlay` (`app/FroggersModulation.hpp`), which addresses its target by slot number.

#### Scenario: A control's range reaches the effect it is named for

- **WHEN** a reverb's pre-delay control is swept from end to end
- **THEN** the tail's arrival moves by tens of milliseconds, far enough for a listener to hear the source and its tail as separate events
- **AND** no two adjacent knob positions produce identical output
- Check: `app/FroggersDspParityTests.cpp`'s `reverb_predelay_sweeps_tens_of_milliseconds_with_no_dead_adjacent_steps` and `reverb_predelay_floor_and_ceiling_match_derived_millisecond_range`. Written first against the 2.08 ms total sweep the samples-for-milliseconds range produced, where they failed.

### Requirement: A knob's travel moves the quantity it is named for

A control's travel SHALL move the quantity its name promises, rather than a correlated quantity that happens to change with it. Where a knob's mapping fuses two quantities that move in opposition, the fused pair SHALL be separated so that the named quantity rises monotonically across the travel.

#### Scenario: A fold control adds folds as it is turned up

- **WHEN** the Drive page's Fold is swept from its floor to its top with the page fully wet, Shape at its own registered default
- **THEN** fold depth increases across the travel, measured by a metric that does not saturate at the input level under test
- **AND** where the same sweep is non-monotonic at some other Shape setting, the manual or the check's own comment says so rather than leaving Fold's behaviour there unstated
- **AND** the set of sounds the control reaches is unchanged from before the fix, so no level reaches the crush stages that did not reach them before
- **AND** the knob's midpoint reproduces the shipped default bit-for-bit
- Check: `app/FroggersDspParityTests.cpp`, `frog_block_fold_density_rises_with_knob_through_the_production_router`, which drives `RouteDriveBank` at the bank's registered defaults and asserts the density ratio across the travel, carrying its own liveness control. The scenario names that operating point (Shape at its own default) deliberately: away from it the same measure is not monotonic, which the check's own header comment now states rather than leaving unstated. The reachable set and the bit-identical midpoint are pinned separately by `frog_block_fold_inverted_map_matches_original_within_two_ulp_at_every_mirrored_pair` and `frog_block_fold_inversion_bit_identical_to_original_at_dyadic_knobs`.

#### Scenario: A symmetry control skews the wave monotonically, in both directions

- **WHEN** the Drive page's Symmetry is swept from one end of its travel to the other with the folder engaged
- **THEN** the output's signed asymmetry moves monotonically in one direction across a clear majority of Gain, Fold, Shape and input-level combinations, rather than reversing near-universally the way the shipped control does
- **AND** the two halves of the travel skew the wave in opposite directions from a centred default
- **AND** the control is audible where the folder is engaged, against the same bar the inertness check uses
- **AND** the bound the control is given achieves that at a strictly higher rate than any wider bound, which is what the bound is chosen on
- **AND** the registered default sits at the centre of the travel, where the offset is exactly zero, so the page's default sound is the one that shipped before the control moved
- **AND** the minority of combinations where the statistic still backslides is recorded next to the check that measures it, rather than left unstated
- Check: `app/FroggersDspParityTests.cpp`, `drive_symmetry_signed_asymmetry_is_monotone_across_gain_shape_fold_and_amplitude`, which sweeps a signed second-harmonic statistic (not an energy ratio) across 180 Shape/Gain/Fold/amplitude cells at the +-0.02 bound — measured 154 of 180; `drive_symmetry_bound_is_the_widest_with_the_best_monotonicity` for the comparison the bound is chosen on, measuring 154 against 113 at +-0.06, 65 at +-0.125 and 31 at the superseded +-0.25; `drive_symmetry_energy_ratio_control_distinguishes_from_the_signed_check` as the positive control, proving the rig tells a signed statistic from an energy ratio apart on the same grid; `drive_symmetry_top_of_travel_does_not_read_weaker_than_its_floor` for the specific reversal the superseded control has and this design does not; and `drive_symmetry_registered_default_reproduces_no_offset` for the centred default.

Monotonicity at EVERY cell is deliberately not required, and an earlier version of this scenario did require it. No bound delivers it, and the cause is the one already traced for the withdrawn even-harmonic-energy criterion: `PolynomialDrive` supplies its own even harmonics whose ratio swings non-monotonically with Gain, so the output's even energy passes through a null wherever the polynomial opposes the folder. Removing that means changing the page's ported voice, which is a different change. Requiring it here would promote a requirement nothing satisfies — the failure the promotion rule exists to stop — so the scenario asserts the rate, and the bound comparison it is chosen on, both of which reproduce.

This scenario deliberately asserts a SIGNED quantity. An earlier version required even-harmonic ENERGY relative to odd to rise monotonically across the whole travel, and that is unmeetable by any design in this chain: `PolynomialDrive` supplies its own even harmonics whose ratio swings non-monotonically with Gain, so the output's even energy passes through a null wherever the polynomial's contribution opposes the folder's. Measured across 180 operating cells, no candidate parameterisation exceeds 103 of 180 on the energy criterion and several score worse than the shipped one. Only zeroing the polynomial's even-order coefficients satisfies it, which changes the page's ported voice and breaks its firmware-parity pin — a different change. The positive control for the replacement check is that zeroing, which moves the same measurement to 150 of 150 and so proves the rig can tell the two criteria apart.

### Requirement: No control is silently disabled by another

Where one control makes another inert, that SHALL be stated in the manual, and the inertness SHALL be pinned by a check carrying its own positive control. A knob that does nothing at some setting of another knob, with nothing saying so, is indistinguishable from a broken knob.

#### Scenario: Fold is inert at the top of Fuzz

- **WHEN** Fuzz sits at its maximum and Fold is swept across its whole travel
- **THEN** either the output moves, or the manual states that Fold does nothing there
- Check: `app/FroggersDspParityTests.cpp`, `drive_fold_moves_the_output_at_fuzz_maximum`, which sweeps Fold at Fuzz maximum through the production router and asserts the output moves. Its positive control is the behaviour it replaced: the linear blend multiplied the folder's leg by exactly zero there, so the same sweep measured bit-identical at -240 dB. The manual states which quantity moves at that setting: at Fuzz maximum Fold moves the balance between harmonics rather than density, against a total level that barely moves. It is not a spectral tilt — measured across a Gain by Shape grid there is no monotone slope, and which harmonic moves depends on Gain and Shape.

### Requirement: A crossfade between two signal paths holds its level

A control that crossfades two paths SHALL NOT lose level partway through its travel. Where the two paths are not fully correlated -- including where they differ only in group delay -- an equal-power law SHALL be used, or the paths SHALL be aligned so that a linear law holds.

The Filter page's dry-to-filtered mixes are the one exception: each is linear with no floor (proposal D-MIX, approved by Diego 2026-11-14), measured and reported by task M2 rather than held to the one-decibel bound of the scenario below.

#### Scenario: The anti-alias control does not dip mid-travel

- **WHEN** the Drive page's anti-alias control is swept end to end on a tone whose harmonics fold, with the bank's other parameters at their registered defaults
- **THEN** the output level does not dip below either endpoint by more than about 1 dB anywhere on that travel
- **AND** where the dip is larger at some other setting of Gain or Shape, the manual says so rather than leaving the control's behaviour there unstated
- **AND** alias reduction is distributed across the travel rather than concentrated in one quarter of it
- Check: `app/FroggersDspParityTests.cpp`, `drive_anti_alias_travel_does_not_dip_below_either_endpoint`, which sweeps the whole travel at five tones through `ProcessDriveBank` with Blend raised to 1.0 and the bank's other parameters at their registered defaults, and asserts the worst dip below the lower endpoint stays under 1 dB; and `drive_anti_alias_crossfade_falls_monotonically_and_the_old_one_pole_barely_moved_it` for the distribution of alias reduction across the travel. The scenario names that operating point deliberately. The bound is met there and is not claimed everywhere: away from those defaults the dip is larger at some Gain and Shape settings, which is what the second clause sends to the manual rather than leaving unstated.

### Requirement: A control's travel does not silently cost level

A control whose name promises emphasis, boost or gain SHALL NOT cost output level silently: where its travel costs level that cannot be removed without degrading the output, the cost SHALL be stated where the control is described, and SHALL be pinned by a check measuring it. A cost that CAN be removed without degrading the output is removed instead of documented.

#### Scenario: A resonance control's level cost is measured, stated, and pinned

- **WHEN** the main filter's resonance, and separately the peak/notch stage's resonance, is swept from its floor to its top through the whole filter chain at the bank's registered defaults
- **THEN** the level at the stage's own cutoff or centre frequency and the level at frequencies at least three octaves away are each recorded at every step, and the check asserts the relationships task M3 measures
- **AND** the manual and the quick dictionary each state what the control delivers at the output and what it costs
- Check: not yet delivered; measurement task M3 determines the figures and writes the assertions into this scenario before any execution task is dispatched, and execution task E4 adds the case; its liveness control is the same sweep with the filter's output scaled by a known factor, which must move every recorded level by exactly that factor.

### Requirement: A document describing a control states what the control does

Prose in the shipped manual SHALL describe the behaviour the code produces at the output, not the behaviour of a stage read in isolation, and SHALL NOT promise an endpoint the signal path does not reach.

#### Scenario: The manual's mix and blend endpoints match the DSP

- **WHEN** the manual's description of a dry-to-filtered mix or a blend control of the Filter page is read against the law the code applies
- **THEN** it does not describe an endpoint as reaching a state the law does not reach, including that at the top of its travel the dry signal is entirely replaced by the filtered one, because the mixes carry no floor
- Check: operator step. No automated gate reads manual prose against DSP behaviour: `app/check_docs_match_parameter_table.py` checks that every table entry exists, not what its sentence claims.

### Requirement: A gate asserting a claim resolves distinguishes evidence from coincidence

A build gate that fails when a prose claim names something that does not exist SHALL NOT accept a token as resolved merely because some unrelated file in the tree shares its name. A marker declaring a scenario not yet delivered SHALL be recognised by that gate rather than passing as an incidental resolution.

#### Scenario: A bare filename is not evidence that a named check exists

- **WHEN** a spec `Check:` line names a token that matches only a common basename appearing throughout the tree
- **THEN** the gate does not count that line as resolved
- **AND** a line declaring its scenario not yet delivered is counted as declared rather than resolved
- Check: `app/check_spec_checks_resolve.py`, run by the test target in `app/Makefile` as check-spec-checks-resolve. Its resolver is inverted: a token resolves only as an exact known test-case name or an exact repo-relative path that exists, and its declared-manual marker recognises the phrase not yet delivered beside none and operator step. The gate is its own check, and the change proved it red by breaking it once. What it still accepts is recorded in the script's own header rather than claimed closed: an indexed PATH counts as evidence, so a full-path citation of a document proves as little as a bare basename did. The delegated adversarial pass against the resolver is spent, run by a context that did not build it, and the two holes that defeated the gate's purpose are closed — a scenario retitled by one comma exempting every bullet under it from any check, and a case name appearing only in comment text being indexed as a real test. The rest are recorded there and left alone, because every gate has holes and a recorded hole is a finding rather than an instruction.

### Requirement: One mechanism carries one name across pages

A control name SHALL identify one mechanism across the whole instrument. Where two pages carry controls with the same name, those controls SHALL perform the same job, so that what a player learns on one page transfers to the next. Where two pages carry different mechanisms, those mechanisms SHALL carry different names.

A control named for a mechanism SHALL perform that mechanism. Diffusion means smearing a signal in time; a control that only cross-feeds two channels is not diffusion whatever the ported firmware called it.

<!-- RESTATES-EXCEPT
either page's Stereo width is swept from floor to top
  keeps: L/R correlation of that stage's wet signal falls monotonically
DELIVERED on both pages. Reverb's Stereo width drives one mechanism
  keeps: the tank's mid/side output scaling
-->

The Delay page's Stereo width is now Spread, bipolar, so its travel runs from the centre to each end (R1, R3); the Check
line names tests that were renamed or changed with it.

#### Scenario: Diffusion smears in time on every page that offers it

- **WHEN** a control named Diffusion is swept on any page
- **THEN** it smears transients in time through an allpass with a real per-section delay, rather than cross-feeding two channels
- Check: `app/FroggersDspParityTests.cpp`, `reverb_density_travel_raises_the_impulse_responses_echo_density`, which drives Density's travel and asserts the impulse response's normalised echo density rises across it, asserting in the same case that the response carries energy at Density's floor and that every section's configured delay exceeds one sample, so an unconfigured cascade acting as a phaser cannot pass. Both pages smear in time through the same cascade: the Delay bank's Diffusion drives it on the wet tap, Reverb's Density on the tank's input.

#### Scenario: A stereo-image control widens across its whole travel

- **WHEN** the Reverb page's Stereo width is swept from floor to top, or the Delay page's Spread from its centre to
  either end
- **THEN** L/R correlation of that stage's wet signal falls monotonically
- **AND** where the control drives more than one stereo mechanism, every mechanism it drives widens in the same direction across that travel
- Check: Reverb: `app/FroggersDspParityTests.cpp`, `reverb_density_correlation_travel_is_a_small_fraction_of_stereo_widths_live_monotonic_travel` and `reverb_damping_filter_split_lowers_wet_leg_correlation_at_every_setting`; Stereo width drives one mechanism, the tank's mid/side output scaling. Delay: Spread drives one mechanism, the later channel's read-time offset; Ping-pong, not Spread, drives the cross-feed. `stereo_delay_width_travel_decorrelates_at_every_hundredth_of_travel_at_feedback_zero` and `stereo_delay_spread_decorrelates_the_feedback_pair_across_its_travel` in the same file run Spread from its centre to each end.

#### Scenario: A control that colours says so

- **WHEN** Density is raised toward its top
- **THEN** the manual states that it trades smoothness for coloration, names the character that coloration has, and says roughly where on the travel it becomes audible
- Check: operator step. `app/FroggersDspParityTests.cpp`'s `reverb_density_travel_raises_the_impulse_responses_echo_density` measures the impulse response's normalised echo density rising across Density's travel -- 0.0514, 0.2342, 0.3403, 0.4132, 0.4782 over the grid {0.0, 0.25, 0.5, 0.75, 1.0} -- the figures the manual's sentence is read against; most of the rise happens between the first two points. The manual's Density entry (Reverb bank) now states plainly that raising Density trades smoothness for coloration -- "the early reflections lose their clean, sparse spacing and start to sound like short, quick repeats rather than a smooth wash" -- and roughly where on the travel that becomes audible -- "turning the knob through roughly its first quarter already makes the coloration clearly audible, and the rest of the travel adds progressively less on top of it" -- matching where the cited figures rise fastest. No automated gate reads manual prose against DSP behaviour: `app/check_docs_match_parameter_table.py` checks that every table entry exists, not what its sentence claims.

### Requirement: Curve morphs every envelope ramp from linear toward the analog family

The Envelope page's Curve control SHALL morph every Attack, Decay and Release ramp from a straight line at its floor toward the conventional analog family at its top: an attack that rises fast and flattens toward its target, and a decay or release that falls fast and lingers toward its target. The quantity the knob moves SHALL move evenly across its travel, and no Curve setting SHALL change whether or when a ramp completes beyond the bounded multiple the completion requirement already fixes.

#### Scenario: The top of Curve is the analog shape on every stage

- **WHEN** one voice runs Attack, Decay and Release at Curve's top with each stage set to the same linear duration
- **THEN** each stage completes more than a quarter of its travel in the first quarter of its duration
- **AND** each stage's progress per window never grows from one window to the next after the first by more than the float accumulator's quantisation where the floor engages (a tolerance of one part in a hundred thousand of the travel against a measured largest step of 1.5 parts in a million), so the ramp flattens toward its target
- Check: `app/FroggersDspParityTests.cpp`, `envelope_curve_top_is_the_analog_shape_on_every_stage`, which samples the envelope output every 10 ms on one voice at 48 kHz with 200 ms stages and Sustain 0.5 and asserts both relations per stage.

#### Scenario: The knob's travel moves the shape evenly

- **WHEN** Curve is set to 0, 0.25, 0.5, 0.75 and 1.0 in turn
- **THEN** each stage's fraction of travel completed at a quarter of its duration rises strictly from one setting to the next
- **AND** each quarter-turn of the knob moves that fraction by a comparable amount: the largest quarter-turn step is less than two and a half times the smallest (measured 1.44 to 1.47; a squared knob measures about five)
- Check: `app/FroggersDspParityTests.cpp`, `envelope_curve_top_is_the_analog_shape_on_every_stage`, whose knob sweep samples every hundredth of the knob on each stage and asserts the quarter-duration fraction rises strictly between adjacent hundredths, that no hundredth carries more than twice the even share of the fraction's travel, and the quarter-turn ratio at the five quarter points; NEW `compute_ramp_step_moves_the_blend_evenly_across_the_knob`, which asserts on the step function itself, across step magnitudes, remainings in both slope regimes and both directions, that progress is monotone in the blend at zero tolerance and that no hundredth carries more than twice the even share, so a band of the knob that reverses or freezes the shape cannot sit between sampled points; and `map_curve_is_the_identity_at_every_float_in_the_knob_range`, which asserts the knob maps onto the blend unchanged at every float from 0 to 1, about a billion of them, so no warp can hide between sampled points because none are skipped.

#### Scenario: Curve's floor is the straight ramp and its top still completes

- **WHEN** Curve sits at its floor
- **THEN** every ramp is bit-identical to the linear ramp
- **AND** at Curve's top every stage still completes within the completion requirement's bounded multiple, which this mechanism fixes at two and a half times the linear duration nominally, realised as no more than 2.75 once the float accumulator's step quantisation is counted (2.60 measured); the floor constant that sets it is pinned, so it cannot drift without the change that moves it saying so
- Check: `app/FroggersDspParityTests.cpp`, `compute_ramp_step_curve_zero_is_bit_identical_to_the_untouched_linear_path` and `compute_ramp_step_bounds_every_stage_duration_across_curve_and_knob_grid_at_multiple_sample_rates` (44.1, 48 and 96 kHz, Sustain 0.05, 0.5 and 0.95), which report the worst multiple observed; `compute_ramp_step_never_progresses_below_the_floor_at_any_curve`, which sweeps the step function itself at every hundredth of Curve and at the largest steps low sample rates produce, so the floor cannot be skipped in a band no grid samples; `compute_ramp_step_curves_at_every_step_magnitude`, which asserts the curved branch is alive at two hundred step magnitudes and that a ramp lands on its target only from within one step, at every hundredth of the blend, probing the landing at exactly one step, one float ulp past one step, a quarter step further and a whole step further, so a landing widened by any factor is rejected down to one ulp of a step; NEW `compute_ramp_step_depends_on_remaining_distance_only`, which holds the step function's progress equal across start values from 0 to 1 at every grid point, so the ramp's law is a function of remaining distance alone and a voice retriggered mid-ramp takes the same shape as one starting fresh; NEW `compute_ramp_step_is_the_same_law_ascending_and_descending`, which holds a rising ramp and its mirror-image falling ramp to the same progress at every grid point, so Attack, Decay and Release share one law; and NEW `envelope_voice_level_is_the_step_function_iterated_with_the_mapped_knob`, which holds the voice's per-sample level bit-identical to the pure step function iterated with the knob map of the same knob on every voice index, across Grace settings and several stage-knob sets, so nothing between the knob and the ramp can scale, bypass, gate or rewire the blend; NEW `mix_osc_voices_forwards_the_shared_knobs_to_every_voice` holds each voice's gated output from the mixer bit-identical to an independent reference across VCO Balance, Grace and every hundredth of Curve, so the shared knob reaches every voice whatever the other knobs hold. The step function and the knob map are static, so neither can read the state's sample rate.

### Requirement: Froggers' modulation depth is an attenuverter, not a crossfade

Froggers' single `ParameterGroup` SHALL be configured with Sheaf's modulation blend mode `kAttenuverter` (the `attenuverter-blend-mode` Sheaf change's spm-92).

The `manager.CreateGroup(...)` call in `FroggersParameters::Init` (`app/FroggersParameters.hpp`) sets that field, realizing one law for every source (ruled by the operator on 2026-09-28, replacing an earlier revision that scaled a resting envelope follower's full depth to `+1.0` instead of `+0.5`): `value = clamp(knob + Σ depth × signal × 0.5, range)`, where `signal` is that source decoded to its real signal, `0` meaning "doing nothing." Each of the 11 modulation sources whose own rest/neutral value sits at the middle of its `[0,1]` range — the six Random S&H lanes, the three VCO Audio sources, External Audio, and Noise — decodes to `signal = 2×source − 1 ∈ [−1,1]`, bipolar around that own midpoint. Each of the 4 modulation sources whose own rest/neutral value sits at the floor of its `[0,1]` range instead — VCO1, VCO2, and VCO3's own Envelope Follower, and the External Audio Envelope Follower, flagged by the registered `restsAtZero` (Sheaf's spm-93) — decodes to `signal = source ∈ [0,1]` unchanged. The SAME `× 0.5` then applies to every source regardless of category, so the target's own commanded knob value keeps full weight at every modulation depth; a bipolar source swings the target `±0.5` of its range at full depth and full signal; an envelope-follower source pushes the target up to `+0.5` — never `+1` — at full depth and full signal, and a resting (silent) envelope-follower source contributes nothing to its target regardless of depth; several sources on one parameter add their swings independently and the sum is clamped to the parameter's range, with no renormalization between sources; a negative depth inverts its source's contribution; and a modulation view opened on a depth parameter's own depth (a nested/recursive view) computes under the identical law, because Sheaf materializes a depth-of-a-depth `Parameter` into the same `ParameterGroup` as its parent (spm-92). The per-source rest-point distinction (which of the 15 sources is which) is read from each source's own registered `ModulatorMetadata::restsAtZero` (Sheaf's spm-93), never from a hardcoded source index inside Sheaf — `app/FroggersModulation.hpp`'s `RegisterSources()` is what sets it, per source. The depth knob's own centre-neutral exponential knob-to-depth curve (`ModulationDepthTargetFromKnob`), Randomize's draws (`RandomizeParameterModulationDepths`, `RandomizeVisibleValue`), Crispy and Crunchy's own resolution path (`mod-blend-semantics`'s "Modulation applied before fuegoization," unchanged by this requirement, and given no carve-out — also ruled by the operator on 2026-09-28), and patch persistence (`Parameter::ToValueJSON`/`LoadValuesFromJSON`) are unchanged by this requirement: a saved patch's depth-knob values load exactly as before, and any patch with a nonzero depth on any parameter sounds different after this change takes effect, with no version marker and no migration. `braid-4` and `miniapp` do not set this field and keep today's crossfade law unless their own owners opt in separately.

UPDATE (`one-way-amount-modulation`, operator ruling 2026-09-28, superseding this requirement's own earlier text naming Crispy and Crunchy as having "no carve-out"): Crispy (all six banks) and Crunchy are now the ONE exception to this requirement's own law. They are amount controls, not signed (sound) parameters, and read `ParameterConfig`'s own new `modulationTargetKind` field as `kOneWayAmount` rather than this requirement's own default `kBipolar` (Sheaf's new spm-94); their full one-way law — `value = clamp(knob + Σ depth × u, [0,1])`, `depth ∈ [0,1]`, `u` the route's own stored source value read directly regardless of `restsAtZero`, `0` when disconnected — is stated in full, once, in this change's own `design.md` and in the ADDED requirement below, not restated here. Every clause above this paragraph continues to hold, unchanged, for every OTHER Froggers parameter (every page parameter on every bank, and every depth-of-a-depth nested under one of them).

#### Scenario: Froggers' group opts into the attenuverter blend mode
- **WHEN** `FroggersParameters::Init` creates its `ParameterGroup`
- **THEN** the group's configuration reports modulation blend mode `kAttenuverter`
- Check: `app/FroggersParameterModelTests.cpp: the_one_parameter_group_is_configured_for_the_attenuverter_blend_mode`

#### Scenario: A parameter's own knob keeps full authority at full depth
- **WHEN** a Froggers page parameter has one rest-at-0.5 modulation source (e.g. External Audio) assigned at depth `1.0` (full depth) and that source's own value is at its neutral midpoint `0.5`
- **THEN** the parameter's resolved value equals its own commanded knob value, unchanged, because the source's swing at its own midpoint is `0` and the knob's weight never drops to `0`
- **AND** this is the outcome the operator's ruling names directly: turning the depth knob to full no longer replaces the target's own knob with the bare source
- Check: `app/FroggersModulationTests.cpp: connected_external_audio_modulation_reaches_a_destination_end_to_end` (knob 0.2, External Audio at 0.9: full positive depth reads 0.6, full negative clamps to 0.0); Sheaf `External/Sheaf/projects/synth/tests/parameter_modulation_tests.cpp: attenuverter_rest_at_half_source_contributes_nothing_at_its_own_rest`

#### Scenario: A resting envelope-follower source contributes nothing, at any depth
- **WHEN** a Froggers page parameter has one of the 4 rest-at-zero modulation sources (VCO1/VCO2/VCO3 Envelope Follower or External Audio Envelope Follower) assigned at any depth, including full depth `1.0`, and that source's own oscillator or input is silent (its own rest value, `0`)
- **THEN** the parameter's resolved value equals its own commanded knob value, unchanged, regardless of the depth's magnitude or sign — not `center - 0.5 * depth`, which is what an unruled uniform-midpoint substitution would have produced (the defect the operator's 2026-09-28 ruling and Sheaf's spm-93 exist to prevent)
- Check: `app/FroggersModulationTests.cpp: a_resting_envelope_follower_source_contributes_nothing_regardless_of_depth`

#### Scenario: A fully-driven envelope-follower source pushes the target up by half the depth, never the whole depth
- **WHEN** a Froggers page parameter has one of the 4 rest-at-zero modulation sources assigned at full depth `1.0`, and that source's own oscillator or input is driving it to its own maximum (its own signal `1.0`, not its rest value)
- **THEN** the parameter's resolved value moves up from its own commanded knob value by exactly `0.5` — half of the full depth, matching a bipolar source's own maximum upward swing at the same depth — never by the full `1.0` a resting-at-zero source's raw signal alone would suggest
- Check: `app/FroggersModulationTests.cpp: a_fully_driven_envelope_follower_source_pushes_up_by_half_the_depth_not_the_whole_depth`; Sheaf `External/Sheaf/projects/synth/tests/parameter_modulation_tests.cpp: attenuverter_rest_at_zero_source_reaches_only_half_the_range_at_full_signal`

#### Scenario: Each source's own rest point is read from what it registered, not its slot number
- **WHEN** the Controllers/Modulation view is inspected for any of the 15 registered sources
- **THEN** each source's contribution to a resolved value follows from that source's own registered `ModulatorMetadata::restsAtZero` (`app/FroggersModulation.hpp`'s `RegisterSources()`), not from which of the 15 slots it happens to occupy
- Check: `app/FroggersModulationTests.cpp: envelope_follower_sources_are_registered_as_resting_at_zero`

#### Scenario: Several sources swing a parameter independently and clamp to its range
- **WHEN** a Froggers page parameter has two modulation sources assigned, each at a nonzero depth whose swings would sum past the parameter's range
- **THEN** each source's contribution is computed independently of the other's depth or value
- **AND** the summed result is clamped to the parameter's `[0, 1]` range without either source's depth being rescaled by the other's presence
- Check: `app/FroggersModulationTests.cpp: attenuverter_two_sources_swing_independently_and_clamp`

#### Scenario: A depth's own depth (nested view) follows the same law
- **WHEN** a modulation view is opened on a depth parameter's own depth, up to the existing three-level limit (`openspec/specs/froggers-sheaf-parameter-model`'s recursive modulation-view scenarios)
- **THEN** that nested depth parameter's resolved value follows the identical attenuverter law as a top-level parameter, because it is materialized into the same `ParameterGroup`
- Check: Sheaf `External/Sheaf/projects/synth/tests/parameter_modulation_tests.cpp: nested_depth_inherits_its_parents_attenuverter_mode`

#### Scenario: Saved patches load unchanged and sound different at nonzero depth
- **WHEN** a patch saved before this change, with a nonzero depth on any parameter, is loaded after this change ships
- **THEN** every stored depth-knob value loads exactly as `Parameter::LoadValuesFromJSON` loaded it before this change (spm-51 is unaffected)
- **AND** the patch's audible result differs wherever a nonzero depth was in effect, because the same stored depth value now resolves through the attenuverter law instead of the crossfade law
- **AND** no patch-format version field or migration step is introduced
- Check: none automated; MANUAL.md's Modulation assignment section states what depth does now, for a reader who never saw the earlier behavior.

#### Scenario: Other Sheaf apps are unaffected
- **WHEN** `braid-4` and `miniapp` build their own `ParameterGroup`s without setting modulation blend mode
- **THEN** their modulation resolution is byte-for-byte unchanged (Sheaf spm-92's own "Existing groups are unaffected" scenario)
- Check: Sheaf `External/Sheaf/projects/synth/tests/parameter_modulation_tests.cpp: modulation_normalization_under_one`, `overfull_negative_modulation_offset_uses_normalized_depths`, and the braid4 and miniapp system test binaries, all passing unchanged under the full Sheaf `test` target with this change applied.

### Requirement: Crispy and Crunchy targets take one-way amount modulation, not the attenuverter's bipolar swing

Crispy (all six banks) and Crunchy SHALL be registered with `ParameterConfig`'s `modulationTargetKind` set to `kOneWayAmount` (Sheaf's spm-94), so every one of their modulation routes resolves under Sheaf's `kCrossfade` weighting (spm-9), restricted to non-negative depths, rather than under the requirement above's own attenuverter law: with `W = Σ_route depth[route]`, `value = clamp((1 − W) × knob + Σ_route depth[route] × u[route], [0, 1])` when `W ≤ 1`, and `value = clamp(Σ_route (depth[route] / W) × u[route], [0, 1])` when `W > 1`, where `depth[route] ∈ [0, 1]` (one-sided: off to full, with no negative half and no inverting position) and `u[route]` is that route's own registered source read as a plain amount — `u[route] = connected(route) ? modulatorSource[route] : 0` — REGARDLESS of that source's own `restsAtZero` registration: an LFO-like source's own stored value, which sweeps `[0,1]`, and an envelope follower's own stored value, which rises from `0`, are both read exactly as stored, with no bipolar recentring of either. This replaces the earlier add-only law (`value = clamp(knob + Σ_route depth[route] × u[route], [0, 1])`), which left no modulation headroom once the knob reached `1.0` and never let a source pull the result below the knob: under the crossfade law the knob's own commanded value keeps full weight only while `W = 0`, loses weight as any depth is assigned, and drops out entirely once `W` reaches `1` — at that point Crispy/Crunchy resolve to the source(s) directly, exactly as any other `kCrossfade` parameter would at full effective depth. This is still a deliberate asymmetry from the requirement above, not an oversight: a bipolar-metadata source at its own rest (stored `0.5`) still contributes to a Crispy/Crunchy route with no `restsAtZero` halving, where the identical source at the identical rest value contributes exactly `0` to a real (sound) parameter under the requirement above. `design.md` states and proves this substitution in full; this requirement states the outcome the player and a future maintainer need, not the derivation.

Every mechanism the requirement above shares with this one is unchanged by this requirement and is not restated here: the depth `Parameter`'s own storage (still raw `[0,1]`, still `RangeKind::Bipolar`, still defaulting to `kNeutralModulationDepthCenter`), `Parameter::ToValueJSON`/`LoadValuesFromJSON` (patch persistence), `Parameter::RevertToDefault`/`RevertAllToDefault` (Reset), and `ModulatorMetadata`/`RegisterSources()` (source registration) — `design.md`'s "What does not change" section traces each.

This requirement's own depth knob cannot be turned below off: Sheaf's `Parameter::EnforceOneWayAmountFloor` (Sheaf's spm-94) floors the stored knob value at `kNeutralModulationDepthCenter` on every write path Sheaf has — encoder tick, absolute set (UI and MIDI), patch load, and Reset/default — so turning left from off stays at off, a legacy patch's negative-encoded value loads as off with no migration, and a value already at or above off loads unchanged. This requirement does NOT change the depth cell's own ring presentation away from Sheaf's generic bipolar-shaped display: with the floor in place, that ring only ever fills from its own centre (off) rightward to full, which is the shipped presentation, decided, not a placeholder (`design.md`'s own "Decisions applied" section).

#### Scenario: A connected route crossfades with the knob, never subtracts
- **WHEN** Crispy or Crunchy's own knob is at `0.3` and one connected route has depth `0.6` and source value `0.8` (`W = 0.6`)
- **THEN** the resolved value is `(1 − 0.6) × 0.3 + 0.6 × 0.8 = 0.60`
- Check: Sheaf test `one_way_amount_target_adds_reach_and_ignores_disconnected_sources` asserts this same working point, knob 0.3 depth 0.6 source 0.8 resolving to 0.60; frogg3rs `app/FroggersModulationTests.cpp`'s own case is `crispy_depth_crossfades_toward_the_source_and_the_floor_disables_it`, at a different working point on the same law, knob 0.1 full depth source 0.8 resolving to 0.8.

#### Scenario: A disconnected source contributes nothing regardless of its own stored value or the assigned depth
- **WHEN** a route's own source is registered `connected = false`
- **THEN** that route's contribution is `0` at any depth, and Crispy/Crunchy's resolved value equals the knob's own value unchanged
- Check: not yet delivered by this change; frogg3rs task 1.2 adds this case.

#### Scenario: Several routes crossfade below the ceiling, unrenormalized
- **WHEN** Crispy or Crunchy's own knob is at `0.2` and two connected routes contribute depth `0.5`/source `1.0` and depth `0.4`/source `1.0` (`W = 0.9`)
- **THEN** the resolved value is `(1 − 0.9) × 0.2 + 0.5 × 1.0 + 0.4 × 1.0 = 0.92`, and neither route's own depth is divided or rescaled by the other's presence, since `W ≤ 1`
- Check: Sheaf test `one_way_amount_two_routes_crossfade_and_renormalize_past_the_top` asserts this same working point (its own `SubCeilingCarrier` case).

#### Scenario: A bipolar-metadata source at its own rest is reached directly once full depth crossfades the knob away
- **WHEN** Crunchy's own knob is at `0.4` and one bipolar-metadata source (rest value `0.5`, e.g. External Audio connected with a silent input) is assigned full depth `1.0` and held at its own rest (`W = 1.0`)
- **THEN** the knob drops out entirely (center scale `0`) and the resolved value is `1.0 × 0.5 = 0.5`, not `0.4` (the knob) and not `0.9` (the superseded add-only law's own value) — the named asymmetry from the requirement above (no `restsAtZero` halving) still applies, substituted into the crossfade law instead
- Check: frogg3rs test `crunchy_full_depth_crossfades_to_the_source_at_its_own_rest`; Sheaf test `one_way_amount_ignores_restsatzero_and_reads_the_route_directly` asserts the underlying law's own case at a different working point.

#### Scenario: An envelope-follower route is read directly, never halved
- **WHEN** a route registered `restsAtZero = true` is assigned depth `1.0` and its own stored source value is `0.3`
- **THEN** that route's contribution is `1.0 × 0.3 = 0.3`, not `0.15` — the requirement above's own `restsAtZero` halving does not apply to a one-way amount target
- Check: not yet delivered by this change; Sheaf task S1.4 adds this case.

#### Scenario: The depth knob's own curve keeps its positive-branch shape and floors the rest at off
- **WHEN** the one-way depth curve is evaluated directly at raw input `0.75` (previously encoding a positive bipolar depth), `0.25` (previously negative), or `0.5` (previously neutral, and this change's own default)
- **THEN** the resolved depth is, respectively, the SAME positive magnitude the old curve already produced at `0.75`, exactly `0` at `0.25`, and exactly `0` at `0.5`
- **AND** no patch migration or version marker is introduced — the same raw input is read differently only because Crispy/Crunchy's own `modulationTargetKind` selects a different curve
- Check: not yet delivered by this change; Sheaf task S1.2 adds the curve's own case.

#### Scenario: The depth knob's own stored value cannot be turned or loaded below off
- **WHEN** a Crispy/Crunchy depth is turned left past off with the encoder, set absolutely (UI or MIDI) to a value that would otherwise resolve below off, or loaded from a patch whose stored value is `0.25` (a legacy negative encoding)
- **THEN** the depth's own stored raw value reads exactly `0.5` (off) in every one of the three cases, not merely its resolved depth
- **AND** the same patch load with a stored value of `0.75` (a legacy positive encoding) leaves the stored value at `0.75`, unchanged
- **AND** no patch migration or version marker is introduced — the same floor construct that governs the encoder and MIDI also governs patch load
- Check: not yet delivered by this change; Sheaf task S1.5 adds the law's own case, and frogg3rs task 1.4 adds the patch-round-trip case.

#### Scenario: Randomize still attaches a live (nonzero) depth at the rate the manual advertises
- **WHEN** Randomize draws a fresh raw value for a newly-attached Crispy/Crunchy route
- **THEN** that draw is biased into the upper half of raw storage (`[0.5, 1.0]`) before being interpreted, so the attached route resolves to a nonzero depth except at the single zero-probability draw that lands exactly on `0.5`
- **AND** Crispy/Crunchy's own top-level VALUE (not a depth) is unaffected by this bias and still draws from the full range
- Check: not yet delivered by this change; Sheaf task S1.6 adds the law's own case, and frogg3rs task 1.5 adds the end-to-end case.

#### Scenario: Nested depth-of-a-depth inherits the one-way law
- **WHEN** a modulation view is opened on one of Crispy or Crunchy's own depths' own depth (the existing three-level limit)
- **THEN** that nested depth parameter resolves under the identical one-way law as its top-level ancestor, inherited by construction the same way the requirement above's own nested scenario is
- Check: not yet delivered by this change; Sheaf task S1.3 adds this case.

#### Scenario: Every other Sheaf app and every other Froggers parameter is unaffected
- **WHEN** `braid-4`, `miniapp`, and every Froggers page parameter are inspected
- **THEN** none of them sets `modulationTargetKind`, so all default to `kBipolar` and resolve exactly as the requirement above states, byte-for-byte unchanged by this requirement
- Check: not yet delivered by this change; Sheaf task S1.7's full `test` target run is the literal proof.

### Requirement: The Filter page limits its output after its last stage

The Filter page SHALL limit its output with one limiter placed after its last stage, so every stage passes through the same limiter and none reaches the pages after Filter unlimited, at every setting of every Filter knob. No stage SHALL carry a limiter of its own ahead of it. The limiter's threshold SHALL sit below the master output limiter's threshold, and its ceiling SHALL be the per-stage ceiling every limiter other than the master's shares. The stage order is main filter, comb, peak/notch.

#### Scenario: A resonant comb is limited at the page's output

- **WHEN** comb feedback is at its maximum, Comb drive is at the bottom of its travel, and the input is a tone at the comb's own pitch
- **THEN** the signal ahead of the limiter exceeds the limiter's threshold, which is the liveness control for the clauses below
- **AND** the page's output is the limiter applied to that signal, sample for sample
- **AND** the page's output peak is lower than the same chain's with its limiter bypassed, in the same run
- Check: not yet delivered; execution task E6 adapts `filter_fx_chain_limits_the_blended_output_so_a_resonant_comb_is_limited` to the new chain, keeping its assertions.

#### Scenario: No stage is limited ahead of the page limiter

- **WHEN** the main filter's resonance, the peak/notch stage's resonance and comb feedback are all at their maximum, with the cutoffs and the comb tune at one shared pitch
- **THEN** each stage's own output peak, read before the next stage, is recorded under its measurement-task M3 excitation, and that stage exceeds the limiter's threshold
- **AND** adding the page-configured limiter separately after each stage changes the output and makes the comparison below fail for every such mutation; no stage may borrow another stage's excitation as its liveness control
- **AND** a replica that applies no limiter to any stage, only to the page's output, matches the chain's own output sample for sample
- Check: not yet delivered; execution task E6 adapts `filter_fx_chain_limits_neither_branch_ahead_of_the_blend_on_a_pinned_comb`; measurement task M3 records each stage's reachable excitation before E6 runs, or reports a failure to make that stage observable.

### Requirement: The main cutoff and the comb tune track one key from the VCO pitches

The Filter page SHALL have one main state-variable filter, one comb and one peak/notch state-variable filter, fed in the signal path the app has: the three VCOs mixed with the VCO Balance weights, then Drive, then the Filter page. One key-tracking construct SHALL hold the key, read by both the main cutoff and the comb tune. The key SHALL be the three VCO pitches as continuous MIDI note numbers (from each VCO's pitch knob through the VCO pitch map) averaged with the same VCO Balance weights the VCO mix applies, and no gate SHALL enter it. The construct returns the offset of the key from the reference note, MIDI 60, in semitones. The main filter cutoff SHALL move one semitone per semitone of that offset at the Keytrk 1 knob's +100%, none at 0% and the opposite way at -100%; the comb tune SHALL move one semitone per semitone of the same offset. The comb's delay in samples SHALL stay within the comb's buffer at every pitch and tune.

#### Scenario: Moving every VCO moves the key one for one

- **WHEN** all three VCO pitch knobs move by n semitones at settings where neither the effective cutoff nor the comb delay reaches a clamp
- **THEN** the comb tune frequency changes by 2^(n/12) and the main cutoff by 2^(t n/12), t the Keytrk 1 amount from -1 to +1
- Check: not yet delivered; E2 prepares the construct and E4 completes both production-router consumers. Ratios are asserted at unclamped settings; the separate buffer scenario checks the intended clamp.

#### Scenario: One VCO moves the key by its Balance weight

- **WHEN** VCO i's pitch knob moves by n semitones with the other two held, at a Balance setting giving VCO i weight w and with both consumers away from their clamps
- **THEN** the key moves by w n semitones, so the comb tune frequency changes by 2^(w n/12) and the main cutoff by 2^(t w n/12)
- **AND** at a Balance setting giving VCO i weight 0 neither changes, which is the liveness control against an unweighted mean
- Check: not yet delivered; execution task E2.

#### Scenario: No gate enters the key

- **WHEN** the three VCOs' gates open and close with the pitch and Balance knobs held
- **THEN** the key, the main cutoff and the comb tune do not change
- Check: not yet delivered; execution task E2; its liveness control is a pitch knob move in the same run, which must move them.

#### Scenario: Key tracking at its neutral position leaves the cutoff independent of the pitch

- **WHEN** the Keytrk 1 knob is at its centre and the VCO pitches move between two notes chosen so the top-of-travel control stays away from the cutoff clamp
- **THEN** the main cutoff is the same at both
- Check: not yet delivered; execution task E2; its liveness control is the same case at the knob's top, where the cutoff must differ.

#### Scenario: Moving inputs keep the key in step with the audio mix

- **WHEN** VCO pitches or Balance weights change within an audio block
- **THEN** the key on every engine sample uses the same current pitch values and Balance weights as that sample's VCO mix, and both unclamped consumers read that key
- **AND** a block-held-key mutation differs during the same run while a fixed-input control agrees
- Check: not yet delivered; E2 prepares the construct and E4 exercises the production router with varying inputs.

#### Scenario: The comb never reads outside its buffer

- **WHEN** the VCO pitches and the comb tune are swept across their whole ranges
- **THEN** the comb's delay in samples stays at least 1 and at most the comb buffer size minus 1, whatever the engine rate
- Check: not yet delivered; E2 prepares the construct and E4 checks the production clamp.

The lowest representable comb pitch is the engine rate divided by that bound, 23.44 Hz at 192 kHz (192000 / 8191); below it the delay clamps at the bound (record item 14, approved by Diego 2026-11-14).

### Requirement: Both state-variable filters are one class and honour the fault-recovery contract

The main filter and the peak/notch filter SHALL be two instances of one state-variable filter class, `synth::ClassicStateVariableFilter` (recovery through an app wrapper carrying `overCeilingSeconds`, with the Sheaf methods and accessors of D-SHEAF, approved by Diego 2026-11-14), and each SHALL be visited by the app's Tier-2 fault recovery: non-finite state is reset, and sustained over-ceiling state is reset. No second state-variable integrator SHALL be defined in the app.

#### Scenario: A poisoned filter state is recovered

- **WHEN** a non-finite sample is fed to either of the two filters and the page then runs a block
- **THEN** the filter's state is reset and the page's output is finite
- **AND** the same case run without the recovery visiting that filter leaves the output non-finite, which is the liveness control
- Check: not yet delivered; E3 prepares the wrapper and E4 adds the production case through `RecoverUnitIfNeeded` for each actual instance.

#### Scenario: One definition site

- **WHEN** the tree is searched for the state-variable integrator's state names and type names, case-insensitively, outside tests and this change's evidence
- **THEN** the app defines none of its own
- Check: operator step. The sweep's C1 enumeration is the pattern; task E3 re-runs it and prints found against changed. Nothing is built as a gate (omni §10.1: no agent but the reviewer hits this failure).

### Requirement: Filter mixes are a linear dry-to-filtered interpolation with no floor

The main filter's and the peak/notch filter's dry-to-filtered mix SHALL each be `out = dry + m (filtered - dry)`, `m` the knob in [0, 1], with no floor (proposal D-MIX, approved by Diego 2026-11-14; the law REPORT2 measured). At mix 0 the output SHALL be the dry sample exactly. The two mixes SHALL share one construct and SHALL NOT introduce a third wet/dry law beside it and `EqualPowerWetDry`.

#### Scenario: A mix at its middle interpolates linearly

- **WHEN** a Filter page mix is at the middle of its travel and its filtered path is a known signal
- **THEN** the output is the average of the dry and filtered samples, and at mix 0 it equals the dry sample bit for bit
- **AND** the equal-power law's output differs from it by more than the float rounding at the middle, which is the liveness control
- Check: not yet delivered; execution task E4 adds the case; measurement task M2 reports the dips both mixes produce (REPORT2: fMix up to -3.5 dB, pMix up to -26.1 dB on saw110) and no figure here is claimed until it runs.

### Requirement: The peak/notch blend follows the stated law

The peak/notch stage's output SHALL be `m (low + high) + 2 m (1 - k) band` for blend knob `k` in [0, 1] (0 peak, 1 notch), `m = sqrt(0.5 k^2 + 0.5)`, `low`, `band` and `high` the stage's own Sheaf state-variable states after processing (Vital's band/peak/notch blend law over its peak-to-notch half, proposal D-PNLAW, approved by Diego 2026-11-14, replacing the linear crossfade whose mid-travel output was a pure low-pass). No level compensation SHALL be applied.

#### Scenario: Notch end nulls the centre and mid-travel is not a low-pass

- **WHEN** the stage runs at resonance Q above 1 with the blend at 1, and again at 0.5
- **THEN** at 1 the output at the stage's own frequency is more than 40 dB below the input's, and away from it within 0.1 dB of it
- **AND** at 0.5 the output at three octaves above the stage's frequency is not more than 3 dB below the input's, which a pure low-pass would fail
- Check: not yet delivered; execution task E4 adds the case, and its liveness control is the old linear crossfade at 0.5, which a hand computation from Sheaf's transfer formula puts at -36.0 dB three octaves above the stage's frequency (Q 1.66 and 5.5) against -2.0 dB for this law; the same computation gives -0.025 dB (Q 1.66) and -0.002 dB (Q 5.5) for the notch end at three octaves. Measurement task M2 supplies the build figures before E4 is dispatched.

### Requirement: The comb's own notch costs at most 6.02 dB

At every comb feedback magnitude from 0 up to the loop's maximum magnitude, the comb's response at its deepest notch SHALL be at least 1/(1+g) times the input's level, which is at least 1/2, that is, no more than 6.02 dB down, given the judgment J-FBMAX that the loop's maximum feedback magnitude g is at most 1. The loop's current maximum, `kMaxFeedbackMagnitude` in `dsp/FilterFx.hpp`, is 0.95, which gives 1/1.95, 5.80 dB. This dip is the comb's chosen sound (Diego, 2026-11-13) and level checks count it as such.

#### Scenario: The notch bound holds for every feedback

- **WHEN** the comb feedback magnitude g is any value from 0 to 1
- **THEN** 1/(1+g) is at least 1/2
- Check: not yet delivered; formal task L2 proves it in Lean with J-FBMAX named as a hypothesis, and reports it as "given J-FBMAX, the bound holds for every g"; the correspondence to code is scenario below.

#### Scenario: The shipped comb's notch sits within the bound

- **WHEN** `dsp::Comb` is driven with a small-amplitude sine at the frequency where its notch falls, at maximum positive and maximum negative feedback, at the lowest, the unity and the highest Comb drive
- **THEN** the output level relative to the input is no lower than minus 6.02 dB
- **AND** the same measurement with the loop low-pass fully open and fully closed is recorded
- Check: not yet delivered; execution task E6 adds the case; its liveness control is the same measurement at feedback 0, which must read 0 dB, and at 0.95, which must read within the bound but below 0 dB.

### Requirement: VCO Balance weights are a point of a triangle

The VCO Balance control's three weights SHALL sum to exactly 1 and each SHALL lie between 0 and 1 inclusive at every pair of knob positions; the knobs' centre SHALL give equal thirds, each side of the knob square but the top SHALL crossfade two VCOs with the third at 0, and each corner SHALL play one VCO alone (Logic ES2 Triangle, Diego). The control SHALL have no floor: Diego's 2026-11-13 ruling ("fine do that then") removed it, following Prophet VS, Logic ES2, Surge and Vital.

#### Scenario: The weights are a point of a triangle for every knob pair

- **WHEN** the two VCO Balance knobs are at any positions from 0 to 1
- **THEN** the three weights sum to exactly 1 and each lies between 0 and 1 inclusive
- Check: not yet delivered; formal task L1 proves it in Lean for the mapping `w3 = y^log2(3)`, `w1 = (1 - w3)(1 - x)`, `w2 = (1 - w3) x`, stated as "given J-BAL-MAP, the weights sum to 1 and each lies in [0, 1]"; execution task E1 adds the case over a knob grid through `dsp::ComputeVcoBalanceWeights`, whose float sum is within rounding of 1, a boundary the Lean model does not cover.

### Requirement: Delay Shift raises each repeat by the Harmony ratio

The Delay page's Shift SHALL blend the delay tap, as it stands after Reverse blend, toward a copy of itself raised in
pitch by the Harmony ratio, using an equal-power law, and that blend SHALL feed the feedback loop, so that at full Shift each
repeat is raised again. Harmony SHALL be continuous and linear in ratio, from 1 at its floor through 11/8 at its centre to
7/4 at its top. At Delay times of 100 ms and longer, a steady note of 330 Hz or higher SHALL come out within 25 cents of
the ratio. Lower notes, and every note at shorter times, MAY be pulled further by the sweep's own restarts, and the manual
SHALL say so.

#### Scenario: Repeats climb

- **WHEN** a 200 ms 440 Hz burst enters the delay at Delay time 500 ms, full Shift, Harmony at its centre, Feedback at 0.8,
  and the rest of the loop at neutral settings
- **THEN** the first four repeats have their strongest frequency near 605, 832, 1144 and 1573 Hz, in that order, within
  15 cents
- **AND** the same burst at Shift 0 repeats at 440 Hz every time
- Check: `app/FroggersDspParityTests.cpp`, `delay_shift_repeats_climb_by_the_harmony_ratio`.

#### Scenario: Harmony is continuous

- **WHEN** a steady 440 Hz tone runs through full Shift at a Delay time of 250 ms, at every landmark and midway between
  each pair
- **THEN** the wet output's strongest frequency is the input's multiplied by `1 + 0.75 * knob`, within 15 cents
- **AND** it rises at every step from one tested position to the next
- Check: `app/FroggersDspParityTests.cpp`, `delay_harmony_is_continuous_and_rises_at_every_step`.

#### Scenario: Shift holds its level across its travel

- **WHEN** broadband noise runs through the shift stage alone, with Harmony at its centre, and Shift is swept from 0 to 1
- **THEN** the stage's output level never falls more than 1 dB below the lower of its two ends
- **AND** the same sweep with a linear blend falls more than 2 dB below it
- Check: `app/FroggersDspParityTests.cpp`, `delay_shift_holds_its_level_across_its_travel`.

#### Scenario: Reversed repeats climb too

- **WHEN** a 200 ms 440 Hz burst whose level rises steadily from silence starts 125 ms after the delay is cleared, with the
  settings of the first scenario and Reverse blend at full
- **THEN** the first and third repeats fall in level and the second rises, because each pass reverses again
- **AND** each of the three has its strongest frequency at 11/8 of the one before, the first at 11/8 of the burst, within
  10 cents
- Check: operator step: at full Reverse with Shift up, listen for each repeat climbing while the direction alternates.

#### Scenario: Shift at zero changes nothing

- **WHEN** Shift is 0
- **THEN** the delay's output is bit-identical whatever the shifter's buffers and heads hold
- **AND** sweeping Harmony does not change the output, and the manual states that Harmony acts only when Shift is raised
- **AND** the same Harmony sweep with Shift raised does change the output
- Check: `app/FroggersDspParityTests.cpp`, `delay_shift_at_zero_ignores_harmony_and_the_shifter`.

#### Scenario: Freeze holds the pitch

- **WHEN** Freeze is at its top, by knob or by the latched button, with Shift raised
- **THEN** the held sound repeats at the pitch it had when it was frozen and does not climb
- **AND** sweeping Shift or Harmony does not change the output, and the manual states this
- **AND** the same setup with Freeze at 0 does climb
- Check: `app/FroggersDspParityTests.cpp`, `delay_freeze_holds_the_pitch_and_makes_shift_and_harmony_inert`; `app/FroggersAudioRoutingTests.cpp`, `delay_shift_and_harmony_knobs_reach_the_shifter_and_freeze_fades_it_out`.

### Requirement: The shifter reads only audio it holds and joins its sweeps without clicks

The shifter SHALL read from its own buffer, sweeping from its window length toward the newest sample and then crossfading
to a new sweep. The window SHALL be the smaller of half the earlier channel's delay time and 50 ms, and both channels SHALL
share one sweep. A crossfade SHALL start early enough to finish at the steepest ratio Harmony offers, whatever the ratio is
when it starts, and its length SHALL be fixed when it starts.

<!-- RESTATES-EXCEPT
Delay time, Stereo width, Width balance, Harmony and Shift are swept
  keeps: Harmony and Shift are swept and abruptly changed
Stereo width is raised and then returned to 0
  keeps: Shift is raised, Reverse blend and Feedback are 0
they differ while Stereo width is raised
  keeps: they differ while Spread is off its centre
delay_shifter_keeps_left_and_right_together_after_width_returns_to_zero
  keeps: delay_shifter_keeps_left_and_right_together_after_spread_returns_to_centre
-->

Stereo width is now the bipolar Spread and Width balance is removed (R1, R3), so the sweeps cover Spread on both sides.

#### Scenario: Reads stay in bounds

- **WHEN** Delay time, Spread (on both sides of its centre), Harmony and Shift are swept and abruptly changed, including
  during a crossfade, at 44.1, 48, 96, 176.4, 192 and 384 kHz
- **THEN** no shifter read is newer than the newest sample written or older than the buffer holds
- **AND** a copy that starts its crossfade from the current ratio instead of the steepest one fails the same run
- Check: `app/FroggersDspParityTests.cpp`, `delay_shifter_reads_stay_inside_what_its_buffer_holds`.

#### Scenario: Sweep restarts and control changes do not click

- **WHEN** a steady 100 Hz sine at amplitude 0.5 is fed straight into the shift stage, so that jumps of the delay tap itself
  are not measured, across several sweep restarts and while Harmony, Delay time and Shift change and the Freeze latch is
  pressed and released
- **THEN** the stage's largest sample-to-sample step, multiplied by the sample rate, stays below 1,040, or below 3,940 while
  Delay time jumps
- **AND** each limit is at most half the step measured with the crossfade removed, and at most half the step measured at the
  latch with the 5 ms limit on Shift's movement removed
- Check: `app/FroggersDspParityTests.cpp`, `delay_shifter_does_not_click_at_restarts_or_control_changes`.

#### Scenario: Left and right sweep together

- **WHEN** Shift is raised, Reverse blend and Feedback are 0, and Spread is turned to either side and then returned to its
  centre at a Delay time of 60 ms
- **THEN** once the audio held from before the return has played out, the two channels are identical
- **AND** they differ while Spread is off its centre
- Check: `app/FroggersDspParityTests.cpp`, `delay_shifter_keeps_left_and_right_together_after_spread_returns_to_centre`.

#### Scenario: The window follows the earlier channel

- **WHEN** impulses 37 ms apart feed the delay at 48 kHz, Delay time 20 ms, Feedback 0, Shift at its top, with Spread at
  either end
- **THEN** on the earlier channel no raised echo arrives more than the window (half the Delay time) plus 2 samples after
  that channel's echo, and the latest arrives after at least 0.8 of the window
- Check: `app/FroggersDspParityTests.cpp`, `delay_shifter_window_follows_the_earlier_channel`.

#### Scenario: Stop and fault recovery clear the shifter

- **WHEN** the delay is cleared, or its sample rate changes
- **THEN** the shifter's buffers and heads return to their initial state, and no earlier audio is heard through them
- **AND** a non-finite value in either buffer or in the heads is reported by the delay's own finiteness check, and the delay
  is reset one block later, without reading the buffers' whole contents
- Check: `app/FroggersDspParityTests.cpp`, `delay_clear_and_rate_change_return_the_shifter_to_its_initial_state`; `app/FroggersAudioRoutingTests.cpp`, `finiteness_recovery_resets_every_watched_buffer`.

### Requirement: The Delay loop stays bounded with Shift raised

Shift SHALL act ahead of the in-loop saturator, so that the value written to the delay line keeps its existing bound at
every Shift, Harmony, Feedback, Feedback drive and Freeze setting with Ping-pong at 0. Raised, Ping-pong adds to the right
line a copy of the left line's repeat held within full scale, so the right line's bound grows by at most 1 and stays finite.

<!-- RESTATES-EXCEPT
alone once the button is latched
  keeps: every value written to the line stays within the input level plus the effective feedback gain
-->

#### Scenario: Full Shift cannot run away

- **WHEN** a constant full-scale input runs with Feedback and Feedback drive at their tops, across Shift's and Harmony's
  travel, with Freeze at 0, at half and at its top, and with the Freeze button latched
- **THEN** every value written to the line stays within the input level plus the effective feedback gain, and within 1
  alone once the button is latched
- **AND** a copy that blends after the saturator exceeds that bound with Shift at half and Harmony at its floor
- Check: `app/FroggersDspParityTests.cpp`, `delay_loop_stays_bounded_at_full_drive_with_shift_raised`.

### Requirement: Feedback drive cannot make the Delay loop sustain itself

With Freeze at 0, no setting of Feedback, Feedback drive, Shift, Harmony, Reverse blend or Ping-pong SHALL let the Delay's
feedback loop return more than 0.98 times what entered it, so a repeat always dies away once the input stops. Shift's
equal-power blend can return up to `cos + sin` of its blend angle, at most the square root of 2, times what entered it, and
that factor SHALL count toward the 0.98. Feedback drive at and below its centre SHALL leave the loop exactly as it was
before this requirement wherever Feedback times that factor is at most 0.98. Above the centre it SHALL still lengthen the repeats
wherever Feedback leaves room under that bound, and where it does not, it SHALL shape loud repeats without lowering
their level.

#### Scenario: The loop dies away at every drive

- **WHEN** a full-scale burst feeds the delay at its shortest time, with Feedback at 0.7, 0.9 and its top and Feedback
  drive at 0.55, 0.75 and its top, and the input then stops for one second
- **THEN** the wet output's peak over the last 0.1 s is below 0.001
- Check: `app/FroggersDspParityTests.cpp`, `delay_feedback_drive_never_lets_the_loop_sustain_itself`.

#### Scenario: Drive still lengthens the repeats where Feedback leaves room

- **WHEN** a quiet burst feeds the delay at its shortest time with Feedback at 0.5, once with Feedback drive at its
  centre and once at 0.75
- **THEN** the tenth repeat is more than 100 times louder at 0.75 than at the centre
- Check: `app/FroggersDspParityTests.cpp`, `delay_feedback_drive_still_lengthens_repeats_below_the_cap`.

#### Scenario: Past the cap, drive shapes loud repeats at full level

- **WHEN** a full-scale tone feeds the delay with Feedback at its top, once with Feedback drive at its centre and once
  at its top
- **THEN** once the tone has stopped and its own first echo has passed, the loudest repeat at the top is at least 0.9
  times the loudest repeat at the centre
- **AND** the two outputs differ by more than 0.001 somewhere
- Check: `app/FroggersDspParityTests.cpp`, `delay_feedback_drive_past_the_cap_shapes_loud_repeats_at_full_level`.

#### Scenario: The loop dies away with Shift part way up

- **WHEN** a 0.1 s full-scale 200 Hz burst feeds the delay at 48 kHz, Delay time knob 0.3, Feedback 0.8 and its top, with
  each of Shift 0, 0.25, 0.5, 0.75 and 1, Harmony 0, 0.5 and 1, Reverse blend 0, 0.5 and 1, Feedback drive 0.5, 0.75 and
  1, and Ping-pong 0, 0.5 and 1
- **THEN** the wet output's peak between 11.5 and 12 s is below 0.001 at every one of the 810 settings
- **AND** the same run on a copy whose limit leaves Shift out stays above 0.1 at Shift 0.5, Feedback 0.8
- Check: `app/FroggersDspParityTests.cpp`, `delay_loop_dies_away_with_shift_part_way_up`.

### Requirement: Reverse blend reads only audio the line still holds, with left and right together

Reverse blend's backward read SHALL never read past the oldest audio the delay line holds, at any Delay time, Spread or
change of either. One backward sweep SHALL serve both channels, timed from the earlier channel, the channel Spread delays
reading it older by its offset, so that with Spread at its centre both channels read the same audio however Spread was set
before. Each reversed
chunk SHALL be one Delay time long, at every Delay time up to the longest.

#### Scenario: The backward read stays inside the line

- **WHEN** a slow ramp feeds the delay with Reverse blend at full and Feedback at 0, at Delay times of 0.5, 0.99, 1.01,
  1.5 and 2 s, with Spread at its centre and at each end
- **THEN** the age of the audio either channel reads changes by less than half the line's length, where a read that wraps moves by nearly all of it from one sample
  to the next
- Check: `app/FroggersDspParityTests.cpp`, `delay_reverse_read_never_runs_off_the_end_of_the_line`.

#### Scenario: Quick knob moves do not wrap the read

- **WHEN** the same ramp feeds the delay at full Reverse and, 1.9 s into a 2 s sweep, Delay time drops to 1 s and Spread
  goes to either end; and, separately, while Delay time and Spread each take a random walk over their whole travel,
  jumping to a random point of it every half second
- **THEN** the age read by either channel changes by less than half the line's length, where a read that wraps moves by nearly all of it from one sample to the next
- Check: `app/FroggersDspParityTests.cpp`, `delay_reverse_read_stays_inside_the_line_while_time_and_spread_move`.

#### Scenario: A reversed chunk is one Delay time long

- **WHEN** a slow ramp feeds the delay at full Reverse with Feedback at 0, at 48 and 192 kHz, at Delay times of 1 s and
  2 s with Spread at its centre, and 1.5 s with Spread at each end
- **THEN** the oldest audio the earlier channel reads is twice the Delay time old, less at most four crossfades (5 ms
  each)
- **AND** no read the sweep makes, with the later channel's offset added, is older than the line serves less
  `kReverseEdgeSamples`, so none is held at that limit
- **AND** at every sample, crossfades included, the later channel reads audio older than the earlier by its offset,
  within 2 samples
- Check: `app/FroggersDspParityTests.cpp`, `delay_reverse_chunk_is_one_full_delay_time_up_to_the_longest`.

#### Scenario: Clearing the line or changing the rate restarts the sweep

- **WHEN** full Reverse has run for half a second at 192 kHz with a Delay time of 2 s, and the line is then cleared, or
  the rate changed to 48 kHz
- **THEN** the sweep's state equals a fresh one's
- Check: `app/FroggersDspParityTests.cpp`, `delay_reverse_sweep_restarts_when_the_line_is_cleared_or_the_rate_changes`.

#### Scenario: Left and right come back together

- **WHEN** a mono input feeds the delay at full Reverse with Feedback at 0, at Delay times of 0.1, 0.4 and 1.5 s, and
  Spread is turned to 0.2, and separately to 0.8, for two seconds and returned to its centre
- **THEN** from three seconds later the two channels are identical
- Check: `app/FroggersDspParityTests.cpp`, `delay_reverse_keeps_left_and_right_together_after_spread_returns_to_centre`.

### Requirement: Spread delays the side its knob turns away from, and Ping-pong alternates the repeats

Spread SHALL delay exactly one channel, by its distance from the centre times 0.35 of the Delay time at either end: the
right channel below the centre, the left above it, neither at the centre. Ping-pong SHALL change nothing at 0, and at its
top SHALL put each repeat of a single input on the channel the previous repeat was not on. A single input SHALL be heard on
the left and then on the right even at Feedback 0, and at the top a held sound SHALL carry the same level on both sides, so
the control bounces the sound instead of panning it.

<!-- RESTATES-EXCEPT
at Feedback 0, outside Freeze, the right channel is exactly silent
  keeps: the right channel is exactly silent until the left has sounded
at Feedback 0.5 it carries the repeats the crossing brought over
  keeps: after that it carries
at Ping-pong p of 0.25, 0.5 and 0.75, the first repeat's right/left amplitude
  keeps: the first repeat's right/left amplitude is
with impulses of 0.1, 0.5 and 0.9, Feedback 0.5 and 0.9
  keeps: none
-->

#### Scenario: Ping-pong works under every other Delay control

- **WHEN** an impulse of 0.1 feeds the delay at Ping-pong's top, Delay time 0.1 s, with each of Spread 0.25 and 0.75,
  Reverse blend 1, Shift 1, Freeze 0.5 and the Freeze latch (pressed straight after the impulse) set in turn
- **THEN** at Feedback 0 and at 0.5, the right channel is exactly silent until the left has sounded
- **AND** after that it carries the sound the crossing brought over, peaking above 0.001
- Check: `app/FroggersDspParityTests.cpp`, `delay_ping_pong_steers_and_crosses_under_every_other_delay_control`.

#### Scenario: Spread's direction and size

- **WHEN** an impulse feeds the delay at 48 kHz, Delay time 0.3 s, Feedback 0, Ping-pong 0, with Spread at 0, 0.25, 0.5,
  0.75 and 1
- **THEN** the earlier channel's first echo arrives at the Delay time and the later channel's at the Delay time plus
  `|2 * Spread - 1| * 0.35` of it, each within one sample; the later channel is the right below 0.5 and the left above
- **AND** at 0.5 the two channels are identical at every sample
- Check: `app/FroggersDspParityTests.cpp`, `delay_spread_delays_the_side_its_knob_turns_away_from`.

#### Scenario: Ping-pong alternates the repeats at its top

- **WHEN** an impulse of 0.1 feeds the delay at 48 kHz, Delay time 0.1 s, Feedback 0.5, Spread at its centre, Ping-pong at 1
- **THEN** across the first six repeats, the odd repeats carry at least 10^6 times more energy on the left than on the
  right, and the even repeats the reverse
- **AND** with Ping-pong at 0 every one of those repeats carries equal energy on both channels
- **AND** at Ping-pong p of 0.25, 0.5 and 0.75, the first repeat's right/left amplitude is `sqrt(1 - p^2)`, within 2 %
- Check: `app/FroggersDspParityTests.cpp`, `delay_ping_pong_alternates_repeats_at_its_top`.

#### Scenario: Ping-pong bounces rather than pans

- **WHEN** a 110 Hz saw at level 0.4, held for 8 s, feeds the delay at 48 kHz, Delay time knob 0.7, Spread at its centre,
  Ping-pong at its top, Feedback 0, 0.5 and 0.9
- **THEN** over the last 4 s the left and right levels are within 0.5 dB of each other at every Feedback
- **AND** their sum is within 2 dB of the same sound's at Ping-pong 0
- **AND** an impulse at Feedback 0 gives one repeat on the left at the Delay time and one on the right at twice the Delay
  time, whose energies are within 2 dB, and nothing else
- Check: `app/FroggersDspParityTests.cpp`, `delay_ping_pong_bounces_instead_of_panning`.

### Requirement: Every Delay knob is heard on its own, in the direction it turns

Each Delay control that shapes the repeats SHALL change the first repeat as well as the later ones, at any Feedback setting.
Feedback drive SHALL make the repeats louder above its centre, at any Feedback.
Unless a scenario says otherwise, the checks here run at 48 kHz with Send and Wet/dry at their tops, Delay time knob 0.7 and
every other control at its registered default, on a 110 Hz saw at level 0.4 that restarts its `exp(-8t)` decay every 0.5 s,
and measure level as the mean square over the second half of a 4 s run.

#### Scenario: Feedback tone and Crush reach the first repeat

- **WHEN** Feedback is 0 and Feedback tone, then Crush, is swept across its travel
- **THEN** the wet output's energy above 3 kHz is at least 3 dB lower at Feedback tone 0.5 than fully open, and at least
  9 dB lower at 0
- **AND** the change Crush makes to the wet output, relative to the output itself, is at least -18 dB at 0.5 and at least
  -3 dB at its top
- **AND** the dry signal never changes
- Check: `app/FroggersDspParityTests.cpp`, `delay_tone_and_crush_reach_the_first_repeat`.

#### Scenario: Feedback drive raises the page above its centre

- **WHEN** Feedback drive is stepped through 0, 0.25, 0.5, 0.75 and 1 on the page's output, dry included, at Feedback 0, 0.5
  and 0.8 and Diffusion 0 and 0.5, over twelve pitches a whole tone apart from 65.4 Hz, at levels 0.2 and 0.6 and
  Wet/dry 0.5 and 1
- **THEN** no step lowers the output by more than 1.2 dB at any pitch
- **AND** averaged over the pitches, the top is at least 3 dB louder than the centre at every Feedback, 0 included
- Check: `app/FroggersDspParityTests.cpp`, `delay_feedback_drive_raises_the_page_above_its_centre`.

#### Scenario: Freeze lengthens before it holds

- **WHEN** Freeze is set before the first note, at 0.25, 0.5 and 0.75, at Feedback 0, 0.5 and 0.9, over a 12 s run
- **THEN** the wet level is never more than 0.5 dB below its level at Freeze 0
- Check: `app/FroggersDspParityTests.cpp`, `delay_freeze_lengthens_before_it_holds`.

#### Scenario: The Freeze button holds for good and the knob does not

- **WHEN** loud notes play, Freeze is closed by the button, or by the knob at its top, and the notes stop, at Delay times of 0.6,
  0.2, 0.05 and 0.01 s and with Feedback drive 0 and 1, Feedback tone 0.3 with Crush 0.6, and Reverse 0.5 each in turn
- **THEN** 30 s later the button's sound is within 0.5 dB of what it was, and notes played on meanwhile change it by exactly nothing
- **AND** the knob's has faded by 2 to 8 dB, and notes played on do enter it
- Check: `app/FroggersDspParityTests.cpp`, `delay_freeze_button_holds_for_good_and_the_knob_does_not`;
  `app/FroggersSurfaceTests.cpp`, `freeze_button_holds_what_the_delay_caught_end_to_end`.

#### Scenario: Freeze keeps loud playing at its level

- **WHEN** loud notes play at Freeze 0, Freeze is turned to 0.85, 0.95 or its top within 0.3 s, and the notes go on, at Delay
  times of 0.6, 0.2 and 0.05 s, Feedback 0, 0.5 and 0.9, and with Feedback drive 0 and 1, Feedback tone 0.3, Crush 0.6, Reverse
  0.5 and Ping-pong 0.5 and 1 each in turn
- **THEN** ten seconds later the wet level is no more than 3 dB below what it was before the turn
- Check: `app/FroggersDspParityTests.cpp`, `delay_freeze_keeps_loud_playing_at_its_level`.

#### Scenario: Diffusion holds its level across its travel

- **WHEN** white noise runs through the delay at Feedback 0.5 and Diffusion is swept from 0 to 1 in eighths
- **THEN** the wet level never falls more than 1 dB below the lower of its two ends
- **AND** the same sweep with a linear blend falls more than 2 dB below it
- Check: `app/FroggersDspParityTests.cpp`, `delay_diffusion_holds_its_level_across_its_travel`.

