# froggers-vco-topology Specification

## Purpose
The Froggers three-oscillator topology (exponential pitch, continuous Shape morph, self-contained phase modulation) with no hardcoded cross-VCO coupling, exposing Sheaf's VCO scope UI-state and envelope followers, and gated by the master clock's quarter-note pulse so pitch and amplitude gating stay independent.
## Requirements
### Requirement: Froggers oscillator topology is preserved
The app SHALL implement the Froggers three-oscillator topology: per-VCO pitch on a continuous exponential map from 27.5 Hz (A0) up to that VCO's own top: 1760 Hz (A6) for VCO1, 880 Hz (A5) for VCO2 and 440 Hz (A4) for VCO3; a continuous waveform **Shape** morph crossfading sine to saw over the lower half of its range and saw to square over the upper half; and per-VCO phase modulation driven by that VCO's **own** dedicated sine LFO whose frequency is an exponential function of a phase-modulation **rate** control. Each VCO SHALL keep its own LFO instance and its own phase-modulation depth control; the rate control MAY be a single control shared by all three LFOs. The registered pitch defaults SHALL map to 110 Hz, 220 Hz and 330 Hz for VCO1, VCO2 and VCO3 respectively.

#### Scenario: Shape morph sweeps continuously
- **WHEN** a VCO's Shape control is swept from minimum to maximum
- **THEN** the waveform morphs continuously from sine through saw to square without discontinuity

#### Scenario: Phase-modulation depth is self-contained
- **WHEN** any VCO's phase-modulation depth control is raised
- **THEN** only that VCO's phase is modulated
- **THEN** no other VCO's output changes as a result

#### Scenario: The phase-modulation rate control is shared by design
- **WHEN** the shared phase-modulation rate control is changed
- **THEN** every VCO whose own phase-modulation depth is above zero changes its LFO rate together
- **THEN** a VCO whose own phase-modulation depth is at zero stays unmodulated, unaffected by the rate

#### Scenario: Each VCO's pitch tops out an octave below the one before
- **WHEN** a VCO's normalized pitch control is set at 0, at the middle and at 1 of its travel with phase and ring modulation off
- **THEN** VCO1's mapping and running oscillator advance at 27.5, 220 and 1760 Hz, VCO2's at 27.5, 155.56 and 880 Hz, and VCO3's at 27.5, 110 and 440 Hz
- **THEN** this pitch mapping is the same at sample rates of 44.1, 48 and 96 kHz
- Check: `app/FroggersDspParityTests.cpp`, `vco_pitch_exp_map_matches_named_range`.

#### Scenario: The VCO audio modulation sources play in the same ranges
- **WHEN** each VCO's pitch control is at full travel with a sine shape
- **THEN** the VCO1, VCO2 and VCO3 Audio modulation sources run at 1760, 880 and 440 Hz, within 1 %
- Check: `app/FroggersModulationTests.cpp`, `vco_audio_sources_play_each_vco_in_its_own_range`.

#### Scenario: Filter key tracking reads each VCO through its own range
- **WHEN** the filter's key tracking follows the balance-weighted VCO pitches
- **THEN** each VCO's pitch is read through that VCO's own range
- Check: `app/FroggersAudioRoutingTests.cpp`, `filter_tracking_follows_actual_current_vco_and_balance_caches`.

#### Scenario: Registered default pitches survive reset
- **WHEN** the app registers its three pitch parameters or restores their registered defaults
- **THEN** their scene centers map to 110, 220 and 330 Hz respectively
- Check: `app/FroggersParameterModelTests.cpp`, `vco_registered_pitch_defaults_preserve_110_220_330_hz`.

### Requirement: No hardcoded cross-VCO coupling
The oscillator section SHALL contain no hardcoded VCO-to-VCO coupling terms. All inter-oscillator routing SHALL be expressed only through the modulation matrix.

#### Scenario: Cross-VCO routing requires an explicit assignment
- **WHEN** no modulation assignment links two VCOs
- **THEN** changing one VCO's parameters does not alter another VCO's output

#### Scenario: Default patch ships ordinary modulation assignments, not topology
- **WHEN** the app starts for the first time
- **THEN** the initial patch includes cross-oscillator modulation assignments at minimal depth
- **THEN** those assignments are ordinary modulation-matrix entries the operator can remove like any other
- **THEN** removing them restores full oscillator independence, with changing one oscillator no longer altering another

#### Scenario: Ring-modulation carriers are internal to their own VCO
- **WHEN** a VCO's ring modulator is processing
- **THEN** its carrier is an oscillator generated inside that VCO's own ring-mod stage
- **THEN** no other VCO's signal is read by that stage, so ring modulation adds no inter-oscillator routing

### Requirement: Phase modulation has a true zero position
The phase-modulation control SHALL be fully inert at its minimum position, with a smooth ramp from that floor into its active range. Ring-modulation depth SHALL behave the same way at its own floor, using the same shared ramp function, given its own floor and ramp width — but unlike phase-modulation depth, which shares one rate control across all three VCOs while each VCO's own depth is a pure amount, the Ring Mod control is not a pure amount: the same per-VCO control that ramps the ring-modulated amount in from its zero floor also sweeps that VCO's own ring-mod carrier frequency across its audio-rate range, so raising Ring Mod changes the carrier and the amount together, not the amount alone.

<!-- RESTATES-EXCEPT
at any carrier frequency
  keeps: that VCO's signal passes through its ring-mod stage unchanged
with no step
  keeps: raising the control past the floor ramps the ring-modulation amount up smoothly
-->

#### Scenario: Minimum position is silent modulation
- **WHEN** a VCO's phase-modulation control is at minimum
- **THEN** that VCO's phase receives zero modulation depth

#### Scenario: Ring modulation is inert at the bottom of its own control
- **WHEN** a VCO's ring-modulation control is at or below its own zero floor
- **THEN** that VCO's signal passes through its ring-mod stage unchanged, whatever carrier frequency the control would otherwise be sweeping toward
- **THEN** raising the control past the floor ramps the ring-modulation amount up smoothly, with no step, while its own carrier frequency sweeps upward across the same travel

#### Scenario: One ramp function serves every such control
- **WHEN** the phase-modulation and ring-modulation depth ramps are computed
- **THEN** both call the same shared ramp function, given their own floor and ramp width
- **THEN** the phase-modulation control's own behaviour is unchanged from before that function was shared

### Requirement: Oscillators expose Sheaf scope state
Each VCO SHALL expose the oscillator UI-state shape Sheaf's scope visualizer consumes — connection flag, scope writer reference, scope channel, and scope color — and SHALL accept a scope writer holder and color, publishing its UI state each block. The app SHALL NOT implement its own waveform drawing for VCO scopes.

#### Scenario: Scope visualizer binds without app drawing code
- **WHEN** the surface is built with VCO scope panels
- **THEN** each panel is driven by the standard Sheaf scope visualizer over the VCO's UI state
- **THEN** no bespoke waveform rasterization exists in the app

#### Scenario: Scope reports connected after processing
- **WHEN** the app has processed at least one block
- **THEN** each VCO's scope state reports connected
- **THEN** the panel renders a live waveform trace

### Requirement: Envelope followers on each oscillator
The app SHALL provide an envelope follower per VCO with fast attack and release characteristics matching the Froggers follower, feeding the three VCO envelope-follower modulation sources. Each follower SHALL read its VCO after that VCO's amplitude envelope, so it follows the notes as they are heard.

#### Scenario: Follower tracks oscillator level
- **WHEN** a VCO's output level rises and then falls
- **THEN** its envelope follower value rises quickly and decays more slowly
- **THEN** that value is available as a modulation source

#### Scenario: Followers rise and fall with each note
- **WHEN** the transport runs and VCO1's envelope has no attack, a short decay, no sustain and no release
- **THEN** VCO1's envelope follower falls below 0.05 between quarter-note pulses and rises above 0.2 on them
- Check: `app/FroggersAudioRoutingTests.cpp`, `vco_envelope_followers_rise_and_fall_with_each_note`.
- **WHEN** the transport then stops
- **THEN** VCO1's envelope follower, as the modulation reads it, holds the level it had when the transport stopped

### Requirement: The transport pulse gates the instrument; pitch stays on the pitch controls
The running transport's quarter-note pulse SHALL be the sole trigger for sound: while the transport runs, the amplitude envelope opens and closes in time with the quarter-note pulse. Oscillator pitch SHALL come solely from the pitch controls — there is no other source of transposition. While the transport is stopped and Freeze is not latched, the instrument SHALL be silent regardless of any other parameter setting; while Freeze is latched, the amplitude envelope SHALL stay open and the instrument SHALL keep sounding whether or not the transport is running.

#### Scenario: A running transport gates the amplitude envelope
- **WHEN** the transport is running
- **THEN** the amplitude envelope opens and closes in time with the transport's quarter-note pulse
- **THEN** oscillator pitch is determined solely by the pitch controls, unaffected by the pulse

#### Scenario: Transport stopped is silence, unless Freeze is latched
- **WHEN** the transport is not running and Freeze is not latched
- **THEN** the instrument produces no audible output, regardless of any other parameter setting
- **WHEN** the transport is not running and Freeze is latched
- **THEN** the amplitude envelope stays open and the instrument keeps sounding

### Requirement: Envelope times map exponentially
THE attack, decay and release controls SHALL map their position to time
exponentially, matching every other time and frequency control in the
instrument, so that equal movements of the control produce equal ratios of
time rather than equal differences. Their minimum positions SHALL sit at a
short but non-zero time, so that a control at minimum is fast rather than
instantaneous. The Grace control SHALL map exponentially too, through a
mapping that reaches exact zero at its minimum, because no minimum hold is a
real setting: it needs the exponential travel AND the true zero, not a choice
between them. (Amended: this required Grace to stay LINEAR, on the ground that
an exponential mapping cannot reach zero. That holds for the floored mapping
the other three use, not for exponential mappings generally -- a zeroed
exponential is exact at both ends, and the instrument already used one for the
sample-rate reducers. Linear spent the bottom twentieth of Grace's travel on
its entire useful short-hold range.)

#### Scenario: Equal movements give equal ratios
- **WHEN** the attack control is moved from its minimum to its midpoint, and
  again from its midpoint to its maximum
- **THEN** each movement multiplies the attack time by the same ratio

#### Scenario: A randomized envelope keeps its transient
- **WHEN** envelope times are randomized repeatedly
- **THEN** most draws produce a fast attack, and long attacks are the
  minority rather than half the draws

#### Scenario: Grace still reaches zero
- **WHEN** the Grace control is at its minimum
- **THEN** there is no minimum hold at all

### Requirement: Control bounds stay inside the useful range
EVERY control's bounds SHALL sit where the control still does something
audible. A control at either extreme SHALL produce a usable setting rather
than a silent or inert one, so that randomizing a control explores its
character instead of disabling it. Controls whose zero position is a real
setting — phase-modulation depth, ring-modulation depth, the Filter page's
dry-to-filtered mixes and Grace — SHALL keep reaching true zero; turning an
effect off belongs to those controls alone. Fold has no such position: its
travel maps exponentially between two nonzero divisors, so it always folds by
some nonzero amount and cannot be turned off. (Peak gain and Scoop depth are
removed by this change; the Filter mixes' bottom is the dry signal, proposal
D-MIX, approved by Diego 2026-11-14.)

<!-- RESTATES-EXCEPT
**WHEN** phase-modulation depth, ring-modulation depth, peak gain or scoop depth is at its minimum
  keeps: phase-modulation depth, ring-modulation depth
**WHEN** the resonant peak, the scoop or the comb has its frequency randomized
  keeps: has its frequency
-->

#### Scenario: A randomized patch stays audible
- **WHEN** every parameter is randomized
- **THEN** the instrument sounds at a usable level, without a sustain so low
  or an envelope so slow that notes disappear

#### Scenario: A randomized effect is audibly present
- **WHEN** a main filter, the peak/notch filter or the comb has its frequency
  randomized
- **THEN** that effect lands within the audible range and is heard working,
  rather than sitting below hearing where it does nothing

#### Scenario: Off is still reachable where off is meaningful
- **WHEN** phase-modulation depth, ring-modulation depth or a Filter page
  mix is at its minimum
- **THEN** that effect contributes nothing at all

### Requirement: Phase modulation has no rate control

Phase modulation SHALL run at one fixed rate of 2 Hz (proposal D-PM, approved by Diego 2026-11-14), shared across all three VCOs. The per-VCO depth controls alone SHALL set the size of the swing and SHALL be the only way to turn phase modulation off. No Audio-page control SHALL change the rate.

#### Scenario: Off lives on the depth controls alone

- **WHEN** every VCO's PM depth control is at minimum
- **THEN** no phase modulation is applied

#### Scenario: The fixed rate is 2 Hz

- **WHEN** a VCO's PM depth is nonzero and the modulation's period is measured
- **THEN** the period is that of 2 Hz, within the tolerance task M5 sets from the measurement
- Check: not yet delivered; execution task E1. The rate today is a 2 Hz minimum to 20 Hz maximum range (`openspec/story.md` AUD-12 records "PM floor set to 2 Hz"); the fixed rate is the 2 Hz minimum with the depth scaling that rate already carries, and the modulation-preview slate's own VCOs in `app/FroggersModulation.hpp` pass the same fixed rate.

### Requirement: Shared frequency-adaptive waveform source
The VCO SHALL reuse Sheaf AdaptiveWavetable generation and evaluation for saw and square, with one immutable shared table bank prepared outside audio processing. The sine endpoint SHALL retain the existing sine evaluation. All six VCO instances SHALL use the same waveform implementation without sharing mutable phase or filter state.

#### Scenario: Shape retains its meaning
- **WHEN** Shape is 0, 0.5 or 1
- **THEN** the source is respectively the existing sine, a mipmapped ascending saw, or a mipmapped square
- **THEN** adjacent endpoints crossfade over their existing halves of the control range
- Check: `app/FroggersDspParityTests.cpp`, `vco_eval_wave_morph_sine_saw_square_endpoints`

#### Scenario: Table selection follows carrier pitch
- **WHEN** carrier frequency or host sample rate changes
- **THEN** table selection receives that carrier frequency and half of the 4× internal sample rate as its frequency ceiling
- **THEN** Sheaf's level selection and interpolation are used without a new selection algorithm
- Check: none in the gate; the level choice is Sheaf's AdaptiveWavetable unchanged. This does not assert a strict spectral cutoff under interpolation or modulation.

#### Scenario: Processing starts with prepared data
- **WHEN** any supported host or a standalone modulation source starts processing
- **THEN** waveform tables are already prepared and Process only reads them
- **THEN** generating tables, allocating storage and first-use initialization do not occur in Process
- Check: `app/FroggersDspParityTests.cpp`, `vco_construction_prepares_one_shared_bank`

### Requirement: Mipmapping supplements complete oscillator oversampling
The oscillator SHALL retain four PM/waveform/ring substeps per host-rate frame. Where the VCO runs at the host rate (the browser build, `Vco::Process`), the substeps SHALL be followed by the existing 4×→2×→1× halfband FIR cascade; where the engine runs at four times the host rate (the native app and the modulation slate's VCOs, `Vco::ProcessEngineSample`), each substep SHALL be one engine sample and the engine's output stage SHALL do the decimation. Carrier/PM/ring phase advance ordering, pitch mapping, defaults, modulation floors, reset and recovery SHALL remain as specified by the existing instrument.

#### Scenario: Modulation remains inside oversampling
- **WHEN** PM and ring modulation are active
- **THEN** mipmapped waveform lookup occurs at the PM-offset phase before ring multiplication within each substep
- **THEN** the complete result is decimated by both existing halfband stages in the browser build, and by the engine's output stage in the native app
- Check: `app/FroggersDspParityTests.cpp`, `vco_active_modulation_matches_full_convolution`, `vco_nonfinite_lookup_preserves_reset_recovery` cover the browser build's path (`Vco::Process`); the native app's path through `ProcessEngineSample` and the output stage has no check yet

