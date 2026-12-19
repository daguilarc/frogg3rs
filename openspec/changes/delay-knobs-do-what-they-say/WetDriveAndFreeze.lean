/- Designs D2 and D6, core library only, exact rationals. -/

/-- JUDGMENT (app/dsp/FilterFx.hpp, PadeSaturator::Saturate, for inputs at or above 0; it is
    odd, so the sizes below 0 follow): y (27 + y^2) / (27 + 9 y^2) up to 3, then 1. -/
def sat (y : Rat) : Rat := if y ≤ 3 then y * (27 + y * y) / (27 + 9 * (y * y)) else 1

/-- JUDGMENT (design D2): the wet output for a drive gain g above 1 and a blend b in [0, 1]. -/
def driveWet (g b x : Rat) : Rat := (1 - b) * x + b * (sat (g * x) / sat g)

/-- JUDGMENT (design D6): the square of the input's gain past Freeze's hold start, with k the
    feedback Freeze has reached and k0 the one it had at the start. -/
def freezeInputPower (k0 k : Rat) : Rat := (1 - k * k) / (1 - k0 * k0)

theorem le_div_iff {a b c : Rat} (hc : 0 < c) : a ≤ b / c ↔ a * c ≤ b := by
  rw [← Rat.not_lt, ← Rat.not_lt, Rat.div_lt_iff hc]

theorem div_le_iff {a b c : Rat} (hb : 0 < b) : a / b ≤ c ↔ a ≤ c * b := by
  rw [← Rat.not_lt, ← Rat.not_lt, Rat.lt_div_iff hb]

theorem den_pos (y : Rat) : 0 < 27 + 9 * (y * y) := by
  have : 0 ≤ y * y := by
    rcases Rat.le_total (a := 0) (b := y) with h | h
    · exact Rat.mul_nonneg h h
    · have := Rat.mul_nonneg (show 0 ≤ -y by grind) (show 0 ≤ -y by grind); grind
  grind

theorem sat_pos {g : Rat} (hg : 0 < g) : 0 < sat g := by
  unfold sat
  split
  · have h1 := Rat.mul_pos hg hg
    rw [Rat.lt_div_iff (den_pos g)]
    have := Rat.mul_pos hg (show 0 < 27 + g * g by grind)
    grind
  · grind

/-- x * sat g never exceeds sat (g * x): the curve lies on or above its chord. -/
theorem chord (g x : Rat) (hg : 1 < g) (hx0 : 0 ≤ x) (hx1 : x ≤ 1) :
    x * sat g ≤ sat (g * x) := by
  have hg0 : 0 ≤ g := by grind
  have hy0 : 0 ≤ g * x := Rat.mul_nonneg hg0 hx0
  have hyg : g * x ≤ g := by have := Rat.mul_le_mul_of_nonneg_left hx1 hg0; grind
  have hyy : (g * x) * (g * x) ≤ g * g :=
    Rat.le_trans (Rat.mul_le_mul_of_nonneg_right hyg hy0) (Rat.mul_le_mul_of_nonneg_left hyg hg0)
  unfold sat
  split <;> split
  · rename_i h3 h4
    rw [le_div_iff (den_pos _)]
    have e : x * (g * (27 + g * g) / (27 + 9 * (g * g))) * (27 + 9 * (g * x * (g * x)))
        = (g * x) * ((27 + g * g) * (27 + 9 * (g * x * (g * x)))) / (27 + 9 * (g * g)) := by grind
    rw [e, div_le_iff (den_pos _)]
    have k : (27 + g * g) * (27 + 9 * (g * x * (g * x))) ≤
        (27 + g * x * (g * x)) * (27 + 9 * (g * g)) := by grind
    have := Rat.mul_le_mul_of_nonneg_left k hy0
    grind
  · exfalso; grind
  · rename_i h3 h4
    rw [le_div_iff (den_pos _)]
    have y9 : (g * x) * (g * x) ≤ 9 := by
      have a := Rat.mul_le_mul_of_nonneg_right h4 hy0
      grind
    have hx3 : 3 * x ≤ g * x := Rat.mul_le_mul_of_nonneg_right (by grind) hx0
    have a := Rat.mul_le_mul_of_nonneg_right hx3 (Rat.le_of_lt (den_pos (g * x)))
    have b := Rat.mul_le_mul_of_nonneg_left
      (show 27 + 9 * (g * x * (g * x)) ≤ 3 * (27 + g * x * (g * x)) by grind) hy0
    grind
  · grind

/-- D2: up to full scale the driven wet signal is never smaller than the undriven one. -/
theorem drive_never_turns_down (g b x : Rat) (hg : 1 < g) (hb0 : 0 ≤ b) (hx0 : 0 ≤ x)
    (hx1 : x ≤ 1) : x ≤ driveWet g b x := by
  have h : x ≤ sat (g * x) / sat g :=
    (le_div_iff (sat_pos (by grind))).2 (chord g x hg hx0 hx1)
  have := Rat.mul_le_mul_of_nonneg_left h hb0
  unfold driveWet
  grind

/-- D6: the input's gain stays within 0 and 1, all of it where the hold starts, none if the
    feedback reached 1. -/
theorem freeze_gain_in_range (k0 k : Rat) (h0 : 0 ≤ k0) (h1 : k0 < 1) (hk : k0 ≤ k) (ht : k ≤ 1) :
    0 ≤ freezeInputPower k0 k ∧ freezeInputPower k0 k ≤ 1 ∧
    freezeInputPower k0 k0 = 1 ∧ freezeInputPower k0 1 = 0 := by
  have hk0 : 0 ≤ k := Rat.le_trans h0 hk
  have a : k0 * k0 ≤ k * k :=
    Rat.le_trans (Rat.mul_le_mul_of_nonneg_right hk h0) (Rat.mul_le_mul_of_nonneg_left hk hk0)
  have b : k * k ≤ 1 := by have := Rat.mul_le_mul_of_nonneg_left ht hk0; grind
  have c : 0 < 1 - k0 * k0 := by
    have := Rat.mul_le_mul_of_nonneg_left (Rat.le_of_lt h1) h0; grind
  unfold freezeInputPower
  refine ⟨(le_div_iff c).2 (by grind), (div_le_iff c).2 (by grind), ?_, ?_⟩
  · rw [Rat.div_def]; exact Rat.mul_inv_cancel _ (by grind)
  · rw [Rat.div_def]; grind

#print axioms drive_never_turns_down
#print axioms freeze_gain_in_range
