# Froggers-on-Sheaf app

## Sheaf

The app is built on [Sheaf](https://github.com/jvictor0/Sheaf). Its `projects/synth`
library is vendored as plain files at `External/Sheaf/projects/synth`, laid out
like `External/libDaisy`, and is edited in this repository. It was copied
byte for byte from the fork [daguilarc/Sheaf](https://github.com/daguilarc/Sheaf)
`main` at commit `211b0ba9`. Two of Sheaf's repository-root files came with it,
unchanged, because Sheaf's own browser tests read them:
`External/Sheaf/playwright.config.mjs` and
`External/Sheaf/.github/workflows/synth-browser-pages.yml` (GitHub runs only
this repository's root `.github`, so that workflow never runs from here).
Nothing else from Sheaf is vendored.

## Audio and matrix rates

On native hosts, the audio engine and modulation sources run at 192 kHz at
the preferred 48 kHz device rate. The editable modulation matrix and Fuego/UI
phases run at 48 kHz;
filtered sources feed each evaluation, and processed parameter values interpolate
across four engine samples and pass through a low-pass that removes the
interpolation images. Other device rates retain the same 4:1 ratio.
The native output FIR adds 143 engine samples (35.75 device samples) of delay.
The plugin reports 36 samples.

Browser builds run the audio chain, modulation sources, and matrix at the
device rate. The oscillators and Drive keep their local oversampling.
Recording and scope history run at the device rate on both paths.

The reusable bridge and Lean behavior model live in Sheaf's `projects/synth`.
With Lean 4.32.0 installed, `make -C External/Sheaf/projects/synth formal-test`
checks the proofs, source correspondence and allowed axioms. See that model's
`formal/README.md` for the proof boundary.

## Build the launcher

```bash
./app/build-launcher.sh
```

Use the script rather than a hand-written `make` command. `EXTRA_APP_HEADERS`
must list every header the app compiles: the sheaf-patch Makefile's
`$(APP): $(APP_HEADERS)` rule treats them as literal prerequisites and
generates no `-MMD` dependency files, so a header left off the list is
silently untracked and edits to it produce a build that succeeds while
ignoring the change. The script globs, so the list cannot go stale.

## Tests

```sh
cd app && make test
```

Builds and runs every app test binary. It stops at the first failing binary, so a run that failed has not
run the rest.

```sh
make -C External/Sheaf/projects/synth test
```

Run from the repository root, this is the test suite of the Sheaf library. It is needed only when something
under `External/Sheaf` changed; a change to the app alone needs only the app's tests.

## Status

A full port of the Froggers synth onto Sheaf: the DSP, parameter/bank model,
modulation slate, and portable UI surface live under `app/` alongside this
file; `app/vst/` hosts the VST3/AU plugin build, `app/browser/` hosts the
browser build and its site/e2e suite, `app/standalone/` hosts the Windows
standalone build, a CMake project producing the same application
`app/build-launcher.sh` produces on macOS. Android runs the browser build,
installed from Chrome as an app; `app/android/midi-test-device/` is only a
test MIDI device for the emulator. `Main.cpp` is a minimal
build-skeleton translation unit kept separate from the real app entry points
(`Froggers.hpp`/`FroggersMain.cpp`) -- see its own header comment.
