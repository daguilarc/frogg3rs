# froggers-guitar-delay Specification

## Purpose
TBD - created by archiving change guitar-morph-delay-page. Update Purpose after archive.
## Requirements
### Requirement: Guitar has a Delay page third in its page order

Froggers Guitar SHALL have five pages in the order Audio, Marbles, Delay, Filter, Drive. The Delay
page's rows SHALL be `TIME FDBK DIFF GRAN SIZE PTCH SPRD FUEG`, with rows 0–6 fuegoized by row 7.
Froggers Solo's pages SHALL be unchanged.

#### Scenario: Page list per variant
- **WHEN** each variant's engine is configured
- **THEN** Guitar reports 5 pages and Solo 5 pages, Guitar's third page's names are the eight labels above
- **AND** Solo's page names and defaults equal today's

#### Scenario: Defaults
- **WHEN** the Guitar engine is configured
- **THEN** the Delay page's stored values are TIME 0.687777, FDBK 0.174277, DIFF 0, GRAN 0, SIZE 0, PTCH 0.5, SPRD 0, FUEG 0 (each within 1e-6)
- **AND** the mapped values are 350 ms ± 0.01 ms, feedback gain 0.35 ± 1e-4, PTCH b = 0, 0 st, playback increment 1.0 exactly, LFO depth 0 ms exactly

### Requirement: Guitar outputs split pre-delay and post-delay

On Guitar, `out[1]` SHALL equal the signal `out[0]` carried before this change, sample for sample,
and `out[0]` SHALL carry only the delay's wet output. Solo's outputs SHALL be unchanged.

#### Scenario: Right jack is the old left jack
- **WHEN** the same seeded input and knob script run through the old and new Guitar engine for 96,000 samples with Delay at its defaults and with Delay knobs randomized every 4,800 samples
- **THEN** new `out[1]` equals old `out[0]` bit for bit in both runs

#### Scenario: Left jack is wet only
- **WHEN** a 0.5-amplitude impulse enters the delay with TIME 100 ms, FDBK 0, DIFF 0, GRAN 0, SPRD 0, PTCH centred
- **THEN** `out[0]` is 0 at every sample except within ±1 sample of 4,800 samples after the impulse, where its peak is 0.5 ± 0.005

### Requirement: Parameter mappings match the design table

Each mapping in `design.md` §2 SHALL hold at its endpoints and be finite, bounded and monotonic in x.

#### Scenario: Endpoints
- **WHEN** each mapping is evaluated at x = 0 and x = 1
- **THEN** TIME gives 1 ms and 5000 ms, FDBK 0 and 1.10, DIFF coefficient 0 and 0.75, GRAN 0 and 1, grain duration 5 ms and 500 ms, PTCH −24/+24 st, −5/+5 ms, increments 0.25/4.0 (relative error ≤ 1e-6)
- **AND** FDBK(0.698489) = 1.0 ± 1e-5

#### Scenario: PTCH shape
- **WHEN** PTCH is evaluated on a 1001-point grid
- **THEN** b(1 − x) = −b(x) within 1e-6, b is strictly increasing, |db/dx| at x = 0.5 is less than at x = 1.0
- **AND** the inverse x(b) round-trips to within 1e-5 on the grid, and x(±12/24) = 0.8653/0.1347 ± 1e-4

#### Scenario: Zero modulation preserves base
- **WHEN** a mod source is assigned with depth 0, or assigned to an inactive external CV
- **THEN** every Delay parameter's processed value equals its processed value with no assignment, bit for bit, and at the defaults equals the stored value exactly (the existing FUEG step re-quantizes through x·255 even at FUEG 0, moving about 1 % of arbitrary stored values by one ulp on every page)

### Requirement: Conventional delay timing, taps, LFO and feedback

The conventional reader SHALL read three taps from the shared history buffer with the timing, weights and PTCH LFO in `design.md` §4, and the feedback SHALL recirculate the wet signal scaled by the FDBK gain.

#### Scenario: Feedback zero has no recirculation
- **WHEN** an impulse enters with FDBK x = 0 and DIFF 0
- **THEN** `out[0]` and the history buffer's feedback input are exactly 0 after the first echo

#### Scenario: Echo decay follows feedback gain
- **WHEN** a 0.1-amplitude impulse enters with TIME 100 ms, DIFF 0 and feedback gains 0.25 and 0.5
- **THEN** each successive echo peak divided by the previous is the gain within 2 %

#### Scenario: Taps
- **WHEN** SPRD = 0
- **THEN** an impulse yields one echo per feedback cycle
- **WHEN** SPRD = 1, FDBK 0, TIME 100 ms
- **THEN** for a 0.5-amplitude impulse (the wet saturator is the identity up to 0.5) echoes appear at 4,800, 6,000 and 8,400 samples (±1) with peaks 0.5/3 each (±0.005), and their sum is 0.5 ± 0.005

#### Scenario: PTCH LFO
- **WHEN** PTCH is centred
- **THEN** the measured echo delay is constant within ±0.5 sample over 4 s
- **WHEN** PTCH = 1.0
- **THEN** the measured delay swings by 480 ± 10 samples peak-to-peak at 0.5 ± 0.05 Hz, and PTCH = 0.0 swings in opposite phase

### Requirement: Diffusion is transparent at zero and smears above

The diffuser SHALL leave echo timing and gain unchanged at DIFF = 0 for every SIZE, and SHALL spread each echo in time as DIFF rises.

#### Scenario: DIFF zero is transparent at any SIZE
- **WHEN** DIFF = 0 and SIZE ∈ {0, 0.5, 1}
- **THEN** a 0.5-amplitude impulse's first echo lands at TIME ± 1 sample with peak 0.5 ± 0.005 and no non-zero samples outside TIME ± 1 sample before the next feedback cycle

#### Scenario: DIFF spreads energy in time
- **WHEN** DIFF = 1, SIZE = 0.5, TIME 200 ms, FDBK 0
- **THEN** for a 0.5-amplitude impulse the first echo's 90 %-energy width is at least 10× its width at DIFF = 0, and its total energy is 0.25 ± 5 %

### Requirement: Granular reader is safe, pitched and bounded

The granular reader SHALL read only written, unoverwritten history behind the write head, transpose by the PTCH increment, and keep at most eight voices without truncating any.

#### Scenario: Read safety on every grain read
- **WHEN** host test builds run any granular configuration
- **THEN** every grain read age satisfies G ≤ age ≤ min(w, capacity) − G with G = 2, checked against the closed form A + (1 − r)·n
- **AND** a deliberately broken copy (guard removed) fails this assertion

#### Scenario: Pitch
- **WHEN** GRAN = 1, SIZE giving 400 ms grains, a 440 Hz sine input, PTCH at x(+12/24) and x(−12/24)
- **THEN** the estimated output frequency is 880 Hz and 220 Hz within 1 %

#### Scenario: Determinism and spread
- **WHEN** SPRD = 0
- **THEN** grain start ages equal TIME − L_ap (or their clamp) for every grain
- **WHEN** SPRD rises 0 → 0.5 → 1
- **THEN** the standard deviation of grain start ages strictly increases

#### Scenario: Overlap and envelope
- **WHEN** grain duration and PTCH are swept continuously for 10 s
- **THEN** active voices never exceed 8, no voice ends before its envelope reaches its last table entry, and no voice is stolen

### Requirement: Morph and shared feedback

The wet signal SHALL be the linear GRAN crossfade of the two readers, and that one wet signal SHALL feed the single feedback loop.

#### Scenario: Endpoints exclude the other reader
- **WHEN** GRAN = 0
- **THEN** `out[0]` equals a run with the granular reader's output forced to 0, bit for bit
- **WHEN** GRAN = 1
- **THEN** `out[0]` equals a run with the conventional reader's output forced to 0, bit for bit

#### Scenario: Recursion through one loop
- **WHEN** GRAN = 1, PTCH at +12 st, FDBK 0.6, a 220 Hz sine burst
- **THEN** the second feedback cycle contains energy at 880 Hz at least 20 dB above a GRAN = 0 control run

### Requirement: Robustness

The delay SHALL stay finite, bounded and memory-safe under any knob, modulation, fuego and input sequence, and SHALL keep its history across page changes.

#### Scenario: Long randomized run
- **WHEN** 5,000,000 samples run with a fixed seed, all Delay knobs and FUEG randomized every 480 samples, inputs alternating silence, impulses, full-scale sines and noise, under ASan and UBSan
- **THEN** no sanitizer report, no non-finite sample, and |out[0]| never exceeds the saturator's ceiling, which is below 1.0
- **AND** history persists across a page change: switching pages does not alter the next 48,000 samples of `out[0]` compared with a run without the switch

### Requirement: Firmware builds and memory placement

Both firmware variants SHALL build, and the delay's buffers SHALL be linked into SDRAM.

#### Scenario: Both variants build
- **WHEN** `make` runs in `src/FroggersGuitar` and `src/FroggersSolo`
- **THEN** both succeed, and the Guitar map places the history and diffuser buffers in `.sdram_bss` at 0xC0000000-range addresses
- **AND** Solo's `.text`/`.data`/`.bss` sizes equal the baseline recorded in `research/repo-map.md` except for the DaisyIO knob-loop fix

