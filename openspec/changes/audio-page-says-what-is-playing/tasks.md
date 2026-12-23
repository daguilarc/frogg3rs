Total time: about 4 minutes of writing for an agent. Build and test time is not measured.

Consumer for every step: a player with more than one audio device. Lost if skipped: sound from the wrong device, and a page that says otherwise. Rulings are in `proposal.md`; read that table first.

## 1. Before code

- [ ] 1.1 Read `omni-rule.md` in full. Confirm the tree matches `origin/main` and that the Sheaf native, JUCE and browser tests pass on it. If something needed is missing, report BLOCKED; do not install it. Needs: nothing. Partly done: the tree matched, and the unchanged code passed the app and desktop suites. The two Braid 4 deadline tests failed in the Sheaf suite with other builds running, and the plugin and browser suites were not run on it.
- [x] 1.2 In Chrome with two named outputs: pick one, press Back, reload, press Play, and record which device plays. Needs: 1.1. This settles the part of the first fault that was only read. Done on 2026-12-22 on the unchanged site: with BlackHole 2ch picked, the page after the reload still selected it while sound went to the system default, and nothing reached BlackHole.

## 2. Failing tests, then the fix

- [x] 2.1 Add the sentence test, make D1, and correct the texts listed in `design.md`. Needs: 1.1.
- [x] 2.2 Add the three native output tests, show them red, then make the C++ half of D2. Needs: 2.1, for the missing-device words.
- [x] 2.3 Add the page test, show it red, then make the `main.ts` half of D2. Show also that granting microphone access still finishes. Needs: 2.2.

## 3. Finish

- [x] 3.1 Correct every comment the change makes false, among them the ones in `BrowserRuntime.hpp` and `main.ts` that say a request comes only from the player's actions.
- [ ] 3.2 Run the Sheaf native, JUCE and browser tests, the site's end-to-end tests and `openspec validate --all --strict`. Repeat 1.2. Record for Chrome, Firefox and Safari whether outputs have names after a reload. Done but for Firefox and Safari, which were not tried: in Chrome with microphone access granted, outputs have names after a reload, and the repeat of 1.2 plays on BlackHole, measured there.
- [x] 3.3 One review round in a context that wrote none of it, then fixes. Then ask Diego before committing.
