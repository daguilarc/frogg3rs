## ADDED Requirements

### Requirement: A knob's jump does not reach the sound in one sample
Every page knob SHALL be smoothed between Fuego and the sound, on every build. In the browser the smoothing SHALL be the
hardware's: a one-pole at 1000 Hz at any sample rate, applied after Fuego. It SHALL start at the knob's own value and SHALL
settle on it exactly. On the desktop and in the plugin it is the bridge that `engine-rates` defines.

#### Scenario: A knob jumps in the browser
- **WHEN** a knob jumps with Crunchy raised, at 44.1, 48, 96 and 192 kHz
- **THEN** what the sound reads follows a 1000 Hz one-pole between the two values Fuego gives, and lands exactly
- Check: `app/FroggersParameterModelTests.cpp`, `knob_smoothing_follows_the_hardwares_curve_after_fuego_at_every_rate`.

#### Scenario: A random source modulates a knob in the running app
- **WHEN** a Random S&H source modulates a knob at full depth, at the desktop's rate or the browser's
- **THEN** no sample moves the knob by as much as a third of its jump, and Comb delay moves by under 5 samples per sample
- Check: `app/FroggersAudioRoutingTests.cpp`, `a_jumping_modulation_source_never_moves_a_knob_in_one_sample`.

### Requirement: Comb delay glides
The Filter page's Comb delay SHALL glide to a new time over about 20 ms, on every build, so that turning or modulating it
bends the pitch and does not cut the sound.

#### Scenario: Comb delay jumps under a tone
- **WHEN** the knob jumps under a steady tone, anywhere on its travel, at 48 and 192 kHz
- **THEN** the line is read no more than six times as fast as the tone went in, and the new time is reached
- Check: `app/FroggersDspParityTests.cpp`, `comb_delay_glides_to_a_new_time_without_a_jump_in_the_sound`.

#### Scenario: The device's rate rises
- **WHEN** Comb delay is at its longest and the engine moves from 192 to 384 kHz, where that time no longer fits the line
- **THEN** the read stays inside the line and a steady tone comes out whole
- Check: `app/FroggersDspParityTests.cpp`, `comb_delay_glides_to_a_new_time_without_a_jump_in_the_sound`.

### Requirement: Tilt colours the reverb tail only
The Reverb page's Tilt SHALL act on the tail and SHALL NOT change the dry sound. The page's limiter SHALL still bound
the sum of the two.

#### Scenario: Tilt with Send closed, and on a tail alone
- **WHEN** Tilt is at either end with Send closed, and then on a tail whose input has stopped
- **THEN** the first equals the output at Tilt's center sample for sample, and the second is darker at one end and brighter at the other
- Check: `app/FroggersDspParityTests.cpp`, `reverb_tilt_colours_the_tail_and_leaves_the_dry_sound_alone`; the limiter's bound is `reverb_tilt_never_raises_the_post_limiter_peak_above_the_stage_ceiling`.
