/-! The Delay feedback loop with no input, one pass. Before this change: x' = k * Saturate(g * x); after it,
StereoDelay::FeedbackLoopTerm (app/dsp/Delay.hpp). Saturate is PadeSaturator::Saturate (app/dsp/FilterFx.hpp).
k is the effective feedback, g is Feedback drive's gain. Exact rationals, Lean core only; the code runs the same
arithmetic in 32-bit floats, which the C++ tests cover.

ASSUMPTION L1 (modelling, Claude, 2026-12-16): the other stages inside the loop -- reading between two samples,
Crush's sample-and-hold, Feedback tone's one-pole low-pass, and Shift at 0 -- never make the largest
magnitude in the line bigger, so the loop's growth or decay is set by this one map. -/
namespace FbLoop

def num (y : Rat) : Rat := y * (27 + y*y)
def den (y : Rat) : Rat := 27 + 9*(y*y)
def pade (y : Rat) : Rat := num y / den y
/-- PadeSaturator::Saturate: the curve, clamped to [-1, 1]. -/
def sat (y : Rat) : Rat := max (-1) (min 1 (pade y))

theorem sq_nonneg (a : Rat) : 0 ≤ a*a := by
  rcases @Rat.le_total 0 a with h | h
  · exact Rat.mul_nonneg h h
  · have := Rat.mul_nonneg (a := -a) (b := -a) (by grind) (by grind); grind

theorem den_pos (y : Rat) : 0 < den y := by have := sq_nonneg y; unfold den; grind

theorem pade_bounds {y : Rat} (hy : 0 ≤ y) : 0 ≤ pade y ∧ pade y ≤ y := by
  have s := sq_nonneg y
  have hn : 0 ≤ num y := Rat.mul_nonneg hy (by grind)
  have hle : num y ≤ y * den y := Rat.mul_le_mul_of_nonneg_left (by unfold den; grind) hy
  have hd := den_pos y
  have hinv : 0 < (den y)⁻¹ := Rat.inv_pos.mpr hd
  constructor
  · unfold pade; rw [Rat.div_def]; exact Rat.mul_nonneg hn (Rat.le_of_lt hinv)
  · rcases @Rat.le_total (pade y) y with h | h
    · exact h
    · have hc : pade y = y ∨ y < pade y := by grind
      rcases hc with e | l
      · grind
      · have := (Rat.lt_div_iff hd).mp l; grind

theorem sat_bounds {y : Rat} (hy : 0 ≤ y) : 0 ≤ sat y ∧ sat y ≤ y ∧ sat y ≤ 1 := by
  have p := pade_bounds hy
  unfold sat; grind

theorem sat_odd (y : Rat) : sat (-y) = -sat y := by
  have hn : num (-y) = -num y := by unfold num; grind
  have hd : den (-y) = den y := by unfold den; grind
  have hp : pade (-y) = -pade y := by unfold pade; rw [hn, hd, Rat.div_def, Rat.div_def]; grind
  unfold sat; rw [hp]; grind

/-- One pass of today's loop, for either sign of x: the result is at most k*g times x in size. -/
theorem today_bound {k g x : Rat} (hk : 0 ≤ k) (hg : 0 ≤ g) :
    -(k*g*x) ≤ k * sat (g*x) ∧ k * sat (g*x) ≤ k*g*x ∨ (x ≤ 0 ∧ k*g*x ≤ k * sat (g*x) ∧ k * sat (g*x) ≤ -(k*g*x)) := by
  rcases @Rat.le_total 0 x with hx | hx
  · left
    have b := sat_bounds (Rat.mul_nonneg hg hx)
    have u := Rat.mul_le_mul_of_nonneg_left b.2.1 hk
    have l := Rat.mul_nonneg hk b.1
    have m := Rat.mul_nonneg (Rat.mul_nonneg hk hg) hx
    constructor <;> grind
  · right
    have e : g * x = -(g * -x) := by grind
    have b := sat_bounds (Rat.mul_nonneg hg (by grind : (0:Rat) ≤ -x))
    have u := Rat.mul_le_mul_of_nonneg_left b.2.1 hk
    have l := Rat.mul_nonneg hk b.1
    rw [e, sat_odd]
    refine ⟨hx, ?_, ?_⟩ <;> grind

/-- Feedback drive at noon (g = 1): every pass shrinks the line by the factor k ≤ 0.98, at any level.
So exactly noon cannot run away. -/
theorem noon_decays {k x : Rat} (hk : 0 ≤ k) (hx : 0 ≤ x) :
    0 ≤ k * sat (1*x) ∧ k * sat (1*x) ≤ k * x := by
  have b := sat_bounds (y := 1*x) (by grind)
  exact ⟨Rat.mul_nonneg hk b.1, Rat.mul_le_mul_of_nonneg_left (by grind) hk⟩

/-- ASSUMPTION L2 (measured from the code, Claude, 2026-12-16): Feedback drive's knob at 0.55 gives
g = 0.25 * 16^0.55 = 1.1487..., which is at least 114/100. Feedback at 0.9 gives k = 9/10. -/
def gAtKnob055 : Rat := 114/100
/-- Just past noon, today's loop makes a quiet repeat louder on the next pass: it runs away. -/
theorem past_noon_grows : (9/10 : Rat) * sat (gAtKnob055 * (1/100)) > 1/100 := by decide +kernel

/-- Option A, rejected (design.md), kept because the comparison was made on it: k * Saturate(g*x) / max(g, 1): for every drive, level and sign, a pass is at most
k times the size of what went in, and never more than k. With k ≤ 0.98 the loop always decays. -/
theorem proposed_decays {k g x : Rat} (hk : 0 ≤ k) (hg : 1 ≤ g) (hx : 0 ≤ x) :
    0 ≤ k * sat (g*x) / g ∧ k * sat (g*x) / g ≤ k * x ∧ k * sat (g*x) / g ≤ k := by
  have hg0 : 0 < g := by grind
  have b := sat_bounds (Rat.mul_nonneg (Rat.le_of_lt hg0) hx)
  have hi : 0 < g⁻¹ := Rat.inv_pos.mpr hg0
  have hgi : g * g⁻¹ = 1 := Rat.mul_inv_cancel g (by grind)
  have hi1 : g⁻¹ ≤ 1 := by
    rcases @Rat.le_total g⁻¹ 1 with h | h
    · exact h
    · have := Rat.mul_le_mul_of_nonneg_left hg (Rat.le_of_lt hi); grind
  have u := Rat.mul_le_mul_of_nonneg_left b.2.1 hk
  have u1 := Rat.mul_le_mul_of_nonneg_left b.2.2 hk
  have n := Rat.mul_nonneg hk b.1
  rw [Rat.div_def]
  refine ⟨Rat.mul_nonneg n (Rat.le_of_lt hi), ?_, ?_⟩
  · have := Rat.mul_le_mul_of_nonneg_right u (Rat.le_of_lt hi)
    have e : k * (g * x) * g⁻¹ = k * x * (g * g⁻¹) := by grind
    rw [hgi, Rat.mul_one] at e
    grind
  · have := Rat.mul_le_mul_of_nonneg_right u1 (Rat.le_of_lt hi)
    have := Rat.mul_le_mul_of_nonneg_left hi1 hk
    grind

/-! ## The loop as built (design.md D1) -/

def clamp1 (y : Rat) : Rat := max (-1) (min 1 y)

theorem clamp1_bounds {y : Rat} (hy : 0 ≤ y) : 0 ≤ clamp1 y ∧ clamp1 y ≤ y := by
  unfold clamp1; grind

theorem clamp1_odd (y : Rat) : clamp1 (-y) = -clamp1 y := by
  unfold clamp1; grind

/-- The curve: Saturate with a share m of a hard clip blended in. -/
def bent (m y : Rat) : Rat := (1 - m) * sat y + m * clamp1 y

/-- For any share m in [0, 1], the bent curve never returns more than its input in size (for y ≥ 0; it is odd). -/
theorem bent_bounds {m y : Rat} (hm0 : 0 ≤ m) (hm1 : m ≤ 1) (hy : 0 ≤ y) : 0 ≤ bent m y ∧ bent m y ≤ y := by
  have s := sat_bounds hy
  have c := clamp1_bounds hy
  have a1 := Rat.mul_nonneg (by grind : (0:Rat) ≤ 1 - m) s.1
  have a2 := Rat.mul_nonneg hm0 c.1
  have b1 := Rat.mul_le_mul_of_nonneg_left s.2.1 (by grind : (0:Rat) ≤ 1 - m)
  have b2 := Rat.mul_le_mul_of_nonneg_left c.2 hm0
  unfold bent; constructor <;> grind

theorem bent_odd (m y : Rat) : bent m (-y) = -bent m y := by
  unfold bent; rw [sat_odd, clamp1_odd]; grind

/-- ASSUMPTION L3 (owner, 2026-12-16, design.md R1): the hard-clip share stops at one half. -/
def maxBend : Rat := 1/2

/-- The gain FeedbackLoopTerm applies above the centre: max(1, min(g, 0.98 / k)). -/
def capGain (k g : Rat) : Rat := max 1 (min g (49/50 / k))

/-- While Feedback alone sets k (so k ≤ 0.98), the capped gain times k is at most 0.98. -/
theorem cap_holds {k g : Rat} (hk : 0 < k) (hk1 : k ≤ 49/50) (hg : 1 ≤ g) : k * capGain k g ≤ 49/50 := by
  have hq : 1 ≤ 49/50 / k := by
    rcases @Rat.le_total 1 (49/50 / k) with h | h
    · exact h
    · have hc : 49/50 / k = 1 ∨ 49/50 / k < 1 := by grind
      rcases hc with e | l
      · grind
      · have := (Rat.div_lt_iff hk).mp l; grind
  have hm : min g (49/50 / k) ≤ 49/50 / k := by grind
  have hcap : capGain k g = min g (49/50 / k) := by unfold capGain; grind
  have hmul := Rat.mul_le_mul_of_nonneg_left hm (Rat.le_of_lt hk)
  have e : k * (49/50 / k) = 49/50 := by rw [Rat.mul_comm, Rat.div_mul_cancel (by grind)]
  rw [hcap]; grind

/-- Given L1 and L3: with Feedback drive above its centre and Feedback alone setting k (k ≤ 0.98), every pass of the
loop as built returns at most 0.98 times what went in, whatever the level, so the loop dies away once the input stops.
(For x ≤ 0 the same holds by bent_odd.) -/
theorem built_decays {k g m x : Rat} (hk : 0 < k) (hk1 : k ≤ 49/50) (hg : 1 ≤ g)
    (hm0 : 0 ≤ m) (hm1 : m ≤ maxBend) (hx : 0 ≤ x) :
    0 ≤ k * bent m (capGain k g * x) ∧ k * bent m (capGain k g * x) ≤ 49/50 * x := by
  have hc1 : 1 ≤ capGain k g := by unfold capGain; grind
  have hy : 0 ≤ capGain k g * x := Rat.mul_nonneg (by grind) hx
  have b := bent_bounds (m := m) hm0 (by unfold maxBend at hm1; grind) hy
  have cap := cap_holds hk hk1 hg
  have u := Rat.mul_le_mul_of_nonneg_left b.2 (Rat.le_of_lt hk)
  have v := Rat.mul_le_mul_of_nonneg_right cap hx
  have e : k * (capGain k g * x) = (k * capGain k g) * x := by grind
  exact ⟨Rat.mul_nonneg (Rat.le_of_lt hk) b.1, by grind⟩

/-- The term never exceeds k in size, so the line stays within |input| + k (Saturate's and the clamp's ceiling). -/
theorem built_bounded {k m y : Rat} (hk : 0 ≤ k) (hm0 : 0 ≤ m) (hm1 : m ≤ 1) (hy : 0 ≤ y) :
    k * bent m y ≤ k := by
  have s := sat_bounds hy
  have c : clamp1 y ≤ 1 := by unfold clamp1; grind
  have b1 := Rat.mul_le_mul_of_nonneg_left s.2.2 (by grind : (0:Rat) ≤ 1 - m)
  have b2 := Rat.mul_le_mul_of_nonneg_left c hm0
  have hb : bent m y ≤ 1 := by unfold bent; grind
  have := Rat.mul_le_mul_of_nonneg_left hb hk
  grind

end FbLoop
