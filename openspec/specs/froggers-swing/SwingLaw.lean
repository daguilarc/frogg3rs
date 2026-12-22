/-! The swing law: which clock position the envelopes and stepped random sources read.

Positions are in quarter notes. `x` is the clock position inside a pair of quarter notes, so
`0 <= x < 2`, and `d` is Swing as a fraction of a quarter note, so `0 <= d <= 1/2`.
Core library only, exact rationals; the engine computes the same expressions in `double`.

Judgments, ruled by Diego on 2026-12-19:
 * `beatTwoAt`: Swing delays the second quarter note of each pair, not the eighths between (R4).
 * `maxSwing`: the slider's top is half a quarter note (R5). -/

def maxSwing : Rat := 1/2

/-- The clock position at which the second beat of a pair sounds. -/
def beatTwoAt (d : Rat) : Rat := 1 + d

/-- The position read in place of `x`. -/
def swung (d x : Rat) : Rat :=
  if x < beatTwoAt d then x / (1 + d) else 1 + (x - (1 + d)) / (1 - d)

/-- The whole position: pair `n`, `x` into it, with the Swing that pair started with. -/
def position (n : Int) (d x : Rat) : Rat := 2 * (n : Rat) + swung d x

/-- At 0 the law returns the clock position itself. -/
theorem swung_zero (x : Rat) : swung 0 x = x := by
  unfold swung beatTwoAt; split <;> grind

/-- A pair starts where the clock's pair starts. -/
theorem swung_start (d : Rat) (_h0 : 0 ≤ d) : swung d 0 = 0 := by
  unfold swung beatTwoAt; split <;> grind

/-- A pair ends where the clock's pair ends, so the tempo over whole pairs is unchanged. -/
theorem swung_end (d : Rat) (_h0 : 0 ≤ d) (h1 : d ≤ maxSwing) : swung d 2 = 2 := by
  unfold maxSwing at h1
  unfold swung beatTwoAt; split <;> grind

/-- The second beat sounds exactly `d` late. -/
theorem swung_beat_two (d : Rat) : swung d (beatTwoAt d) = 1 := by
  unfold swung beatTwoAt; split <;> grind

/-- The position only moves forward, so no beat is doubled or skipped inside a pair. -/
theorem swung_strictMono (d x y : Rat) (h0 : 0 ≤ d) (h1 : d ≤ maxSwing) (hxy : x < y) :
    swung d x < swung d y := by
  unfold maxSwing at h1
  have ha : (0 : Rat) < 1 + d := by grind
  have hb : (0 : Rat) < 1 - d := by grind
  have below (z : Rat) (hz : z < 1 + d) : z / (1 + d) < 1 := by
    rw [Rat.div_lt_iff ha]; grind
  have above (z : Rat) (hz : ¬ z < 1 + d) : 0 ≤ (z - (1 + d)) / (1 - d) := by
    refine Rat.not_lt.mp fun h => ?_
    rw [Rat.div_lt_iff hb] at h; grind
  unfold swung beatTwoAt
  split <;> split
  · rw [Rat.div_lt_iff ha, Rat.div_mul_cancel (by grind)]; exact hxy
  · have := below x ‹_›; have := above y ‹_›; grind
  · grind
  · have : (x - (1 + d)) / (1 - d) < (y - (1 + d)) / (1 - d) := by
      rw [Rat.div_lt_iff hb, Rat.div_mul_cancel (by grind)]; grind
    grind

/-- Inside a pair the position stays inside that pair. -/
theorem swung_mem (d x : Rat) (h0 : 0 ≤ d) (h1 : d ≤ maxSwing) (hx0 : 0 ≤ x) (hx2 : x < 2) :
    0 ≤ swung d x ∧ swung d x < 2 := by
  constructor
  · by_cases h : x = 0
    · subst h; rw [swung_start d h0]; grind
    · have := swung_strictMono d 0 x h0 h1 (by grind)
      rw [swung_start d h0] at this; grind
  · have := swung_strictMono d x 2 h0 h1 hx2
    rwa [swung_end d h0 h1] at this

/-- Given Swing held for a whole pair, the position moves forward from any pair to any later
one whatever Swing each has, so moving the slider cannot repeat a beat. -/
theorem position_lt_across_pairs (n m : Int) (d e x y : Rat) (hnm : n < m)
    (hd0 : 0 ≤ d) (hd1 : d ≤ maxSwing) (he0 : 0 ≤ e) (he1 : e ≤ maxSwing)
    (hx0 : 0 ≤ x) (hx2 : x < 2) (hy0 : 0 ≤ y) (hy2 : y < 2) :
    position n d x < position m e y := by
  have hx := (swung_mem d x hd0 hd1 hx0 hx2).2
  have hy := (swung_mem e y he0 he1 hy0 hy2).1
  have hn : (n : Rat) + 1 ≤ (m : Rat) := by exact_mod_cast hnm
  unfold position; grind

/-- Why the hold is needed: raising Swing from 0 to the top at `x = 5/4` moves the position back
over the second beat, which would sound it twice. -/
theorem midpair_change_repeats_a_beat : swung 0 (5/4) ≥ 1 ∧ swung maxSwing (5/4) < 1 := by
  unfold swung beatTwoAt maxSwing; constructor <;> grind

#print axioms position_lt_across_pairs
