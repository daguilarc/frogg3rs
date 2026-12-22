/-
When a take stops being a plain WAV (proposal.md, "How it works"; R2, P3).

`app/FroggersTakeRecorder.hpp` writes every desktop take with an 80-byte
header that leaves room for RF64's `ds64` chunk. A take is a plain WAV while
the two 32-bit size fields a plain WAV would hold, the RIFF size and the data
size, fit; past that, the header is RF64 with 0xFFFFFFFF in both and the true
sizes in `ds64`. `WavNeedsRf64` is that test; this file models it over the
natural numbers, for every frame count.

Judgments the proofs depend on, each its own definition:
- `fieldMax`: a 32-bit size field holds 0 to 0xFFFFFFFF, the RIFF format.
- `headerOverhead`: 72, the bytes the RIFF size counts besides the data in
  the 80-byte header (everything after the 8 bytes of `RIFF` and the size).
  The layout is EBU Tech 3306's, with `ds64` directly after `WAVE`.
- `frameBytes`: 4, two channels of 16-bit samples (R2, P1: record in stereo).

Proved here: whenever a take stays plain, both size fields it writes fit
and the file's sizes agree with its bytes; whenever it does not, a plain
header would have wrapped one of them; the switch sits exactly between the
largest plain take and the next frame; and the take of 2^30 + 7 frames the
spec names is RF64.

Check with: lake env lean <this file>, from External/Sheaf/projects/synth.
-/

def fieldMax : Nat := 4294967295
def headerOverhead : Nat := 72
def frameBytes : Nat := 4

def dataBytes (frames : Nat) : Nat := frameBytes * frames
/-- The RIFF size field's true value: the file's length less its first 8 bytes. -/
def riffBytes (frames : Nat) : Nat := headerOverhead + dataBytes frames

/-- `WavNeedsRf64`: the RIFF size would not fit 32 bits. -/
def needsRf64 (frames : Nat) : Bool := decide (fieldMax < riffBytes frames)

theorem plain_fields_fit (frames : Nat) (h : needsRf64 frames = false) :
    riffBytes frames ≤ fieldMax ∧ dataBytes frames ≤ fieldMax := by
  simp only [needsRf64, decide_eq_false_iff_not, Nat.not_lt, riffBytes, dataBytes, headerOverhead,
    frameBytes, fieldMax] at h ⊢
  omega

theorem rf64_means_plain_would_wrap (frames : Nat) (h : needsRf64 frames = true) :
    fieldMax < riffBytes frames := by
  simpa [needsRf64] using h

def largestPlainFrames : Nat := (fieldMax - headerOverhead) / frameBytes

theorem the_switch_sits_at_the_wrap :
    needsRf64 largestPlainFrames = false ∧ needsRf64 (largestPlainFrames + 1) = true := by
  decide

theorem a_take_of_two_to_the_30_plus_7_frames_is_rf64 :
    needsRf64 (2 ^ 30 + 7) = true := by
  decide
