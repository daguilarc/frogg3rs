Consumer for every step: a player who does not want a microphone opened that they did not ask for. Lost if skipped: that. Rulings are in `proposal.md`.

- [x] 1.1 Add the tests named in the specs, and show each red with the change it covers undone.
- [x] 1.2 The app says whether it wants input; the desktop runtime and the browser runtime act on it.
- [x] 1.3 The input rows follow "Use input as" on the Audio I/O page.
- [x] 1.4 `MANUAL.md` and `openspec/story.md` say so.
- [x] 1.5 Every suite, and `openspec validate --all --strict`.
- [x] 1.6 In the real desktop app with a saved microphone: launch gives no prompt and opens no input, Mod opens it, None closes it. Done on 2026-12-22 with the MacBook microphone; Pass was not tried there, because the speakers would have howled. In Chrome this is the site's `audio-devices` tests, which use stand-in devices.
- [x] 1.7 One review round in a context that wrote none of it, then ask Diego before committing.
