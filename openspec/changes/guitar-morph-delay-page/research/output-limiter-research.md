This research informed R9; R10 superseded R9.

# Output limiter research: do commercial delays limit dry+wet output, or only wet/feedback?

Date of research: 2026-12-05. Read `Desktop/omni-rule.md` before starting (it binds this task).

Consumer and decision: a guitarist on a Daisy Field delay whose left jack carries dry + echoes at full level. The owner ruled a limiter goes on that sum. Decision waiting: does that design match practice, and what do limiter settings look like where they exist.

Method: primary manufacturer manuals/pages fetched and grepped (PDF text extracted locally with pdftotext, pages fetched via curl/WebFetch). "No limiter documented" means the manual text I could read has none; it is not proof of absence in the DSP. Quotes are kept under 15 words.

## Per-product table

| # | Product | Limiter / clipper / saturator? | Where it sits | Always on or switchable | Documented threshold / knee | Source |
|---|---|---|---|---|---|---|
| 1 | Softube Echoes | Yes, "Feedback Limit" | Inside the feedback loop only. Output Gain after the limiter acts on dry+wet and is not limited. | Switchable ("When this function is turned on") | Ceiling -6 dB: "never exceeds -6dB". At 100% feedback volume "only restrained by the limit-parameter". No knee/attack/release given. | https://softube.com/user-manuals/echoes |
| 2 | Soundtoys EchoBoy | Yes, limiter-type saturation styles (Hard Limit, Soft Limit, Warm Limit, Bright Limit, Pump) and an Echo Style "Limited" ("built-in limiter. Great for hyper-feedback settings") | Echo (wet) signal only. Input and Output "only affects the echo signal and leaves the dry signal unchanged". Exact position in the feedback loop is not stated. | Part of the chosen style/saturation type; amount set by the Saturation knob. Not a separate switch. | No numeric value. "Limited" style: saturation acts "more like a limiter threshold". LEDs: yellow = 6 dB below clipping, red = possible clipping. Manual also warns feedback near max enters "runaway". | EchoBoy User's Guide PDF (v5-era), https://barryrudolph.com/recall/manuals/echoboy.pdf ; product page https://www.soundtoys.com/echoboy/ (not fetched) |
| 3 | Valhalla DSP ValhallaDelay | Yes in Quartz and Clarity modes: soft-knee / program-dependent limiter driven by the Drive control | Wet/feedback path ("loop through the delay"). Not on the dry sum. | Mode-dependent (only in those modes) | Qualitative only: "soft knee limiter controlled by Drive". No numbers. | Search-result excerpts of https://valhalladsp.com/2021/04/29/valhalladelay-quartz-mode/ and https://valhalladsp.com/2019/04/16/valhalladelay-the-controls/ . SECONDARY: direct fetch returned HTTP 403, so I did not read the page itself. |
| 4 | FabFilter Timeless 3 | No explicit limiter. Saturation inside the feedback path; Drive effect. | Feedback path / delay input. Output section has no limiter. | Always present; Drive amount adjustable | Feedback range 0 to 200%; "over 100%, feedback will get louder and louder, driving the internal saturation". Output gain -36 to +36 dB. No threshold published. | https://www.fabfilter.com/help/fftimeless3-manual.pdf ; https://www.fabfilter.com/help/timeless/using/inputoutput |
| 5 | u-he Colour Copy | No limiter. Compressor and expander in the feedback loop; INPUT/OUTPUT amp clipping indicator; PANIC button. | Compressor/expander in feedback loop. Signal-flow diagram shows output amp after dry/wet mix, with only a clip indicator. | Compressor/expander always in the loop, shaped by Colour. Panic manual. | INPUT and OUTPUT gain -24 to +24 dB. "values above 70% can cause delays to build up". No threshold. | https://u-he.com/downloads/manuals/plugins/colourcopy/ColourCopy-user-guide.pdf |
| 6 | Ableton Echo (Live 12 manual) | None documented | n/a. Output = gain on processed signal; Dry/Wet after. Feedback has no stated limiting. | n/a | none | https://www.ableton.com/en/manual/live-audio-effect-reference/ (section 29.14) |
| 7 | Arturia Delay Eternity | None documented. Panic button; manual says high feedback will "self-oscillate, creating saturated feedback". | n/a | Panic is manual | none | https://www.arturia.com/api/download/products/delay-eternity/manual/Delay-Eternity_Manual_1_0_0_EN.pdf |
| 8 | Apple Logic Delay Designer | None documented. Feedback Level at 100% returns tap "at full volume". | n/a | n/a | none | https://help.apple.com/logicpro/mac/9.1.6/en/logicpro/effects/chapter_2_section_1.html (Logic 9 help; current Logic page fetches were truncated) |
| 9 | Strymon TimeLine | None documented | n/a. Feedback loop switch only inserts an external effect. dTape bias lowers headroom (modelled). | n/a | none | https://www.strymon.net/manuals/TimeLine_UserManual_Mobile_RevH.pdf |
| 10 | Eventide H9 (Gen 2 manual) | None documented on delays. Input clip LED only; delay algorithms are allowed to self-oscillate. | n/a | n/a | none. Eq algorithm "gracefully" clips; unrelated to delay output. | https://cdn.eventideaudio.com/manuals/h9/1.0.0/en/_static/141974_EventideH9HarmonizerGen2Manual_v1.0.0.pdf |
| 11 | Boss DD-8 | None documented. "Oscillation may occur" at some feedback positions. | n/a | n/a | none | https://static.roland.com/assets/media/pdf/DD-8_Reference_eng03_W.pdf |
| 12 | Red Panda Raster | None documented. Designed for "feedback on the verge of blowing up". | n/a | n/a | none | https://aadl.org/files/catalog_guides/raster_instructions.pdf (mirror of the manual) |
| 13 | Chase Bliss Thermae | None documented. "RUNAWAY OSCILLATION" is an intended footswitch function. | n/a | n/a | none | https://www.chasebliss.com/s/Thermae_Manual_2022_Pedal_Chase-Bliss.pdf |
| 14 | Kilohearts Delay | Could not confirm. Product page text mentions feedback and ducking only. | unknown | unknown | unknown | https://kilohearts.com/products/delay ; docs URL /docs/delay returned 404 |
| 15 | Boss RE-202 | Could not confirm. Product page only says it reproduces "runaway feedback" at max Intensity. Reference PDF not retrieved. | unknown | unknown | unknown | https://www.boss.info/us/products/re-202/ |

## Counts (15 products checked)

- Limit the full output (dry+wet sum): 0 found. No source documents a limiter on the sum of dry and wet.
- Limit only the wet / feedback path with an explicit limiter: 3 (Softube Echoes, Soundtoys EchoBoy, ValhallaDelay; the last on secondary excerpts only).
- Feedback-path saturation or dynamics but no limiter: 2 (FabFilter Timeless 3, u-he Colour Copy).
- None documented: 8 (Ableton Echo, Arturia Delay Eternity, Logic Delay Designer, Strymon TimeLine, Eventide H9, Boss DD-8, Red Panda Raster, Chase Bliss Thermae).
- Could not confirm: 2 (Kilohearts Delay, Boss RE-202).

## Documented numbers

- Softube Echoes: feedback loop capped at -6 dB (the only hard numeric ceiling found). No attack, release or knee published.
- ValhallaDelay: "soft knee" (qualitative); no numbers.
- EchoBoy: no threshold; meter LED yellow at -6 dB below clipping.
- Timeless 3: feedback up to 200%, saturation engages as it exceeds 100%.
- Colour Copy: Regen above 70% can build up; in/out gain +/-24 dB.

## Verdict

1. Practice does not match the owner's design as stated. In everything I could read, protection against runaway lives in the wet/feedback path (Softube -6 dB feedback limit; EchoBoy and Valhalla limiter/saturation on the echo signal; EchoBoy states the dry signal is left unchanged). No product I could confirm limits the dry+wet sum.
2. The majority (8 of 15) document no limiter at all and rely on the user, a Panic button, or intended self-oscillation.
3. This does not make a sum limiter wrong. Plausible reasons for the difference, which I did not verify in any source: DAW plugins run in floating point with host headroom, while the Daisy output stage hits DAC/codec clipping; and dry guitar through a limiter colours the direct sound, which is what EchoBoy explicitly avoids. A feedback-path ceiling (Softube-style, -6 dB) plus a last-resort output safety is the combination closest to documented practice, but that is my inference, not something a source states.
4. If the owner keeps the limiter on the sum, the "full level dry" requirement means the limiter should be transparent below its ceiling; no source gives attack/release/knee values to copy, so those would need to be measured, not borrowed.

## Not confirmed / failures (stated plainly)

- Valhalla pages (valhalladsp.com) returned HTTP 403 to every direct fetch (controls page, quartz page, gain-staging page, shop page, tag page). Valhalla findings rest on search-tool excerpts only. A claimed "+12 dBFS input shuts the output off" safety behaviour from the gain-staging article is unverified and I did not rely on it.
- EchoBoy: the official PDF text was extracted from a third-party hosted copy; the Feedback/Saturation passages were read. Where saturation sits relative to the feedback loop is not stated.
- Kilohearts Delay and Boss RE-202: unconfirmed (see table).
- u-he Colour Copy: zzounds, manualmachine and scribd copies failed (403 or no text); the official u-he PDF worked.
- Logic Delay Designer: current support.apple.com pages were truncated; only the Logic 9 help page was read.
- Absence statements are "not found in the manual text", checked by case-insensitive grep for limit/clip/saturat/runaway/oscillat on the downloaded PDFs (Timeless 3, Strymon, H9, DD-8, Delay Eternity, Raster, Thermae, Colour Copy, EchoBoy) and by reading the Ableton Echo section. Softube Echoes and Valhalla were not exhaustive greps of a full manual.
- Not researched: Eventide UltraTap, Delay-specific third-party analysis of actual DSP behaviour. No measurement of any product's audio was made.
