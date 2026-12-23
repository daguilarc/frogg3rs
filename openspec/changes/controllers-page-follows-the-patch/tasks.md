Total time: about 3 minutes of writing for an agent. Build and test time is not measured.

Consumer for every step: a player who keeps controller setups in patches. Lost if skipped: the setup saved in a patch. Rulings are in `proposal.md`; read that table first.

## 1. Before code

- [ ] 1.1 Read `omni-rule.md` in full. Confirm the tree matches `origin/main` and that the Sheaf, app and plugin tests pass on it. Needs: nothing. Without this, a later failure cannot be told from an old one. Partly done: the tree matched, and the unchanged code passed the app and desktop suites. The two Braid 4 deadline tests failed in the Sheaf suite with other builds running, and the plugin and browser suites were not run on it.
- [x] 1.2 In the real desktop app: load patch A, click Controllers in the sidebar, load patch B from File, click Controllers, and read the row. Record what it shows. Needs: two patches with one row each. If it shows B, correct the desktop line in `proposal.md`; the fix still stands for the browser. Done on 2026-12-22 in the build before the change: launched with a two-row setup, loaded a one-row patch, and the page still showed both rows, listing the Launchpad as set up and as waiting to be set up.
- [x] 1.3 Grep the whole tree, ignoring case, for `MarkInstrumentRebuilt`, `MidiProcessorsRebuiltHook`, `rebuiltHook_`, `FocusGuard` and "rebuilt hook". Keep the output as the list of code, comments and docs to change.

## 2. Failing tests, then the fix

- [x] 2.1 Add the two browser tests and show both red. Needs: 1.1.
- [x] 2.2 Add the focus test and show its first half red and its second half green. Needs: 1.1.
- [x] 2.3 Add the plugin test. It passed before through the notice, so it was shown red on a copy whose binding ignores the revision.
- [x] 2.4 Add `Engine::InstrumentRevision()` and the comparison in `ControllersPageBinding::Refresh` (D1). All four tests green. Needs: 2.1 to 2.3.
- [x] 2.5 Delete the notice and its forwarders on every host (D1). All four tests still green. Needs: 2.4.
- [x] 2.6 Add the message test and show it red, then reset the message when the page is opened (R3).

## 3. Finish

- [x] 3.1 Correct every comment from 1.3 that the change makes false.
- [x] 3.2 Run the Sheaf, app and plugin tests and `openspec validate --all --strict`. Repeat 1.2 in the real app: it shows B. It does, for the same one-row patch and going from one row to two.
- [x] 3.3 One review round in a context that wrote none of it, then fixes. Then ask Diego before committing.
