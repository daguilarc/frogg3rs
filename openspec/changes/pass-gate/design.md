# Design

## D1. The gate

Guitar's: the size of the input through a 5 Hz one-pole low-pass, open above 0.002 and closed below 0.001. It runs once per device frame on the input after the DC blocker, so an interface's offset cannot hold it open, and before the feedback guard's gain.

While the guard is muting the input the gate does not close. Otherwise a muted howl would read as silence, the VCOs would come in, the microphone would hear them, and the two would take turns.

It starts closed each time Pass turns on.

## D2. The fade

The gate moves between 0 and 1 in a straight line over 5 ms. The chain input is the VCO mix at 0, the Guitar mix at 1, and a weighted sum between. At 0 it is the VCO mix exactly, so Pass with no input is None or Mod sample for sample.

## D3. The Drive and Filter limit

`PassLevelLimit` keeps those pages within 6 dB of what goes into the chain. It is there for the input, and the plain VCOs are not limited. But those pages hold what they amplified, the Comb for up to 100 ms, so a limit that came and went with the gate let bursts out: up to 0.96 as a note of 0.006 died away, and 33 dB over a soft tone as it started.

- It follows the level of the input's share of the chain alone, never the VCOs'. A soft note is not measured against VCOs that were sounding a moment before.
- It takes hold with the gate, and lets go only as the VCOs sound, in proportion to their level: about 100 ms at the default patch's. Once let go it stays so until the gate opens.
- With no VCO sounding it never lets go, and what the pages hold dies away unheard. A microphone therefore cannot hear it and open the gate again.

## D4. No proof

The gate is two comparisons and a clamped ramp, and what could be wrong is how it meets the guard, the limit and the envelopes. That is settled by running it.

## D5. Broken samples

A sample that is not a finite number would stay in the DC blocker and the gate's level for good, and silence the input and the VCOs until the mode was changed. It is read as silence.
