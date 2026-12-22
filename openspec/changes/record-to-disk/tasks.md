# Tasks

Approved 2026-12-21 (R2). Every check's assertion is written in `specs/froggers-transport-and-reset-controls/spec.md`; each is shown failing before its code.

- [ ] 1. Sweep the recording code and everything that states the 30-minute limit or mono capture.
- [ ] 2. Let a Sheaf file export name a file as well as carry bytes; the standalone moves it on save and deletes it on cancel, and Android does the same through its own save step.
- [ ] 3. Stereo capture on every host that records, with the browser storing 16-bit samples and keeping its limit.
- [ ] 4. Desktop and Android: the 10-second ring, the writer thread and the take file in `<dataRoot>/takes/`, with no limit.
- [ ] 5. RF64 past 4 GB, tested through a counting sink rather than a six-hour take.
- [ ] 6. Full disk, slow disk and other write failures: stop, keep, explain.
- [ ] 7. Save, cancel and quitting mid-take leave no take file.
- [ ] 8. Update MANUAL.md and QUICK_DICT.md for a first-time reader, including where a crash leaves a take. Someone who wrote none of it checks each sentence is needed and true.
- [ ] 9. One review by a context that did not build it, then fixes. Operator step: record past 30 minutes on the standalone and open the file.
