## ADDED Requirements

### Requirement: Reverse blend reads only audio the line still holds, with left and right together

Reverse blend's backward read SHALL never read past the oldest audio the delay line holds, at any Delay time, Stereo
width or change of either. One backward sweep SHALL serve both channels, the right channel reading it older by its width
offset, so that with Stereo width at 0 both channels read the same audio however width was set before. Each reversed
chunk SHALL be one Delay time long, at every Delay time up to the longest.

#### Scenario: The backward read stays inside the line

- **WHEN** a slow ramp feeds the delay with Reverse blend at full and Feedback at 0, at Delay times of 0.5, 0.99, 1.01,
  1.5 and 2 s, with Stereo width at 0 and at its top
- **THEN** the age of the audio either channel reads changes by less than half the line's length, where a read that wraps moves by nearly all of it from one sample
  to the next
- Check: `app/FroggersDspParityTests.cpp`, `delay_reverse_read_never_runs_off_the_end_of_the_line`.

#### Scenario: Quick knob moves do not wrap the read

- **WHEN** the same ramp feeds the delay at full Reverse and, 1.9 s into a 2 s sweep, Delay time drops to 1 s and Stereo
  width goes to its top; and, separately, while Delay time and Stereo width each take a random walk, jumping to a random
  point of their travel every half second
- **THEN** the age read by either channel changes by less than half the line's length, where a read that wraps moves by nearly all of it from one sample to the next
- Check: `app/FroggersDspParityTests.cpp`, `delay_reverse_read_stays_inside_the_line_while_time_and_width_move`.

#### Scenario: A reversed chunk is one Delay time long

- **WHEN** a slow ramp feeds the delay at full Reverse with Feedback at 0, at 48 and 192 kHz, at Delay times of 1 s and
  2 s with Stereo width at 0, and 1.5 s with Stereo width at its top
- **THEN** the oldest audio the left channel reads is twice the Delay time old, less at most four crossfades (5 ms each)
- **AND** no read the sweep makes, with the right channel's offset added, is older than the line serves less
  `kReverseEdgeSamples`, so none is held at that limit
- **AND** at every sample, crossfades included, the right channel reads audio older than the left by its width offset,
  within 2 samples
- Check: `app/FroggersDspParityTests.cpp`, `delay_reverse_chunk_is_one_full_delay_time_up_to_the_longest`.

#### Scenario: Clearing the line or changing the rate restarts the sweep

- **WHEN** full Reverse has run for half a second at 192 kHz with a Delay time of 2 s, and the line is then cleared, or
  the rate changed to 48 kHz
- **THEN** the sweep's state equals a fresh one's
- Check: `app/FroggersDspParityTests.cpp`, `delay_reverse_sweep_restarts_when_the_line_is_cleared_or_the_rate_changes`.

#### Scenario: Left and right come back together

- **WHEN** a mono input feeds the delay at full Reverse with Feedback at 0, at Delay times of 0.1, 0.4 and 1.5 s, and
  Stereo width is raised for two seconds and returned to 0
- **THEN** from three seconds later the two channels are identical
- Check: `app/FroggersDspParityTests.cpp`, `delay_reverse_keeps_left_and_right_together_after_width_returns_to_zero`.
