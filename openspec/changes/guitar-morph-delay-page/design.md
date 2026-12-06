# Design — guitar-morph-delay-page

Sources: `rulings.md` (R1–R12), `research/owner-spec.md`, `research/repo-map.md` (firmware facts with
file:line), `research/diffusion-term-research.md`. Every number below was computed by the script in
`research/numbers.md`. Items marked **[C]** are choices Claude filled where the rulings leave a gap;
they are listed together at the end for the owner's task-order review.

## 1. Signal path (Guitar)

```
chain = ApplyOutputFx(mix)            # drive → DELF → comb → bump (unchanged)
out[1] (right) = chain                # bit-identical to today's out[0]
conv  = Σ w_k · H.read(age_k − L_ap + lfo)        # three taps, straight part
gran  = Σ grains (Hann, 8 voices)  reading H around TIME − L_ap
mix   = conv + GRAN · (gran − conv)                # linear morph
wet   = Diffuse(mix; g = DIFF·0.75, L_ap = SIZE·(TIME − G))
fb    = Protect(FDBK_gain · wet)                   # DC block → soft sat → finite guard
H.write(chain + fb)
out[0] (left) = wet (after the wet saturator)    # R10: wet only
```

`ProcessBlockWetAndChain(in, wetOut, chainOut, n)` writes the wet signal and the pre-delay chain signal;
`ProcessBlock` is unchanged, and Solo and the existing tests keep calling it. R6: no headphone channel exists in the
callback, so R4 needs no code; whether the Field hardware has a headphone jack is undeterminable
from the tree (repo-map Q4) and goes to the owner in the final report.

**[C1] Diffusion acts on the morphed wet signal, not only the conventional reader.** R5 moved
diffusion from SIZE to its own knob. Inside the conventional reader only, `DIFF` would do nothing at
`GRAN` = 1, which breaks R1's "no parameter becomes functionally redundant". On the wet signal it
works at every `GRAN`, and Softube Echoes / FabFilter put it in the feedback path the same way.

**[C2] Valhalla's length rule.** The diffuser's total length `L_ap = SIZE · (TIME − G)` is
subtracted from every read age, so the echo still arrives at `TIME` (Valhalla Delay: diffusion
length plus straight length equals the displayed time). At `DIFF` = 0 the all-pass stages have
`g` = 0 and are pure delays whose sum the subtraction cancels, so `DIFF` = 0 is transparent
(timing exact, unity gain). Stage lengths keep Dattorro's input-diffuser ratios 142:107:379:277
(Dattorro 1997, nonuniform), as integer lengths M_i = round(fraction_i · L_ap) taken from the smoothed L_ap; the straight read
subtracts ΣM_i exactly, so at `g` = 0 the network is an exact integer delay with no interpolation
loss. Stages update round-robin, one stage per sample, so ΣM_i changes in one stage at a time; while
SIZE moves slowly each update moves one read by one sample. A fast TIME sweep at SIZE 1 moves ΣM_i by up to
29 samples per sample (measured): round-robin limits the change to one stage per sample, not to one sample.

## 2. Parameter mappings (x = normalized value after mod and fuego)

| knob | mapping | default x | default meaning |
|---|---|---|---|
| TIME | t = 1 ms · 5000^x | 0.687777 | 350.0 ms |
| FDBK | g = 1.10 · (1 − (1 − x)²); unity at x = 0.698489 | 0.174277 | gain 0.35 |
| DIFF | all-pass coefficient = 0.75 · x (Dattorro input diffusion 0.75) | 0 | off |
| GRAN | morph = x | 0 | conventional only |
| SIZE | L_ap = x · (TIME − G); grain duration d = 5 ms · 100^x | 0 | no network / 5 ms grains |
| PTCH | b = sinh(2.5(2x − 1)) / sinh(2.5); LFO depth 5·b ms; st = 24·b; r = 2^(st/12) | 0.5 | b = 0, r = 1 |
| SPRD | s = x | 0 | one tap / no displacement |
| FUEG | existing (`Page::SetFuegoization`, default 0) | 0 | — |

Modulation is the existing crossfade in normalized space, then fuego, then these mappings (value
path `Parameter::Get`, repo-map §2). Zero modulation leaves the knob value. At FUEG = 0 the fuego
step returns `(127 + 0.5)/255` = 0.5 exactly for PTCH's default, so b = 0 exactly; at FUEG > 0 the
centre is scrambled by design. No dead zone. sinh and exp2 run at block rate (48 samples) and at
grain spawn, never per sample. B1/B2 randomize can land FDBK above unity; that is in range (F6).

FDBK's quadratic is **[C3]**: monotonic, slope 0.66 at unity against 1.10 for linear.

## 3. History buffer

Capacity 2^19 = 524,288 floats (10.92 s, 2 MiB) in `.sdram_bss` via `DSY_SDRAM_BSS` (empty on
host). Required maximum ages:

- conventional: tap2 = 1.75 · 5 s + 5 ms LFO = 8.755 s = 420,240 samples
- granular: TIME 5 s + displacement 3 s + growth (1 − 0.25) · 0.5 s = 8.375 s

plus guard G = 2 samples (linear interpolation reads floor and floor+1; the write happens after
the read each sample). The SDRAM is not zeroed at boot (`NOLOAD`), and `SdramHandle::Init` runs
inside `DaisyIO::Init` after the engine is constructed (repo-map F3). A hardware-ready hook between
`m_field.Init()` and `StartAudio` clears the history and diffuser buffers. A written-sample counter
`w` (saturating at capacity) bounds every grain read.

## 4. Conventional reader

Taps: age_k = TIME · (1, 1 + 0.25 s, 1 + 0.75 s); weights (1 − 2s/3, s/3, s/3) sum to 1 and the
secondary taps are 0 at s = 0 (spec's starting ratios kept). One 0.5 Hz sine LFO
(`SDDSine`-style phase accumulator) adds 5·b ms to every tap's age. Ages are clamped to
[G, capacity − G]. TIME and L_ap are smoothed by a per-sample one-pole on the age in samples with coefficient 0.00007
(τ ≈ 0.298 s), the value Electro-Smith's own Daisy `MultiEffect` example uses for its delay time
(`research/thresholds.md` 1.1; sourced range 32–298 ms). The existing 1 kHz `RuntimeParam` is too
fast (repo-map Q2). A one-pole on age gives read rate 1 − dA/dt, so a large TIME jump glides with
pitch, briefly reading backward for jumps larger than τ; that is the tape-style behaviour asked for.

## 5. Granular reader

Eight voices; spawn interval d/4 (target overlap 4); Hann envelope from a 1024-entry table; output
scaled by a fixed 0.5 (Hann at hop d/4 sums to 2), never by the instantaneous envelope sum. Each
grain latches d, r, start age A. Start age request: A_req = TIME − L_ap + u · D, u uniform in
[−1, 1] from a voice-local xorshift32 seeded deterministically, D = SPRD · (TIME/2 + d) **[C4]**.

Read safety: age(n) = A + (1 − r)·n for n ∈ [0, N], N = d·fs. Valid iff for all n
`G ≤ age(n) ≤ w − G`. The extremes are at n = 0 and n = N, so
A_min = G + max(0, (r − 1)·N), A_max = min(w, capacity) − G − max(0, (1 − r)·N).
A = clamp(A_req, A_min, A_max). If A_min > A_max (startup, or d too long for r) the spawn is
skipped. Host test builds assert the invariant on every grain read against this closed form.
Pool exhaustion: if all eight voices are active at a spawn time, the spawn is skipped; no voice is
ever stolen or truncated.

## 6. Feedback and output protection

DC blocker y = x − x₁ + R·y₁, R = 0.998691 (10 Hz). Soft saturation: the existing `TanhSaturator`
if its small-signal gain is 1 within 1 % below 0.25 FS, else x for |x| ≤ 0.5 and a tanh knee above
— the executor reports which. Non-finite sample → 0 and the protector state resets. FDBK = 1.10
regenerates until the saturator's slope × 1.10 = 1, a bounded level. The left jack (wet only) passes the same
saturator, so it never exceeds its ceiling (below 1.0); the right jack is untouched.

The left jack carries only the wet signal after the echo saturator, whose ceiling is below 1.0, so
it cannot clip the codec; no separate jack limiter exists (R10).

## 7. UI

Delay page rows draw text instead of the 72 px bar (5 px are free beside it today, repo-map §3):
`TIME 350ms`, `FDBK 35%`, `DIFF 0%`, `GRAN 0%`, `SIZE 0%/5ms`, `PTCH 0.0/0.0` (ms / st; a value that rounds to zero prints without a sign),
`SPRD 0%`, `FUEG` keeps its bar. Pickup, badges and mod-assign rows are unchanged. **[C5]**

## 8. Profiling

`FROGGERS_PROFILE=1` builds call `CpuLoadMeter` (exists, `daisy.h:67`, unused) around the
callback; the main loop shows average/peak % in the FUEG row's value area on every page; peak is since boot
(all 16 keys are taken, so there is no reset). Deadline = 48 / 48 kHz = 1 ms.

## Choices for the owner's review

- C1 diffusion on the morphed wet (both readers), not inside the conventional reader.
- C2 Valhalla length subtraction; Dattorro stage ratios and 0.75 coefficient ceiling.
- C3 FDBK quadratic (unity at 69.8 % of travel).
- C4 granular displacement D = SPRD · (TIME/2 + d).
- C5 Delay rows show text in place of the bar; page sits third (Reverb's slot on Solo).
- Spec deviations forced by R2–R10: no DMIX; left = wet only, right = dry; diffuser buffers are 1.44 MB, not
  "small", because SIZE follows TIME up to 5 s.
