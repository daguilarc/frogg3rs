## Why

All three VCOs span the same six octaves (27.5–1760 Hz), so Randomize puts each of them anywhere in
that range with equal likelihood, and two of three often land high. The owner wants randomized
patches to sound heavier (R1).

## What Changes

- VCO1 keeps 27.5–1760 Hz (A0–A6). VCO2 spans 27.5–880 Hz (A0–A5) and VCO3 27.5–440 Hz (A0–A4):
  each top is an octave below the one before, over a shared floor (R2).
- The filter's key tracking reads each VCO's pitch through that VCO's own range.
- Registered defaults still sound at 110, 220 and 330 Hz.
- Saved patches keep their knob positions, so VCO2 and VCO3 in them sound lower.

## Impact

`app/dsp/Vco.hpp`, `app/dsp/FilterFx.hpp`, `app/FroggersAppCore.hpp`, `app/FroggersParameters.hpp`,
their tests, `MANUAL.md`, `QUICK_DICT.md`, spec `froggers-vco-topology`.
