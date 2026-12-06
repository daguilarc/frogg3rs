# Owner specification (R1, 2026-11-29), verbatim

R2–R4 in `../rulings.md` amend it: DMIX is replaced by DIFF, and the wet/dry mix moves outside the device (left jack post-delay, right jack pre-delay).

---

# Implement a unified morphable conventional/granular delay page for Froggers Guitar

Implement a new Delay page for the Daisy Field Guitar variant of Froggers.

The effect must unify conventional digital delay, modulated delay, multitap delay, diffuse delay, and granular delay within a single DSP engine, sharing one circular audio history buffer per processed channel and one regenerative feedback topology.

The design must maximize the usefulness of the Daisy Field's eight physical knobs. No grain-specific parameter should become functionally redundant simply because the granular morph amount is zero.

Preserve Froggers' existing philosophy of continuous parameter modulation, CV integration, nonlinear sound transformation, and fuegoization.

## 1. Repository inspection

Before modifying code:

- Read the README, Daisy manual, firmware source, build configuration, and relevant tests.
- Identify the Guitar-specific page architecture, parameter storage, modulation routing, FUEG behavior, knob pickup, OLED rendering, and audio signal chain.
- Identify existing SDRAM allocations, sample rate, audio block size, channel architecture, and DSP dependencies.
- Identify existing delay, interpolation, all-pass, oscillator, saturation, and random-number utilities that can be reused.
- Follow existing coding conventions and architectural patterns.
- Preserve the behavior of the Solo variant and all existing Guitar pages.
- Do not remove or repurpose the existing pure delay or comb filter parameters.
- Preserve existing parameter identifiers and serialized state wherever applicable.

Resolve implementation details against the actual repository rather than assuming particular filenames or interfaces.

## 2. Delay page parameter layout

Implement the following eight controls:

| Parameter | Conventional interpretation | Granular interpretation |
|---|---|---|
| TIME | Delay time | Nominal grain source age |
| FDBK | Feedback gain | Feedback gain |
| DMIX | Wet/dry balance | Wet/dry balance |
| GRAN | Conventional-to-granular morph | Conventional-to-granular morph |
| SIZE | All-pass diffusion amount | Grain duration |
| PTCH | Bipolar delay-time modulation | Grain transposition |
| SPRD | Multitap temporal spacing | Randomized grain source displacement |
| FUEG | Existing page-local fuegoization | Existing page-local fuegoization |

All seven DSP parameters must participate in the existing modulation and parameter-management systems wherever supported.

Maintain a single normalized value for each physical parameter. Derive its conventional and granular interpretations independently from that value.

Do not switch parameter meanings at a discrete GRAN threshold. Both interpretations must operate simultaneously at intermediate GRAN values.

Retain DMIX as an independently modulatable parameter. Do not replace wet/dry mixing with separate dry and wet hardware outputs.

## 3. Parameter mappings

### TIME

- Exponential mapping from 1 ms to 5 seconds.
- Controls nominal conventional delay time and nominal granular source age.
- Smooth changes sufficiently to prevent clicks while preserving intentional tape-style pitch shifts.

### FDBK

- Range: 0–1.10.
- Use a monotonic nonlinear mapping that provides finer control near unity.
- Provide controlled regenerative feedback above unity.
- Document the exact mapping and the knob position corresponding to unity feedback.

### DMIX

- Range: 0–1.
- Linear dry/wet crossfade.
- Zero must produce an unchanged dry signal.
- One must produce exclusively the wet signal.
- Support continuous CV modulation and fuegoization.

### GRAN

- Range: 0–1.
- Linear conventional-to-granular crossfade.
- Zero produces exclusively conventional delay.
- One produces exclusively granular delay.
- Intermediate values continuously combine both readers.
- Support continuous CV modulation and fuegoization.

### SIZE

Conventional interpretation:

- Linear mapping of diffusion amount.
- Controls a short cascade of all-pass filters.
- Zero produces no diffusion.
- Maximum produces dense, smeared, reverberant echoes.
- Use stable all-pass coefficients and bounded internal state.

Granular interpretation:

- Exponential grain-duration mapping from 5–500 ms.

### PTCH

PTCH must use a symmetric, zero-centered, normalized hyperbolic sine mapping for both interpretations.

Given normalized parameter value x in [0, 1]:

    u = 2 * x - 1
    b = sinh(k * u) / sinh(k)

Use an initial curvature coefficient k = 2.5.

The resulting bipolar value b must satisfy:

- b(0.0) = -1.0
- b(0.5) = 0.0
- b(1.0) = +1.0
- b(1 - x) = -b(x)

This mapping provides finer resolution near neutral pitch and progressively greater sensitivity toward the extremes.

Do not use arcsinh for the forward mapping. Arcsinh is appropriate only for the inverse mapping.

Conventional interpretation:

    modulation_depth_ms = 5.0 * b

- Bipolar delay-time modulation depth from −5 to +5 ms.
- Exact center disables modulation.
- Negative and positive values produce opposite modulation polarity.
- Use a low-cost internal modulation oscillator at a fixed, musically useful rate, initially approximately 0.5 Hz.
- Constrain modulation excursions to valid delay bounds.
- Existing external modulation of TIME must remain independently available.

Granular interpretation:

    semitones = 24.0 * b
    playback_increment = exp2(semitones / 12.0)

- Continuous transposition from −24 to +24 semitones.
- Exact center produces zero semitones and unity playback speed.
- Minimum playback increment: 0.25.
- Maximum playback increment: 4.0.

Use the same mapped bipolar value for both interpretations.

Calculate sinh and pitch-ratio mappings at control rate or grain creation, not per audio sample. Precompute constant denominators where appropriate.

If the existing parameter architecture requires an inverse mapping for pickup or synchronization, use:

    x = 0.5 * (1 + asinh(b * sinh(k)) / k)

Clamp inputs and outputs to their valid domains.

### SPRD

Conventional interpretation:

- Linear control of spacing between multiple delay taps derived from TIME.
- Zero produces a single conventional delay tap.
- Increasing values introduce progressively separated secondary echoes.
- Initially implement three taps.
- Normalize tap weights to avoid unintentionally increasing feedback gain.

Granular interpretation:

- Linear control of randomized temporal displacement around the nominal TIME source age.
- Zero produces deterministic source positions.
- Maximum produces substantially dispersed grain positions.
- Use a bounded displacement range related to TIME and grain duration.

### FUEG

- Preserve the existing page-local fuegoization mechanism.
- Apply the repository's existing parameter eligibility, randomization, modulation, and safety conventions.

## 4. Defaults and bipolar parameter invariants

Use the following initial defaults:

| Parameter | Default |
|---|---|
| TIME | Approximately 350 ms |
| FDBK | Approximately 35% |
| DMIX | 0% |
| GRAN | 0% |
| SIZE | 0% |
| PTCH | Semantic zero |
| SPRD | 0% |
| FUEG | Existing default |

Existing patches must retain their original sound.

All bipolar parameters introduced by this feature must default to their semantic zero rather than their minimum mapped value.

For normalized storage in [0, 1], initialize bipolar parameters to 0.5.

Specifically, PTCH must initialize to:

- Normalized value: 0.5.
- Mapped bipolar value: 0.0.
- Conventional modulation depth: 0 ms.
- Granular transposition: 0 semitones.
- Granular playback increment: 1.0.

Ensure initialization, factory defaults, parameter resets, knob pickup, modulation offsets, and OLED rendering respect this distinction.

Zero modulation input must preserve the parameter's base value.

Apply modulation in accordance with the existing Froggers modulation architecture. Document whether modulation is applied before or after nonlinear mapping and ensure the resulting behavior is consistent and predictable.

Prefer modulation in normalized parameter space before nonlinear mapping if compatible with existing architecture.

Do not introduce an undocumented center dead zone.

Do not change existing pages' bipolar mappings or defaults as part of this feature.

## 5. Shared delay architecture

Insert the new delay stage after the existing Guitar filter processing and before final output processing, subject to verification of the actual signal chain.

Allocate one shared circular audio history buffer per processed channel in onboard SDRAM using the repository's existing allocation conventions.

Small auxiliary buffers for all-pass diffusion are permitted.

Do not require:

- An SD card.
- Filesystem access.
- External samples.
- Dynamic memory allocation.
- Additional hardware.

Size the history buffer to support:

- Maximum nominal delay time.
- Maximum grain duration.
- Minimum and maximum granular playback increments.
- Maximum grain-position displacement.
- Conventional multitap spacing.
- Conventional delay modulation.
- Interpolation safety margins.

Derive and document the required capacity from these constraints.

Do not assume that a five-second nominal delay requires only five seconds of storage.

Continuously record incoming audio plus processed feedback.

Both conventional and granular readers must read from the same history buffer.

## 6. Conventional delay reader

Implement a fractional-sample conventional delay reader with:

- Interpolated reads.
- Smoothed delay-time changes.
- Intentional tape-style pitch shifts during TIME modulation.
- Bipolar periodic delay-time modulation controlled by PTCH.
- Multitap temporal dispersion controlled by SPRD.
- All-pass diffusion controlled by SIZE.

### Multitap processing

Use three read taps derived from the nominal TIME value.

A suggested starting arrangement is:

    tap0 = TIME
    tap1 = TIME * (1 + 0.25 * SPRD)
    tap2 = TIME * (1 + 0.75 * SPRD)

These ratios are starting points, not mandatory constants.

Ensure:

- Secondary taps have zero weight when SPRD is zero.
- Secondary tap weights increase smoothly with SPRD.
- Combined tap weights sum to one.
- All read positions remain valid.
- Parameter modulation does not produce abrupt discontinuities.

Apply conventional PTCH modulation coherently across the taps.

### Diffusion processing

Process the conventional tap mixture through a small cascade of all-pass filters.

Use short, preferably nonuniform delay lengths to reduce obvious periodic resonances.

SIZE controls diffusion through stable coefficients and/or a continuous dry/diffused crossfade.

At SIZE zero, the diffusion stage must be transparent.

Ensure the diffusion network cannot become independently unstable.

The conventional reader should cover:

- Clean digital delay.
- Modulated tape-like delay.
- Multitap rhythmic delay.
- Diffuse, reverberant delay.
- Combinations of these behaviors.

## 7. Granular delay reader

Implement a real-time granular reader using the shared circular history buffer.

Requirements:

- Fixed-size, preallocated grain voice pool.
- Approximately four overlapping grains under steady-state conditions.
- Initially eight available voices to accommodate parameter transitions.
- Hann or another suitable smooth grain envelope.
- Fractional-sample interpolation.
- Independent read position, playback increment, duration, envelope phase, and active state per grain.
- Latch grain duration, playback increment, and initial read position when spawning each grain.
- Apply parameter changes to newly spawned grains without abruptly resetting existing grains.
- Derive grain spawning interval from grain duration divided by the target overlap count.
- Normalize overlapping grain amplitudes to prevent excessive gain and unnecessary amplitude modulation.
- Use a bounded, real-time-safe pseudorandom generator.

Do not normalize by an arbitrarily small instantaneous envelope sum in a manner that defeats grain fade-ins and fade-outs or causes excessive gain.

SPRD controls temporal displacement of grain starting positions.

At zero spread, source positions must be deterministic.

At maximum spread, grains should sample a substantially wider portion of recorded history.

### Grain read safety

Explicitly account for the relationship between:

- Write-head advancement.
- Grain playback increment.
- Grain duration.
- Starting read position.
- Available recorded history.
- Interpolation requirements.

For a forward-playing grain with initial source age A, playback increment r, and elapsed sample count n, the approximate source age is:

    age(n) = A + (1 - r) * n

Derive valid starting-age bounds over the entire lifetime of each grain.

Account for interpolation guard samples and actual read/write ordering.

Grain read heads must not:

- Enter unwritten regions.
- Cross the current write head.
- Read overwritten history.

Circular index wrapping alone is insufficient to establish read safety.

When requested parameters are incompatible with available history, apply a documented, deterministic adjustment to the effective source position or displacement.

Handle startup and partially populated history explicitly.

If the grain voice pool becomes exhausted during rapid parameter changes, use a bounded scheduling policy that does not abruptly truncate audible grains.

## 8. Unified morph and feedback topology

Use the following conceptual processing order:

    conventional = ProcessConventionalReader(
        buffer, TIME, SIZE, PTCH, SPRD
    )

    granular = ProcessGranularReader(
        buffer, TIME, SIZE, PTCH, SPRD
    )

    wet = lerp(conventional, granular, GRAN)

    feedback = ProcessFeedback(wet * FDBK)

    buffer.write(input + feedback)

    output = lerp(input, wet, DMIX)

The crossfaded wet signal must feed back into the shared buffer.

Do not implement independent conventional and granular feedback loops.

Both readers must operate on audio that may already have undergone previous conventional or granular processing.

This topology must support recursive:

- Pitch transposition.
- Diffusion.
- Temporal displacement.
- Multitap dispersion.
- Granulation.
- Hybrid combinations of these effects.

Use a linear GRAN crossfade rather than an equal-power crossfade because the readers can produce correlated signals.

Do not independently scale dual-purpose parameters by GRAN. The crossfade itself determines the relative contribution of their conventional and granular interpretations.

For example, at GRAN = 0.5:

- SIZE simultaneously controls conventional diffusion and granular duration at their full mapped values.
- PTCH simultaneously controls conventional modulation and granular transposition using the same sinh-mapped bipolar value.
- SPRD simultaneously controls conventional multitap spacing and granular displacement.

DMIX controls only the final output mixture. It must not directly attenuate the shared feedback loop.

## 9. Feedback stability and signal protection

The shared feedback processor must include:

- DC blocking.
- Bounded soft saturation.
- Protection against NaN and infinity.
- Appropriate feedback and output amplitude limits.

Preserve approximately linear behavior at ordinary signal levels.

Avoid unnecessary coloration of conventional delay at conservative feedback settings.

Account for the possible peak gain of:

- All-pass diffusion.
- Interpolated delay reads.
- Multiple conventional taps.
- Overlapping granular voices.
- Morph crossfading.
- Feedback above unity.

Do not assume that normalized tap weights or unity all-pass frequency response alone guarantee bounded instantaneous amplitudes.

Ensure feedback above unity produces controlled regeneration rather than numerical instability or uncontrolled output.

Avoid hard clipping during normal operation.

Apply signal protection without altering the original dry signal when DMIX is zero.

## 10. Real-time performance

- No heap allocation, logging, filesystem operations, locks, or blocking calls in the audio callback.
- Avoid expensive transcendental calculations per sample.
- Calculate exponential and hyperbolic parameter mappings at control rate or grain creation.
- Use precomputed window tables or efficient envelope calculations.
- Reuse existing interpolation and oscillator utilities where appropriate.
- Smooth continuous parameters to prevent zipper noise.
- Maintain valid state during rapid CV modulation and FUEG randomization.
- Keep processing cost bounded independently of parameter values.
- Continue recording the history buffer when DMIX is zero.
- Do not clear delay history when changing UI pages.
- Verify SDRAM initialization and linker placement.
- Preserve existing stereo behavior.

Allow either reader to become computationally inactive at its corresponding inaudible GRAN endpoint, but only if reactivation occurs smoothly without clicks, missing grain history, or abrupt diffusion-state changes.

Do not sacrifice modulation responsiveness to optimize endpoint processing.

Prioritize predictable real-time behavior over premature optimization.

## 11. UI integration

Add a Guitar-specific Delay page using the existing page-selection mechanism.

Use the following labels:

    TIME FDBK DMIX GRAN
    SIZE PTCH SPRD FUEG

Integrate with:

- Existing knob pickup.
- Parameter storage.
- Modulation assignments.
- CV routing.
- FUEG.
- OLED rendering.
- Preset or state persistence, if applicable.

Display meaningful units wherever supported.

For dual-purpose parameters, prefer compact representations that communicate both interpretations.

Examples:

- SIZE: diffusion percentage / grain milliseconds.
- PTCH: signed modulation depth / signed semitones.
- SPRD: normalized dispersion percentage.

The OLED must display semantic parameter values rather than raw normalized storage values.

At PTCH's neutral position, display zero rather than 50% or a negative endpoint.

Do not introduce abrupt display or parameter-mode changes at arbitrary GRAN thresholds.

Preserve existing UI conventions and avoid unrelated interface redesign.

## 12. Host-side DSP verification

Structure the DSP engine so it can be tested on a desktop computer without Daisy hardware.

Add automated tests using the repository's existing test framework or a minimal standalone C++ harness.

Compile and execute host tests with AddressSanitizer and UndefinedBehaviorSanitizer where supported.

### Parameter mapping tests

Verify:

- All parameter mappings are finite, bounded, and monotonic where appropriate.
- TIME and granular SIZE have correct exponential endpoints.
- DMIX and GRAN have correct linear endpoints.
- FDBK includes the intended unity and above-unity regions.
- PTCH initializes to exact semantic zero.
- PTCH maps normalized endpoints to −24 and +24 semitones.
- PTCH maps normalized endpoints to −5 and +5 ms conventional modulation depth.
- PTCH is symmetric around its midpoint.
- PTCH has finer resolution near zero than near its endpoints.
- PTCH playback increment is exactly 1.0 at neutral pitch.
- PTCH playback increment reaches 0.25 and 4.0 at its endpoints.
- Forward and inverse mappings round-trip within floating-point tolerance, if inverse mapping is implemented.
- Zero modulation preserves base parameter values.
- Factory resets restore correct bipolar defaults.

Do not assume that 25% and 75% knob positions correspond to octave transpositions under the sinh mapping.

For pitch tests, calculate the normalized parameter values corresponding to the desired semitone intervals using the inverse mapping.

### Conventional behavior tests

Verify:

- DMIX zero produces an unchanged dry signal.
- GRAN zero produces exclusively conventional delay.
- An impulse produces the expected delay timing with neutral conventional parameters.
- Feedback zero produces no recirculating echoes.
- Successive echoes decay approximately according to feedback gain at conservative signal levels, accounting for feedback filtering.
- SIZE zero produces transparent diffusion behavior.
- Increasing SIZE produces measurable temporal diffusion.
- Centered PTCH disables conventional delay-time modulation.
- Noncentered PTCH produces measurable periodic delay-time variation.
- SPRD zero produces a single tap.
- Nonzero SPRD produces expected secondary taps.
- Tap weighting does not introduce unintended gain.

### Granular behavior tests

Verify:

- GRAN one produces exclusively granular delay.
- Grain duration corresponds to SIZE.
- PTCH mapped to +12 semitones produces approximately octave-up playback.
- PTCH mapped to −12 semitones produces approximately octave-down playback.
- Pitch accuracy using FFT or another appropriate frequency estimator with sufficiently long grains.
- SPRD zero produces deterministic grain source positions.
- Increasing SPRD increases measured temporal displacement.
- Grain overlap remains bounded.
- Grain envelopes do not produce abrupt truncation artifacts.
- Grain amplitude normalization preserves smooth envelopes.

### Morph behavior tests

Verify:

- Intermediate GRAN values combine both readers correctly.
- SIZE affects both conventional diffusion and granular duration.
- PTCH affects both conventional modulation and granular transposition.
- SPRD affects both conventional multitap spacing and granular displacement.
- Rapid GRAN transitions do not produce unacceptable discontinuities.
- Recursive granular transformations occur through the shared feedback loop.
- Neither reader becomes unintentionally audible at its excluded endpoint.
- DMIX modulation does not directly change internal feedback gain.
- Delay history persists when DMIX is zero and when UI pages change.

### Safety and robustness tests

Cover:

- Circular-buffer wraparound.
- Startup and partially initialized history.
- Extreme combinations of delay time, pitch, grain duration, and spread.
- Rapid parameter modulation.
- FUEG randomization.
- Grain pool exhaustion.
- Feedback above unity.
- Sustained silence.
- Impulse and sustained sine-wave inputs.
- Millions of randomized processing samples without invalid memory accesses, NaN, infinity, or unbounded output.

Use deterministic random seeds for reproducibility.

Add explicit read-position assertions in host test builds. Sanitizers alone cannot detect logically invalid reads that remain within allocated memory.

Test grain read-position invariants against an independent reference calculation where practical.

Where practical, export representative test signals as WAV files for listening and spectral analysis.

Define measurable acceptance tolerances for numerical, spectral, and discontinuity tests. Document their justification.

## 13. Firmware build and memory verification

Compile both Guitar and Solo firmware variants.

Run all existing repository tests.

Inspect the ARM ELF file and linker map using available ARM toolchain utilities.

Report:

- Delay history buffer size.
- Auxiliary diffusion buffer size.
- Grain voice state size.
- Total incremental SDRAM consumption.
- Total incremental internal SRAM consumption.
- Firmware binary size changes.
- Remaining memory headroom.

Verify actual linker placement rather than relying solely on source-level allocation attributes.

Confirm that SDRAM is initialized before the delay buffer is accessed.

Confirm that existing firmware variants remain compatible with their intended hardware.

## 14. Hardware CPU profiling

Implement an optional compile-time profiling mode using libDaisy's CpuLoadMeter, if supported by the installed version, or the Cortex-M7 cycle counter.

Measure:

- Average audio callback utilization.
- Peak audio callback utilization.
- Incremental processing cost of the new delay engine, where practical.

Display profiling results on the OLED or use the repository's existing diagnostics interface.

Update the display outside the audio callback.

Derive the callback deadline from the actual sample rate and block size.

Provide a reproducible hardware stress-test procedure covering:

- All existing Guitar DSP stages enabled.
- Maximum conventional diffusion.
- Maximum multitap dispersion.
- Maximum granular overlap.
- Intermediate GRAN values with both readers active.
- Rapid CV modulation.
- FUEG randomization.
- High feedback.
- Extreme grain pitch and duration settings.
- Rapid DMIX and GRAN transitions.
- Sustained operation sufficient to observe intermittent deadline overruns.

Target peak callback utilization below 75% under representative worst-case conditions.

If the target is exceeded, identify bottlenecks and optimize before reducing functionality.

Do not infer Cortex-M7 performance from desktop execution speed.

Do not claim hardware validation unless firmware has actually been executed and measured on the Daisy Field.

## 15. Documentation

Update the Daisy manual with:

- Delay page controls.
- Dual-purpose parameter mappings.
- Shared-buffer feedback architecture.
- Continuous GRAN morph behavior.
- Zero-centered bipolar parameter conventions.
- The normalized sinh mapping and its curvature coefficient.
- The distinction between semitone mapping and exponential playback-rate conversion.
- Grain overlap and scheduling.
- Feedback regeneration.
- Effective read-position restrictions.
- CPU and memory requirements.
- Hardware profiling instructions.

Include example patches for:

- Clean digital delay.
- Modulated tape-like delay.
- Rhythmic multitap delay.
- Diffuse ambient delay.
- Subtle granular detuning.
- Octave-up shimmer.
- Descending granular echoes.
- Granular clouds.
- Metallic resonances.
- Regenerative drones.
- CV-controlled transitions between conventional and granular processing.
- CV-modulated wet/dry balance.

Explain explicitly that intermediate GRAN values allow SIZE, PTCH, and SPRD to influence both processing mechanisms simultaneously.

Explain that PTCH's nonlinear mapping provides finer control around neutral pitch without sacrificing extreme transposition.

Provide approximate knob positions for musically relevant pitch intervals using the actual implemented mapping.

## 16. Scope and final deliverables

Keep changes scoped to this feature.

Avoid unrelated refactoring or new dependencies unless technically necessary.

Do not introduce separate delay modes that require additional page switching.

Do not add SD card dependencies.

After implementation, report:

1. Files modified.
2. DSP architecture.
3. Final parameter mappings and defaults.
4. Bipolar mapping and modulation behavior.
5. Feedback stability measures.
6. SDRAM and internal memory consumption.
7. Host-side test results.
8. Firmware build results.
9. Hardware profiling results, if available.
10. Known limitations and outstanding hardware validation requirements.
11. Deviations from this specification and their technical justification.

Clearly distinguish host-verified, compile-verified, and hardware-verified results.

Do not fabricate test results or claim that unexecuted tests passed.
