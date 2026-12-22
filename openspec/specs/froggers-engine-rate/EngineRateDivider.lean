/-
The engine-rate divider for task 1b.3 (R24 to R26 in proposal.md).

Above 48 kHz the engine runs at the device rate divided by `divider rate`:
the smallest power of two that brings the rate to 48 kHz or below. Powers
of two keep the converter a cascade of halfband stages.

Proved here, for every whole-number rate:
- the divider is a power of two, at least 1;
- the reduced rate fits: rate ≤ 48000 * divider;
- it is the smallest that fits: the divider is 1, or half of it does not fit;
- rates of 48 kHz and below are left alone (divider 1).

Core Lean only. Check with: lean EngineRateDivider.lean
-/

def kEngineCeilingHz : Nat := 48000

/-- Doubles `n` until `rate ≤ 48000 * n`, for at most `fuel` steps. -/
def pick (rate : Nat) : Nat → Nat → Nat
  | 0, n => n
  | fuel + 1, n => if rate ≤ kEngineCeilingHz * n then n else pick rate fuel (2 * n)

def divider (rate : Nat) : Nat := pick rate (rate + 1) 1

theorem pick_pow2 (rate : Nat) :
    ∀ (fuel n : Nat), (∃ k, n = 2 ^ k) → ∃ k, pick rate fuel n = 2 ^ k := by
  intro fuel
  induction fuel with
  | zero => intro n h; simpa [pick] using h
  | succ fuel ih =>
    intro n ⟨k, hk⟩
    unfold pick
    split
    · exact ⟨k, hk⟩
    · apply ih
      exact ⟨k + 1, by rw [hk, Nat.pow_succ, Nat.mul_comm]⟩

theorem pick_fits (rate : Nat) :
    ∀ (fuel n : Nat), rate ≤ kEngineCeilingHz * (n * 2 ^ fuel) →
      rate ≤ kEngineCeilingHz * pick rate fuel n := by
  intro fuel
  induction fuel with
  | zero => intro n h; simpa [pick] using h
  | succ fuel ih =>
    intro n h
    unfold pick
    split
    · assumption
    · apply ih
      have e : n * 2 ^ (fuel + 1) = 2 * n * 2 ^ fuel := by
        rw [Nat.pow_succ, Nat.mul_comm 2 n, Nat.mul_assoc, Nat.mul_comm (2 ^ fuel) 2]
      rw [← e]; exact h

theorem pick_least (rate : Nat) :
    ∀ (fuel n : Nat), (n = 1 ∨ kEngineCeilingHz * (n / 2) < rate) →
      (pick rate fuel n = 1 ∨ kEngineCeilingHz * (pick rate fuel n / 2) < rate) := by
  intro fuel
  induction fuel with
  | zero => intro n h; simpa [pick] using h
  | succ fuel ih =>
    intro n h
    unfold pick
    split
    · exact h
    · rename_i hn
      apply ih
      right
      have : 2 * n / 2 = n := by omega
      rw [this]; omega

theorem lt_two_pow' : ∀ m : Nat, m < 2 ^ m := by
  intro m
  induction m with
  | zero => decide
  | succ m ih => rw [Nat.pow_succ]; omega

/-- The divider is a power of two. -/
theorem divider_pow2 (rate : Nat) : ∃ k, divider rate = 2 ^ k :=
  pick_pow2 rate (rate + 1) 1 ⟨0, rfl⟩

/-- The reduced rate is at most 48 kHz. -/
theorem divider_fits (rate : Nat) : rate ≤ kEngineCeilingHz * divider rate := by
  apply pick_fits
  have := lt_two_pow' (rate + 1)
  unfold kEngineCeilingHz
  omega

/-- No smaller power of two fits. -/
theorem divider_least (rate : Nat) :
    divider rate = 1 ∨ kEngineCeilingHz * (divider rate / 2) < rate :=
  pick_least rate (rate + 1) 1 (Or.inl rfl)

/-- 48 kHz and below run as today. -/
theorem divider_identity (rate : Nat) (h : rate ≤ kEngineCeilingHz) : divider rate = 1 := by
  unfold divider
  simp [pick, h]

example : divider 44100 = 1 := by decide
example : divider 48000 = 1 := by decide
example : divider 88200 = 2 := by decide
example : divider 96000 = 2 := by decide
example : divider 176400 = 4 := by decide
example : divider 192000 = 4 := by decide
example : divider 384000 = 8 := by decide
