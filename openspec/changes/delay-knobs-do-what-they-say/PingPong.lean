/- Design D5, core library only, exact rationals. -/

/-- The loop limit (requirement "Feedback drive cannot make the Delay loop sustain itself"). -/
def c : Rat := 98 / 100

/-- JUDGMENT (design D5): Shift's blend returns at most t = cos a + sin a times its largest
    input, and the engine limits the loop term's gain so that, with t counted, it is A <= c. -/
def ShiftCountedGain (A : Rat) : Prop := 0 ≤ A ∧ A ≤ c

/-- JUDGMENT (design D5): reverse, tone and Crush never return more than their largest input,
    so the delayed magnitudes L, R are bounded by what the lines held. -/
def StagesNeverExpand (L R m : Rat) : Prop := 0 ≤ L ∧ L ≤ c * m ∧ 0 ≤ R ∧ R ≤ m

theorem mulr {a b x : Rat} (h : a ≤ b) (hx : 0 ≤ x) : a * x ≤ b * x :=
  Rat.mul_le_mul_of_nonneg_right h hx

theorem mull {a b x : Rat} (h : a ≤ b) (hx : 0 ≤ x) : x * a ≤ x * b :=
  Rat.mul_le_mul_of_nonneg_left h hx

theorem pass_shrinks (q A k L R m : Rat) (hq0 : 0 ≤ q) (hq1 : q ≤ 1)
    (hA : ShiftCountedGain A) (_hk0 : 0 ≤ k) (hk : k ≤ c)
    (hS : StagesNeverExpand L R m) :
    (1 - q) * A * L + q * k * A * R ≤ c * (c * m) ∧
    q * L + (1 - q) * A * R ≤ c * m := by
  obtain ⟨hA0, hA1⟩ := hA
  obtain ⟨hL0, hL, hR0, hR⟩ := hS
  have hc : (0 : Rat) ≤ c := by unfold c; grind
  have hp : 0 ≤ 1 - q := by grind
  have hAL : A * L ≤ c * (c * m) := Rat.le_trans (mulr hA1 hL0) (mull hL hc)
  have hAR : A * R ≤ c * m := Rat.le_trans (mulr hA1 hR0) (mull hR hc)
  have hAR0 : 0 ≤ A * R := Rat.mul_nonneg hA0 hR0
  have hkAR : k * (A * R) ≤ c * (c * m) := Rat.le_trans (mulr hk hAR0) (mull hAR hc)
  have a1 := mull hAL hp
  have a2 := mull hkAR hq0
  have b1 := mull hL hq0
  have b2 := mull hAR hp
  constructor <;> grind

#print axioms pass_shrinks
