## MODIFIED Requirements

### Requirement: Sources advance on the master clock quarter-note pulse
Every stepped source SHALL derive its rate from the master clock's quarter-note pulse, rather than from a free-running internal timer, each at its own fixed multiple or division of that pulse. WHILE a LooP loop leads the tempo, that pulse SHALL be the master clock as bent by the loop, per `froggers-loop-page`. WHILE Swing is above 0%, that pulse SHALL be swung as defined by `froggers-swing`. These per-source rates SHALL be fixed: Random S&H 1 advances three times per quarter note (eighth-note triplets); Random S&H 2 advances twice per quarter note (eighth notes); Random S&H 3 advances once per quarter note; Random S&H 4 advances once per two quarter notes; Random S&H 5 advances once per four quarter notes; Random S&H 6 is smooth and is not stepped at all, per its own requirement.

#### Scenario: Advances track the clock
- **WHEN** the transport runs for a known number of quarter notes
- **THEN** each stepped source advances exactly that number multiplied by its own fixed rate ratio

#### Scenario: A bar means four quarter notes
- **WHEN** the master clock supplies quarter notes and no time signature
- **THEN** this capability defines one bar as four quarter notes
- **THEN** every "bar" referenced in a source's character means four quarter notes

#### Scenario: Tempo change tracks immediately
- **WHEN** the tempo is changed
- **THEN** the advance rate follows the new tempo without drift or reset

#### Scenario: External MIDI clock drives advancement
- **WHEN** the host is synchronized to an external MIDI clock
- **THEN** the sources advance on that external clock's quarter notes

#### Scenario: A missing clock plan is handled
- **WHEN** a processing block arrives with no clock plan
- **THEN** the sources do not advance and do not fault
