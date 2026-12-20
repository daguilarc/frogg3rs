## ADDED Requirements

### Requirement: A LooP button opens a page of four loops
The transport row SHALL show a LooP button beside Record, or beside Freeze where Record is absent, with the two o's drawn as an infinity sign. It SHALL select the LooP page through the same selection authority as the page buttons. The page arrows SHALL NOT visit it. The page SHALL hold four columns, one per loop, with Loop, Speed, Crispy and Pull from top to bottom, all in Crunchy's yellow.

#### Scenario: Opening and leaving
- **WHEN** the LooP button is pressed, then a page button
- **THEN** the LooP page shows with no page button highlighted, then that page shows
- Check: not yet delivered

### Requirement: Pressing a Loop knob records
Pressing a Loop knob SHALL start a take when its loop is empty, close the take when recording, and otherwise switch layering on or off. It SHALL NOT open modulation, from the screen or any controller. A take SHALL close on the nearest whole beat, at least one, and SHALL close by itself at 15 seconds at the latest, on the most whole beats that fit. A take SHALL hold the instrument's output without any loop. Starting a take with the transport stopped SHALL be refused with the notice Record shows.

#### Scenario: A late press drops the tail
- **WHEN** the BPM is 120 and a take is closed after 2.1 seconds
- **THEN** the loop is 2.0 seconds long and 4 beats
- Check: not yet delivered

#### Scenario: An early press waits for the beat
- **WHEN** the BPM is 120 and a take is closed after 1.9 seconds
- **THEN** recording continues to 2.0 seconds and the loop is 4 beats
- Check: not yet delivered

#### Scenario: The limit closes on a beat
- **WHEN** the BPM is 30 and a take is never closed
- **THEN** it closes by itself with 7 beats, 14 seconds long
- Check: not yet delivered

#### Scenario: Loops do not record each other
- **WHEN** loop 1 is playing, the instrument is silent and loop 2 records
- **THEN** loop 2 is silent
- Check: not yet delivered

### Requirement: Turning a Loop knob sets the loop's volume
Turning a Loop knob SHALL set how loud its loop plays, from silent fully left to the level it was recorded at fully right, full by default, without clicks. Nothing SHALL raise a loop above that level. Layering SHALL keep a loop within the instrument's own maximum level, and the loops and the instrument together SHALL never leave the app louder than that maximum. It SHALL take no modulation. It SHALL NOT alter the recorded audio, what layering writes, the beat count or the tempo. The knob's ring SHALL show the volume, and on screen the knob SHALL show the waveform, the grain playing and the moving playhead.

#### Scenario: Loops never exceed the instrument's maximum
- **WHEN** four loops recorded and repeatedly layered from the instrument at its loudest play at full volume over it
- **THEN** no output sample exceeds the largest the instrument can put out alone
- Check: not yet delivered

#### Scenario: Down is silent whatever Crispy does
- **WHEN** a Loop knob is fully left and its Crispy is at each of its steps
- **THEN** that loop adds nothing to the output
- Check: not yet delivered

### Requirement: Speed sets rate and direction
Speed SHALL play the loop at ×1 at centre and up to ×4 fully right. Turned left it SHALL slow the loop, stop it at a quarter of the knob's travel, and then reverse it up to ×4 fully left, without a jump anywhere. A stopped loop SHALL be silent. Playback above ×1 SHALL be filtered against aliasing. Speed, Crispy and Pull SHALL accept the same modulation sources and levels as any page parameter, evaluated at the modulation matrix's rate.

#### Scenario: Centre is the recording
- **WHEN** Speed is at centre, Crispy at zero and Pull at centre
- **THEN** away from the seam the loop plays the recorded samples unchanged
- Check: not yet delivered

### Requirement: Crispy granulates the loop
Above zero, a column's Crispy SHALL play its loop as grains and SHALL set three things. Grain length SHALL halve at each step, from half the loop to a 128th of it. Each grain's starting point SHALL be its own place in the loop, moved on a little each pass and scrambled by the instrument's scramble function, so that grains stay near their places at low settings and come from anywhere at full. Each grain's loudness SHALL be scrambled by the same function, varying more as Crispy rises, and SHALL NOT exceed the Loop knob's volume. Both SHALL be keyed by column. At zero the loop SHALL play whole at the knob's volume. Grains SHALL be crossfaded. It SHALL NOT affect another column, and no other Crispy nor Crunchy SHALL affect it.

#### Scenario: Grains keep time
- **WHEN** an 8-beat loop plays at Speed ×1 with Crispy at each step above zero
- **THEN** grains begin every 4, 2, 1, 1/2, 1/4, 1/8 and 1/16 of a beat
- Check: not yet delivered

#### Scenario: Every place is a starting point once
- **WHEN** 256 consecutive grains play at any one step above zero, in any column
- **THEN** they start at 256 different points of the recording
- Check: not yet delivered

#### Scenario: Grains are never louder than the knob
- **WHEN** 256 consecutive grains play at full Crispy
- **THEN** their loudness runs from silent to the knob's volume and never above it
- Check: not yet delivered

#### Scenario: No dead travel
- **WHEN** Crispy moves from zero to its first step
- **THEN** the loop plays as two grains whose starting points change from pass to pass
- Check: not yet delivered

### Requirement: Grains turn at the end of the recording
WHILE Crispy is above zero, a grain that reaches the end of the recording it is travelling towards SHALL slew through a stop to the opposite direction and finish that way. This SHALL apply equally to loops Speed plays forward, at the end, and in reverse, at the start. A grain SHALL turn at most once.

#### Scenario: Long grains turn often and short ones rarely
- **WHEN** 256 consecutive grains play at the first step above zero, then at the last
- **THEN** 127 of them turn at the first step and 1 at the last
- Check: not yet delivered

#### Scenario: A reversed loop is sent forward partway
- **WHEN** Speed is at ×1 reverse and a grain reaches the start of the recording
- **THEN** it slews to forward and finishes forward, without a jump in playback position at the turn
- Check: not yet delivered

#### Scenario: Crispy off never turns
- **WHEN** Crispy is at zero
- **THEN** the loop only plays in Speed's direction
- Check: not yet delivered

### Requirement: Pull lets a loop follow or lead the tempo
At centre, Pull SHALL leave loop and tempo independent. Turned right it SHALL move the loop's playback rate towards the one that fits its beats to the tempo, with Speed still multiplying it. Turned left it SHALL move the tempo towards the one at which the loop, at its current Speed, lasts exactly its beats. Crispy SHALL NOT change the tempo. WHEN several loops lead, the tempo SHALL be `base + sum(w * (A - base)) / max(1, sum(w))`, where `base` is the BPM slider, `w` is each loop's lead from 0 to 1 and `A` the tempo it asks for. The tempo SHALL stay within 30 to 300 BPM. An empty loop SHALL neither lead nor follow. The BPM slider SHALL keep its own value, and its text SHALL also show the resulting tempo while a loop leads.

#### Scenario: One leader is followed exactly
- **WHEN** an 8-beat, 4-second loop leads fully and its Speed is raised to ×1.25
- **THEN** the tempo is 150 BPM
- Check: not yet delivered

#### Scenario: Four leaders average
- **WHEN** four loops lead fully and ask for 120, 120, 120 and 240 BPM
- **THEN** the tempo is 150 BPM
- Check: not yet delivered

#### Scenario: A follower keeps its beats
- **WHEN** one loop leads fully and another follows fully at Speed ×1
- **THEN** with Crispy at zero the follower completes each pass in exactly its own beat count
- Check: not yet delivered

#### Scenario: An outside tempo wins
- **WHEN** the tempo comes from external MIDI clock or the DAW
- **THEN** leading has no effect and following works
- Check: not yet delivered

### Requirement: Loops have a fixed CPU ceiling
No knob, modulation, Randomize press or loop length SHALL raise the work done per output sample past a fixed amount. Each loop SHALL read from at most two places at once, and a grain that falls due while both are in use SHALL wait. The playback rate SHALL be limited to ×4 in either direction. The audio thread SHALL NOT allocate, wait, or go over a whole loop in one block, including when a loop is recorded, closed, cleared or drawn. An empty loop SHALL add no audio work.

#### Scenario: The worst case fits
- **WHEN** four full loops play at ×4 with full Crispy, all layering, with Speed, Crispy and Pull modulated at audio rate over a Randomize All patch
- **THEN** the slowest block stays within the limit measured and written down before the loop code was built, on desktop and in the browser
- Check: not yet delivered

#### Scenario: Modulated Crispy cannot pile up grains
- **WHEN** an audio-rate source modulates Crispy and Speed at full depth on a short loop
- **THEN** no loop ever reads from more than two places at once
- Check: not yet delivered

#### Scenario: Clearing is immediate at any length
- **WHEN** a full 15-second loop is cleared, and one is started in its place
- **THEN** neither block takes longer than an ordinary one
- Check: not yet delivered

### Requirement: The tempo can bend every sample
The envelope gate, the stepped random sources and the loops SHALL read one clock whose rate can change every sample. It SHALL never run backwards. While no loop has led since the transport started, its position SHALL be identical to the master clock's. MIDI clock the app sends SHALL follow a smoothed copy.

#### Scenario: LooP unused changes nothing
- **WHEN** a patch runs with every loop empty
- **THEN** the output is bit-identical to the same build without LooP's audio path
- Check: not yet delivered

#### Scenario: Fast modulation fires each beat once
- **WHEN** an audio-rate source modulates a leading loop's Pull at full depth
- **THEN** the clock position increases every sample and no quarter note fires twice or is skipped
- Check: not yet delivered

### Requirement: Loops obey the transport
Stop SHALL close any take, silence every loop within the bound Stop guarantees and hold the playheads; Play SHALL resume them. Freeze SHALL keep loops playing. Reset SHALL return LooP knobs to default without erasing audio. Loop audio SHALL NOT be saved in a patch.

#### Scenario: Stop then Play
- **WHEN** Stop is pressed with four loops playing, then Play
- **THEN** all output falls silent within the bound, then the loops resume where they stopped
- Check: not yet delivered

### Requirement: Each loop can be cleared
The LooP page SHALL offer a Clear control for each loop on screen, on every host and at phone size, and it SHALL be mappable to a controller. Clear SHALL empty only its own loop.

#### Scenario: Clear is local
- **WHEN** loop 2 is cleared while four loops play
- **THEN** loop 2 is silent and empty and the other three continue unchanged
- Check: not yet delivered

### Requirement: LooP parameters are host parameters in the plugin
The plugin SHALL expose Loop, Speed, Crispy and Pull for each loop as host parameters with stable ids, and SHALL keep the ids of every existing parameter. Its saved state SHALL include LooP's knobs.

#### Scenario: A session round-trips
- **WHEN** a host saves and restores a session with every LooP knob off its default and the default modulation present
- **THEN** every LooP knob and every other parameter reads back its saved value
- Check: not yet delivered
