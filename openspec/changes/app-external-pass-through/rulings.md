# Rulings — app-external-pass-through

| id | date | owner's words |
|---|---|---|
| R1 | 2026-12-08 | "how can we make the non-daisy froggers app include a third mode for external audio, a \"pass through\" mode modeled after \"froggers guitar\" actually processes external audio instead of just using it as another modulation source. this would probably mean dropping mod slot 14, probably also the ringmod parameters on the audio page? ... just speculative for now" |
| R2 | 2026-12-08 | "you can make an openspec thing for a new worktree i guess, whatever" |
| R3 | 2026-12-08 | (answering design Q1) "EF should probably go too. and yes, muting is right -- we mute it when it's not connected, so what's the big deal?" |
| R4 | 2026-12-08 | "isnt there a thing where an android or ios app can just be a wrapper around a browser running wasm?" / "oh, there's no midi for it on ios, but still. i'd prefer we do that so we can test android just using playwright" |
| R5 | 2026-12-08 | "hmm, let's just make it step 0 of this, an android app refactor." |
| R6 | 2026-12-08 | "rule audit and commence implementation of openspec/changes/app-external-pass-through/" |
| R7 | 2026-12-08 | "when the worktree is pushed, i'll need a download URL to test the android app before we merge with main" |
| R8 | 2026-12-08 | "Install Android SDK" (answering: install the SDK, emulator and API 35 image, or CI APK on the phone) |
| R9 | 2026-12-08 | "Yes, accept" (answering: accept the Android SDK license agreements) |
| R10 | 2026-12-08 | "can you finish with the rest of what's in this openspec plan before i have to test it though" |
| R11 | 2026-12-08 | "awesome, let's do A." (answering Q2: Ringmod knobs unchanged in Pass; Guitar's fixed 7/12 dry, 5/12 ring) |
| R12 | 2026-12-08 | "that's what we want then" (answering: step 0 is a PWA in Chrome, with the service worker caching the site so it runs offline after install) |
| R13 | 2026-12-08 | "for a pre-merge test, a temporary pages swap works for me" (answering task 0.6) |
| R14 | 2026-12-08 | "oh, in Audio I/O page for sure" (answering Q4 for the standalone, browser and phone apps; the plugin has no Audio I/O page) |
| R15 | 2026-12-08 | "okay, the smaller test then" (answering A2: no bit-identity check; instead, in None and Mod the input never reaches the output) |
| R16 | 2026-12-08 | "i accept your other recommendations" — read as: Q3, full input level while stopped, no cap, and delay/reverb not cleared on stop in Pass; D3, Guitar's tanh input stage (`x_extInputLimiterDrive`) plus a DC blocker; D1, D2, D4 and D6 as proposed |
| R17 | 2026-12-08 | "as long as you follow the same pattern, i approve" (answering: edit Sheaf to add the input-mode row to the Audio I/O page, following the existing Sheaf PR pattern) |
| R18 | 2026-12-08 | "who cares about sustained guitar notes, the point is to prevent microphone feedback! option 3 please! omni rule" (answering: a feedback guard in Pass that ducks the input on detected feedback; ducking a sustained note by mistake is acceptable) |
| R19 | 2026-12-09 | "back off sounds great" (answering: after each trip the guard waits twice as long before restoring the input, rather than latching until Pass is chosen again) |
| R20 | 2026-12-10 | "when this merges, since we are deleting the old shitty APK, i will want you to update the install link. stand by for test approval" — at merge: retire the APK and update the install link; the merge waits for the owner's test approval. |
| R21 | 2026-12-10 | "let's take 5x out of main froggers" (the app's Pass input boost, copied from `x_extInputLimiterDrive`; the Daisy firmware is not part of this) — narrows R16's D3 to the DC blocker alone. |
| R22 | 2026-12-11 | "and yes, go ahead" (answering: "Build the Drive volume fix and the input scope trace?" — in Pass, Drive changes the tone but adds at most 6 dB; the scope draws the input as a white fourth trace in Pass). Placed after the Filter page, not right after Drive: 16 Randomize All patches measured, worst hiss -41 dBFS against -18. |

R1 is a direction, not an approval of any design below: R3 settles Q1 (both external sources muted in Pass, slate size unchanged);
the Ringmod knobs, transport and host control stay open (design.md, Q2–Q4). R4/R5 add the
Android WebView refactor as step 0; its open points are design.md Q5–Q7. R4 is a preference, not
an approval to drop any existing Android requirement. Until R6, no code was authorized.

R6 approves starting execution in the drafted task order (§5.8), beginning with step 0. It does not rule
Q2–Q7. R7 adds a delivery requirement: a downloadable APK from the pushed branch, tested by Diego before
merge to main.
