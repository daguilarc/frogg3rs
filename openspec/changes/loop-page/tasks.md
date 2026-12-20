# Tasks

Approved by Diego on 2026-12-19 in this order (R16 in `proposal.md`). Task 1.4 still needs his eye before section 3. No time estimate is given: build and suite times have not been measured for this change.

Before starting, read `omni-rule.md` in the Desktop folder and the rulings table in this change's `proposal.md`.

## 1. Measure first
- [ ] 1.1 Sweep the files this change touches for stale names and dead code.
- [ ] 1.2 Measure block processing time and plugin state size on today's tree, on desktop and in the browser.
- [ ] 1.3 Repeat with 16 extra parameters and no loop code. Report both and set the CPU limit for later tasks from them. If the state exceeds 256 KB, stop and report. Write the worst-case benchmark from "Keeping CPU bounded" in `design.md` here too, so every later task runs it.
- [ ] 1.4 Mock up the page at desktop and phone sizes, with Clear in the band. Diego approves the picture.

## 2. One loop, heard
- [ ] 2.1 Add the LooP bank, its 16 parameters and the raised capacity.
- [ ] 2.2 Record, close on the beat, play, layer and clear, with the press routed on the audio thread.
- [ ] 2.3 Volume, Speed with rate-following filtering, and the limiter after the sum.
- [ ] 2.4 Crispy on grain length, start and loudness, with grains turning at the end of the recording. Prove in Lean that every step is a start once per 256 grains and that no grain is louder than the knob.
- [ ] 2.5 Stop, Freeze, Reset and Randomize behaviour.

## 3. The page
- [ ] 3.1 LooP button, yellow page, waveform and playhead, and Clear.
- [ ] 3.2 Controller catalog entries, and the Sheaf shifted press for clear.
- [ ] 3.3 Plugin: button, host parameters and saved state.

## 4. Pull and the bent clock
- [ ] 4.1 The bent clock with no loop leading. Show output is bit-identical to the tree before it.
- [ ] 4.2 Follow, then lead, then several leading at once.
- [ ] 4.3 Leading switched off under external tempo.
- [ ] 4.4 Smoothed tempo for outgoing MIDI clock.

## 5. Finish
- [ ] 5.1 Re-run 1.2 against the limit from 1.3. Include the slowest block of the worst case, on desktop and in the browser.
- [ ] 5.2 Document LooP in MANUAL.md and QUICK_DICT.md for a first-time reader. Someone who wrote none of it checks each sentence is needed and true.
- [ ] 5.3 One review by a context that did not build it, then fixes.
- [ ] 5.4 Diego plays it.
