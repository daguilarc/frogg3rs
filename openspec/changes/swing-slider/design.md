# Design

## The swing law

Let `d` be Swing from 0 to 0.5, and `x` the clock position within a pair of quarter notes, from 0 to 2. The position the envelopes and stepped sources read is:

- `x / (1 + d)` while `x < 1 + d`
- `1 + (x - 1 - d) / (1 - d)` after that

So the first beat of each pair is on time, the second arrives `d` beats late, and the pair's length does not change. Over any whole number of pairs the tempo is exactly the BPM.

- Long to short is `(1 + d) : (1 - d)`: 1:1 at 0%, 2:1 at 33.3%, 3:1 at 50%.
- The position always moves forward, so no beat is skipped or doubled.
- At 0 the clock position is used directly, not computed, so output is bit-identical to today's.
- A new value takes effect at the start of the next pair, because applying it mid-pair could step the position backwards and trigger a beat twice. The slider and its label move at once. At 30 BPM that wait is up to 4 seconds.

## What it affects

| Reader | Swings? |
|---|---|
| Envelope gate (open for the first half of each quarter) | Yes; long beats hold open longer |
| Random S&H 1, 2, 3 | Yes |
| Random S&H 4, 5 (every two and four quarters) | Unmoved, since they step where pairs begin |
| Random S&H 6 (smooth) | No |
| Loop playback and beat counts | No; a swung rate would wobble their pitch |
| Outgoing MIDI clock | No |

With `loop-page`, the tempo is bent first and swing applied to the result.

Pairs are counted from where the transport started. In a DAW started partway through a bar, the late beat may be the bar's first or third.

## Controls

The slider uses the BPM slider's shared labelled form and width. The transport row needs 64 px when Record's notice shows, and six equal rows would leave 54 px in a 640x480 window, so the room comes from the scope and from empty space around the scene buttons. On a phone each row is exactly as tall as what it holds and the scope takes the rest; the block is as tall as the buttons beside it need. Its range is stated once and read by the slider, the label and the controller catalog. A shifted detent moves it 1%, stopping at each end.
