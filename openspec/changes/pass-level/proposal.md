# Level in Pass

## Why

In Pass the input is never as loud as the VCOs that take over when it stops. Some notes also start with a click, depending on the patch.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-25 | On the clicks: "it's not every pluck that elicits a click"; later: "i'm not able to reproduce the clicks anymore. it must be extremely context-dependent based on what is randomized and how. anyway. that probably means the compression has to happen anyway. more interesting is good. just gotta be defensive on this stuff either way." |
| R2 | 2026-12-25 | On compression: "phone microphone can be a special case as far as compression is concerned, the compression has to come before its limiter. it is a strongly discouraged route for a reason but a nice party trick" |
| R3 | 2026-12-25 | On this order: fix the browser's patches folder; smooth the limit's gain; stop the limit from turning new notes down because it is still reacting to the VCOs; add compression with a cap on the boost: "yes, go in that order" |
| R4 | 2026-12-25 | On what level the compressor aims for: "yes, i agree on fixed target, but fixed target calibrated to the other half of the instrument" (the VCOs) |
| R5 | 2026-12-25 | On where the two are compared: "shouldnt the relative comparison for compression be *before* they pass through the full effect chain?" |
| R6 | 2026-12-25 | On the howls the boost allows with a microphone that hears the speakers, and a proposed Boost switch: "no, just make it be off when it is phone mic input" |

The compression in R3 replaces the rule that the input keeps the level its interface gave it (`froggers-external-pass-through`, "a DC blocker that leaves its level unchanged"). The DC blocker still leaves the level alone; the compressor after it does not.

## What Changes

- The browser creates its patches folder after it loads what is stored, so Save As and Load find one on a first visit.
- In Pass, the limit on Drive and Filter catches a spike as it comes, lets go smoothly, and no longer holds a new note down for the VCOs' level.
- In Pass, a compressor turns a quiet input up, by no more than 12 dB, towards the level the VCOs have where the two meet. A phone's own microphone is not turned up (R6).

## Limits

- An input whose peaks are under about 0.3 is still quieter than the VCOs.
- With any other microphone that hears the speakers, a laptop's for one, the boost makes some loops howl that die out without it, at an input the feedback guard does not act on (D5).
- On a phone the boost needs an input whose listed name says it is USB, wired or Bluetooth. "Default", or an interface listed under a name with none of those, is taken for the phone's own microphone and plays as it did before.
- The input is not shaped by the Envelope page, apart from its ring with the VCOs, as before.
