# Tasks

The consumer is a player with an instrument or a microphone in Pass, and anyone saving a patch in the browser. Rulings are in `proposal.md`.

- [x] 1.1 The patches folder (D1). Checks: after a first load the folder is there when the app starts; the app starts again on storage that has it.
- [x] 1.2 The limit's followers, gain and hold (D2). Checks: a note out of silence starts without a spike on random patches; the gain falls at once and comes back smoothly; the burst and gain checks still hold.
- [x] 1.3 The limit forgets the VCOs (D3). Check: a soft note over the VCOs is within 6 dB of the same note out of silence.
- [x] 1.4 The compressor (D4). Checks: a well played note is within 4 dB of the VCOs it replaces; the boost stops at 12 dB and never turns the input down.
- [x] 1.5 No boost for a phone's own microphone (R6, D5). Checks: which names count, in either order of being told; the device's name reaches the app, also when one replaces another; a soft tone comes out 12 dB lower.
- [x] 1.6 The bounds proved (D6).
- [x] 1.7 `MANUAL.md` and the spec.
- [x] 1.8 All suites, and one fresh-context review with its findings fixed. The review came before 1.5. In a build of the browser app run as a phone, a tone named "USB audio" came out 12 dB over the same one named "Speakerphone".
- [ ] 1.9 Heard on Diego's phone.

The code for 1.2 to 1.5 was written before this design; only the rulings were recorded first.
