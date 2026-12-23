Consumer for every step: a player with an instrument on either input of an interface, and a reader of the code who must trust it. Rulings are in `proposal.md`.

- [x] 1.1 One mix, `AudioInputView::MonoSampleOrSilence`, read once per frame before that frame's output is written; the plugin's mixer deleted.
- [x] 1.2 One channel is no shortfall for an app that mixes, and an unreported count is one channel.
- [x] 1.3 Android branches removed, with the save path only Android's file chooser needed.
- [x] 1.4 One None/Mod/Pass list, in the order saved plugin projects number the modes; the app id read from `FroggersManifest()`; the take comment corrected.
- [x] 1.5 The two leftovers in R5.
- [x] 1.6 All suites, `openspec validate --all --strict`, one review round, then ask Diego before committing.
