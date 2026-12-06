# Guitar morph delay page

## Why

A guitarist on Froggers Guitar has no time-based effect: the Guitar build drops the reverb, and the
Filter page's `DELF` delay is an 8192-sample comb colour, not an echo. The owner's specification
(`rulings.md` R1, verbatim at `research/owner-spec.md`) asks for one Delay page that covers clean,
modulated, multitap, diffuse and granular delay with eight knobs that stay useful at every morph
position. R2–R10 amend it: knob 3 is `DIFF` (all-pass diffusion amount) instead of a wet/dry mix,
and the mix moves outside the Field — the left jack carries the delay's wet output only and the right
jack carries the dry signal alone (what the left jack carries today).

## What changes

- New Guitar-only Delay page `TIME FDBK DIFF GRAN / SIZE PTCH SPRD FUEG`, third in the page order
  (the slot Reverb holds on Solo). Solo's only change is the knob-loop bound (its `.bin` differs from main by those two compare instructions).
- New host-testable DSP in `src/core/`: one shared history buffer (2^19 floats in SDRAM), a
  three-tap conventional reader with PTCH delay-time LFO, an eight-voice granular reader, a
  four-stage all-pass diffuser on the morphed wet signal, and one feedback processor (DC block,
  soft saturation, non-finite guard).
- Guitar outputs: `out[0]` (left) = wet only (R10); `out[1]` (right) = the current full chain,
  bit-identical to today's `out[0]`.
- Delay page OLED rows show semantic values (ms, %, st) instead of the bar.
- Optional `FROGGERS_PROFILE` build that shows audio-callback load from libDaisy `CpuLoadMeter`.
- Sanitizer (ASan + UBSan) configuration for the firmware host tests.
- Fix found during inspection: `DaisyIO` reads `knob[0..9]` but the Field has eight knobs
  (`DaisyIO::ProcessControls` and `DaisyIO::Init`, `KNOB_LAST` = 8), so rows 8–9 read past the array.
- `DAISY_MANUAL.md` documents the page, outputs, mappings, example patches and profiling.

## Not in scope

Solo's Reverb and mixing (apart from the knob-loop bound), the app (`app/`), Sheaf, presets (none exist on the Field), the Filter page's `DELF`/comb.
Hardware CPU load and audio are measured only by the owner on a Field; this change ships the
profiling build and the procedure, and claims no hardware result.

## Consumers

Guitarists flashing Froggers Guitar (the page, both jacks); the owner who designs and listens on
hardware (profiling build, manual); a reader of `src/core` who must trust the DSP's read-safety and
tests.
