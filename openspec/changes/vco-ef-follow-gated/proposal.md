## Why

The VCO1–3 EF modulation sources follow free-running copies of the oscillators that no envelope
gates, so each sits near one level set by its Shape (about 0.82 for a sine, 1.0 for a square) and
does not follow the notes. The owner wants them to work like External Audio EF, which follows the
signal as it is played (R1).

## What Changes

- Each VCO envelope follower reads that VCO after its amplitude envelope, the signal the scope
  draws, one engine sample after the audio path produces it.
- The VCO Audio sources are unchanged.

## Impact

`app/FroggersModulation.hpp`, `app/FroggersAppCore.hpp`, `app/FroggersAudioRoutingTests.cpp`,
`MANUAL.md`, spec `froggers-vco-topology`.
