# Tasks

The consumer is a player with an instrument or a microphone in Pass.

- [x] 1.1 The gate and its fade (D1, D2). Checks: opens and closes at Guitar's levels; an offset does not open it; it holds while the guard mutes; it moves by no more than one step a frame.
- [x] 1.2 The chain input and the limit follow it (D2, D3). Checks: Pass with a silent input equals Mod sample for sample with the transport running; silence with it stopped; an input opens it and the plain VCOs are gone; the closed-loop guard test still holds.
- [x] 1.3 The hiss case of the limit test: a hiss under the gate is now silent, and the quiet input measured is one that opens it.
- [x] 1.4 Measure the VCOs through a loop too weak to howl, for the Limits section.
- [x] 1.5 `MANUAL.md`, `README.md`, `openspec/story.md`, and comments that say Pass has no gate.
- [x] 1.6 One fresh-context review and its findings fixed: bursts as notes started and ended (D3), a broken sample (D5), Freeze and the closing level in the manual.
- [x] 1.7 All suites; pushed.
