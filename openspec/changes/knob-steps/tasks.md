# Tasks

The consumer is a player who randomizes or modulates a patch, in the browser above all. Rulings are in `proposal.md`. Diego approved this order (R4).

- [x] 1.1 Smooth every page knob in the browser, after Fuego (D1). Check: a knob that jumps reaches 63% of the way in 0.16 ms at 44.1, 48 and 96 kHz, starts at its own value, and Fuego is applied before the smoothing. Without it, random patches crackle.
- [x] 1.2 Comb delay glides over 20 ms (D2). Check: a jump of the knob under a steady tone makes no step larger than the tone's own by more than a margin measured first; the time still arrives; it holds at the desktop's rate. Without it, most of what crackles after 1.1 stays.
- [x] 1.3 Tilt colours the tail only (D3). Check: with Send at 0, Tilt at either end leaves the output identical to its centre; with a tail, it still darkens and brightens it. Without it, Tilt colours the dry sound.
- [x] 1.4 `MANUAL.md`, `QUICK_DICT.md`, the "Smoothing NOT ported" comments and the spec say what is now true.
- [x] 1.5 The table in D2 measured again on the real code, on the browser build and the desktop's rate; all suites, `make formal-test`; one fresh-context review with its findings fixed.
- [x] 1.6 Diego listens to a local browser build, before anything is committed or pushed (R5).
