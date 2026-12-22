# Tasks

- [x] 1. Confirm Sheaf `main` (fork) and Frogg3rs `main` are pushed before vendoring: `fork/main` = `211b0ba9`, `origin/main` = `748c6cc1`.
- [x] 2. Copy `projects/synth` at `211b0ba9` into `External/Sheaf/projects/synth` with `git archive`, remove the gitlink and `.gitmodules`, and check blob ids and modes against Sheaf's tree.
- [x] 3. Drop `submodules:` from the six CI checkout steps; trigger `parameter-model.yml` on `External/Sheaf/**`.
- [x] 4. Ignore `projects/synth` build output in the root `.gitignore`.
- [x] 5. Reword submodule and pin wording (README.md, app/README.md, app/Makefile, app/check_citations_resolve.py, app comments, conversion-alias-rejection's CI scenario) and re-point citations of Sheaf's unvendored openspec spec.
- [x] 6. Run Sheaf's tests (C++/wasm `make test`, browser unit and Playwright suites), the proof gate, `nice make -C app -j2 test`, the browser build and e2e, and `app/build-launcher.sh`. The first run found 8 browser unit tests reading two unvendored Sheaf root files; R2 vendors them.
- [x] 7. Land in the main checkout: `git submodule deinit -f External/Sheaf` (removes the `.git/config` entry and empties the old checkout; `.git/modules/External/Sheaf` and its branches stay), remove the stale `External/q` and `External/infra` config entries (R5), then fast-forward `main` (R6).
