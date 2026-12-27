# Tasks

The consumer is a player at the screen or The DiegoStack. Rulings are in `proposal.md`.

- [x] 1.1 Reroll one cell, with the level draw (D2, D3). Checks: level counts over seeded presses match 7:19:12; nothing stale is left below; a Loop knob changes value only and does not record.
- [x] 1.2 Route presses while the state is on; keep view replays clear of it (D4). Checks: an open view and its knob survive an input connecting; the last cell goes back.
- [x] 1.3 Page buttons (R9, P6). Checks: the named page's values change, the page shown and the other pages do not; an arrow still changes page and rerolls nothing.
- [x] 1.4 Recording (D5). Check: one press during a recording lands in the gesture, and the knob returns when it stops.
- [x] 1.5 The button: three in a row on desktop, in the column on a phone, colours swapped while on (D7).
- [x] 1.6 Controllers page job and presets (P1, P2, D6).
- [x] 1.7 With every knob rerolled, blocks still finish inside the time allowed and no press comes up short of storage. Being heavier than Randomize All is fine (R10). Measured on three seeds at 48 kHz, 256 frames, with all 112 knobs pressed: none short of storage, 1,052 depths, mean load 68 to 69%, slowest block 77%, slowest press block 85%.
- [x] 1.8 `MANUAL.md`, `QUICK_DICT.md`, `README.md`, `openspec/story.md`, the Twister diagrams.
- [x] 1.9 Rebase on main, all suites, the button seen working in a fresh build, one fresh-context review and its findings fixed.
- [x] 1.10 Knobs turn while it is on (R13). Check: turns from the Twister move a page knob and Crunchy as far as with it off.
- [x] 1.11 The UC4's encoder 7 switches it, as Shift and Crispy's push do on the Twister (R14). Check: it stays on when the encoder is let go, and a second push switches it off. Moved to encoder 8 (R16).
- [x] 1.12 A page button redraws its page's modulation too (R15, P7, D8). Checks: every page button leaves only first-level modulation, on a share of the knobs that varies, and changes no other page, nor Crunchy; a view three levels deep stays open; a recorded press silences the patch's deeper modulation.

## Found by the review and by looking, and fixed

- A recorded press left the knob's own deeper modulation sounding in the gesture when it drew fewer levels.
- Letting go of a Hold Random button within 33 ms of a push gave the push its normal job, and on a Loop knob began a take.
- Random Hold stayed on when its button's row went while held.
- A session restored into an open plugin with Random Hold on had its page randomized.
- On a phone the button shrank while on and cut off its name.

Not tried on a UC4 or a Twister when it was first built. The Lean gate was not run then; no proof or statement changed.
