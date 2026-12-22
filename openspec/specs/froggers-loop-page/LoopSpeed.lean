/-
Speed on a LooP column (design.md, "Speed, Pull and tempo"; R34, R35).

The knob runs 0..1. Fully right is x4, centre x1, a band around a quarter
of the travel is stopped, x1 reverse at an eighth, x4 reverse fully left;
linear between x1 reverse and x1 outside the band, exponential beyond.
`app/dsp/LoopBank.hpp` computes this in float as `SpeedFromKnob` and
`SpeedKnobAfterBand`; this file models them over the reals.

Judgments the proofs depend on, each its own definition:
- `bandLow`, `bandHigh`: the band's edges, 0.21 and 0.29, drawn in the
  mockup Diego approved on 2026-12-20 (R21); Diego approved its width by
  feel on 2026-12-21 (R43).
- `afterBand`: R35, Diego on 2026-12-20, "modulation should skip the stop
  band": with the knob outside the band the band counts as one point.

Proved here: the table's five points; zero across the whole band; the
pieces meet where they join, so there is no jump; forward above the band
and reverse below it; and given the knob outside the band, modulation
never lands strictly inside the band except at its one stopping point,
while a knob inside the band always stops; and the band test that lights a
Speed knob red on a controller (R44, `SpeedKnobInStopBand`) holds exactly
when that knob stops its loop.

Check with: lake env lean <this file>, from External/Sheaf/projects/synth.
-/
import Mathlib.Analysis.SpecialFunctions.Pow.Real
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.NormNum
import Mathlib.Tactic.Positivity

noncomputable section
open Real

def bandLow : ℝ := 21 / 100
def bandHigh : ℝ := 29 / 100
def bandMid : ℝ := (bandLow + bandHigh) / 2

/-- The exponential pieces: x1 at their inner end, x4 at the knob's end. -/
def fwdExp (k : ℝ) : ℝ := (2 : ℝ) ^ (2 * (k - 1 / 2) / (1 / 2))
def revExp (k : ℝ) : ℝ := -((2 : ℝ) ^ (2 * (1 / 8 - k) / (1 / 8)))
def fwdLin (k : ℝ) : ℝ := (k - bandHigh) / (1 / 2 - bandHigh)
def revLin (k : ℝ) : ℝ := -(bandLow - k) / (bandLow - 1 / 8)

def speed (k : ℝ) : ℝ :=
  if 1 / 2 ≤ k then fwdExp k
  else if bandHigh < k then fwdLin k
  else if bandLow ≤ k then 0
  else if 1 / 8 ≤ k then revLin k
  else revExp k

/-- R35: the modulation offset is applied with the band removed. -/
def collapse (k : ℝ) : ℝ := if k < bandLow then k else k - (bandHigh - bandLow)
def afterBand (base modulated : ℝ) : ℝ :=
  if bandLow ≤ base ∧ base ≤ bandHigh then bandMid
  else
    let c := collapse base + (modulated - base)
    if c < bandLow then c
    else if c = bandLow then bandMid
    else c + (bandHigh - bandLow)

theorem table_points :
    speed 1 = 4 ∧ speed (1 / 2) = 1 ∧ speed (1 / 4) = 0 ∧ speed (1 / 8) = -1 ∧ speed 0 = -4 := by
  refine ⟨?_, ?_, ?_, ?_, ?_⟩ <;>
    norm_num [speed, fwdExp, revExp, revLin, bandLow, bandHigh]

theorem zero_across_band (k : ℝ) (h1 : bandLow ≤ k) (h2 : k ≤ bandHigh) : speed k = 0 := by
  have h12 : ¬ (1 / 2 ≤ k) := by unfold bandHigh at h2; intro h; linarith
  unfold speed
  rw [if_neg h12, if_neg (not_lt.mpr h2), if_pos h1]

/-- Where the pieces join, the piece on each side gives the same value. -/
theorem pieces_meet :
    fwdLin (1 / 2) = fwdExp (1 / 2) ∧ fwdLin bandHigh = 0 ∧ revLin bandLow = 0 ∧
      revLin (1 / 8) = revExp (1 / 8) := by
  refine ⟨?_, ?_, ?_, ?_⟩ <;> norm_num [fwdLin, fwdExp, revLin, revExp, bandLow, bandHigh]

theorem forward_above_band (k : ℝ) (h : bandHigh < k) : 0 < speed k := by
  unfold speed
  by_cases h1 : 1 / 2 ≤ k
  · simp only [h1, if_true]; unfold fwdExp; positivity
  · simp only [h1, if_false, h, if_true]
    unfold fwdLin bandHigh at *
    apply div_pos <;> linarith

theorem reverse_below_band (k : ℝ) (h : k < bandLow) : speed k < 0 := by
  unfold speed
  have hh : ¬ (bandHigh < k) := by unfold bandLow at h; unfold bandHigh; intro h'; linarith
  have h12 : ¬ (1 / 2 ≤ k) := by unfold bandLow at h; intro h'; linarith
  simp only [h12, if_false, hh, not_le.mpr h]
  by_cases h8 : 1 / 8 ≤ k
  · simp only [h8, if_true]; unfold revLin bandLow at *
    rw [neg_div]; apply neg_neg_of_pos; apply div_pos <;> linarith
  · simp only [h8, if_false]; unfold revExp
    apply neg_neg_of_pos; positivity

/-- Given the knob inside the band, the loop stops whatever modulation does. -/
theorem hand_stop_holds (base m : ℝ) (h1 : bandLow ≤ base) (h2 : base ≤ bandHigh) :
    speed (afterBand base m) = 0 := by
  unfold afterBand
  simp only [h1, h2, and_self, if_true]
  apply zero_across_band <;> unfold bandMid bandLow bandHigh <;> norm_num

/-- Given the knob outside the band, modulation lands in the band only at
    its single stopping point: a sweep passes through without dwelling. -/
theorem modulation_skips_band (base m : ℝ) (hout : ¬ (bandLow ≤ base ∧ base ≤ bandHigh)) :
    let r := afterBand base m
    r = bandMid ∨ r < bandLow ∨ bandHigh < r := by
  intro r
  show afterBand base m = bandMid ∨ afterBand base m < bandLow ∨ bandHigh < afterBand base m
  unfold afterBand
  simp only [hout, if_false]
  set c := collapse base + (m - base)
  by_cases hc : c < bandLow
  · simp [hc]
  · by_cases he : c = bandLow
    · simp [he]
    · simp only [hc, he, if_false]
      right; right
      have : bandLow < c := lt_of_le_of_ne (not_lt.mp hc) (Ne.symm he)
      linarith

/-- R44: `SpeedKnobInStopBand` (edges included) is true exactly when the knob
    stops its loop, so a controller shows red on every stopping position and
    on no other. -/
theorem red_exactly_when_stopped (k : ℝ) : (bandLow ≤ k ∧ k ≤ bandHigh) ↔ speed k = 0 := by
  constructor
  · rintro ⟨h1, h2⟩
    exact zero_across_band k h1 h2
  · intro h0
    by_contra hn
    rcases not_and_or.mp hn with h | h
    · have := reverse_below_band k (not_le.mp h); linarith
    · have := forward_above_band k (not_le.mp h); linarith

end
