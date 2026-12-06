# Repo map for the Guitar Delay page (research, 2026-12-05)

Consumer: the guitarist flashing Froggers Guitar, and the OpenSpec author who writes the design from this.
What they lose if this is wrong: the design names an interface that does not exist and executors build against it.
Decision waiting: the design's map of where the page, parameters, buffers and tests plug in.
Read first: `/Users/diegoaguilar-canabal/Desktop/omni-rule.md` (read in full). Rulings: `rulings.md` R1-R6 (not restated).
Tree state: branch `guitar-morph-delay-page`, HEAD `f467b34a`, worktree clean apart from `openspec/changes/guitar-morph-delay-page/`.
All figures below were taken today (2026-12-05, 23:03 PST) on this tree. Citations are pointers for re-derivation.
No source file was changed. Build products were created in gitignored dirs (`src/*/build/`, `External/libDaisy/build/`, `test/firmware/build/`; `git check-ignore` confirms all three).

## 1. Page architecture

- A page is a `Page` (`src/core/Page.hpp:12-103`): `Parameter m_parameters[Parameter::x_numParameters]`, `m_pageId`, `m_modMgr`.
- `Parameter::x_numParameters = 10` (`src/core/Parameter.hpp:36`), not 8. Every page has 10 slots; rows 0-6 are DSP, row 7 is FUEG by `SetFuegoization(crispyRow = 7)` (`Page.hpp:75-90`), rows 8-9 are never named or used. See finding F1.
- `PageManager` holds `m_pages[x_numPages = 8]` (`Page.hpp:107-108`). Guitar has 4, Solo 5, so a fifth Guitar page fits (cap 8).
- Declaration = call order. `PageManager::AddPage()` (`Page.hpp:146-152`) assigns `m_pageId = m_numPages++`. `FroggersEngine::Config()` (`src/core/FroggersEngine.hpp:402-451`) calls it in this order: Audio, Marbles (via `m_marbles.InitPage`), [Reverb, only `#if FROGGERS_HAS_REVERB`], Filter, Drive. `SW1`/`SW2` step with wrap (`PagePrevious`/`PageNext`, `Page.hpp:413-436`; called `DaisyIO.hpp:49-61`). So the order a guitarist sees IS the AddPage order; there is no separate ordering table.
- Pointers to pages are engine members: `m_audioGenParams`, `m_reverbParams` (guarded), `m_filterParams`, `m_driveParams` (`FroggersEngine.hpp:24-30`); Marbles keeps its own `m_page` (`Marbles.hpp:22`). Nothing indexes pages by absolute number (grep `m_pages\[` in src: only inside `Page.hpp`), so inserting a page moves no hard-coded id. `FieldMutationQueue` loops `0..m_numPages` (`FieldMutationQueue.hpp:62-66`).
- Labels: `ParameterName`, `char m_name[5]`, `x_nameSize = 4` (`Parameter.hpp:11-32`). `SetName` copies at most 4 chars and silently truncates. Labels are copied into the `Parameter` at `InitParam` (RAM), not read from flash. `TIME FDBK DIFF GRAN SIZE PTCH SPRD FUEG` all fit exactly in 4.
- Guitar-only page pattern. `src/core/FroggersVariant.hpp:15-21`: `FROGGERS_VARIANT_GUITAR` gives `FROGGERS_HAS_REVERB 0`. The Makefile defines it (`src/FroggersGuitar/Makefile:6`); with neither defined the default is Solo (`FroggersVariant.hpp:11-13`). Reverb shows the pattern in 7 places in `FroggersEngine.hpp`: member `Page*` (26-28), members (49-75), `ApplySmoothingRates` list (141-143), `SoftResetFxState` (182-196), `ReadParamsBlock` (250-258), `Config` (419-429), `ApplyOutputFx` (561-583), ctor init list (376-378, 389-397). A Guitar-only page needs the inverse macro (for example `FROGGERS_HAS_DELAY_PAGE` = guitar). Delay members must not be present in the Solo binary: comment `FroggersVariant.hpp:5-6` and `DAISY_MANUAL.md` state each binary carries only its own code.
- Documented page order that the new page changes: `DAISY_MANUAL.md:134-153` ("four pages"), signal flow `:35-48`, Filter page `:289-303`. Spec `openspec/specs/field-operator-doc-parity/spec.md` requires manual/code alignment.
- Existing tests that pin page count: `test/firmware/VariantMix_test.cpp:40-42` (`GuitarPageCount() == 4`, `Solo - Guitar == 1`). These fail on purpose when the page is added and must be changed in the same change.

## 2. Parameter storage and value path

Stored value. `Parameter::m_knobValue` (float 0..1), set by `Init(name, pageId, position, default)` (`Parameter.hpp:80-88`) via `InitParam(name, row, default)`. All engine mappings read the stored value through `Page::GetParam(row)` -> `Parameter::Get(modMgr)` (`Page.hpp:24-27`, `Parameter.hpp:128-150`).

Order inside `Get`: effective override (if set, `Parameter.hpp:100-103`) -> else modulation (`Modulate`) -> else knob; then fuegoization (if `m_fuegoizationKnob`). So FUEG acts after modulation (`DAISY_MANUAL.md:192`).

Knob pickup (`Parameter.hpp`):
- State `Idle/Tracking/Below/Above` (39-45). `PageSelect` (172-187): `Close()` => Tracking and adopt knob; else Below/Above depending on knob vs stored.
- `KnobUpdate` (224-245): Tracking follows knob; Below/Above wait to cross the stored value.
- `Close` (152-170): within `x_knobEpsilon = 0.001`, or if fuegoized, equal on the high bits above the FUEG mask (uses FUEG's stored `m_knobValue`, not the modulated one).
- Page switch: `PageManager::SelectPage` (`Page.hpp:402-411`) runs `PageDeSelect` then `PageSelect` for every row against `m_knobPositions`.
- Boot: `DaisyIO::Init` reads knob positions then `Finalize()` for the current page only (`DaisyIO.hpp:217-224`, `Page.hpp:343-349`). Other pages stay Idle until first visited.

Modulation. `ModMgr::Modulate` (`src/core/ModMgr.hpp:23-34`): `clamp(knob*(1-amount) + mods[idx]*amount, 0, 1)` - a crossfade, as `DAISY_MANUAL.md:192` says. `x_numMods = 7`; indices 0-3 are external CV and return the bare knob when `m_externalCvActive[i]` is false (`ModMgr.hpp:29-31`); 4 = VCO feature (`FroggersEngine.hpp:216-231`); 5, 6 = Marbles outputs (`Marbles.hpp:41-42, 115-121`). Mods are unipolar 0..1. Routing is per-parameter (`m_modIndex`, `m_modAmount`); default no route (`Parameter.hpp:66-67`). Any new parameter is modulatable for free if it is read through `GetParam`. A bipolar parameter (PTCH) must map the unipolar normalized value itself; there is no bipolar mod concept.

Fuegoization (`Parameter.hpp:128-150`, assignment `Page.hpp:75-90`):
- Applies to rows `i != crispyRow` of the page (`Page.hpp:82-89`), including unused rows 8-9. Rows keep a pointer to the page's FUEG `Parameter`.
- `mask = (1 << round(fueg*8)) - 1` (0..255); `inputInt = uint16(value*255)`; the low `mask` bits get XOR scrambles (`<<3`, `>>5`, `<<1`, `>>sh` with `sh = 1 + position % (mask+1)`); result `(inputInt + remainder)/255`.
- It scrambles the NORMALIZED value before any engine mapping. A mapping that makes part of the knob range dangerous (FDBK above unity) can therefore be reached by scramble at high FUEG. That is existing behaviour, not a defect, but the design should say what it does for FDBK.
- FUEG itself is `Init("FUEG", ...)` with default 0.0 and no fuego pointer; it is modulatable.
- Audio page only: row 7 stored value also drives PM3 (`FroggersEngine.hpp:597`). Other pages' FUEG is only the fuegoizer. A Delay page FUEG at row 7 follows the Filter/Drive/Marbles pattern.

RuntimeParam smoothing (`src/core/RuntimeParam.hpp:5-29`): target + one `OPLowPassFilter`; alpha from `SetAlphaFromNatFreq(1000/sampleRate)` (`:13, :18`), i.e. a fixed 1 kHz natural frequency (time constant ~159 us, ~7.6 samples at 48 kHz). Targets are set once per block in `ReadParamsBlock` (`FroggersEngine.hpp:238-286`, called from `ProcessBlock:455`), smoothed per sample in `UpdateParams` (`:352-371`, called each sample at `:588`). All RuntimeParams get the rate in `ApplySmoothingRates` (`:137-152`) - a new RuntimeParam must be added to that array or it keeps the 44.1 kHz default. There is no per-instance cutoff API; `m_filter.SetAlphaFromNatFreq` is public and can be called directly. A 159 us slew on TIME is far faster than a click-free, tape-style delay-time glide: the spec's TIME slew needs its own slower slew stage (finding Q2).

Randomize:
- `B1` -> `RandomizeCurrentPage` (`DaisyIO.hpp:65-69`, `Page.hpp:351-357`); `B2` -> queue `RandAll` -> one page per `DrainOne` (`FieldMutationQueue.hpp:47-69`, `Page.hpp:370-376`); `B3`/`B4` do the mod routes (`RandomizeMod`, `Parameter.hpp:204-216`).
- `Parameter::Randomize` (`Parameter.hpp:189-202`) sets `m_knobValue = uniform(0,1)` for every row except one whose name is exactly `"FUEG"` (`strcmp`, line 191). This is the ONLY exclusion mechanism; there is no per-parameter range, no exclusion flag. So `B1`/`B2` will randomize TIME, FDBK, DIFF, GRAN, SIZE, PTCH, SPRD uniformly over 0..1, including FDBK above unity. Excluding anything else needs a new mechanism or a safe mapping.
- Rows 8-9 are also "randomized" (names empty) - harmless but see F1.
- Other changes in flight touch randomisation (`openspec/changes/randomization-coverage-source-bias`, `randomize-all-density-quartiles`); their proposals describe `app/` behaviour (banks, scenes, drill); I did not trace whether either edits `src/core/Parameter.hpp`.

Persistence/presets: none. `grep -rniE "PersistentStorage|persist|preset|serializ|flash_write|qspi\.Write|Save|Load\(" src test/firmware` finds only generated `.d` files listing the libDaisy `PersistentStorage.h` header (pulled in by `daisy.h`, never called). The spec's "preserve serialized state" has nothing to preserve on the firmware: every boot starts from `InitParam` defaults. Page ids shift if the new page is inserted before others, but nothing stores them. (`app/` has its own state; out of scope.)

Defaults. Set only by the third argument of `InitParam` (`Page.hpp:19-22`); no table. Non-zero/centre defaults exist today: Audio `V1VO 0.35, V2VO 0.4, V3VO 0.45, XCPL 0.5, OLVL 0.4` (`FroggersEngine.hpp:406-412`), Reverb `0.2/0.4/0.5/0.1/0.6/0.2/0.2` (`:421-427`), Filter `DELF 0.5, BUPF 0.5, BUPW 0.5, COMF 0.5, COMQ 0.5, CMLP 1.0` (`:432-438`), Marbles `PROB 1.0, DJV 0.5, SZ 1` (`Marbles.hpp:30-36`). Drive is all 0.0. Existing delay: `DELF 0.5` -> pure delay 0.001..0.1 s exponential (`FroggersEngine.hpp:260`), i.e. ~10 ms by default and ALWAYS in the chain (`ApplyOutputFx:554`); `COMQ 0.5` -> `Comb::GetFeedback(0.5) = 0` (`Comb.hpp:66-76`), so the comb is transparent at default.

## 3. OLED rendering

`DaisyIO::UpdateScreen` (`src/common/DaisyIO.hpp:163-196`), per row 0..7 (8 rows x 8 px = 64 px):
- x=0: 4-char name, `Font_6x8` (6 px/char).
- x=25 (`xValue = 4*6+1`): a filled bar `DrawRect(xValue, y, xValue + 72*value, y+8, fill)`. Bar value = `GetParamCurrentPageOrMod(row)` = the post-mod, post-fuego value (or mod depth while an A-key is held). Max bar end x = 97.
- x=99 (`xValue + 74`): a 4-char field: `[0]='M'`, `[1]='1'+modIndex` if routed, `[2]=' '`, `[3]=` tracking badge (`' ' '-' '<' '>'`).
- No numbers, no units. No hook exists: `UpdateScreen` reads only name, normalized value, mod index and badge; a per-parameter text/unit callback would be new code in `DaisyIO.hpp` (an app-layer file that includes `daisy_field.h`, so it is NOT host-testable - `test/firmware` includes only `src/core`).
- Width: 128 px / 6 = 21 characters per row (126 px). Used: name 0-23, gap, bar 25-97, status 99-122. Remaining at the right: 5 px (less than one char). `buf[2]` is an unused blank. Any text on the row must replace bar pixels or the status field; there is no free column.

## 4. Audio

- Sample rate: 48 kHz. `DaisySeed::ConfigureAudio` sets `SAI_48KHZ` (`External/libDaisy/src/daisy_seed.cpp:252-326`, lines 256, 322-324). The engine is told 48000 at `App::Config` (`src/common/App.hpp:12-16`); the engine default is 44100 (`FroggersEngine.hpp:104`) until then, and the host tests run at 44100/48000.
- Block size: 48 samples. `audio_config.blocksize = 48` (`daisy_seed.cpp:324`) and `DaisyField::Init` calls `seed.SetAudioBlockSize(48)` (`External/libDaisy/src/daisy_field.cpp:79`). Block rate 1000 Hz. Parameter targets update once per 48 samples.
- Callback: non-interleaved `AudioCallback(InputBuffer in, OutputBuffer out, size_t)` (`External/libDaisy/src/hid/audio.h:55-66`), 2 channels (hardware is stereo; `audio.h:105` says channel count; the interleaving path says "only two channels are supported"). `DaisyIO::Init` calls `m_field.StartAudio(process)` (`DaisyIO.hpp:212`).
- Guitar callback (`src/FroggersGuitar/FroggersGuitar.hpp:10-17`): `ProcessBlock(in[0], out[0], size)` then `out[1][i] = 0.0f`. Mono: reads left in only, writes the engine mono to out[0], silence to out[1]. Solo is identical (`src/FroggersSolo/FroggersSolo.hpp:10-17`) - `out[1] = 0` on BOTH variants. R6's "today the right jack is silent" is true for Guitar, and Solo also leaves right silent (R6 says Solo unchanged; consistent).
- Guitar chain per sample (`ProcessSample`, `FroggersEngine.hpp:586-610`): `UpdateParams` (smoothers, per sample) -> Marbles -> oscillators -> `extIn = m_extInputLimiter(input)` -> gate -> `MixExternalAndOsc` (7/12 dry + 5/12 ring mod when gate open; `:534-550`) -> `m_frogBlock.Process` (Drive: poly drive+fuzz at 2x oversample, reorganizer, SRR1, SRR2; `PolynomialDrive.hpp:165-202`) -> `ApplyOutputFx` (`:552-584`): `m_pureDelay` -> `m_comFilter` -> `m_resonantBump` -> `m_simFxInsert` (null on firmware, set only by app/sim) -> reverb (Solo only) -> return.
- Where the stage after the resonant bump goes: between `output = m_resonantBump.Process(output)` (`:556`) and the `m_simFxInsert` call (`:557`) - or after `m_simFxInsert` and before the `#if FROGGERS_HAS_REVERB` block (`:561`). Guitar has no reverb, so on Guitar this is the last stage. Note `ApplyOutputFx` returns a single float (`ProcessSample` returns float, `ProcessBlock` writes `out[i]` once). R3 needs two outputs (pre-delay to right, post-delay to left): `ProcessBlock(const float* in, float* out, size_t n)` (`:453-460`) has a single-output signature, shared by Solo and the host tests (`EngineDeterminism_test.cpp:21`, `VariantMix_body.inl`). A second output is a signature/state change in the shared engine, or a Guitar-only member the `FroggersGuitar::Process` wrapper reads (the wrapper already owns `out[1]`).
- out[0]/out[1] today: out[0] = mono output of the whole chain; out[1] = 0 (both variants).
- Headphones: UNDETERMINABLE from the tree. `grep -rniI "headphone|phones"` over src, test, docs, libDaisy `src/` and `doc/` finds only the WM8731 codec driver registers (`External/libDaisy/src/dev/codec_wm8731.cpp:16-17, 43, 103-109`, which writes "headphone mute" and is used only on `DAISY_SEED_1_1`, `daisy_seed.cpp:271-290`). `daisy_field.h/.cpp` has no headphone symbol and no output-stage code; the Field board schematic is not in the tree. Whether a headphone jack exists and what feeds it (almost certainly the same codec L/R pair as the line outs, as codec output, not software-selected) cannot be shown from this tree. R4 ("both mixed to mono, or post-delay only") is moot at the firmware level: the callback has two output channels and no headphone channel. If the owner's hardware has a headphone amp tied to the codec outputs, it will carry out[0] and out[1] as left/right, not a mono sum; that is an owner/hardware question (Q4).

## 5. Memory

- SDRAM use today: none. `grep -rn "SDRAM\|sdram\|DSY_SDRAM" src test/firmware` hits only the linker-script copy in `src/mk`. Map: `arm-none-eabi-size -A` -> `.sdram_bss 0`; `-Wl,--print-memory-usage`: `SDRAM: 0 B / 64 MB` for both builds.
- Attributes: `DSY_SDRAM_BSS` = `__attribute__((section(".sdram_bss")))` (`External/libDaisy/src/dev/sdram.h:81`); `DSY_SDRAM_DATA` = `.sdram_data` (`:73`, no matching output section in either linker script - do not use). `DMA_BUFFER_MEM_SECTION` -> `.sram1_bss` (`daisy_core.h:25`), `DTCM_MEM_SECTION` -> `.dtcmram_bss` (`:31`).
- Linker script actually used: `External/libDaisy/core/STM32H750IB_flash.lds`, not `src/mk/STM32H750IB_flash.lds`. Evidence: the link command contains `-T.../External/libDaisy/core/STM32H750IB_flash.lds` (build log), and `src/mk/daisy.mk:68` sets `LDSCRIPT := $(SYSTEM_FILES_DIR)/STM32H750IB_flash.lds` with `SYSTEM_FILES_DIR = $(LIBDAISY_DIR)/core` (`config.mk:7`). Nothing references `src/mk/STM32H750IB_flash.lds` (`grep -rn "\.lds"` outside External finds only `daisy.mk`, `DAISY_MANUAL.md:371`). The `src/mk` copy is an unreferenced near-duplicate (diff is `.ARM.attributes`, `PROVIDE_HIDDEN`, heap symbols) - a stale file (finding F4). Both define `.sdram_bss (NOLOAD) > SDRAM` at 0xC0000000, 64 MB.
- Regions (both lds): FLASH 128K @0x08000000, DTCM 128K, SRAM 512K @0x24000000, RAM_D2 288K, SDRAM 64M. `.data` and `.bss`, `.heap`, `.reserved_for_stack` go to SRAM; `_estack = 0x20020000` (DTCM).
- Init order. `.sdram_bss` is NOLOAD: startup zeroes only `_sbss.._ebss` (`External/libDaisy/core/startup_stm32h750xx.s:80-90`), so SDRAM statics are NOT zeroed and NOT constructed. The engine is constructed as the function-static `static App<FroggersGuitar> app` in `main` (`src/FroggersGuitar/FroggersGuitar.cpp:6`), before `Init`. `App::Init` (`src/common/App.hpp:44-50`) runs `Config()` (which calls `engine.Config` and `SetSampleRate`) BEFORE `m_daisyIO.Init`, and `DaisyIO::Init` (`DaisyIO.hpp:198`) calls `m_field.Init()` -> `DaisyField::Init` (`daisy_field.cpp:75`) -> `seed.Init` -> `sdram_handle.Init()` (`daisy_seed.cpp:130`, inside the branch at 124-131 that is true when running from internal flash, which is `BOOT_NONE`). `m_field.StartAudio` follows (`DaisyIO.hpp:212`). Consequence: SDRAM is not readable or writable in the engine constructor or in `Config()`/`SetSampleRate()`; the delay buffer must be a plain POD array (no constructor), cleared explicitly after `m_field.Init()` returns and before/at first audio (for example in `DaisyIO::Init` before `StartAudio`, or lazily on the first callback), and the engine's constructor and `Config()` must not touch it. D-cache is enabled in `System::Init` (`system.cpp:230-234`), SDRAM is CPU-accessed only.
- Host build: `src/core` headers include no libDaisy header; the test target compiles with only `src/core` on the include path (`test/firmware/CMakeLists.txt:7-11`). `DSY_SDRAM_BSS` is not available on host; a core-resident delay buffer needs a guard macro (for example empty on host), and tests need their own storage.
- Size fact: TIME max 5 s at 48 kHz = 240,000 samples. As float32: 960,000 B (937.5 KiB) per channel. Free SRAM on Guitar = 524,288 - 124,020 = 400,268 B (390.9 KiB). So a 5 s float32 buffer cannot live in SRAM, even mono; even int16 (480,000 B) does not fit in what is left. SDRAM (64 MB) fits float32 stereo (1.92 MB) many times over. Only mono is processed (callback reads `in[0]`); "one buffer per processed channel" = one buffer today.
- Existing large statics (all in SRAM `.bss`): the Guitar `app` object is `0x1ab0c` = 109,324 B (`nm -S`), containing `PureDelay` 8192 floats = 32,768 B (`Comb.hpp:81-82`) and `Comb` 8192 floats = 32,768 B (`Comb.hpp:12-13`); Solo adds three 4096-float reverb lines (`FroggersEngine.hpp:63-66`).
- Build figures, today, built by me (no pre-existing build dir or `.elf`; `External/libDaisy/build` was also absent and was built by the same command):

```
Guitar  (cd src/FroggersGuitar && make; 22.5 s with libDaisy build)
           FLASH:       85288 B       128 KB     65.07%
         DTCMRAM:           0 B       128 KB      0.00%
            SRAM:      124020 B       512 KB     23.65%
          RAM_D2:       17220 B       288 KB      5.84%
          RAM_D3:           0 B        64 KB      0.00%
     BACKUP_SRAM:          12 B         4 KB      0.29%
           SDRAM:           0 B        64 MB      0.00%
   text	   data	    bss	    dec	    hex	filename
  83780	   1500	 140428	 225708	  371ac	build/FroggersGuitar.elf

Solo   (cd src/FroggersSolo && make)
           FLASH:       86452 B       128 KB     65.96%
            SRAM:      173296 B       512 KB     33.05%
          RAM_D2:       17220 B       288 KB      5.84%
           SDRAM:           0 B        64 MB      0.00%
   text	   data	    bss	    dec	    hex	filename
  84944	   1500	 189704	 276148	  436b4	build/FroggersSolo.elf
```

  Elf timestamps: Guitar `Dec 5 23:03:34 2026`, Solo `Dec 5 23:03:43 2026`. Free flash = 131072 - used: **Guitar 45,784 B (44.7 KiB); Solo 44,620 B (43.6 KiB)**. Flash is 128 KB because the lds is `BOOT_NONE` internal flash; there is no QSPI/bootloader escape in this repo (`DAISY_MANUAL.md:371`). Flags: `-Os -flto`, `-Wall`, `gnu++17`, `-fno-exceptions -fno-rtti` (`daisy.mk:101-118`). `-fno-exceptions`/`-fno-rtti` and `-Os` apply to new code.
- Build log noise: link prints newlib stub warnings (`_kill/_lseek/_read/_write not implemented`), "LOAD segment with RWX permissions", and "serial compilation of 3 LTRANS jobs". No compiler warnings from `src/`.

## 6. Reusable utilities (all in `src/core`, host-compilable, no libDaisy dependency)

| need | what exists | signature / note |
|---|---|---|
| delay line + fractional read | `PureDelay` (`Comb.hpp:79-109`) | `SetDelaySeconds(float seconds, float sampleRate)`, `float Process(float input)`; linear interpolation (`frac`), fixed `x_size = 8192` floats, modulo indexing, writes then reads; the read wraps modulo 8192, no clamp, so a delay above 8191 samples aliases. Existing, always in the chain: must be kept (spec). Not reusable at 5 s (8192 = 170 ms at 48 kHz) without a new class; reusable as the pattern |
| feedback comb | `Comb` (`Comb.hpp:9-77`) | `m_delaySamples` is `size_t` set from `Comb::GetDelaySamples(float freq)` (returns `1.0/freq`, truncated), `SetFeedback`, `SetCutoffAlpha`, `Reset`, `Process(float)`; feedback through `OPLowPassFilter` then `TanhSaturator<true>(0.5)`. Integer delay only; `GetFeedback(knob)` gives +-1.1 asymmetric law (`:66-76`) |
| fractional interpolation | only the inline linear lerp in `PureDelay::Process` | no standalone interpolator; no cubic/Hermite/allpass-interp |
| all-pass | none | grep `allpass|all-pass|AllPass` over `src` returns nothing. `BiquadSection` (`BiquadSection.hpp:5-40`, `Process(float)`, public coefficient fields `m_b0..m_a2`) could realise a 2nd-order all-pass; `ResonantBump` (`ResonantBump.hpp:7-81`, `SetParams(freq,height,width)`, `Process(float)`) is a peaking EQ (does `cos/sin/sqrt` per `SetParams`). No Schroeder/Gerzon all-pass delay-line section exists: DIFF needs a new one |
| sine / LFO | `SDDSine::Evaluate(float phase)` (`SDDSine.hpp:5-14`) = `std::sin(2pi*frac(phase))`; oscillator phase pattern in `StepOscillators` (`FroggersEngine.hpp:486-524`) with `WrapPhase` (`:119-122`) | no dedicated LFO class |
| saturation | `TanhSaturator<bool Normalize>` (`TanhSaturator.hpp:6-55`) | `Saturate(float)` static is a rational tanh approximation `x(27+x^2)/(27+9x^2)` clamped to +-1 (not true tanh); `SetInputGain(float)`, `Process(float)`; `<true>` divides by `Saturate(gain)` to normalise. Engine uses `<true>` for ext input (gain 5, `FroggersEngine.hpp:101-102`) and in `Comb` (0.5) |
| RNG | `RGen` (`RGen.hpp:6-66`) | xorshift32; `s_state` is a SINGLE static shared by every `RGen` instance (`:12, :66`); `UniGen()` [0,1) 24-bit, `UniGenRange(min,max)`, `NormGen()` (sum of 6), `NormGen(mu,sigma)`, `RangeGen(size_t max)` (modulo). Not thread-safe (main loop uses it for randomize, audio thread would use it for grains); the host determinism test (`EngineDeterminism_test`) depends on the fixed seed `0xa341316c` |
| one-pole | `OPLowPassFilter` (`OPLowPassFilter.hpp:7-33`) | `Process(float)`, `SetAlphaFromNatFreq(float cyclesPerSample)` (clamped to 0.499, `assert(>0)`), public `m_alpha`/`m_output`; `Engine::Alpha(natFreq)` (`FroggersEngine.hpp:233-236`) does the same `1-exp(-2 pi f)` |
| DC blocker | none | grep `dc|DC` finds none usable; the loop's feedback with a `>1.0` gain can accumulate DC |
| ramp/slew for time | none (only `RuntimeParam`, fixed 1 kHz) | see section 2 |
| ExpMap | `PhaseUtils::ExpParam::Compute(min,max,value)` = `min*pow(max/min,value)` (`PhaseUtils.hpp:49-52`); `ZeroedExpParam::Compute(base,value)` = `(base^value-1)/(base-1)` (`:87-90`) | used for TIME (1 ms..5 s) and FDBK shaping; the Comb feedback law at `Comb.hpp:66-76` is the existing "exp law near unity" precedent |
| oversampler | `Oversampler2x` in `PolynomialDrive.hpp` (via `FrogBlock`) | Drive only |

Search coverage: `grep -rniE "allpass|all-pass|diffus|lfo|dc.?block|interp|hermite|lerp" src` was reviewed for hits; the only matches are `m_rvDiffusion` (reverb cross-feedback mix, not an all-pass, `FroggersEngine.hpp:313-316`) and the `PureDelay` lerp.

## 7. Test harness

- Layout: `test/firmware/CMakeLists.txt` (41 lines). `add_firmware_test(name sources...)` (`:9-13`) builds an executable with ONLY `src/core` on the include path (`CORE_DIR`, `:7`) and `-DFROGGERS_TEST_INSTRUMENTATION`. 7 tests: `EngineDeterminism_test, ModMgr_test, Parameter_fuego_test, DspModules_test, Page_test, RefreshGate_test, VariantMix_test` (`:19-32, :35-41`). `VariantMix_test` is one binary with two TUs (`VariantMix_solo.cpp`, `VariantMix_guitar.cpp`) including `VariantMix_body.inl`, which includes `FroggersEngine.hpp` inside an anonymous namespace once per variant define (`VariantMix_body.inl:1-25`); it is the only place a Guitar-variant engine is built on host, and `GuitarPageCount()` reads `m_numPages` from it.
- Framework: none. Each test is a `main()` with `Check(bool, "message")` (`Check.hpp:1-17`: prints `FAIL: ...` and increments `g_failures`) and returns non-zero on failure; `EngineDeterminism_test` prints a checksum. No gtest/catch.
- Sanitizers: none (`grep -rn "sanitize\|fsanitize" test Makefile .github` -> no output). Compiled `-DCMAKE_BUILD_TYPE=Release`. The host tests would not catch finding F1 (nothing builds `DaisyIO` on host).
- Run: `make firmware-test` (`Makefile:46-47`) = `cmake -S test/firmware -B test/firmware/build -DCMAKE_BUILD_TYPE=Release && cmake --build ... -j2 && ctest --test-dir ... --output-on-failure`; the root `Makefile:2-4` skips the Arm toolchain check for this goal. CI: `.github/workflows/firmware-tests.yml` runs the same target on `src/core/**` and `test/firmware/**` changes (ubuntu-latest). Today's literal result:

```
100% tests passed, 0 tests failed out of 7
Total Test time (real) =   0.99 sec
make firmware-test  2.41s user 1.02s system 92% cpu 3.696 total
```
  (7/7 Passed; per-test 0.09-0.29 s; first build included. Run at 23:0x PST, 2026-12-05.)
- Toolchain: `/Applications/ArmGNUToolchain/14.3.rel1` exists (`bin/arm-none-eabi-*` present). `make` in `src/FroggersGuitar` and `src/FroggersSolo` both succeeded (section 5). They ran one at a time.
- Firmware tests reach into `app/`? No. `grep -n "app/" test/firmware/*` -> no output; includes are only `src/core` headers and `Check.hpp`. The reverse is true: `app/` includes and cites `src/core` (`app/FroggersDspParityTests.cpp`, `app/dsp/*.hpp`, `app/FroggersParameters.hpp:579,596` cite `src/core/Page.hpp:203-207`, `src/core/Parameter.hpp:129-151`, `Comb.hpp:54, 66-76`, `FroggersEngine.hpp:254-256, 301-342, 519-521, 538-563` by line number). `app/check_citations_resolve.py` treats `src/` as "frozen" (lines 19, 169): it checks path resolution, not that the cited line still contains what is claimed. Inserting lines into `FroggersEngine.hpp`, `Page.hpp`, `Parameter.hpp` or `Comb.hpp` silently moves those pointers (finding F5).

## 8. libDaisy CpuLoadMeter

Available. `External/libDaisy/src/util/CpuLoadMeter.h:18`, `namespace daisy`, included by `daisy.h:67`. API: `Init(float sampleRateInHz, int blockSizeInSamples, float smoothingFilterCutoffHz = 1.0f)`, `OnBlockStart()`, `OnBlockEnd()`, `GetMinCpuLoad()/GetAvgCpuLoad()/GetMaxCpuLoad()`, `Reset()`; uses `System::GetTick()` and `System::GetTickFreq()` (`system.cpp:575-578`), so it cannot run on host. The repo uses it nowhere (`grep -rn "CpuLoadMeter\|GetTick" src test/firmware` -> no output apart from `System::GetNow()` in `DaisyIO`). No baseline CPU load of either build is recorded anywhere; per-sample cost today includes `ResonantBump::SetParams` -> `UpdateCoefficients` (cos, sin, sqrt) at every sample (`FroggersEngine.hpp:355-356`, called from `UpdateParams` per sample at `:588`), the 2x-oversampled Drive with `sin`, and ~20 `RuntimeParam` smoothers. A meter would live in the app wrapper (`FroggersGuitar::Process`, which already includes `daisy.h`), reported on the OLED or via LED; it is not host-testable. CPU headroom for the new page is therefore unmeasured (Q3).

## 9. Contradictions with the owner spec's assumptions

1. Spec assumes "eight physical knobs ... incl. FUEG per page". Tree: 8 physical knobs (`daisy_field.h:32-40`, `KNOB_LAST = 8`), 8 OLED rows, and a page has 7 DSP rows + FUEG at row 7; the same count the spec has after R2 (TIME, FDBK, DIFF, GRAN, SIZE, PTCH, SPRD + FUEG). Consistent. But the engine arrays are 10 wide (F1).
2. Spec says "Daisy manual says pure delay is on the Filter page as DELF": correct (`DAISY_MANUAL.md:289-296`, `FroggersEngine.hpp:260, 432`). Spec: "Do not remove or repurpose the existing pure delay or comb": `DELF`, `COMF/COMQ/CMLP` and `m_pureDelay`/`m_comFilter` must stay in `ApplyOutputFx:554-555`. The new stage then sits after both and the bump, in series (spec section 1).
3. Spec: "Preserve existing parameter identifiers and serialized state". There is no serialized state on firmware; ids are the 4-char names and the page-order index. The only fixed identifiers are names (`Randomize` special-cases "FUEG").
4. Spec: "DMIX ... independently modulatable" is superseded by R3 (no mix parameter; two jacks). Tree: nothing in the engine produces two outputs (section 4); R3 needs a new second output path.
5. Spec: "TIME 1 ms .. 5 s smoothed to preserve tape-style pitch shifts": the only smoother is `RuntimeParam` at 1 kHz (section 2); and `PureDelay` itself has no slew, jumping with the smoothed value.
6. Spec: "5 s buffer": the only existing 5 s-scale candidate is 960,000 B/channel float32; it cannot fit SRAM (section 5). SDRAM is the only home, and it has not been used before in this repo.
7. Spec: "Do not replace wet/dry mixing with separate dry and wet hardware outputs": overruled by R3 (the owner's later words win; recorded).
8. `DAISY_MANUAL.md` says the source "Matches dazed-and-con-fielded" (`:366`) - not checked.

## Findings framed as open questions

- F1 (existing defect, say-something). `DaisyIO` loops `i < Parameter::x_numParameters` (= 10) over `m_field.knob[i]` (`DaisyIO.hpp:141-145` and `:217-220`), but `DaisyField::knob` has `KNOB_LAST = 8` entries (`daisy_field.h:219`). Rows 8 and 9 read past the array into the adjacent `cv[0]`, `cv[1]` members (`knob[]` is followed by `cv[]` at `daisy_field.h:219-220`), calling `AnalogControl::Process()` on them a second time per poll (the first is in `ProcessAnalogControls`, `daisy_field.cpp:246-252`). It also writes LEDs 24 and 25 (`SetLedTracked(i + 16)`). Pointer-arithmetic UB, no sanitizer in the harness, no test reaches `DaisyIO`. Does it block the delay page? No for execution; it is neutral to the new page, but the design must not copy the `x_numParameters` loop for the new page's knob handling, and a fix is a separate decision for the owner. Not verified on hardware; derivation by reading only. Neither blocks nor changes the delivery.
- Q1 (blocks the design's module map). R3 needs two outputs from the engine; `ProcessBlock`/`ProcessSample`/`ApplyOutputFx` return one float, shared by Solo and every host test (`FroggersEngine.hpp:453-460, 552-584, 586-610`). Which signature does the design pick (a Guitar-only second-output member read by `FroggersGuitar::Process`, versus changing the shared `ProcessBlock`)? Blocks the audio-path section of the design and the executors' task split; tests (`VariantMix_*`, `EngineDeterminism_test`) constrain it.
- Q2 (blocks the TIME mapping task). `RuntimeParam` smoothing is a fixed 1 kHz one-pole (time constant ~159 us). The spec's "click-free yet tape-style" TIME needs a slower dedicated slew; its rate is a number nobody has measured. Per omni-rule section 4, that threshold needs its own measurement task, written into the implementation task before it starts. Blocks the TIME task only.
- Q3 (blocks the cost budget, not execution). No baseline CPU load exists for either variant, and no host measurement is possible (`CpuLoadMeter` needs `System`). The design needs a hardware measurement task (owner's Field) with a stated ceiling the owner rules on; otherwise "does it still fit in the 48-sample block" is unanswered.
- Q4 (hardware, not the tree). Does the owner's Field have a headphone jack, and is it a mono sum or the codec L/R pair? Not determinable from `External/libDaisy` or `src/` (section 4). It does not block R4, which needs no code because the callback has two output channels and no headphone channel; it only decides whether the owner hears "left = post-delay only" in the headphones.
- F2 (blocks the test task). `test/firmware/VariantMix_test.cpp:40-42` asserts Guitar has exactly 4 pages and Solo minus Guitar equals 1. Adding the page makes both fail by design. The design must name that edit, and the task must write the new assertion first (omni-rule section 4).
- F3 (blocks SDRAM task design). SDRAM is not initialised until `DaisyIO::Init` -> `m_field.Init()` (`App.hpp:44-50`, `DaisyIO.hpp:198-212`), `.sdram_bss` is NOLOAD and unzeroed, and `src/core` has no libDaisy header. So the buffer needs a host-guarded `DSY_SDRAM_BSS`, a POD type, and a post-`Field::Init` clear. A constructor or `Config()` that touches it hard-faults (bus error) on hardware; no host test can show that, so only a hardware run can. State the init hook in the design.
- F4 (hygiene, neither blocks nor needs action unless the owner wants). `src/mk/STM32H750IB_flash.lds` is not used by any build (`daisy.mk:68`, `config.mk:7`); an editor changing it would change nothing.
- F5 (hygiene with a consumer: `app/`). Inserting lines into `src/core/FroggersEngine.hpp`, `Page.hpp`, `Parameter.hpp` or `Comb.hpp` moves the line numbers cited by `app/FroggersDspParityTests.cpp`, `app/FroggersParameters.hpp` and others; `app/check_citations_resolve.py` checks only that a path resolves. Does the design add its engine code by appending (keeping cited lines in place) or accept stale pointers in `app/` comments? Neither blocks firmware; a design choice with a reader consumer.
- F6 (design constraint). `B1`/`B2` randomize every non-FUEG row uniformly over 0..1 with no per-row range (`Parameter.hpp:189-202`), and FUEG scrambles the normalized value before mapping (`:128-150`). With FDBK defined 0..1.10, both can place the loop above unity at random. The design must say what that does, or add a per-parameter exclusion/limit mechanism (new code in `Parameter`). Blocks the FDBK mapping spec only.
- F7 (documentation consumers). `DAISY_MANUAL.md` page count, order, signal flow and a new page table; `openspec/specs/field-operator-doc-parity` requires alignment; `openspec/config.yaml` rules require two reader questions per changed sentence. Not blocking; part of the doc task.
- Note on the OLED: no hook for units/text exists; the row has 5 px spare (section 3). If the design wants values shown (for example the unity-feedback position or ms), it needs new `UpdateScreen` code, which is app-layer (not host-testable). Does the owner want that? Blocks nothing unless asked for.
