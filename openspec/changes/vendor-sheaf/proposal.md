# Vendor Sheaf's synth library in place of the submodule

Status: dispatched on 2026-12-21 as task 5.5 of `openspec/changes/loop-page/tasks.md` (loop-page R37).

## Why

Sheaf, the DSP and runtime library Frogg3rs is built on, was a git submodule pointing at the fork daguilarc/Sheaf. Every library change meant a commit in Sheaf, a push, and a pin bump in Frogg3rs, and CI failed whenever the two got out of step. With the library in this repository, one commit carries a library change and the app change that needs it.

## What changes

- `External/Sheaf` stops being a submodule. Sheaf's `projects/synth` at fork commit `211b0ba9` (the pin on `main` at `748c6cc1`) is copied in as plain files at `External/Sheaf/projects/synth`, laid out like `External/libDaisy`: the upstream path is kept and everything the builds do not read is left out. Two repository-root files come too, at their own paths, because Sheaf's browser unit tests read them (R2): `External/Sheaf/playwright.config.mjs` and `External/Sheaf/.github/workflows/synth-browser-pages.yml`, which GitHub never runs from there. Nothing else from Sheaf is copied.
- Every file keeps its exact bytes, mode and line endings. `formal/requirements.json` holds sha256 fingerprints, and its `../../../../app/...` entries depend on the copy staying four levels below the repository root.
- `.gitmodules` goes; it held only this entry. The local `.git/config` entry goes when the submodule is deinitialised in a checkout, along with the stale `External/q` and `External/infra` entries (R5).
- The six CI checkout steps lose `submodules:`. `parameter-model.yml` triggers on `External/Sheaf/**`, because a plain directory no longer changes as one gitlink path.
- Sheaf's own root `.gitignore` is not copied, so the root `.gitignore` takes over the entries for `projects/synth` build output.
- Text that called Sheaf a submodule or a pin is reworded. The vendored library is edited in place like app code, under the same checks (R4), so comments that forbade editing it now say what the code does. Three comments that cited Sheaf's synth-browser-app-catalog spec under `External/Sheaf/` now name it at `211b0ba9`, since Sheaf's `openspec/` is not vendored.

No behaviour, control, patch format, release or manual change.

## Invariant

Byte-identity: for every file, the blob id and mode in this repository equal those at `211b0ba9` in Sheaf. Shown by comparing `git ls-files -s External/Sheaf` with `git ls-tree -r 211b0ba9 projects/synth .github/workflows/synth-browser-pages.yml playwright.config.mjs`. Build and test results equal those on `748c6cc1`: Sheaf's tests, the proof gate (`make formal-test` and the native parameter and DSP tests), `nice make -C app -j2 test`, the browser build and e2e, and `app/build-launcher.sh`.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-20 | loop-page R37: "we can vendor sheaf when this is done, at the appropriate step for doing so" |
| R2 | 2026-12-21 | Relayed by the loop-page session, which says Diego asked for this to be done without questions back to him: "Vendor the two Sheaf root files byte-for-byte from 211b0ba9, at their original paths under External/Sheaf/" |
| R3 | 2026-12-21 | Relayed as R2: "Once it has landed, archive vendor-sheaf with --skip-specs, following the three precedents" |
| R4 | 2026-12-21 | Relayed as R2: "Yes. Vendored Sheaf is now edited in place like app code, under the same checks" |
| R5 | 2026-12-21 | Relayed as R2: "Remove the stale submodule.External/q and submodule.External/infra entries from .git/config" |
| R6 | 2026-12-21 | Relayed as R2: rebase onto 187925ee, land in the main checkout, "Commit with no AI attribution, and fast-forward main", keep .git/modules/External/Sheaf, do not push |
