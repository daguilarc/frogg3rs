# LooP: a page of four loops that can lead or follow the tempo

Status: approved for implementation on 2026-12-19 (R16). Nothing is implemented.

## Why

Players can record the whole instrument to a file but cannot capture a phrase and play against it. Tempo is also the one control no modulation source can reach. LooP gives four loops of up to 15 seconds, cut into grains by the instrument's own Crispy function, and lets any of them pull the tempo.

## What changes

A **LooP** button (the two o's replaced by a typed ∞, R21) sits beside Record and opens a special page. It is not one of the six pages and the page arrows do not visit it. Each column is one loop. All 16 knobs are yellow.

| Row | Knob | Press | Turn | Modulation |
|---|---|---|---|---|
| 1 | Loop | Record, close; on a recorded loop, record again, replacing it (R33) | Volume; fully right is full, fully left is silent | none |
| 2 | Speed | Opens modulation | Centre ×1, right to ×4; left slows to a stop at a quarter of the travel, then reverses up to ×4 | same levels as other knobs |
| 3 | Crispy | Opens modulation | Granulates the loop: higher means shorter grains, with the place each starts and how loud it is scrambled more | same levels |
| 4 | Pull | Opens modulation | Centre free, right follows the BPM, left leads it | same levels |

- The Loop knobs read LOOP 1 to LOOP 4 (R30). The knobs below end in their loop number with no space: SPEED1, CRISPY1, PULL1, and so on (R29).
- Each Loop knob shows its loop's waveform and playhead. Its ring, on screen and on a controller, shows the volume.
- Crunchy does not affect LooP. It is unchanged on the six pages.
- The envelopes, random sources and loops read a tempo that can change every sample. With no loop leading, it is identical to today's.

## Rulings

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-19 | "a special page accessible by a button next to the record button that says "LooP" with the infinity symbol instead of the two os" |
| R2 | 2026-12-19 | "all the encoders are yellow like crunchy is now" |
| R3 | 2026-12-19 | "maybe 10 second loops max", then "let's make it a max of 15 secs on each instead of 10" |
| R4 | 2026-12-19 | "key point of all this is that each loop column would have a crispy knob!" |
| R5 | 2026-12-19 | "not sure we'd have room for a global crunchy here *for the looper* but of course for the other parameters we'd still have cruncny" |
| R6 | 2026-12-19 | "the top knob should record when pressed, instead of going down modulation levels then the knob itself can default to representing the full loop and can be turned to trim the size of the loop, and is itself not modulatable" (turning is replaced by R14; pressing and "not modulatable" stand) |
| R7 | 2026-12-19 | "the one below that can be playback speed which does take 3 levels of modulation, then... crispy" |
| R8 | 2026-12-19 | "the bottom row of knobs here could do something that affect the BPM clock" |
| R9 | 2026-12-19 | "by scrambling the top knob, it is effectively scrambling the grain size of the loop. but this should be specifically in a way the user can't do simply by turning the top knob, which is not just trimming the length of the loop but also scrambling its starting point" (trimming is gone with R14; the scrambled start stands) |
| R10 | 2026-12-19 | "could the trim cutoff have that effect as an overriding but slewed constraint?" (with no trim, the constraint is the end of the recording, per R15) |
| R11 | 2026-12-19 | "i like your modified count to five method actually, but let's have this slewed crispy grain thing also be a way to get reverse, which means that already-reversed loops could be reversed back part of the way through" (replaces an earlier lean towards a forward-only Speed) |
| R12 | 2026-12-19 | "yes" to renaming the bottom knob from Clock to Pull |
| R13 | 2026-12-19 | "no one has saved any patches yet" (so this change does no work to keep old patches loading) |
| R14 | 2026-12-19 | "i changed my mind on the top knob in loop, it should be a volume knob not a trim knob, which means that crispy has to do double duty in fuegoizing both start position and volume so it is effectively a granularizer" |
| R15 | 2026-12-19 | "Rewrite it", to: Crispy sets grain length, start and loudness; grains stay in time with the beat; Crispy only makes grains quieter than the knob; grains turn around at the end of the recording |
| R16 | 2026-12-19 | "i liked your defaults" (every row of the next table), and "give me a handof message for a new session to execute the looper plan" |
| R17 | 2026-12-19 | "why would randomize all skip loop?" (so it does not; see P6) |
| R18 | 2026-12-19 | "it is possible to randomize their volumes and modulation without a loop being recorded there, but it wont actually start playing anything until something is put in that loop bank" |
| R19 | 2026-12-19 | "yes, but loops can't get louder than the maximum volume of the main instrument" (to: should Randomize change the volume knobs too?); "a shared ceiling" for the instrument and all four loops together |
| R20 | 2026-12-19 | "make sure we are guarding against cpu blowups, you'll have to do research on looper VSTs to make sure you are using the tools of the trade" |
| R21 | 2026-12-20 | "i approve" (the page mockup, task 1.4), and "but yes, use a typed ∞" (for the two o's on the LooP button) |
| R22 | 2026-12-20 | "and approve of your fixes" (the three proposals: Stop or Freeze during a take keeps whole beats and discards a take under one beat; a device rate change keeps loops at the right pitch, counting towards ×4; a follower past ×4 halves its rate until it fits; and making the Randomize All press cheaper) |
| R23 | 2026-12-20 | "i dont understand how anyone could use desktop at 96khz, that's not a thing" (open: whether 96 kHz stays a target; see design.md) |
| R24 | 2026-12-20 | "make all of it safer for higher sample rates, sounds like it could even be a setting as an accident" (after: "do any audio interfaces run at that sample rate??"), and "use lean and fresh context subagents as needed" |
| R25 | 2026-12-20 | "isnt that part of this plan more accurately" (to: making the instrument safe at 192 kHz, where today's build already cannot keep up, as a separate plan); "how did you determine \"the usual way\" to handle this?" (so the method waits on cited research) |
| R26 | 2026-12-20 | "so A then B?" (to: option A, automatic engine rate, recommended, with B, a setting defaulting to A, addable later) |
| R27 | 2026-12-20 | "it would be in Audio I/O, no?" (where option B's setting lives) |
| R28 | 2026-12-20 | "Automatic only" (to: should the plugin always use option A, with no setting?) |
| R29 | 2026-12-20 | "each column's parameters below the loop should say its loop number, like \"SPEED1\" \"CRISPY1\" etc" |
| R30 | 2026-12-20 | "oh, LOOP # with space is fine" |
| R31 | 2026-12-20 | "when you are not on the loop page, the loops dont stop, right?" then "Pass it on" (in a side chat, relayed by that session); confirmed here: "yes, but you should also be able to stop each loop simply by switching speed down to zero" |
| R32 | 2026-12-20 | "...we did not add layering to this, there should only be four layers" (in a side chat, relayed by that session; layering is removed) |
| R33 | 2026-12-20 | "Record again" (in a side chat, relayed by that session; to: what does a press on a recorded loop do?) |
| R34 | 2026-12-20 | "yes" (to: when you record again on a loop, should the old loop stop as soon as you press?), "and label the band with red bars" (to: keep reverse and make Speed's stop an easy-to-hit band, with a stopped loop no longer leading the tempo) |
| R35 | 2026-12-20 | "also, modulation should skip the stop band, no?", then "yes, and note this in the manual" (to: should a loop stopped by hand stay stopped even while modulation moves its Speed?) |
| R36 | 2026-12-20 | "no" (to: should the old loop keep playing until the new recording closes? asked after a side chat relayed the opposite; R34 stands) |
| R37 | 2026-12-20 | "we can vendor sheaf when this is done, at the appropriate step for doing so" |
| R38 | 2026-12-20 | "oh ok yes" (to: start section 2 now?), then "why dont you just continue to section 3, i dont understand how im supposed to test section 2 alone" (sections 2 and 3 run straight through; the first hands-on test is after section 3) |
| R39 | 2026-12-21 | "...why cant loop 2 record what is going on in loops 1 3 and 4, etc?", then "since there's no page selection on the loop page, why not replace those two buttons with "V" and "+" buttons, the former for synth-only and the latter for additive recording. the page select buttons linked to any midi device also activate these on that page, nothinc ghanges there" then ""and do what they always did on the other pages" i just mean in terms of midi connections, they are not rewired, they just do different things on this page" then "yes" (to: by "+" you mean the take hears the other loops (resampling), not layering onto the same loop, which R32 removed?) |
| R40 | 2026-12-21 | "there is way too much horizontal space between the loop clear buttons and the page select buttons. also, i'm not sure if a separate button is the right way to do it. couldn't a rapid double-click be sufficient to clear a loop, as distinct from re-starting recording? if so, no need for those buttons at all", then "i confirm. and i mean double click with a mouse, or double press with a finger, or double press on the midi controller function associated with that button/encoder" (to: two presses within 0.3 s always leave the loop empty, from any state; the Clear buttons, their catalog entries and the Shift + press go) |
| R41 | 2026-12-21 | "bro. you can click onto loop mode but not out of it, shouldnt clicking out of it bring you back to audio page" (a second press of the LooP button leaves the page for the page shown before it, which is Audio until another page has been chosen) |
| R42 | 2026-12-21 | "still way too much horizontal space here" (two screenshots: the empty band between the page tabs and the V / + or arrow row in a narrow window), then "oh, sorry. vertical, yeah duh lol", then "interesting. why not just have a narrower empty band in general" (the page-tabs row takes its compact phone height at every window size, closing that band on every page; wide windows give the height to the knob rows) |
| R43 | 2026-12-21 | "i think the band feels right" (the Speed stop band stays at 0.21 to 0.29 of the knob's travel) |
| R44 | 2026-12-21 | "can't there just be two red dots adjacent to a yellow dot showing where the band is?", then "Check the docs" (the Twister's firmware lights its white ring from one position number and offers no way to light chosen ring LEDs), then "Yes, turn it red" (a Speed knob's colour on a controller turns red while that knob sits in the stop band, and is yellow again outside it; the on-screen knob is unchanged) |
| R45 | 2026-12-21 | "have you looked at what other apps do, this is ridiculous that i am still being asked about shit like this", then "is this what other apps do??" (no app sets a CPU percentage of its own: a DAW's meter compares each block's processing time with its playback time and dropouts come only above 100%. So the limit everywhere is that deadline: the slowest block finishes inside its playback time. CPU limits are not asked again) |
| R46 | 2026-12-21 | "i think we forgot to give the midi fighter twister preset a clear way to access the loop button. perhaps that could be shift + crunchy press?" (in the Twister preset, pushing Crunchy's encoder while Shift is held presses L∞P: it opens the LooP page, and on the LooP page returns to the page before. Crunchy's push without Shift is unchanged) |
| R47 | 2026-12-21 | "why can't the loops record in freeze mode if they can still play in freeze mode", then "Send it as R47" (in a side chat, relayed by that session: during Freeze a take starts and closes as with the transport running, its beats those of the tempo in force; Stop still refuses a new take; a take already recording when Freeze is pressed keeps recording instead of closing. The relay said a Freeze take "starts on the next beat", but it also said "the same as with the transport running", where a take starts at the press and only its end lands on a whole beat. This follows "the same": it starts at the press) |
| R48 | 2026-12-21 | "what? why are we still waiting on shit?" (to: task 1b.4 waiting on his approval of the setting's wording; so the wording is decided by what other apps do, as R45 asks: caption "Engine rate", options "Up to 48 kHz", the default, and "Match device") |
| R49 | 2026-12-21 | "i didnt mean for A to be the default. it sounds like in VCV the opposite is the case?" (VCV Rack's engine sample rate defaults to Auto, the audio device's rate: `float sampleRate = 0;` in VCV Rack's own settings.cpp, resolved to the device's suggested rate in its engine's Engine.cpp; so "Match device" is the default and "Up to 48 kHz" the opt-in. The plugin keeps R28) |

## Decided defaults

Proposed by Claude and accepted by Diego on 2026-12-19: "i liked your defaults" (R16).

| Id | Question | Answer |
|---|---|---|
| P1 | What does the bottom row do? | Pull, with the lead / free / follow law in `design.md`. |
| P2 | What happens when several loops lead? | The tempo is their weighted average, kept within 30 to 300 BPM. |
| P4 | How is a loop cleared? | Two presses of its Loop knob within 0.3 s (R40 replaces the Clear buttons and Shift + press). |
| P5 | Is LooP in the plugin? | Yes. Leading does nothing there while the DAW supplies the tempo. |
| P6 | What do the Randomize buttons do? | Randomize All moves volume, Speed, Crispy and Pull on all four loops, recorded or empty, and the first level of modulation on the three that take it, along with everything it already moves. Randomize Page moves the same four knobs on the LooP page. Neither touches a recording or starts one. (The accepted default left LooP out; R17 to R19 replace it.) |
| P7 | Does Crispy's grain size move the tempo of a leading loop? | No. Pull uses the whole loop's length, so Crispy can cut grains without jerking the BPM. |

## Impact

- **App:** parameter model, audio loop, clock reads, surface, controller catalog, plugin host parameters.
- **Sheaf:** sending the bent tempo out as MIDI clock needs `MasterClock::SetOutputBend`. Clearing needs nothing from Sheaf (R40).
- **Capacity:** `FroggersParameterModel::kMaxParameters` is 96 and 91 are used; LooP adds 16, so it must rise. The larger patch was measured to fit the plugin's fixed 256 KB starting state; see `design.md`.
- **Controller mapping:** nothing new. A double press on a Loop knob clears (R40), and the page-previous and page-next mappings press V and + on the LooP page (R39).
- **Memory:** 23 MB for four stereo 15-second loops at 48 kHz, and 40 MB with their half-rate and quarter-rate copies.
- **CPU:** the work per sample has a fixed ceiling that no setting can raise; see "Keeping CPU bounded" in `design.md`.

## Not included

- Saving loop audio in patches. Knob settings are saved; the audio is gone when the app closes.
- Changing a loop's beat count while it plays.
- The Daisy firmware under `src/`.
- Recording longer files, which is the separate change `record-to-disk`.
- Swing, which the separate change `swing-slider` has already built. The tempo is bent by loops first and swung after.
