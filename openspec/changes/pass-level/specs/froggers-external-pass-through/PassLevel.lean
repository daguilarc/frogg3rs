/-
The two bounds Pass keeps for every input (design.md, D2 and D4), over the
reals. `app/dsp/ExternalInput.hpp` computes them in floats.

`PassLevelLimit`: `inLevel` and `outLevel` are its two followers after this
frame. The output's follower rises at once, so `|x| ≤ outLevel` for the frame's
sample `x`. The gain it applies is at most the wanted one, `min` of that and a
recovering value. `ruled` is R22 of the app-external-pass-through change: the
pages stay within twice the input's level.

`InputCompressor`: the boost is a clamp to [1, m].

Check with: lake env lean <this file>, from External/Sheaf/projects/synth.
-/
import Mathlib.Data.Real.Basic
import Mathlib.Tactic.Linarith
import Mathlib.Tactic.Positivity
import Mathlib.Tactic.Ring

noncomputable section

/-- R22: +6 dB. -/
def ruled : ℝ := 2

/-- The gain the two levels ask for. -/
def wanted (inLevel outLevel : ℝ) : ℝ :=
  if ruled * inLevel < outLevel then ruled * inLevel / outLevel else 1

/-- With the limit holding, no sample leaves louder than twice the input's level,
whatever the page made of it and whatever gain came before. -/
theorem limited_le (x inLevel outLevel g : ℝ) (hin : 0 ≤ inLevel) (hx : |x| ≤ outLevel)
    (hg0 : 0 ≤ g) (hg : g ≤ wanted inLevel outLevel) : |x * g| ≤ ruled * inLevel := by
  have hr : (0 : ℝ) ≤ ruled * inLevel := mul_nonneg (by norm_num [ruled]) hin
  rw [abs_mul, abs_of_nonneg hg0]
  unfold wanted at hg
  split_ifs at hg with h
  · have hpos : 0 < outLevel := lt_of_le_of_lt hr h
    calc |x| * g ≤ outLevel * (ruled * inLevel / outLevel) := mul_le_mul hx hg hg0 hpos.le
      _ = ruled * inLevel := mul_div_cancel₀ _ hpos.ne'
  · have h' : outLevel ≤ ruled * inLevel := not_lt.mp h
    calc |x| * g ≤ outLevel * 1 := mul_le_mul hx hg hg0 (le_trans (abs_nonneg x) hx)
      _ ≤ ruled * inLevel := by linarith

/-- The recovering gain never passes the wanted one and never goes below 0. -/
theorem gain_step (g w c : ℝ) (hg : 0 ≤ g) (hw : 0 ≤ w) (hc0 : 0 ≤ c) (hc1 : c ≤ 1) :
    0 ≤ min w (g + (w - g) * c) ∧ min w (g + (w - g) * c) ≤ w := by
  refine ⟨le_min hw ?_, min_le_left _ _⟩
  have : g + (w - g) * c = g * (1 - c) + w * c := by ring
  rw [this]
  exact add_nonneg (mul_nonneg hg (by linarith)) (mul_nonneg hw hc0)

/-- The input is never turned down and never raised past the cap. -/
theorem boost_bounds (b m : ℝ) (hm : 1 ≤ m) : 1 ≤ max 1 (min b m) ∧ max 1 (min b m) ≤ m :=
  ⟨le_max_left _ _, max_le hm (min_le_right _ _)⟩
