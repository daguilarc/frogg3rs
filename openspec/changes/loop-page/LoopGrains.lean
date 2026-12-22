/-
Crispy grains on a LooP column (design.md, "Crispy on a loop"; R4, R9,
R14, R15).

The recording is 256 steps. Crispy sets `k` scrambled bits, 2..8; the
loop is cut into G = 2^(k-1) grains of S = 256 / G steps. Grain `n`
starts at `scr k c (arg k n)` and has loudness `1 - scr k c (51 n mod 2^k)
/ 255` times the Loop knob, where `c` is the column, 0..3.

Judgments the proofs depend on, each its own definition:
- `scr`: the instrument's Crispy function at k bits on an integer step,
  keyed by the column as its row. It is an integer transcription of
  `Fuegoize` in `app/dsp/Fuegoize.hpp`; `FroggersLoopTests.cpp` checks that
  `LoopScramble`, which calls `Fuegoize` itself, equals it at every input.
  Using it for grains is R4 and R15 (Diego, 2026-12-19).
- `arg`: a grain aimed at its own place, moved on one step per pass
  (design.md, approved with R15).

Proved here, for every k from 2 to 8, every column and every first grain:
- `scr` is a permutation of 0..255 (decided at each of the 28 settings);
- any 256 consecutive grains start at 256 different steps;
- loudness is between silent and the knob.

Core Lean only. Check with: lean LoopGrains.lean
-/

def scr (k c x : Nat) : Nat :=
  let mask := 2 ^ k - 1
  let l0 := x &&& mask
  let l1 := l0 ^^^ ((l0 <<< 3) &&& mask)
  let l2 := l1 ^^^ ((l1 >>> 5) &&& mask)
  let l3 := l2 ^^^ ((l2 <<< 1) &&& mask)
  let sh := 1 + c % (mask + 1)
  let l4 := l3 ^^^ ((l3 >>> sh) &&& mask)
  (x - (x &&& mask)) + l4

def arg (k n : Nat) : Nat :=
  let g := 2 ^ (k - 1)
  let s := 256 / g
  (n % g) * s + (n / g) % s

/-- The inverse of `scr` at one setting, packed 8 bits per step into one
    number: step `y`'s slot holds the `x` with `scr x = y`. -/
def table (k c : Nat) : Nat :=
  (List.range 256).foldl (fun t x => t ||| (x <<< (8 * scr k c x))) 0

def look (t y : Nat) : Nat := (t >>> (8 * y)) % 256

/-- `scr` at one setting maps 0..255 into 0..255, and looking each output
    up in the table gives back its input, so no two inputs share an output. -/
def isPerm (k c : Nat) : Bool :=
  let t := table k c
  (List.range 256).all fun x => scr k c x < 256 && look t (scr k c x) == x

theorem scr_perm_all : ∀ k, 2 ≤ k → k ≤ 8 → ∀ c, c < 4 → isPerm k c = true := by
  intro k hk1 hk2 c hc
  have : k = 2 ∨ k = 3 ∨ k = 4 ∨ k = 5 ∨ k = 6 ∨ k = 7 ∨ k = 8 := by omega
  have hc' : c = 0 ∨ c = 1 ∨ c = 2 ∨ c = 3 := by omega
  rcases this with rfl | rfl | rfl | rfl | rfl | rfl | rfl <;>
    rcases hc' with rfl | rfl | rfl | rfl <;> decide +kernel

theorem perm_at (k c x : Nat) (h : isPerm k c = true) (hx : x < 256) :
    scr k c x < 256 ∧ look (table k c) (scr k c x) = x := by
  unfold isPerm at h
  simp only [List.all_eq_true, List.mem_range, Bool.and_eq_true, decide_eq_true_eq, beq_iff_eq] at h
  exact h x hx

theorem scr_lt (k c x : Nat) (h : isPerm k c = true) (hx : x < 256) : scr k c x < 256 :=
  (perm_at k c x h hx).1

theorem scr_inj (k c x y : Nat) (h : isPerm k c = true) (hx : x < 256) (hy : y < 256)
    (he : scr k c x = scr k c y) : x = y := by
  have h1 := (perm_at k c x h hx).2
  have h2 := (perm_at k c y h hy).2
  rw [he] at h1
  omega

/-- Any 256 consecutive grain numbers fall on 256 different residues. -/
theorem arg_period (k n : Nat) (hk1 : 2 ≤ k) (hk2 : k ≤ 8) : arg k n = arg k (n % 256) := by
  have : k = 2 ∨ k = 3 ∨ k = 4 ∨ k = 5 ∨ k = 6 ∨ k = 7 ∨ k = 8 := by omega
  rcases this with rfl | rfl | rfl | rfl | rfl | rfl | rfl <;> simp only [arg] <;> omega

theorem arg_inj (k n m : Nat) (hk1 : 2 ≤ k) (hk2 : k ≤ 8) (_hn : n < 256) (_hm : m < 256)
    (he : arg k n = arg k m) : n = m := by
  have : k = 2 ∨ k = 3 ∨ k = 4 ∨ k = 5 ∨ k = 6 ∨ k = 7 ∨ k = 8 := by omega
  rcases this with rfl | rfl | rfl | rfl | rfl | rfl | rfl <;> simp only [arg] at he <;> omega

theorem arg_lt (k n : Nat) (hk1 : 2 ≤ k) (hk2 : k ≤ 8) (_hn : n < 256) : arg k n < 256 := by
  have : k = 2 ∨ k = 3 ∨ k = 4 ∨ k = 5 ∨ k = 6 ∨ k = 7 ∨ k = 8 := by omega
  rcases this with rfl | rfl | rfl | rfl | rfl | rfl | rfl <;> simp only [arg] <;> omega

/-- Given the scramble and the aim above: over any 256 consecutive grains,
    every step of the recording is a start exactly once (no two grains in
    the window share a start). -/
theorem every_step_a_start_once (k c first n m : Nat) (hk1 : 2 ≤ k) (hk2 : k ≤ 8) (hc : c < 4)
    (hn1 : first ≤ n) (hn2 : n < first + 256) (hm1 : first ≤ m) (hm2 : m < first + 256)
    (he : scr k c (arg k n) = scr k c (arg k m)) : n = m := by
  have hp := scr_perm_all k hk1 hk2 c hc
  rw [arg_period k n hk1 hk2, arg_period k m hk1 hk2] at he
  have h1 := scr_inj k c _ _ hp (arg_lt k _ hk1 hk2 (Nat.mod_lt _ (by decide)))
    (arg_lt k _ hk1 hk2 (Nat.mod_lt _ (by decide))) he
  have h2 := arg_inj k _ _ hk1 hk2 (Nat.mod_lt _ (by decide)) (Nat.mod_lt _ (by decide)) h1
  omega

/-- Loudness in 255ths of the knob: 255 - scr(...). It never exceeds the
    knob (255) and never goes below silent (0). -/
def loudness255 (k c n : Nat) : Nat := 255 - scr k c ((51 * n) % 2 ^ k)

theorem loudness_bounded (k c n : Nat) (hk1 : 2 ≤ k) (hk2 : k ≤ 8) (hc : c < 4) :
    loudness255 k c n ≤ 255 ∧ scr k c ((51 * n) % 2 ^ k) ≤ 255 := by
  have hp := scr_perm_all k hk1 hk2 c hc
  have hpow : 2 ^ k ≤ 256 := by
    have : k = 2 ∨ k = 3 ∨ k = 4 ∨ k = 5 ∨ k = 6 ∨ k = 7 ∨ k = 8 := by omega
    rcases this with rfl | rfl | rfl | rfl | rfl | rfl | rfl <;> decide
  have hx : (51 * n) % 2 ^ k < 256 := Nat.lt_of_lt_of_le (Nat.mod_lt _ (Nat.two_pow_pos k)) hpow
  have := scr_lt k c _ hp hx
  unfold loudness255
  omega
