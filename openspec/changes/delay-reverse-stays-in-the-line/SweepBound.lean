/-! Model of StereoDelay::ApplyReverse / DelayReverser (Delay.hpp).
Judgments (named hypotheses of the theorem):
 * W, f held fixed; 2 <= W; 0 < f; 2f <= W      (steady settings; f = min(F, W/2))
 * m = calls a fade lasts (counting the call fadeGain reaches 1, not the arming call);
   1 <= m and m <= f + 9/8  (abstracts float accumulation of 1/f; float32 sweeps found m - f at
   most 1.055, at sample rates the app does not run at; at most 1 at 44.1/48/88.2/96/176.4/192 kHz)
 The fadeGain float is replaced by a call counter k: the fade ends on the call
 where k reaches m. -/

structure S where
  age : Rat
  elapsed : Rat
  fadeAge : Rat
  k : Nat
  fading : Bool

def reset : S := ⟨-1, 0, 0, 0, false⟩

/-- One call of ApplyReverse (state update). -/
def step (W f : Rat) (m : Nat) (s : S) : S :=
  if s.fading then
    if m ≤ s.k + 1 then ⟨s.fadeAge + 2, f, s.fadeAge + 2, 0, false⟩
    else ⟨s.age + 2, s.elapsed + 1, s.fadeAge + 2, s.k + 1, true⟩
  else if W - f ≤ s.elapsed + 1 then ⟨s.age + 2, s.elapsed + 1, 1, 0, true⟩
  else ⟨s.age + 2, s.elapsed + 1, s.fadeAge, s.k, false⟩

/-- The ages read on the call that starts in state s: age+2, and fadeAge+2 if fading. -/
def readsOK (B : Rat) (s : S) : Prop :=
  s.age + 2 ≤ B ∧ (s.fading = true → s.fadeAge + 2 ≤ B)

/-- Reachable-state invariant. -/
def RInv (W f : Rat) (m : Nat) (s : S) : Prop :=
  s.age ≤ 2 * s.elapsed + 13/4 ∧
  (if s.fading then
     s.elapsed ≤ W - f + 1 + (s.k : Rat) ∧ s.k < m ∧ s.fadeAge = 1 + 2 * (s.k : Rat)
   else s.elapsed ≤ W - f)

theorem inv_reset (W f : Rat) (m : Nat) (hW : 2 ≤ W) (_hf : 0 < f) (hf2 : 2 * f ≤ W) (_hm1 : 1 ≤ m) :
    RInv W f m reset := by
  simp only [RInv, reset]
  simp
  grind

theorem step_ok (W f : Rat) (m : Nat) (hW : 2 ≤ W) (hf : 0 < f) (hf2 : 2 * f ≤ W)
    (hm1 : 1 ≤ m) (hm : (m : Rat) ≤ f + 9/8) (s : S) (h : RInv W f m s) :
    RInv W f m (step W f m s) ∧ readsOK (2 * W + 15/2) s := by
  obtain ⟨s1, s2, s3, s4, s5⟩ := s
  simp only [RInv, step, readsOK] at *
  have hm1' : (1 : Rat) ≤ (m : Rat) := by exact_mod_cast hm1
  cases s5
  · simp at h ⊢
    split <;> simp <;> grind
  · simp at h ⊢
    obtain ⟨h1, h2, h3, h4⟩ := h
    have h5 : ((s4 : Nat) : Rat) + 1 ≤ (m : Rat) := by exact_mod_cast h3
    split
    · have : m = s4 + 1 := by omega
      have h6 : (m : Rat) = (s4 : Rat) + 1 := by exact_mod_cast this
      simp
      grind
    · have h7 : ((s4 + 1 : Nat) : Rat) = (s4 : Rat) + 1 := by push_cast; rfl
      have h8 : s4 + 1 < m := by omega
      simp [h7, h8]
      grind

/-- Bounded runs: state after n calls from Reset. -/
def run (W f : Rat) (m : Nat) : Nat → S
  | 0 => reset
  | n + 1 => step W f m (run W f m n)

theorem run_inv (W f : Rat) (m : Nat) (hW : 2 ≤ W) (hf : 0 < f) (hf2 : 2 * f ≤ W)
    (hm1 : 1 ≤ m) (hm : (m : Rat) ≤ f + 9/8) (n : Nat) : RInv W f m (run W f m n) := by
  induction n with
  | zero => exact inv_reset W f m hW hf hf2 hm1
  | succ n ih => exact (step_ok W f m hW hf hf2 hm1 hm _ ih).1

/-- Given steady W,f (2<=W, 0<f, 2f<=W) and fade length m with 1<=m<=f+1,
every age read on every call from Reset (age, and fadeAge while fading, before the
spread) is at most 2W+15/2. Call n+1 reads run n's age+2 / fadeAge+2. -/
theorem read_bound (W f : Rat) (m : Nat) (hW : 2 ≤ W) (hf : 0 < f) (hf2 : 2 * f ≤ W)
    (hm1 : 1 ≤ m) (hm : (m : Rat) ≤ f + 9/8) (n : Nat) :
    readsOK (2 * W + 15/2) (run W f m n) :=
  (step_ok W f m hW hf hf2 hm1 hm _ (run_inv W f m hW hf hf2 hm1 hm n)).2

/-- The right channel reads `s` samples older (s = timeR - timeL, in samples). Process() keeps
timeL and timeR within the forward reach C, so W + s <= C. The line serves ages up to
lineLength - kReverseEdgeSamples = 2C + kReverseOvershootSamples = 2C + 8 (LineLengthForSampleRate),
and every steady read, offset included, stays at or below it. -/
theorem line_bound (W f s C : Rat) (m : Nat) (hW : 2 ≤ W) (hf : 0 < f) (hf2 : 2 * f ≤ W)
    (hm1 : 1 ≤ m) (hm : (m : Rat) ≤ f + 9/8) (hs : 0 ≤ s) (hR : W + s ≤ C) (n : Nat) :
    (run W f m n).age + 2 + s ≤ 2 * C + 8 ∧
    ((run W f m n).fading = true → (run W f m n).fadeAge + 2 + s ≤ 2 * C + 8) := by
  obtain ⟨h1, h2⟩ := read_bound W f m hW hf hf2 hm1 hm n
  refine ⟨by grind, fun hfd => by have := h2 hfd; grind⟩

#print axioms read_bound
#print axioms line_bound
