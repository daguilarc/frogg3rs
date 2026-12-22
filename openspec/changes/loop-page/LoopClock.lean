/-
The bent clock (design.md, "The bent clock"; froggers-loop-page, "The
tempo can bend every sample").

Each frame the master clock moves on by `q` quarter notes (q > 0). While a
loop leads, the bent clock's offset gains (bpm / base - 1) * q, so the bent
position moves on by (bpm / base) * q. Once none leads, the offset settles
towards a pair of beats at a rate change of at most `kSettle` per frame.
`dsp::BentClock` in `app/dsp/LoopBank.hpp` computes this in double; this
file models it over the reals.

Judgments the proofs depend on, each its own definition:
- `tempoMin`, `tempoMax`: 30 and 300 BPM, the BPM slider's range and the
  limit on any leading tempo (design.md, approved with R16).
- `kSettle`: 0.25, the largest change of rate while settling, chosen in
  design.md ("It moves slowly enough that the clock still only goes
  forward").

Proved here: given both tempos within 30..300, a leading frame moves the
bent position forward by at least a tenth of the master's step, and never
more than ten times it, so it never runs backwards and, with q below a
tenth of a quarter note, never crosses two quarter-note boundaries in one
frame. A settling frame moves it forward by at least three quarters of the
master's step.

Check with: lake env lean <this file>, from External/Sheaf/projects/synth.
-/
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.Ring
import Mathlib.Tactic.FieldSimp
import Mathlib.Tactic.Positivity
import Mathlib.Data.Real.Basic

def tempoMin : ℝ := 30
def tempoMax : ℝ := 300
noncomputable def kSettle : ℝ := 1 / 4

/-- How far the bent position moves in one leading frame. -/
noncomputable def leadStep (bpm base q : ℝ) : ℝ := q + (bpm / base - 1) * q

/-- How far it moves in one settling frame, with rate change `d`. -/
noncomputable def settleStep (d q : ℝ) : ℝ := q + d * q

theorem lead_step_is_ratio (bpm base q : ℝ) :
    leadStep bpm base q = bpm / base * q := by
  unfold leadStep; ring

/-- Given both tempos within 30..300, a leading frame moves forward by at
    least a tenth and at most ten times the master's step. -/
theorem lead_step_bounded (bpm base q : ℝ)
    (hq : 0 < q) (h1 : tempoMin ≤ bpm) (h2 : bpm ≤ tempoMax)
    (h3 : tempoMin ≤ base) (h4 : base ≤ tempoMax) :
    q / 10 ≤ leadStep bpm base q ∧ leadStep bpm base q ≤ 10 * q := by
  unfold tempoMin tempoMax at *
  have hbase : 0 < base := by linarith
  rw [lead_step_is_ratio bpm base q]
  constructor
  · rw [div_mul_eq_mul_div, le_div_iff₀ hbase]
    nlinarith
  · rw [div_mul_eq_mul_div, div_le_iff₀ hbase]
    nlinarith

theorem lead_never_backwards (bpm base q : ℝ)
    (hq : 0 < q) (h1 : tempoMin ≤ bpm) (h2 : bpm ≤ tempoMax)
    (h3 : tempoMin ≤ base) (h4 : base ≤ tempoMax) :
    0 < leadStep bpm base q := by
  have := (lead_step_bounded bpm base q hq h1 h2 h3 h4).1
  have : 0 < q / 10 := by positivity
  linarith

/-- With the master stepping less than a tenth of a quarter note a frame
    (true of any audio rate: at 300 BPM and 8 kHz it is 1/1600), a leading
    frame moves less than one quarter note, so no quarter-note boundary is
    crossed twice or skipped. -/
theorem lead_fires_each_beat_once (bpm base q : ℝ)
    (hq : 0 < q) (hsmall : q < 1 / 10) (h1 : tempoMin ≤ bpm) (h2 : bpm ≤ tempoMax)
    (h3 : tempoMin ≤ base) (h4 : base ≤ tempoMax) :
    0 < leadStep bpm base q ∧ leadStep bpm base q < 1 := by
  have h := lead_step_bounded bpm base q hq h1 h2 h3 h4
  constructor
  · have : 0 < q / 10 := by positivity
    linarith
  · linarith [h.2]

/-- Given a rate change of at most kSettle either way, a settling frame
    moves forward by at least three quarters of the master's step. -/
theorem settle_never_backwards (d q : ℝ) (hq : 0 < q) (hd1 : -kSettle ≤ d) (_hd2 : d ≤ kSettle) :
    3 / 4 * q ≤ settleStep d q := by
  unfold settleStep kSettle at *
  nlinarith
