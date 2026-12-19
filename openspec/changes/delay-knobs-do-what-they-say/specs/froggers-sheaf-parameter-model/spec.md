## ADDED Requirements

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

## MODIFIED Requirements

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
