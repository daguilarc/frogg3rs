# Rulings — guitar-morph-delay-page

One row per ruling. Edit rows in place; point to ids elsewhere.

| id | date | owner's words |
|---|---|---|
| R1 | 2026-11-29 | The pasted specification "Implement a unified morphable conventional/granular delay page for Froggers Guitar" (sections 1–16), kept verbatim at `research/owner-spec.md`. "follow omni rule. use subagents to project manage and follow openspec steps". |
| R2 | 2026-12-05 | "actually, i want DIFF instead of DMIX, DIFF is for diffusion, which i think is just a soft low pass filter on the delay output, please send a sonnet subagent to research delay VSTs online to confirm." |
| R3 | 2026-12-05 | "instead of a delay mix parameter, we will have the right output jack put out the pre-delay output only, just as it does now, and the left output jack will put out the post-delay output, so that the mix can be managed outside of the daisy field device." |
| R4 | 2026-12-05 | "the headphone output would just be both mixed down to mono i guess, or just the post delay output if that is easier / lower-compute. whatever makes most sense. proceed otherwise." |
| R5 | 2026-12-05 | "great. works for me" — reply to the split DIFF = all-pass diffusion amount (0 = off), SIZE = diffusion network length (conventional) and grain duration (granular), after `research/diffusion-term-research.md`. Refines R2: DIFF is the all-pass smear amount, not a low-pass; the page has no low-pass tone knob. |
| R6 | 2026-12-05 | Claude read R3's "post-delay output" as wet only; owner: "um, i didn't say wet only". Superseded by R7. Facts kept: today the right jack is silent (`src/FroggersGuitar/FroggersGuitar.hpp` writes `out[1] = 0`); the audio callback has two output channels and no headphone channel. |
| R7 | 2026-12-05 | Asked "With no mix knob on the Delay page, what should the left jack carry?" — owner chose "Dry + echoes": the pre-delay signal at full level with the echoes added on top; the right jack carries the same dry signal alone. (Superseded by R10.) |
| R8 | 2026-12-05 | "who cares if the limiter changes the dry level on the jack, it would only matter if feedback in the delay output were blowing shit out anyway, add it!" — the left jack's sum (dry + echoes) passes a limiter; the right jack stays untouched. (Superseded by R10.) |
| R9 | 2026-12-05 | Asked "Sum with limiter, or average?" after research found no product limits the dry + echoes sum (`research/output-limiter-research.md`) — owner: "Sum + limiter". Confirms R7 + R8 and C6. (Superseded by R10.) |
| R10 | 2026-12-06 | "wait. actually. now i want it to be wet-only lol" — the left jack carries the delay's wet output only; supersedes R7, R8 and R9. The right jack stays the dry signal alone. With no dry on the left jack there is no sum, so the sum limiter (C6) is dropped; the echo saturator alone bounds the left jack. |
| R11 | 2026-12-06 | "Approve, go" — owner review of the task order in `tasks.md` and choices C1–C5 in `design.md` (omni §5.8); satisfies task 0.1. |
| R12 | 2026-12-06 | "ok just deal with any merge issues when you push delay to main" — Claude resolves merge conflicts itself when the delay branch goes to main (the reorganizer fix is on both: branch a847db12, main a07308fc). Merge timing is unchanged: after the owner listens on a Field (tasks.md 6.2). |
| R13 | 2026-12-09 | "it works, you can merge this worktree to main" — owner flashed the Guitar build (1be13bdd) on a Field and approved merging the delay branch to main; per R12, Claude resolves merge conflicts. |
