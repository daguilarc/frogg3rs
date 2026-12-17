# Froggers Daisy Field Manual

Firmware for the original **Daisy Field** Eurorack module. It builds as two
separate programs, and the Field holds one at a time — flashing one replaces the
other.

| variant | app directory | artifact | extra page | external input | output jacks |
|---|---|---|---|---|---|
| **Froggers Solo** | `src/FroggersSolo/` | `build/FroggersSolo.bin` | Reverb | only the oscillators' ring mod of the input is output | left: the signal; right: silent |
| **Froggers Guitar** | `src/FroggersGuitar/` | `build/FroggersGuitar.bin` | Delay | the dry input is mixed with that ring mod | left: delay echoes only; right: the signal without echoes |

The Field holds whichever you flashed last. Guitar is the one with the Delay
page and no Reverb page; Solo is the other way round. See [Outputs](#outputs).

The firmware builds and flashes from this tree; `make firmware-test` at the repository root builds and runs its host-side tests. The two variants are the table above.

This instrument is unrelated to the Sheaf app that shares this repository. It uses a different parameter
model entirely: seven knobs per page plus a page-local `FUEG` fuegoizer, `M1..M7` modulation assignment,
a cross-coupler, and a Marbles-style random page. None of that maps onto the app's banks.

- Current app (`app/`) → [`MANUAL.md`](MANUAL.md), with the terse glossary at [`QUICK_DICT.md`](QUICK_DICT.md)

---

Firmware for **Daisy Field**: external input plus three VCOs, drive/DSP, algorithmic reverb (Solo only), a morphable conventional/granular delay (Guitar only), CV
modulation, and Marbles-style random sources.

## Quick Start

- Power on and connect audio in/out.
- **`SW1` / `SW2`**: previous / next parameter page (works anytime, including during mod-assign — paging exits assign mode).
- **Knobs 1–7**: page parameters (after modulation and fuegoization — see below).
- **Knob 8 (`FUEG`)**: fuegoizer amount on pages that use it.
- **`A1..A7`**: hold to assign modulation from `M1..M7`.
- **`A8` / `B8`**: VCO1 / VCO2 waveform.

## Signal flow (audio)

```text
external input + three VCOs
  → mix (external present: parallel ring mod alone on Solo, dry + ring mod on Guitar;
     VCO-only at OLVL when silent)
  → Drive (polynomial drive, fuzz, digital reorganizer, SRR)
  → Pure delay
  → Comb filter
  → Resonant bump
  → Reverb (wet/dry) — Solo only
  → output (Solo: left jack; Guitar: right jack)

Guitar only: the chain's output also feeds the Delay page, whose echoes
alone go to the left jack:
  chain output → Delay page → left jack (echoes only)
```

**External input** (when audio is detected above ~−54 dBFS): each VCO
ring-modulates the external signal and the firmware averages those three
products — parallel ring mod.

- **Froggers Solo:** that average is the whole signal. The oscillators' own voice
  is gone, not quieter.
- **Froggers Guitar:** the dry external signal is summed with it, weighted 7:5 —
  the dry path is 1.4× the ring-mod path, and the two weights add to 1, so the
  level matches Solo at the same knobs. You hear the instrument and the ring mod
  together. Both terms go into one chain, so the drive and filter act on the sum.

When the input is silent both variants are identical: **VCO-only** at `OLVL` ×
the oscillator mix. `FUEG` does not change the external mix on either.

Modulation and Marbles run in parallel; they shape **parameter values**, not a separate audio bus.

## Outputs

The Field has two audio output jacks. What they carry depends on the variant:

| Variant | Left jack | Right jack |
|---------|-----------|------------|
| **Froggers Guitar** | The Delay page's echoes **only**. Nothing dry is added. | The signal without echoes: the chain exactly as the signal flow above shows it (drive, pure delay, comb, bump), before the Delay page. |
| **Froggers Solo** | The signal (the chain, with the Reverb page's wet/dry mix applied). | Silent. |

On Guitar the Delay page has **no wet/dry knob**. To blend dry and echoes, patch
both jacks into a mixer, crossfader or VCA outside the Field and set the balance
there; a CV on that external module gives you a CV-controlled blend. A
single jack alone gives you either echoes only (left) or the plain signal
(right).

The left jack's level stays below 0.95 of full scale even at maximum feedback,
because the echoes pass a soft ceiling; the right jack is not limited by the
Delay page.

Plugging in only the left jack gives echoes and no dry signal.

The delay always runs on Guitar, on every page; the Delay page only sets how it
sounds. At the default settings the left jack carries echoes 350 ms apart, each repeat
35 % of the one before.

## Fuegoizer (`FUEG`, knob 8)

The fuegoizer is key to how Froggers feels on the Field. The FUEG parameter controls how strongly knobs **1–7** are “fuegoized” before they reach the DSP.

Each affected parameter is a value from **0 to 1** (after CV/modulation). The firmware treats that value like an **8-bit number** (0–255). With fuegoization active:

1. **Modulation is applied first** (your `M1..M7` amounts) — crossfade blend, not attenuator multiply; see [Modulation](#modulation-m1m7).
2. **FUEG** picks how many **low bits** participate in a scramble (more `FUEG` → more low bits).
3. Those low bits are **XOR-mangled** (bit flips, shifts) in a pattern that depends on **which knob** on the page you are on.
4. The result is what the synth actually uses.

**At `FUEG` = minimum:** knobs behave normally — smooth, predictable control.

**As you raise `FUEG`:** the **fine resolution** of knobs 1–7 gets destroyed on purpose — stepped, gritty, “wrong” values between stable islands. Small knob moves can jump the sound dramatically. This is the main performance character of the instrument.

### What it does to the hardware knobs (pickup)

When fuegoization is active, the firmware does **not** require the physical knob to match the stored value exactly. It only compares the **high bits** (the part fuego leaves alone). So:

- **High `FUEG`:** easier to “catch” a parameter when you touch a knob, but **coarser** effective resolution.
- **Low `FUEG`:** normal pick-up behavior; you must land closer to the stored value.

See [Knob tracking](#knob-tracking) for what the display symbols mean and how to activate a knob.

### Which pages have `FUEG`

| Page   | Knobs 1–7 fuegoized? | Knob 8 |
|--------|----------------------|--------|
| Audio  | Yes                  | `FUEG` (also PM3 on Audio page — see below) |
| Marbles| Yes                  | `FUEG` |
| Delay  | Yes                  | `FUEG` (Guitar only) |
| Reverb | Yes                  | `FUEG` (Solo only) |
| Filter | Yes                  | `FUEG` |
| Drive  | Yes                  | `FUEG` |

`B1` randomize **does not** randomize `FUEG` itself (so you can randomize the other seven without losing your fuego setting).

### Audio page exception: PM3

On the **Audio** page only, the **stored Audio-page `FUEG` value** (raw, not fuegoized) is read for one extra DSP role — always from the Audio page parameter store, even when you are viewing another page:

1. **PM3 depth** — extra phase modulation from **VCO2 → VCO3** when the cross-coupler is on the 2→3 side.

So on Audio, knob 8 is the page fuegoizer **and** PM3 depth.

Diego designed it this way because he ran out of parameters on this page and got lazy, sorry.

---

## Knob tracking

Each parameter row on the OLED ends with a **tracking badge** — a single character that tells you whether the physical knob is controlling that parameter yet.

| Badge | Meaning |
|-------|---------|
| **`>`** | The physical knob is **below** the stored value. The parameter is **not** updating. Turn that knob **clockwise** until you pass through the stored value; the badge clears to a blank and the knob takes over. |
| **`<`** | The physical knob is **above** the stored value. Turn **counter-clockwise** until you pass through the stored value to activate tracking. |
| **` `** (blank) | **Tracking** — the knob is live and moves the parameter normally. |
| **`-`** | Idle — seen briefly when you first land on a page before pickup is evaluated. |

This is intentional **pickup** behavior: after a page change, randomize, or any time the stored value and the physical knob disagree, the firmware waits for you to **cross** the stored value before it hands control to the knob. That avoids jumps when you touch a knob that was left in a very different position.

With **fuegoization** active, “close enough” compares only the **high bits** (the part fuego leaves alone), so pickup can feel easier but coarser — see above.

**Mod-assign mode** (`A1..A7` held): the same symbols apply to modulation depth instead of the main parameter value.

---

## Page order (`SW1` / `SW2`)

**Froggers Solo** — five pages:

1. **Audio** — oscillators, coupling, PM, level  
2. **Marbles** — random mod sources `M6` / `M7`  
3. **Reverb** — stereo-ish algorithmic reverb send  
4. **Filter** — delay, comb, resonant peak (in series before reverb)  
5. **Drive** — distortion / digital destruction (first in the FX chain after osc mix)

**Froggers Guitar** — five pages. It has the **Delay** page in third place and
no Reverb page:

1. **Audio**  
2. **Marbles**  
3. **Delay** — morphable conventional / granular echoes, see [Delay page](#delay-page-froggers-guitar-only)  
4. **Filter**  
5. **Drive**

`SW1` / `SW2` wrap around whatever the page count is, so neither variant has a gap.
(note: on some initializations, device may start on the last page; we may try to fix this)

---

## Buttons

### A row

| Key | Action |
|-----|--------|
| `A1..A7` | Hold to select modulation source **`M1..M7`**; turn knobs to set depth |
| `A8` | Cycle **VCO1** wave: sine → saw → square → sine |

### B row

| Key | Action |
|-----|--------|
| `B1` | Randomize knobs 1–7 on **current** page (not `FUEG`) |
| `B2` | Randomize knobs 1–7 on **all** pages |
| `B3` | Randomize modulation assignments on **current** page |
| `B4` | Randomize modulation on **all** pages |
| `B5` | **Marbles increment** — step both Marbles bags (see [Marbles](#marbles-page)) |
| `B6` | Randomize **XCPL** toward **1→2** coupling (lower half of knob) |
| `B7` | Randomize **XCPL** toward **2→3** coupling (upper half of knob) |
| `B8` | Cycle **VCO2** wave: sine → saw → square → sine |

---

## Modulation (`M1..M7`)

### Assignment

1. Open the page with the targets you want.  
2. Hold **`A1..A7`** for the source you want (`M1` = first CV, …, `M7` = Marbles 2).  
3. Turn knobs to set how much that source pushes each parameter.  
4. Release the key to exit mod-assign mode.

The display shows **`M#`** and per-knob tracking when assigning.

Mod depth is a **crossfade** between the stored knob value and the mod source (`base × (1 − depth) + mod × depth`), not `knob × CV`. Fuegoization runs **after** modulation — see [Fuegoizer](#fuegoizer-fueg-knob-8).

### Sources

| Source | Origin |
|--------|--------|
| `M1..M4` | External CV inputs |
| `M5` | **VCO feature**: every 64 samples, average \|VCO1+VCO2+VCO3\| is sampled, tanh-compressed and smoothed → slow 0–1 control (not audio-rate) |
| `M6` | Marbles channel 1 (smoothed marble value) |
| `M7` | Marbles channel 2 |

### External CV bypass

If `M1..M4` is assigned but no active CV is detected, that mod source is **ignored** and the parameter uses knob + other mods only.

---

## Audio page

Three oscillators feed the mix, with cross-coupling and three phase-mod paths.

**Cross-coupler (`XCPL`, knob 4):** one knob, two directions from noon. **CCW** turns on VCO1↔VCO2 coupling; **CW** turns on VCO2↔VCO3; **noon** = independent VCOs.

**Phase mod:** `PM1A` = VCO2 modulates VCO1 when 1→2 coupling is active. `PM2A` = VCO1 and VCO3 modulate VCO2. `PM3A` (via stored Audio-page `FUEG`) = VCO2 modulates VCO3 when 2→3 coupling is on.

**External input:** optional line/mic. When silent, output is VCO-only at `OLVL` on both variants. When loud enough (gate open): parallel ring mod alone on Solo, dry-plus-ring-mod at 7:5 on Guitar. `FUEG` does not change that mix shape.

| Knob | Label | What it does |
|------|-------|----------------|
| 1 | `V1VO` | VCO1 frequency (exponential, ~20 Hz–20 kHz range via phase increment) |
| 2 | `V2VO` | VCO2 frequency (same mapping) |
| 3 | `V3VO` | VCO3 frequency (sine only) |
| 4 | `XCPL` | **Cross-coupler** — one knob, two directions from noon: **CCW** enables 1→2 coupling strength; **CW** enables 2→3; **noon** = independent VCOs. Strength uses exponential curve from noon. |
| 5 | `PM1A` | Phase-mod depth: **VCO2 modulates VCO1** when 1→2 coupling is active |
| 6 | `PM2A` | Phase-mod depth: **VCO1 and VCO3 modulate VCO2** (1→2 and 2→3 paths) |
| 7 | `OLVL` | Oscillator level for **VCO-only** output when external input is silent (no effect on external ring-mod mix) |
| 8 | `FUEG` | Fuegoizer for knobs 1–7; **also PM3 depth** (VCO2 → VCO3 PM when 2→3 coupling is on) |

**Waveforms:** VCO1 (`A8`) and VCO2 (`B8`): sine → saw → square. VCO3 is always sine.

**Coupling detail:** PM amounts are gated by coupling — e.g. `PM1` only does work when `XCPL` is turned toward 1→2.

---

## Marbles page

Inspired by **Mutable Instruments Marbles**. Two independent “bags” of random values, **manually** advanced with **`B5`**. Outputs feed **`M6`** and **`M7`**.

| Knob | Label | What it does |
|------|-------|----------------|
| 1 | `PROB` | Per-channel chance that a **`B5`** press actually steps (higher = more likely) |
| 2 | `DJV1` | Channel 1 **Deja vu** — below noon: step through bag, sometimes **re-roll** current marble; above noon: mostly step, sometimes **random jump** in bag |
| 3 | `SZ1` | Channel 1 bag size (**2–8** marbles) |
| 4 | `SLW1` | Channel 1 output slew (low-pass on the active marble value → `M6`) |
| 5 | `DJV2` | Same as `DJV1` for channel 2 |
| 6 | `SZ2` | Bag size channel 2 |
| 7 | `SLW2` | Slew channel 2 → `M7` |
| 8 | `FUEG` | Fuegoizer for knobs 1–7 on this page |

### `B5` (increment trigger)

Not a clock input — **you** are the clock.

Each press, **per channel**:

1. Roll against **`PROB`**; on fail, that channel does nothing this press.  
2. Otherwise advance the bag (next index, maybe jump or re-randomize per **`DJV`**).  
3. The active marble value is smoothed and written to **`M6`** / **`M7`**.

No presses = frozen random level (still smoothed). Fast presses = fast random walks.

**Typical use:** set Marbles on this page; assign `M6`/`M7` on Filter/Audio (and Reverb on Solo); tap **`B5`** in time with music.

---

## Delay page (Froggers Guitar only)

One delay that morphs between two ways of reading the past: a **conventional**
delay (three taps) and a **granular** delay (overlapping grains). It records
the signal that feeds the right jack and plays the echoes on the left jack
(see [Outputs](#outputs)). Froggers Solo has no Delay page.

Every value below is the knob position after modulation and fuegoization (see
[Modulation](#modulation-m1m7) and [Fuegoizer](#fuegoizer-fueg-knob-8)). "x" is
that position from 0 (fully counter-clockwise) to 1 (fully clockwise); "50 %"
means x = 0.5.

| Knob | Label | What it does | Range | Default |
|------|-------|--------------|-------|---------|
| 1 | `TIME` | Delay time | 1 ms to 5 s, exponential: `5000^x` ms | x = 0.688 → 350 ms |
| 2 | `FDBK` | Feedback: how much of the echoes goes back into the delay | gain 0 to 1.10 | x = 0.174 → gain 0.35 |
| 3 | `DIFF` | Diffusion: smears the echoes with four all-pass filters | 0 (off) to 100 % | 0 |
| 4 | `GRAN` | Morph from conventional (0 %) to granular (100 %) | 0 to 100 % | 0 (conventional only) |
| 5 | `SIZE` | Diffusion length (conventional side) and grain length (granular side) | diffusion 0 to the whole `TIME`; grains 5 ms to 500 ms | 0 → no diffusion length, 5 ms grains |
| 6 | `PTCH` | Pitch: tape wobble on the conventional side, transposition on the granular side | wobble ±5 ms; ±24 semitones; centre = none | 50 % → 0 |
| 7 | `SPRD` | Spread: tap spacing on the conventional side, grain scatter on the granular side | 0 to 100 % | 0 |
| 8 | `FUEG` | Fuegoizer for knobs 1–7 | — | 0 |

**What the OLED shows on this page.** The rows show the mapped value as text
instead of the usual bar, so you can read the setting:

| Row | Shows | Example at the defaults |
|-----|-------|-------------------------|
| `TIME` | delay time, in ms below 1 s, in seconds (two decimals) from 1 s | `350ms` |
| `FDBK` | loop gain in percent, 0 to 110 | `35%` |
| `DIFF` | knob percent | `0%` |
| `GRAN` | knob percent | `0%` |
| `SIZE` | knob percent, then the grain length | `0%/5ms` |
| `PTCH` | wobble depth in ms, then transposition in semitones; a value that rounds to zero prints without a sign | `0.0/0.0` |
| `SPRD` | knob percent | `0%` |
| `FUEG` | the usual bar (the profiling build shows the CPU load here, see [Profiling](#cpu-load-profiling-froggers-guitar)) | bar |

While you hold `A1..A7` (mod-assign), the rows go back to bars, and the tracking
badge and `M#` marker at the right end of each row work as on every other page.
The delay keeps running when you leave the page (see [Limits you can hear](#limits-you-can-hear)).

### How it works

**One history, one feedback loop.** The delay writes the signal plus the
feedback into a single recording of the last 10.9 seconds. Both readers read
from that one recording, and whatever they play, after diffusion, is what goes
back in as feedback and what the left jack outputs. Nothing is switched: both
readers always run.

**Conventional reader.** Three taps read the recording at `TIME`,
`TIME × (1 + 0.25·SPRD)` and `TIME × (1 + 0.75·SPRD)`, with weights
`1 − 2·SPRD/3`, `SPRD/3` and `SPRD/3` (they always add up to 1). At `SPRD` = 0
you hear one tap; at 100 % you hear three equal taps at 1×, 1.25× and 1.75× of
`TIME`. `PTCH` moves all three taps with a slow 0.5 Hz sine wobble, so the echoes
waver in pitch like a tape machine. The wobble's depth is `5 ms × b` (`b` is
the PTCH curve below), so the sign of `b` only flips the wobble's phase.

**Granular reader.** Short windowed slices ("grains") of the recording are
played back. A new grain starts every quarter of its own length, so about four
overlap at any time (there are eight voices; a grain that would start with all
eight busy is skipped). Each grain has a smooth (Hann) fade in and out, fixed
at its start: its length comes from `SIZE`, its playback speed from `PTCH`, and
its start position is `TIME` back from now, minus the diffusion length, plus a
random offset. Moving `SIZE` or `PTCH` therefore changes the grains that start
after the move; grains already playing finish as they started.

- `SIZE` sets the grain length: `5 ms × 100^x` (5 ms at 0 %, 50 ms at 50 %, 500 ms at 100 %).
- `PTCH` transposes: a transposition of `st` semitones plays the recording at
  speed `2^(st/12)`, so +12 st is double speed (an octave up), −12 st is half
  speed, and the centre is exactly speed 1.
- `SPRD` scatters the start positions by up to ±`SPRD × (TIME/2 + grain length)`.
  At 0 % every grain starts at the same place.

**`GRAN` crossfades the two readers continuously.** The delay plays
`(1 − GRAN) × conventional + GRAN × granular`. At 0 % you hear only the taps; at
100 % only the grains; in between you hear both at once. `SIZE`, `PTCH` and `SPRD`
act on **both processing mechanisms at the same time** at intermediate `GRAN`: `SIZE`
sets the diffusion length and the grain length, `PTCH` sets the wobble and the
transposition, `SPRD` sets the tap spacing and the grain scatter. Changes to
`GRAN` follow a 0.3 s time constant: the crossfade reaches 95 % of its move after
0.89 s and 99 % after 1.37 s, so a sweep (by hand or by CV) crossfades smoothly.

**`DIFF` and `SIZE`: diffusion.** The combined echoes pass four all-pass filters
in series before they are output and fed back. `DIFF` sets how strongly they smear
(all-pass coefficient `0.75 × x`; 0 means the filters do nothing) and `SIZE` sets
their total length, `SIZE × TIME` (less 2 samples; four stages at 142 : 107 : 379 : 277
of that length). The length counts against `TIME`: the echo still arrives at `TIME`,
with the smear occupying the last `SIZE × TIME` of it. Because diffusion works on the
combined echoes, it acts at every `GRAN` setting. With `GRAN` at 0 % and `DIFF` at
0 %, `SIZE` has no audible effect: it sets the smear length and the grain length,
and neither is heard then.

**Feedback.** The gain is `1.10 × (1 − (1 − x)²)`: 0 at 0 %, 0.35 at 17.4 %,
0.825 at 50 %, exactly 1.0 (unity) at **69.8 % of travel (about 70 %)**, and 1.10
at 100 %. Above 70 % each repeat is louder than the last, so the echoes grow until
a soft ceiling stops them: a high-pass at 10 Hz removes DC from the loop, and a
saturator is transparent up to a level of 0.5 and bends toward 0.95, which it never
reaches. The loop then sustains instead of blowing up. A value that is not a
number is replaced by silence. `B1` / `B2` randomization can land `FDBK` above
unity; that is within range.

**Moving `TIME` glides like tape.** `TIME` (and the diffusion length) moves to a
new setting with a 0.3 s time constant, and the reader's speed changes while it
moves. Turning `TIME` down plays the echoes faster (pitch up) during the glide;
turning it up plays them slower (pitch down); an upward jump of more than about
0.3 s briefly plays backward. The move takes about 1.5 s to finish; how far the
pitch bends depends on how far `TIME` moves. For example, turning `TIME` from 50 %
to 30 % (71 ms to 13 ms) leaves the echo 119 cents sharp 0.3 s later and under
5 cents after about 1.25 s.

### Mapping formulas

All use x after modulation and fuegoization, clamped to 0..1.

| Control | Formula |
|---------|---------|
| `TIME` | `t = 1 ms × 5000^x` |
| `FDBK` | `g = 1.10 × (1 − (1 − x)²)` |
| `DIFF` | all-pass coefficient `0.75 × x` |
| `GRAN` | morph `= x` |
| `SIZE` | diffusion length `x × (TIME − 2 samples)`; grain length `d = 5 ms × 100^x` |
| `PTCH` | `b = sinh(2.5 × (2x − 1)) / sinh(2.5)`; wobble depth `5 ms × b`; transposition `st = 24 × b`; granular speed `r = 2^(st/12)` |
| `SPRD` | `s = x` |

**PTCH is zero-centred and nonlinear.** `b` runs from −1 to +1 and is exactly 0
at the centre, where there is no wobble and the grains play at speed 1. There is no
dead zone around the centre. The `sinh` curve (curvature coefficient 2.5)
makes the knob move slowly near the centre and quickly at the ends, which gives you
fine control around the neutral pitch and still reaches ±24 semitones. The
semitone value `st` is converted to playback speed exponentially (`r = 2^(st/12)`),
not linearly: −24 st is speed 0.25 and +24 st is speed 4. With `FUEG` above
zero the centre is scrambled with the other positions, like every fuegoized knob.

**PTCH knob positions for musical intervals** (granular transposition; position
as percent of knob travel, 50 % = centre):

| Interval | Up (clockwise of centre) | Down (counter-clockwise) |
|----------|--------------------------|--------------------------|
| 1 semitone | 55.0 % | 45.0 % |
| 2 (whole tone) | 59.7 % | 40.3 % |
| 3 (minor third) | 64.0 % | 36.0 % |
| 5 (fourth) | 71.1 % | 28.9 % |
| 7 (fifth) | 76.7 % | 23.3 % |
| 12 (octave) | 86.5 % | 13.5 % |
| 19 (octave + fifth) | 95.4 % | 4.6 % |
| 24 (two octaves) | 100 % (fully clockwise) | 0 % (fully counter-clockwise) |

A knob at 25 % or 75 % gives ±6.35 st, not ±12.

### Limits you can hear

- **Grains need recorded history.** A grain can only play material that exists.
  Right after power-up the recording is silent and empty. Until `TIME` worth of
  signal has been recorded, grains start at the oldest recorded sample
  instead of `TIME` back. A grain that is pitched up reads towards the present, and
  one pitched down reads further into the past; a grain needs at least
  `|r − 1| × grain length` of recorded material (plus a few samples) or it is skipped.
  Examples: +12 st with 79 ms grains needs about 79 ms; +24 st with 500 ms grains
  (`SIZE` 100 %, `PTCH` 100 %) needs about 1.5 s; −24 st with 500 ms grains needs about
  375 ms. A longer grain at a higher upward pitch needs more, so right after boot
  (or with a short `TIME`) those settings start later or are skipped, and each
  grain that cannot be placed is silent. When history exists but is shorter than the
  requested start position (for example just after boot with a long `TIME`), the
  grain starts at the nearest position that fits instead.
- **Short `TIME` with long grains and high upward pitch.** The same limit moves a
  grain's start further back than `TIME`, so those echoes arrive later than `TIME`.
- **The recording is 10.9 seconds.** `TIME` of 5 s plus the widest tap spacing
  (1.75×) plus the wobble reads back 8.76 s at most; granular reads reach 8.4 s at
  most. Both fit.
- **History survives page changes.** The recording is not cleared when you leave the
  page, change settings or flip `SW1` / `SW2`; it is cleared only at power-up and
  reset.
- **Taps read what was recorded.** Before the recording has filled, a tap that
  reaches back past the start of the recording plays silence. A grain never reads
  past the present or before the oldest recorded sample; its start moves to the
  nearest allowed position.

### Example patches

Percentages are knob positions (x × 100) after rounding; the values in brackets
are what those positions map to. Anything not listed stays at its default (`TIME`
350 ms, `FDBK` 0.35, `DIFF` 0, `GRAN` 0, `SIZE` 0, `PTCH` 50 %, `SPRD` 0), and
`FUEG` is at 0. For every patch, the left jack carries the
echoes and the right jack the dry signal; mix them outside the Field.

| Patch | TIME | FDBK | DIFF | GRAN | SIZE | PTCH | SPRD |
|-------|------|------|------|------|------|------|------|
| Clean digital delay | 68.8 % (350 ms) | 17.4 % (0.35) | 0 | 0 | 0 | 50 % (0) | 0 |
| Modulated tape-like delay | 65 % (254 ms) | 40 % (0.70) | 0 | 0 | 0 | 75 % (wobble 1.3 ms) | 0 |
| Rhythmic multitap delay | 70 % (388 ms) | 30 % (0.56) | 0 | 0 | 0 | 50 % | 100 % (taps at 388, 485, 680 ms) |
| Diffuse ambient delay | 73 % (502 ms) | 45 % (0.77) | 100 % (coeff 0.75) | 0 | 100 % (smear 502 ms) | 50 % | 0 |
| Subtle granular detuning | 40 % (30 ms) | 0 | 0 | 100 % | 50 % (50 ms grains) | 52 % (+0.4 st, r = 1.023) | 10 % (±6.5 ms) |
| Octave-up shimmer | 73 % (502 ms) | 50 % (0.825) | 60 % (coeff 0.45) | 100 % | 60 % (79 ms grains, smear 301 ms) | 86.5 % (+12 st, r = 2) | 0 |
| Descending granular echoes | 69 % (357 ms) | 55 % (0.877) | 0 | 100 % | 60 % (79 ms grains) | 13.5 % (−12 st, r = 0.5) | 0 |
| Granular clouds | 73 % (502 ms) | 17.4 % (0.35) | 0 | 100 % | 50 % (50 ms grains, a new grain every 12.5 ms) | 50 % | 100 % (±301 ms) |
| Metallic resonances | 19 % (5.0 ms) | 65 % (0.965) | 100 % | 0 | 100 % | 50 % | 0 |
| Regenerative drone | 77 % (705 ms) | 80 % (1.056, above unity) | 60 % | 50 % | 60 % | 50 % | 0 |

Notes on the patches:

- **Clean digital delay** is the page's default: one tap, no diffusion, no pitch.
  The settings above are the defaults, `TIME` 68.8 % giving 350 ms.
- **Modulated tape-like delay:** the wobble at `PTCH` 75 % is `5 ms × 0.264 = 1.3 ms`
  at 0.5 Hz, a peak speed change of `2π × 0.5 Hz × 1.3 ms ≈ 0.4 %` (about 7 cents).
  Turn `TIME` while you play to hear the glide.
- **Rhythmic multitap delay:** at `SPRD` 100 % the three taps have equal weight
  (⅓ each). Lower `SPRD` for a stronger first tap.
- **Diffuse ambient delay:** `SIZE` 100 % makes the smear as long as `TIME`.
- **Subtle granular detuning:** with `FDBK` at 0 each echo is a single detuned copy.
  `SPRD` 10 % scatters grain starts by `0.1 × (15 ms + 50 ms) = 6.5 ms`.
- **Octave-up shimmer:** each repeat is fed back and transposed up another octave
  while the loop gain is below 1 (0.825 here). The grain needs about 79 ms of
  recorded signal (see the limits above).
- **Descending granular echoes:** each repeat drops a further octave (`r = 0.5`).
- **Granular clouds:** about four grains overlap; `SPRD` at 100 % starts them
  within ±`(502 ms / 2 + 50 ms) = ±301 ms` of the nominal position.
- **Metallic resonances:** a 5 ms loop recirculates every 5 ms, which puts the
  loop's resonant peaks about `1 / 5 ms = 200 Hz` apart (the formula
  `1 / TIME`). `DIFF` and `SIZE` at 100 % add the all-pass smear inside that loop.
  Lower `TIME` raises the spacing.
- **Regenerative drone:** loop gain above 1 grows until the soft ceiling holds it
  (see Feedback). Bring `FDBK` below 70 % (unity) to let it die away. Play
  something into it first; with silence in and an empty recording it has nothing to
  regenerate.

**CV-controlled transition between conventional and granular.** Put a CV in
`CV1` (`M1`). On the Delay page hold `A1` and turn knob 4 (`GRAN`): the knob sets how
far `M1` pushes `GRAN` (mod depth). With the `GRAN` knob at 0 % and depth at 100 %,
`GRAN = M1`; at 50 % depth `GRAN = 0.5 × M1`. In general `GRAN = base × (1 − depth) +
M1 × depth` (see [Modulation](#modulation-m1m7)). A base of `TIME` 69 % (357 ms),
`FDBK` 40 % (0.70), `SIZE` 50 % (50 ms grains), `PTCH` 55 % (+1 st), `SPRD` 30 % then
moves from three taps (CV at its lowest) to grains (CV at its highest). If `M1..M4`
has no active CV connected, the assignment is ignored, as with any parameter.
Marbles (`M6` / `M7`) work the same way.

**CV-controlled dry/echo balance.** The Delay page has no mix knob (see
[Outputs](#outputs)). Patch the left jack (echoes) and the right jack (dry) into two
inputs of an external VCA, mixer or crossfader, and drive its balance with your CV
there.

### CPU and memory (Froggers Guitar)

Sizes from the build of this tree (`make` in `src/FroggersGuitar`, Arm GNU
toolchain 14.3.rel1):

| | Guitar with the Delay page | Solo |
|---|---|---|
| Program size (`.bin`) | 89,812 B of the 128 KB flash (41,260 B free) | 86,516 B |
| Internal RAM used | 128,656 B of 512 KB | 173,296 B |
| External SDRAM used | 3,538,944 B of 64 MB | none |

The SDRAM holds the delay's recording (2 MiB, 524,288 samples = 10.9 s) and the four
diffusion buffers (1.44 MB in total). Solo contains no Delay page code and uses no SDRAM.

**No CPU figure for the Field exists yet.** The only numbers above are sizes from a build; the figures for how much of the
audio deadline the delay uses have to come from the profiling build below.
The target is a peak below 75 % of the callback deadline under the worst case you can
create.

### CPU load profiling (Froggers Guitar)

Build the profiling variant in the Guitar directory:

```sh
cd src/FroggersGuitar
make PROFILE=1 clean
make PROFILE=1
```

It writes to `build-profile/` and leaves the normal `build/` alone. Flash it like
any other build, with the same flag:

```sh
make PROFILE=1 program-dfu
```

(Put the Field in DFU mode first, as in [Build and flash](#build-and-flash-firmware-update).)
The profiling build is Guitar only.

**Where the reading appears.** On **every** page the `FUEG` row's value area (knob 8)
shows `avg/peak%` instead of the bar, for example `12/31%`:

- **avg** is the audio callback's load, smoothed by a 1 Hz low-pass.
- **peak** is the largest load of any single callback **since power-up**. There
  is no reset key; press `RESET` (or power-cycle) to clear it, which also clears the
  delay's recording.
- Before the first block it reads `--`.

The knob 8 `FUEG` control still works in this build; only its bar is hidden.

**The deadline.** The audio callback gets 48 samples per call at 48 kHz, which is
1 ms. A load of 100 % means the callback used all of that 1 ms; above 100 % the
Field misses its deadline and the audio breaks up. The **target is a peak below
75 %** in every case below.

**Stress procedure.** Run each case on the profiling build. Play a steady guitar or
a continuous noisy source into audio input 1 so the external input stays above
the gate. The load does not depend on what is patched to the outputs, so you may
leave them unconnected. Before every case press `RESET`, so the peak shows only that case; write down
`avg/peak` after the time given. The times are suggestions, not firmware limits.

1. **Baseline.** Power up with the Delay page at its defaults and the other pages
   at theirs. Play for 1 minute. Read `avg/peak`.
2. **All Guitar stages on.** Turn on every stage ahead of the delay: on the Drive
   page raise `GAIN`, `SHAPE`, `SRR1`, `SRR2`, `DIGR`, `HASH` and `FUZZ` away from 0;
   on the Filter page raise `BUPR` and turn the other Filter knobs up toward the
   middle or beyond, so the pure delay, comb and bump all act. Leave these
   settings for all later cases. On the Delay page keep the defaults. Play for 1 minute.
3. **Maximum diffusion.** `DIFF` 100 %, `SIZE` 100 %, `GRAN` 0 %. 1 minute.
4. **Maximum tap spacing.** `GRAN` 0 %, `DIFF` 0 %, `SPRD` 100 %, `TIME` at 5 s
   (100 %). 1 minute.
5. **Maximum granular overlap.** `GRAN` 100 %, `SPRD` 100 %. Run it twice: once with
   `SIZE` 0 % (5 ms grains, a new grain every 1.25 ms) and once with `SIZE` 100 %
   (500 ms grains). 1 minute each.
6. **Intermediate `GRAN`.** Set `DIFF` 100 %, `SIZE` 100 %, `SPRD` 100 %, `PTCH` at the
   centre, and step `GRAN` through 25 %, 50 % and 75 %, one minute each. Both readers run at every `GRAN`
   position, so the three loads should match closely; a difference is a finding.
7. **Rapid CV modulation.** Patch a fast CV (an LFO at several Hz, or a random source)
   into `CV1..CV4`. On the Delay page hold `A1`..`A4` and give `TIME`, `FDBK`, `GRAN`,
   `SIZE`, `PTCH`, `SPRD` and `DIFF` full depth. Also assign `M6` / `M7` and press
   `B5` quickly. 2 minutes.
8. **Fuegoizer.** Turn `FUEG` (knob 8) to maximum on the Delay page, then press `B1`
   repeatedly (randomize this page; it does not randomize `FUEG` itself) and `B2`
   (all pages), a few presses per second. 2 minutes.
9. **High feedback.** `FDBK` 100 % (gain 1.10), `DIFF` 100 %, with input playing so the loop
   fills up to the soft ceiling. Run it at `GRAN` 0 %, 50 % and 100 %, one minute each.
10. **Extreme pitch and size.** `GRAN` 100 %: set `PTCH` 0 % and 100 % (±24 st), each with
    `SIZE` 0 % and 100 %, one minute each (four combinations). Repeat with `TIME` at 5 s.
11. **Fast `GRAN` moves.** Sweep the `GRAN` knob between 0 % and 100 % as fast as you
    can for 2 minutes, then repeat with `GRAN` driven by a fast CV.
12. **Sustained worst case.** Combine the worst settings from the cases above:
    all Drive and Filter stages on, `DIFF` 100 %, `SIZE` 100 %, `SPRD` 100 %,
    `GRAN` around 50 %, `FDBK` 100 %, `PTCH` at an extreme, `FUEG` at maximum, fast CV on
    the Delay knobs. Let it run for at least 30 minutes, check `avg/peak` every few
    minutes, and listen for dropouts. The peak only rises, so one number at the end
    is enough; a single callback that missed its deadline shows as a peak above 100 %.

Log each case as case / settings / avg / peak. A case with a peak at or above 75 %
means the target is missed there; a peak at or above 100 % means audible dropouts
are possible. In both cases, note the settings and the page where it happened.

**No hardware measurement exists yet.** No avg or peak figure exists for any case above. Do not read this
manual's CPU section as a measured result.

---

## Reverb page (Froggers Solo only)

Dual delay-line reverb with pre-delay, damping, and delay-time LFO. Froggers
Guitar does not have this page; its reverb delay lines are not in that binary at all.

While the mix rests at zero the reverb is bypassed entirely, so it costs nothing
when you are not using it. The bypass has separate enter and exit thresholds so a
knob parked at the very bottom does not chatter in and out.

| Knob | Label | What it does |
|------|-------|----------------|
| 1 | `RVMX` | Wet/dry mix (0 = dry only, 1 = wet only) |
| 2 | `RSIZ` | Room size — scales base delay lengths of the two lines |
| 3 | `RDEC` | Feedback / decay time (higher = longer tail) |
| 4 | `RPRE` | Pre-delay before energy enters the tank |
| 5 | `RDMP` | High-frequency damping in the feedback path (higher knob = brighter tail) |
| 6 | `RMOD` | LFO depth on delay times (chorus-like motion) |
| 7 | `RRAT` | LFO rate for that modulation |
| 8 | `FUEG` | Fuegoizer for knobs 1–7 |

---

## Filter page

Serial tone shaping **after** Drive, **before** reverb (Solo) or as the last stage of the chain (Guitar; the Delay page then reads the chain's output).

| Knob | Label | What it does |
|------|-------|----------------|
| 1 | `DELF` | **Pure delay** line frequency / length (short delay, comb-ish color) |
| 2 | `BUPF` | **Resonant bump** center frequency |
| 3 | `BUPR` | Bump **gain / resonance** (peak height) |
| 4 | `BUPW` | Bump **width** (Q) |
| 5 | `COMF` | **Comb** delay time (comb filter pitch) |
| 6 | `COMQ` | Comb **feedback** (resonance of comb peaks) |
| 7 | `CMLP` | Low-pass inside the comb feedback loop (darker comb when higher) |
| 8 | `FUEG` | Fuegoizer for knobs 1–7 |

---

## Drive page

First processing stage on `(input + oscillators)`.

| Knob | Label | What it does |
|------|-------|----------------|
| 1 | `GAIN` | Polynomial **drive** amount |
| 2 | `SHAPE` | Polynomial **curve / coefficients** (harmonic character) |
| 3 | `SRR1` | **Sample-rate reducer** 1 — lower rate = heavier decimation |
| 4 | `SRR2` | **Sample-rate reducer** 2 (second stage) |
| 5 | `DIGR` | **Digital reorganizer** XOR flip amount on sample bits |
| 6 | `HASH` | How many low bits the reorganizer scrambles (more = harsher digital grit) |
| 7 | `FUZZ` | Blend between sine-shaped and tanh-saturated distortion in the drive core |
| 8 | `FUEG` | Fuegoizer for knobs 1–7 |

**Drive chain (inside `FrogBlock`):** polynomial drive (+ fuzz blend) at 2× oversampling → digital reorganizer → SRR1 → SRR2.

---

## Build and flash (firmware update)

Matches [dazed-and-con-fielded](https://github.com/jvictor0/dazed-and-con-fielded) except that the app directories are **`src/FroggersSolo`** and **`src/FroggersGuitar`** (not `src/Froggers`).

The two variants are separate builds with separate `build/` directories, so
building one does not disturb the other. Pick the one you want on the device.

### Toolchain

Building the firmware needs these host tools on `PATH`:

- `arm-none-eabi-gcc`, `arm-none-eabi-g++`, `arm-none-eabi-ar`, `arm-none-eabi-objcopy`, `arm-none-eabi-size`
- `dfu-util`
- `make`

The build requires **Arm GNU Toolchain 14.3.rel1** installed under `/Applications/ArmGNUToolchain/14.3.rel1`. On Apple Silicon, download `arm-gnu-toolchain-14.3.rel1-darwin-arm64-arm-none-eabi.tar.xz` from [Arm GNU downloads](https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads), extract it, and `sudo mv` the folder to that path.

`make` looks for `arm-none-eabi-g++` in `14.3.rel1/bin` or `14.3.rel1/arm-none-eabi/bin`. It does not use Homebrew or any other version on `PATH`.

`External/libDaisy` holds the parts of libDaisy that these builds use. Its upstream examples, tests and docs are in the [libDaisy repository](https://github.com/electro-smith/libDaisy).

**First time (or after libDaisy changes), from repo root:**

```sh
make vendor-libs
```

**Every firmware update:**

```sh
cd src/FroggersGuitar   # or: cd src/FroggersSolo
make clean
make
```

Put the Field in **DFU mode** (required every flash):

1. Connect USB (Seed port on the Field).
2. Hold **BOOT**.
3. Press **RESET** (or power-cycle) while holding **BOOT**.
4. Release **BOOT** — verify with `dfu-util -l` that **`[0483:df11]`** appears.

Then flash (from the same app directory):

```sh
make program-dfu
```

`program-dfu` uses `-s 0x08000000:leave` and resets into the new firmware when flash succeeds. That address comes from `APP_TYPE=BOOT_NONE`, the one supported build mode for apps in this repo — it links against `STM32H750IB_flash.lds` and targets internal flash at `0x08000000`. The underlying Daisy build system also has `BOOT_SRAM` and `BOOT_QSPI`, which link against `STM32H750IB_sram.lds` / `STM32H750IB_qspi.lds` and load through the bootloader at `0x90040000` instead — this repo does not build apps that way.

**Confirm which one you flashed:** page through with `SW1` / `SW2`. Both
variants have five pages. Guitar's third page is **Delay** (`TIME`, `FDBK`, ...);
Solo's third page is **Reverb** (`RVMX`, ...).

### Updating the bootloader

The vendored bootloader binary is `External/libDaisy/core/dsy_bootloader_v6_4-intdfu-2000ms.bin` — the correct variant for a Field connected over its normal Seed USB port. Put the Field into STM32 ROM DFU mode with the same BOOT-button procedure above, then from the repo root:

```sh
make program-boot
```

That flashes the bootloader itself to `0x08000000` with `:leave`.

---

## Troubleshooting

- **`SW1` / `SW2` seem dead:** the tactile switch LEDs should light while each switch is held. If an LED lights but OLED page labels do not change (`V1VO` ↔ `PROB` ↔ `TIME` on Guitar or `RVMX` on Solo …), the UI path is wrong; if neither LED lights, the switch or flash failed. Re-flash **`src/FroggersSolo`** or **`src/FroggersGuitar`** (not dazed `src/Froggers`). Old dazed firmware blocks page switches while **`A1..A7`** mod-assign is held.  
- **`SW1` stuck / always pressed (`r=1 p=1` on diag firmware):** a hardware fault on `D30`, not a firmware one — a pin audit cannot clear the raw stuck state. Firmware suppression stops runaway page flips but cannot fix a stuck switch.  
- **Intermittent slowness on `SW2` / randomize (`B1`–`B4`):** the firmware decouples control polling from OLED refresh (~30 FPS), rations LED I2C traffic to the same rate, and spreads a queued **Rand All** (`B2`/`B4`) over one page per poll so the loop stays fast under audio load. Bootloader is not involved (`BOOT_NONE` @ `0x08000000`).  
- **Weird knob behavior on a page:** check **`FUEG`** — high fuegoization is supposed to make small moves jumpy.  
- **Modulation seems dead on CV:** confirm cable and that the input is above the auto-bypass threshold.  
- **Marbles not changing:** you must press **`B5`**; it does not free-run.  
- **After editing firmware:** from the app directory you are building, run `clean → make`, DFU mode, then `program-dfu` before judging behavior.
