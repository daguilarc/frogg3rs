## MODIFIED Requirements

### Requirement: Envelope followers on each oscillator
The app SHALL provide an envelope follower per VCO with fast attack and release characteristics matching the Froggers follower, feeding the three VCO envelope-follower modulation sources. Each follower SHALL read its VCO after that VCO's amplitude envelope, so it follows the notes as they are heard.

#### Scenario: Follower tracks oscillator level
- **WHEN** a VCO's output level rises and then falls
- **THEN** its envelope follower value rises quickly and decays more slowly
- **THEN** that value is available as a modulation source

#### Scenario: Followers rise and fall with each note
- **WHEN** the transport runs and VCO1's envelope has no attack, a short decay, no sustain and no release
- **THEN** VCO1's envelope follower falls below 0.05 between quarter-note pulses and rises above 0.2 on them
- Check: `app/FroggersAudioRoutingTests.cpp`, `vco_envelope_followers_rise_and_fall_with_each_note`.
- **WHEN** the transport then stops
- **THEN** VCO1's envelope follower, as the modulation reads it, holds the level it had when the transport stopped
