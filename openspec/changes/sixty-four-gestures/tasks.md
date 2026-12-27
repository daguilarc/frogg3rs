# Tasks

The consumer is a player with one or more of the three controllers, and a host that saves a project. Rulings are in `proposal.md`.

- [x] 1.1 Patch stores only what a gesture holds (D1); loading clears the rest.
- [x] 1.2 The plugin's starting state grows until it fits.
- [x] 1.3 64 gestures; one square colour; numbers from 0; "+N" above 16 (D6).
- [x] 1.4 The four button jobs, their lights and their Controllers page entries (D2, D3).
- [x] 1.5 Launchpad Mini MK3 grid, Faderfox UC4 preset, The DiegoStack (D4, D5).
- [x] 1.6 Randomize recorded in one press (R11).
- [x] 1.7 `MANUAL.md`, `README.md`, `openspec/story.md`.
- [x] 1.8 Size, CPU and memory against the figures below; all suites; gesture 63 seen on a knob in a fresh build; one fresh-context review and its findings fixed.
- [x] 1.9 Ask Diego before committing.
- [x] 1.10 Randomize rounds in one recording do not pile up; badges follow the gesture (R12).
- [x] 1.11 Crispy counts drawn around two, banks and loops apart (R13).
- [x] 1.12 Reset stops recorded loops at their Speed knob (R14).
- [x] 1.13 A held record button ends its recording when let go (R16).
- [x] 1.14 The UC4's horizontal fader blends scenes, encoder 8 switches Random Hold and encoder 5 deletes while held (R17, R18). Check: the fader sets the blend and moves no gesture, and the other pushes do nothing. Not tried on a UC4.

## Measured

Randomize All is one press from the densest quarter, seeded. Memory is the heap the engine holds.

| | 8 gestures, before | 64, old format | 64, after |
|---|---|---|---|
| Default patch, buffer | 230,439 B | 1,445,415 B | 42,407 B |
| Default patch, file | 28,583 B | 146,071 B | 6,827 B |
| Randomize All patch, buffer | 660,231 B | 4,165,383 B | 117,767 B |
| Randomize All patch, file | 87,283 B | 443,331 B | 22,075 B |
| Memory after start | 13.84 MB | 14.62 MB | 14.68 MB |
| Memory after Randomize All | 16.16 MB | 18.38 MB | 18.43 MB |

At 12 gestures the old format needed 346,151 B for the default patch, so the plugin's 256 KB buffer (262,144 B) overflowed there, as the old comment said.

Audio load at 48 kHz, 256 frames, nothing else running, runs alternated. Share of the time allowed, mean and slowest block:

| | Before | After |
|---|---|---|
| Default | 32.3%, 32.5% | 32.4%, 32.6% |
| Randomize All | 45.1 to 45.3%, 46.6 to 46.7% | 45.5 to 45.7%, 47.1 to 47.2% |
| Four loops | 49.8 to 50.0%, 52.4 to 52.8% | 49.8 to 51.2%, 53.4 to 54.3% |
