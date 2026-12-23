Total time: about 3 minutes of writing for an agent. Test time is not measured.

Consumer for every step: a player using the browser build, on a computer or a phone. Lost if skipped: mappings they never asked for, and controls that show the wrong value. Rulings are in `proposal.md`; read that table first.

## 1. Before code

- [ ] 1.1 Read `omni-rule.md` in full. Confirm the tree matches `origin/main` and that the Sheaf browser tests pass on it. If a test browser is missing, report BLOCKED; do not install one. Needs: nothing. Partly done: the tree matched, and the unchanged code passed the app and desktop suites. The two Braid 4 deadline tests failed in the Sheaf suite with other builds running, and the plugin and browser suites were not run on it.
- [x] 1.2 List every test that fills a text field, or renders a frame over a focused control, and say for each whether it stays, finishes the field first, or is rewritten as `design.md` says. Needs: 1.1. Without this, an assertion could be weakened to pass.

## 2. Failing tests, then the fix

- [x] 2.1 Add the two text tests, show them red, then make D1 and show them green. Needs: 1.2.
- [x] 2.2 Add the three follow tests. The first two are red today. The third passes today through focus, so show it red with the unanswered count removed. Then make D2. Needs: 1.2.
- [x] 2.3 Update the tests listed in 1.2, each as listed there. Needs: 2.1 and 2.2.

## 3. Finish

- [x] 3.1 Correct the comments in `ui.ts` that describe the focus rule, and any other that the change makes false.
- [ ] 3.2 Run the Sheaf browser tests, the site's end-to-end tests and `openspec validate --all --strict`. On Safari and on a real phone: name and save a patch by tapping Save without leaving the name field, and rename a controller.
- [x] 3.3 One review round in a context that wrote none of it, then fixes. Then ask Diego before committing.
