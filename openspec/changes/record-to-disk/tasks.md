# Tasks

Approved 2026-12-21 (R2). Every check's assertion is written in `specs/froggers-transport-and-reset-controls/spec.md`; each is shown failing before its code.

- [x] 1. Sweep the recording code and everything that states the 30-minute limit or mono capture. Done 2026-12-21: case-insensitive grep over the tree (limit, mono, `EncodeWavPcm16Mono`, `RecordedAudio`, `recordBuffer_`, the old 30-minute constant, 345 MB); hits fixed in the code, `MANUAL.md`, `QUICK_DICT.md` and `openspec/story.md`.
- [x] 2. Let a Sheaf file export name a file as well as carry bytes; the standalone moves it on save and deletes it on cancel, and Android does the same through its own save step. Done 2026-12-21: `FileExport::filePath`, `MoveFileExport` and `DiscardFileExport` in Sheaf's `AppConcepts.hpp`, tested; the engine deletes a named file it drops for want of a handler; `AppContext::dataPaths` carries the host's data root to the app. `app/FroggersMain.cpp` has one save handler for the standalone and for Android (its `content://` branch streams the file in, then deletes it); it was checked by compiling it for syntax only, not built or run, and Android was not built.
- [x] 3. Stereo capture on every host that records, with the browser storing 16-bit samples and keeping its limit. Done 2026-12-21: `FroggersTakeRecorder` (`app/FroggersTakeRecorder.hpp`), in a disk mode and a memory mode the browser build selects.
- [x] 4. Standalone (the Android app runs the browser build): the 10-second ring, the writer thread and the take file in `<dataRoot>/takes/`, with no limit. Done 2026-12-21. The Android app is the browser build (`MANUAL.md`, Android app), so it takes the memory mode and its 30-minute limit; the disk mode runs on the standalone only.
- [x] 5. RF64 past 4 GB, tested through a counting sink rather than a six-hour take. Done 2026-12-21, with `Rf64Header.lean` proving where a take stops being plain for every length.
- [x] 6. Full disk, slow disk and other write failures: stop, keep, explain. Done 2026-12-21.
- [x] 7. Save and cancel leave no take file (quitting: task 11). Done 2026-12-21.
- [x] 8. Update MANUAL.md and QUICK_DICT.md for a first-time reader, including where a crash leaves a take. Someone who wrote none of it checks each sentence is needed and true. Done 2026-12-21 for the writing; the check by someone who wrote none of it is still to do and rides with task 9.
- [ ] 9. One review by a context that did not build it, then fixes. Operator step: record past 30 minutes on the standalone and open the file.
- [x] 10. Browser limit to 60 minutes (R3): the capture buffer is the WAV file, the limit shrinks above 48 kHz to fit 768 MiB, and a failed allocation refuses the take. Checks in the spec's browser requirement. Done 2026-12-22.
- [x] 11. Quitting mid-take keeps the take in `takes/` with its true length instead of deleting it. Check: `quitting_mid_take_keeps_the_take_with_its_length`. Done 2026-12-22.
