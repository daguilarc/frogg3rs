/-
The limiter after the loops' sum (design.md, "Volume"; spec, "Turning a Loop
knob sets the loop's volume": the loops and the instrument together never
leave the app louder than the instrument's maximum).

`app/dsp/Limiter.hpp`'s `OutputLimiter` computes, per sample of magnitude
`x`, a target gain `D(x) / x`, where `D` is the identity up to `threshold`
and `threshold + h * (1 - exp(-(x - threshold) / h))` above it, with
`h = ceiling - threshold`. Its gain envelope moves towards the target with
coefficient `a` when the target is lower (attack) and `r` when higher
(release): `env' = c * env + (1 - c) * target`. The loop limiter uses an
attack coefficient of exactly 0 (`kLoopLimiterAttackSeconds` in
`app/FroggersAppCore.hpp`). This file models that over the reals.

Judgments the proofs depend on, each its own hypothesis:
- `0 < threshold < ceiling`, as `OutputLimiter`'s static_assert pins.
- the release coefficient lies in [0, 1], as `exp(-1 / (t * rate))` does.
- the envelope is above 0, as `Reset()` (1) and every later step
  (`step_le_target`) leave it; one step from any such state stays in (0, 1].

Proved here: for every input magnitude and every envelope state, the output
magnitude `x * env'` is strictly below `ceiling` (so the last-guard clamp
never acts), and the envelope stays in (0, 1].

Check with: lake env lean <this file>, from External/Sheaf/projects/synth.
-/
import Mathlib.Analysis.SpecialFunctions.Exp
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.Positivity
import Mathlib.Tactic.FieldSimp

noncomputable section

/-- The desired output magnitude. -/
def desired (t c x : ℝ) : ℝ :=
  if x ≤ t then x else t + (c - t) * (1 - Real.exp (-(x - t) / (c - t)))

/-- The desired magnitude stays strictly below the ceiling, and is at most `x`. -/
theorem desired_below_ceiling (t c x : ℝ) (htc : t < c) :
    desired t c x < c ∧ desired t c x ≤ x := by
  unfold desired
  split_ifs with h
  · exact ⟨by linarith, le_refl x⟩
  · have hh : 0 < c - t := by linarith
    have hpos : 0 < Real.exp (-(x - t) / (c - t)) := Real.exp_pos _
    have hle : Real.exp (-(x - t) / (c - t)) ≤ 1 := by
      apply Real.exp_le_one_iff.mpr
      apply div_nonpos_of_nonpos_of_nonneg <;> linarith
    -- 1 - exp(-u/h) ≤ u/h, so t + h (1 - exp(-u/h)) ≤ x
    have hlin : 1 - Real.exp (-(x - t) / (c - t)) ≤ (x - t) / (c - t) := by
      have := Real.add_one_le_exp (-(x - t) / (c - t))
      have e : -(x - t) / (c - t) = -((x - t) / (c - t)) := by ring
      rw [e] at this ⊢
      linarith
    refine ⟨?_, ?_⟩
    · nlinarith
    · have := mul_le_mul_of_nonneg_left hlin hh.le
      have e : (c - t) * ((x - t) / (c - t)) = x - t := by field_simp
      linarith

/-- The target gain, `D(x) / x`, guarded at 0 as `NextGain` is. -/
def target (t c x : ℝ) : ℝ := if 0 < x then desired t c x / x else 1

theorem target_pos_le_one (t c x : ℝ) (ht : 0 < t) (htc : t < c) :
    0 < target t c x ∧ target t c x ≤ 1 := by
  unfold target
  split_ifs with h
  · obtain ⟨_, hle⟩ := desired_below_ceiling t c x htc
    have hdpos : 0 < desired t c x := by
      unfold desired
      split_ifs with h'
      · exact h
      · have hh : 0 < c - t := by linarith
        have hneg : -(x - t) / (c - t) < 0 := by
          apply div_neg_of_neg_of_pos <;> linarith
        have : Real.exp (-(x - t) / (c - t)) < 1 := by
          have := Real.exp_lt_exp.mpr hneg
          simpa using this
        nlinarith
    exact ⟨div_pos hdpos h, (div_le_one h).mpr hle⟩
  · exact ⟨one_pos, le_refl 1⟩

/-- One step of the envelope with an attack coefficient of 0. -/
def step (t c r x env : ℝ) : ℝ :=
  if target t c x < env then target t c x else r * env + (1 - r) * target t c x

/-- With an instant attack the gain never exceeds the target gain, and stays in (0, 1]. -/
theorem step_le_target (t c r x env : ℝ) (ht : 0 < t) (htc : t < c)
    (hr0 : 0 ≤ r) (hr1 : r ≤ 1) (he0 : 0 < env) :
    step t c r x env ≤ target t c x ∧ 0 < step t c r x env ∧ step t c r x env ≤ 1 := by
  obtain ⟨hg0, hg1⟩ := target_pos_le_one t c x ht htc
  unfold step
  split_ifs with h
  · exact ⟨le_refl _, hg0, hg1⟩
  · have hge : env ≤ target t c x := not_lt.mp h
    refine ⟨?_, ?_, ?_⟩ <;> nlinarith

/-- The output magnitude is strictly below the ceiling for every input and
    every envelope state the limiter can be in. -/
theorem output_below_ceiling (t c r x env : ℝ) (ht : 0 < t) (htc : t < c) (hx : 0 ≤ x)
    (hr0 : 0 ≤ r) (hr1 : r ≤ 1) (he0 : 0 < env) :
    x * step t c r x env < c := by
  obtain ⟨hs, _, _⟩ := step_le_target t c r x env ht htc hr0 hr1 he0
  obtain ⟨hd, _⟩ := desired_below_ceiling t c x htc
  rcases eq_or_lt_of_le hx with h0 | hpos
  · rw [← h0]; linarith
  · have hxs : x * step t c r x env ≤ x * target t c x := mul_le_mul_of_nonneg_left hs hx
    have htgt : x * target t c x = desired t c x := by
      unfold target; rw [if_pos hpos]; field_simp
    linarith

end
