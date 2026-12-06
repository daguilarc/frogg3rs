# Tasks — guitar-morph-delay-page

Estimate: about 8 hours of delegated work plus one owner listening session on hardware.
Executors run one at a time (shared files; 16 GB Mac). Each executor's deliverable is a report;
code is a side effect. Every brief names `rulings.md`, `design.md` and the spec.

## 0. Owner review
- [x] 0.1 Owner reviews this task order and design choices C1–C5 once; recorded as a ruling.

## 1. Measure what the assertions still lack (Sonnet, no source edits)
Consumer: the guitarist turning TIME/GRAN live — without numbers, slew and click tests get thresholds filled toward green.
- [x] 1.1 Find sourced practice for delay-time smoothing that keeps tape-style pitch shifts (time constant or slew limit) and report the number with sources.
- [x] 1.2 On today's tree, measure the largest sample-to-sample step of the Guitar chain output for a 440 Hz full-scale sine and for guitar-like noise bursts; report it as the click baseline.
- [x] 1.3 Claude writes both numbers into tasks 3.2 and 3.4 assertions before dispatching them.

## 2. Hygiene and test scaffolding
- [x] 2.1 Fix `DaisyIO` knob loops to the Field's eight knobs (`src/common/DaisyIO.hpp:141,217`). Consumer: every Field user (out-of-bounds reads of `knob[8..9]`). Check: both firmware builds succeed.
- [x] 2.2 Add a sanitizer configuration to `test/firmware` (ASan + UBSan) and a `make firmware-test-sanitize` target; show it red once on a deliberately out-of-bounds test copy. Consumer: a reader trusting the delay's memory safety.

## 3. DSP in `src/core/` (host-testable, no daisy headers)
- [x] 3.1 Mappings (`DelayMappings.hpp`) + tests: spec "Parameter mappings" scenarios.
- [x] 3.2 History buffer, conventional reader, feedback protector (`MorphDelay.hpp`) + tests: spec "Conventional delay" scenarios and this slew assertion: on the isolated reader (not the full chain — its default output already steps rail to rail, `research/thresholds.md` 1.2), a 440 Hz sine at 0.5, FDBK 0, TIME stepped from 350 ms to T2 ∈ {360 ms, 420 ms, 500 ms, 970 ms, 1500 ms} (420 and 970 ms added: 500 and 1500 ms jumps are whole 440 Hz cycles, so an unsmoothed jump is invisible there) in one block: the wet output's max sample step ≤ S·(1 + |T2 − 350 ms|/0.298 s)·1.05, where S is the max step of the same run with TIME held; and the same check fails on a copy with smoothing removed.
- [x] 3.3 Diffuser (four all-pass stages, C2) + tests: spec "Diffusion" scenarios.
- [x] 3.4 Granular reader with the closed-form read guard + tests: spec "Granular reader" and "Morph" scenarios, GRAN-sweep assertion: with both readers running on a 440 Hz sine, GRAN stepped 0→1 and 1→0 in one block, the wet max step ≤ max(S_c, S_g) + D·2P, where S_c/S_g are each reader's max step in control runs with GRAN held at 0 and at 1 (an in-run S is a triangle-inequality tautology that cannot go red), plus each reader's own output in the sweep equals its control output exactly, D the largest per-sample change of the smoothed GRAN value, P the larger reader peak in those control runs — and the check fails on a copy that resets grain voices on a GRAN change; WAV exports of pitch, cloud and recursion cases to `test/firmware/out/` (gitignored).
- [x] 3.5 Robustness (page-change bullet moves to 4.1; adds a feedback-ceiling assertion, the only check that catches a missing protector saturator) run: spec "Robustness" under the sanitizer target.

## 4. Engine and firmware integration
- [x] 4.1 Guitar Delay page third, parameter reads at block rate, `ProcessBlock` pre-delay output pointer, Guitar `out[0]`/`out[1]` per R6, SDRAM storage, hardware-ready clear hook. Tests: spec "Delay page", "outputs split" (old-vs-new bit equality), page-change persistence; update `VariantMix_test` page count.
- [x] 4.2 OLED text rows for the Delay page (design §7). Check: a host test of the formatter for every row at x = 0, 0.5, default and 1 (PTCH centre prints 0).
- [x] 4.3 `FROGGERS_PROFILE` build with `CpuLoadMeter`, OLED readout outside the callback.
- [ ] 4.4 Build both variants (and the profile build); report sizes, `.sdram_bss` placement from the map, free flash/RAM against the repo-map baseline.

## 5. Docs
- [ ] 5.1 `DAISY_MANUAL.md`: page list, outputs, Delay page table, mappings, PTCH knob positions from `research/numbers.md`, example patches, read-position limits, memory, profiling and the hardware stress procedure (spec §14 list). Check per `openspec/config.yaml` rules by a context that wrote none of it.

## 6. Review and delivery
- [ ] 6.1 One review round, separate contexts per axis (spec-vs-code, adversarial on the read guard and saturator, hygiene/blast radius on Solo); fix findings.
- [ ] 6.2 Final report (spec §16 list) separating host-verified, compile-verified, hardware-unverified. Branch stays unmerged until the owner listens on a Field.
