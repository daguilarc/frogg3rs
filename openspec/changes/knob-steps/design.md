# Design

Measured at the browser's rate on 24 Randomize All patches (25 to 48), seed 3, 3 s each, transport running, synthetic plucks into Pass. A big step is a change of over 0.1 of full scale between two output samples. Numbers are the median per second at Fuego 0 and Fuego 0.5. The lab and its full results are in `app/build/knob-steps-lab`, which git ignores. Nobody has listened to any variant yet.

## D1. Smoothing

| | Fuego 0 | Fuego 0.5 |
|---|---|---|
| shipped | 7367 | 8414 |
| every page knob at 0.16 ms | 1357 | 1474 |

The hardware put a 1000 Hz one-pole on every knob (`src/core/RuntimeParam.hpp`), and `dsp::OnePoleLowPass` has the same formula. It goes in `FroggersParameterModel::ProcessSample`, after `ApplyFuegoSeam`, which only the browser uses. The desktop app and the plugin already smooth through Sheaf's `RateSeparatedParameters`, which calls the seam itself. Stepped controls are smoothed too: R1 says every knob, and so did the hardware. A filter starts at its knob's first value, so nothing glides in at startup.

## D2. Comb delay, not XOR

The run that led to R3 forced knob "2.5" to 0 and called it XOR. Bank 2 is Filter and Drive is bank 3, so it was Comb delay. A control shows it: "2.5" leaves Drive's output identical in 8 patches of 8, and "3.5" changes it in all 8. The rows called Bit depth, SRR, Fuzz, Fold and Drive wet were Filter knobs too. The Reverb rows were right.

With every knob at 0.16 ms:

| | Fuego 0 | Fuego 0.5 |
|---|---|---|
| nothing else | 1357 | 1474 |
| Comb delay at 0 | 160 | 93 |
| Comb delay glides over 5 ms | 426 | |
| Comb delay glides over 20 ms | 159 | 90 |
| Comb delay glides over 50 ms | 161 | |
| XOR at 0 | 1236 | 1525 |
| Grit at 0 | 1689 | 1727 |
| XOR and Grit redesigned | 1272 | 1638 |

Comb delay sets a delay of 1 to 100 ms. Moving it moves the point the sound is read from, so a jump of the knob is a jump in the sound, and 0.16 ms is too fast to hide it. 20 ms does as well as switching it off, and 50 ms adds nothing.

It is the time that glides, not the knob. The knob is exponential, so gliding it would sweep the line up to 23 times as fast on a drop from the top; gliding the time stays under 6. On the patches they measure the same (159 and 163 at Fuego 0, 90 and 84 at Fuego 0.5).

XOR does jump by itself: a 110 Hz sine at 0.3 with XOR at 0.5 has a step of 1.99. In whole patches that is not what crackles. The redesign tried folds the sound smoothly, never makes it louder and never jumps, but it left as many steps, made the output about 2 dB quieter, and changed the sound of both knobs. So they stay as they are (R4).

## D3. Tilt

Tilt now filters dry and wet together (`app/dsp/Reverb.hpp`). It will filter the wet part before the two are added. The limiter after it still sees the sum, so the level leaving the page keeps the same bound.

Cutting the dry part out took isolated clicks in three bad patches from 49 to 5, 17 to 1 and 12 to 5. Over 40 other patches it made almost no difference, and on the big-step count it is not a clear gain: on top of the 20 ms glide at Fuego 0, the median goes from 159 to 378 and the mean from 1016 to 809. It is worth doing because the manual describes a tail control (R2), not for the crackle.

## D4. Measured on the finished code

The same patches, seed and settings, before and after all three changes. The desktop's rate was measured at Fuego 0 only.

| | shipped | finished |
|---|---|---|
| browser, Fuego 0 | 7370 | 413 |
| browser, Fuego 0.5 | 8488 | 330 |
| desktop, Fuego 0 | 2790 | 946 |

The desktop was already smoothed by Sheaf's bridge, so there it is Comb delay and Tilt that changed.
