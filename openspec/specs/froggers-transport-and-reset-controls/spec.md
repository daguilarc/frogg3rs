# froggers-transport-and-reset-controls Specification

## Purpose
Transport (Play/Stop/Freeze) and Reset controls for the Froggers app: silencing guarantees on Stop, the Freeze latch's sustained-drone behavior, and reset semantics for parameters and depths.
## Requirements
### Requirement: Stop silences the instrument in bounded time, in every patch
Pressing Stop SHALL always silence the instrument: its output SHALL decay below audibility and every voice SHALL reach its idle state within a fixed bound measured in seconds, regardless of the parameter values, modulation depths, or modulation sources in effect — including any state reachable through Randomize All, and including while the Freeze latch is engaged, which Stop SHALL disarm as part of stopping. (⚠ AMENDED TWICE on 2026-08-17, both times by the operator exercising the built app. First version made the Freeze effect unreachable by any route. Second version reached it by making Stop-while-latched sustain instead of stop — which made a button labelled Stop conditionally mean "sustain", a trap. This version: the drone is reached by the FREEZE button alone, and Stop is unconditional. Operator ruling: Freeze stops the transport itself.) On the running-to-stopped edge, every non-idle voice SHALL enter Release immediately, bypassing the Grace minimum-hold and any in-progress Attack or Decay: Grace is a play-time musical guarantee and SHALL NOT delay transport stop (audit-added 2026-08-17, restoring the pre-Grace synchronous-force semantic that the Grace mechanism removed from Stop as a side effect). While the transport is stopped, the delay's feedback-drive, the reverb's tank-drive and the filter's comb-drive pre-gains SHALL resolve to unity, and the Freeze and reverb Grit parameters SHALL resolve to zero, without altering their commanded values, so that resuming play restores the patch bit-exactly. No stage inside a feedback loop SHALL be able to hold that loop's state up while the loop's input is silent: any in-loop stage whose local gain is unbounded resolves to its bypass value while stopped (measured 2026-08-17: reverb Grit re-amplifies a sub-audible tail into a bounded but non-decaying limit cycle). The sustained-drive character SHALL be reachable through the transport Freeze BUTTON ALONE, requiring no other control: engaging the latch SHALL itself stop the transport — reproducing the stopped-transport-plus-sustaining-audio state the effect only ever existed in — and SHALL suppress the entire stop-edge teardown (the forced release, the stopped-state effective-value overrides, and the stateful-unit clear), so the instrument holds its sounding state instead of silencing. Releasing the latch with a second Freeze press SHALL return the transport to the state it was in when the latch engaged: if the transport was running, releasing SHALL start it exactly as pressing Play does; if it was stopped, releasing SHALL restore the teardown and silence the instrument within the same bound Stop guarantees, and the transport SHALL stay stopped. Parameter edits SHALL remain live while the latch is engaged: the drone responds to encoder changes exactly as the original accidental state did (operator ruling 2026-08-17, choosing faithful reproduction over a full state lock).

<!-- RESTATES-EXCEPT
resuming audio requires Play
  keeps: silences within the same bound Stop guarantees
-->

#### Scenario: Randomized patches stop like any other
- **WHEN** Randomize All has been applied any number of times and Stop is then pressed, with the Freeze latch in either state
- **THEN** the output peak falls below audibility within the bound
- **THEN** every voice reaches idle within the bound, so the stateful-unit clear actually fires

#### Scenario: A stage that cannot advance cannot hold a voice open
- **WHEN** the transport stops while any voice is in any non-idle stage, at any Curve and Grace setting
- **THEN** that voice enters Release on the stop edge, without waiting for its current stage or the Grace minimum-hold
- **THEN** that voice reaches idle within the bound
- **THEN** no envelope configuration exists whose ramp fails to complete within a small multiple of its knob time

#### Scenario: Stopping does not edit the patch
- **WHEN** the transport is stopped and later restarted
- **THEN** every commanded parameter value is bit-identical to its pre-stop value
- **THEN** the stop-time overrides were applied to the resolved values only

#### Scenario: The Freeze button alone reaches the sustained drone
- **WHEN** the transport is running and the Freeze button is pressed
- **THEN** the transport stops as part of engaging the latch
- **THEN** the instrument SUSTAINS its sounding state — the drone the accidental stop-state used to produce — instead of silencing
- **THEN** encoder edits continue to reach the audio, reshaping the sustained drone
- **WHEN** the Freeze button is pressed a second time
- **THEN** the latch is disarmed and the transport runs again, exactly as if Play had been pressed
- Check: `app/FroggersAudioRoutingTests.cpp: releasing_freeze_resumes_the_transport_it_stopped`, `freeze_alone_holds_the_ring_above_an_audible_floor_and_stops_the_transport`, `encoder_edit_while_frozen_changes_the_output_measurably`

#### Scenario: Stop always means stop
- **WHEN** the Freeze latch is engaged and sustaining the drone, and Stop is pressed
- **THEN** the latch is disarmed
- **THEN** the instrument silences within the bound, exactly as any other Stop
- **THEN** no sequence of Freeze and Stop presses leaves the instrument sounding after Stop

#### Scenario: Releasing a Freeze engaged while stopped silences and stays stopped
- **WHEN** the transport is stopped, the Freeze button is pressed and the drone it holds is audible, and the Freeze button is pressed a second time
- **THEN** the instrument silences within the same bound Stop guarantees
- **THEN** the transport is still stopped
- Check: `app/FroggersAudioRoutingTests.cpp: freeze_engaged_while_stopped_releases_to_silence_within_the_bound`

#### Scenario: Play and Stop while frozen still decide the transport
- **WHEN** the transport is running, the Freeze button is pressed, and then Play is pressed
- **THEN** the latch is disarmed and the transport runs
- **WHEN** the transport is running, the Freeze button is pressed, and then Stop is pressed
- **THEN** the latch is disarmed and the instrument silences within the bound, with the transport stopped
- Check: `app/FroggersAudioRoutingTests.cpp: play_disarms_the_freeze_latch_and_returns_the_voice_gate_to_the_transport`, `no_freeze_stop_press_sequence_leaves_the_instrument_sounding_after_stop`

### Requirement: Reset restores the default patch
THE Reset controls SHALL revert to the instrument's fresh-launch
default patch — the values a first launch presents, which are 0 for
most parameters but not all — never to a flat all-zeros state no
launch ever shows. Reset All SHALL be global: every bank's page
parameters, every parameter's modulation depths, every bank's local
Crispy, and the shared global Crunchy all revert to their defaults.
Reset Page SHALL revert the currently shown page's slice of that same
default patch, including that page's Crispy, and SHALL NOT touch other
pages. From a drilled-in modulation grid, reset SHALL revert the
selected parameter's modulation depths to their default-patch values.
The default patch SHALL have a single definition shared by launch,
reset, and New, so the three can never drift apart.

Equality with a fresh launch SHALL be evaluated over which parameters and
modulation depths EXIST as well as the values they carry. A depth parameter that
was materialized by an operation and left at a neutral value is not equal to one
that was never materialized.

Equality SHALL further be observable in the instrument's AUDIO OUTPUT, not only
in its stored values. A reset that leaves every stored value correct while the
instrument goes on sounding differently has not restored the default patch. This
clause exists because parameter-level equality and audible behaviour are not
interchangeable evidence: stored equality has held while the instrument
audibly did not decay.

Every Reset SHALL restore each parameter it resets through the framework's whole reset of that parameter, which returns every level below it, SHALL release the depths left neutral in the same block, and SHALL take the knobs and depths it resets out of every gesture in every scene it resets, since gesture membership is patch state.

#### Scenario: Reset All lands exactly on a fresh launch
- **WHEN** the operator has changed parameters, depths, Crispy, and
  Crunchy — including via Randomize All — and presses Reset All
- **THEN** the instrument's entire state equals a fresh launch's
  default patch, field for field, in both scene poles
- **THEN** the set of materialized modulation depth parameters equals a fresh
  launch's set, with no extra depths left over from the operations before it
- **THEN** Crispy on every bank and global Crunchy are at their
  default values

#### Scenario: Reset All restores the envelope's decay, not only its values

- **WHEN** the operator presses Randomize All, and then presses Reset All on a
  later block than the randomize landed on
- **THEN** the instrument decays to silence on the same schedule a fresh launch
  does, measured in the audible band rather than as a broadband level
- **THEN** this holds however many blocks separate the two presses, so that a
  reset arriving on the same block as the randomize is not the only case that
  works

#### Scenario: Reset Page restores that page's defaults, not zeros
- **WHEN** the Audio page's parameters have been edited and Reset Page
  is pressed while the Audio page is shown
- **THEN** the Audio page's parameters return to their default-patch
  values — including the non-zero VCO shape defaults and the default
  cross-VCO pitch modulation depths — and the page's Crispy returns to
  its default
- **THEN** every other page's state is untouched

#### Scenario: One definition of the default patch
- **WHEN** the default patch is changed in a future edit
- **THEN** launch, reset, and New all present the changed defaults, because
  all three read the same single definition

#### Scenario: Reset All after a drilled randomize equals a fresh launch, gestures included
- **WHEN** Randomize All is pressed in a modulation view, depths are edited, a gesture button is held while a knob moves, and Reset All is pressed on the rig
- **THEN** every parameter value, every depth's existence and every gesture mask equal a fresh rig's, in both scenes
- Check: `app/FroggersModulationTests.cpp: reset_all_after_drilled_randomize_equals_a_fresh_launch_including_which_depths_exist` and `reset_with_a_gesture_button_held_matches_a_fresh_launch`

### Requirement: New returns the instrument to its fresh-launch state

New SHALL leave the instrument in the same state a fresh launch presents,
including every modulation depth the launch state carries. New is reached
through the runtime's File page rather than the app's own surface, but it
restores the app's state and is governed here alongside Reset.

Restoring the launch state SHALL NOT be reconstructible from per-parameter
registration alone. A parameter's registered default is a single value on one
parameter and cannot express a modulation depth, which is a relationship between
a target parameter and a source slot. Any path claiming to restore the default
state SHALL therefore restore it from the state the application actually
established at startup, not from registration.

#### Scenario: New restores the cross-oscillator modulation depths

- **WHEN** the operator presses New
- **THEN** the cross-oscillator pitch modulation depths are present at the same
  values a fresh launch shows, not absent and not neutral
- **THEN** the three oscillators are not left in unison

#### Scenario: New, Reset All and launch agree

- **WHEN** the instrument's state is captured after a fresh launch, after New,
  and after Randomize All followed by Reset All
- **THEN** all three states are identical, both in which parameters and
  modulation depths exist and in the values they carry

#### Scenario: Drift in any one of the three paths is caught

- **WHEN** any one of launch, Reset All, or New is changed so that it no longer
  produces the same state as the other two
- **THEN** a check fails

Reset and New drift are caught by direct checks: the three-way detent
equality, and a sensitivity case that perturbs a Reset-restored value and
asserts the comparison reports it. Launch drift has no dedicated check and is
covered as near-vacuous: the wider suite asserts against the default patch
throughout, so a drifted launch fails broadly rather than through one named
check.

### Requirement: A stopped recording is offered for saving under today's date on every host that records
WHEN a recording stops with captured audio, THE app SHALL encode it as a stereo 16-bit WAV file, name it with the current local date in the form `YYYY-MM-DD` and a `.wav` extension, computed when the recording stops, and hand it to the runtime as a file export carrying the name, the media type, the bytes or the file holding them and, when anything other than the operator ended the capture, a note saying why. Only the browser build SHALL have a length limit: 60 minutes, or above 48 kHz the whole minutes whose 16-bit stereo samples fit in 768 MiB. A capture the length limit stops SHALL be handed over the same way without a stop press, and arming a new take SHALL hand over an unsaved one first. The app SHALL do this the same way on every host; how the file is saved is the host's: THE standalone SHALL open its save dialog on that name in the user's documents folder, keep its overwrite warning, and show the note in its completion message; THE browser build SHALL offer the file as a download under that name. A recording SHALL never be captured and then discarded for want of a host that saves it.

<!-- RESTATES-EXCEPT
whose bytes begin with the RIFF header and decode to the captured frame count
  keeps: named for today with `.wav`
-->

#### Scenario: The app queues one named export per stopped recording
- **WHEN** Play, Record and Record are dispatched with the transport running
- **THEN** exactly one file export is pending, named for today with `.wav`, whose contents, from its bytes or from the file it names, begin with the RIFF header, state two channels, and decode to the captured frame count
- **AND** each channel equals the captured left or right output converted to 16 bits as the encoder converts it
- **AND** taking it leaves none pending
- Check: `app/FroggersSurfaceTests.cpp: record_action_stop_with_data_queues_one_named_wav_export`

#### Scenario: A truncated capture carries its note and needs no stop press
- **WHEN** a capture stops at its length limit
- **THEN** the engine's next tick hands the host one export whose note says the recording stopped at the limit
- **AND** arming a new take before that tick hands it over first
- Check: `app/FroggersSurfaceTests.cpp: truncated_capture_queues_its_export_without_a_stop_press`, `arming_after_an_unpolled_truncated_capture_flushes_it_first`

#### Scenario: The standalone dialog opens on today's date
- **WHEN** the operator presses Record, Play, then Record on the standalone
- **THEN** the save dialog's file name is today's date followed by `.wav`
- Check: operator step with `date +%Y-%m-%d` (no automated check builds the dialog)

#### Scenario: The browser downloads the recording
- **WHEN** Play, Record and Record are clicked in the browser build
- **THEN** the page offers a download whose suggested name is today's date followed by `.wav` and whose body is a WAV file
- Check: `app/browser/e2e/recording.spec.mjs`, `a stopped recording downloads under today's date`

### Requirement: A refused Record says why, on screen, on every host
WHEN Record is pressed while the transport is stopped, THE app SHALL show the refusal ("Press Play before recording.") as a label beneath its own transport plates, on every host that shows Record, and SHALL clear it when a recording arms or Play is pressed. The app SHALL NOT depend on a host-registered callback or a modal dialog to show it.

#### Scenario: The notice appears and clears
- **WHEN** Record is dispatched with the transport stopped
- **THEN** the surface tree holds a transport notice reading "Press Play before recording." beneath the transport plates, inside the transport cell, with the plates where they were
- **WHEN** Play is dispatched
- **THEN** the notice is gone
- Check: `app/FroggersSurfaceTests.cpp: record_action_refused_while_stopped_shows_the_transport_notice`

#### Scenario: The browser shows it
- **WHEN** Record is clicked in the browser build with the transport stopped
- **THEN** the transport notice node reads "Press Play before recording."
- Check: `app/browser/e2e/recording.spec.mjs`, `Record with the transport stopped shows the notice`

### Requirement: The Play plate shows whether the transport is running
The Play plate SHALL show a held state whenever the transport is running and SHALL show its idle state whenever the transport is stopped, on every host that shows Play. The held state SHALL swap the plate and glyph colours, the same way the Freeze plate shows its latch and the Record plate shows that it is armed. The state SHALL be read on every rebuild from the transport state the engine publishes in its clock diagnostics through `AppContext`, never from a mirror the app keeps, so it follows every route that starts or stops the transport: the Play, Stop and Freeze buttons, their MIDI mappings, a MIDI Start or Stop message, and the transport restart after an audio-device change.

#### Scenario: Play is held while the transport runs
- **WHEN** Play is pressed and the transport is running
- **THEN** the Play plate's draw commands swap its plate and glyph colours
- Check: `app/FroggersSurfaceTests.cpp: play_plate_is_held_while_the_transport_runs`

#### Scenario: Stop and Freeze release the Play plate
- **WHEN** the transport is running and Stop is pressed
- **THEN** the Play plate shows its idle colours
- **WHEN** the transport is running and Freeze is pressed
- **THEN** the Play plate shows its idle colours while the drone holds
- **WHEN** Freeze is then pressed a second time
- **THEN** the Play plate shows its held colours again
- Check: `app/FroggersSurfaceTests.cpp: play_plate_is_held_while_the_transport_runs`

#### Scenario: The held colours are a real exchange
- **WHEN** the Play plate's draw commands are built held and idle
- **THEN** the held plate colour is the idle glyph colour and the held glyph colour is the idle plate colour
- Check: `app/FroggersSurfaceTests.cpp: play_draw_commands_swap_plate_and_glyph_colours_while_running`

### Requirement: Stopping a long take never holds a UI tick
WHEN a take stops, THE app SHALL finish it on a thread other than the UI and message thread, and SHALL offer the file at the first message-thread tick after it is finished: on every host the take's writer thread drains the ring into its sink and writes the true length into the header, a file on the standalone and the take's memory buffer in the browser, and the file's bytes SHALL equal a one-pass encode of the captured frames.

<!-- RESTATES-EXCEPT
a 30-minute take stops
  keeps: take stops
the file is offered within one tick of the encode finishing
  keeps: within one tick
its bytes equal the one-pass encode's
  keeps: one-pass encode
-->

#### Scenario: A 30-minute take
- **WHEN** a 60-minute browser take stops
- **THEN** no UI or message-thread call spends more than 33,333,333 ns on it
- **AND** the file is offered within one tick of the writer finishing
- **AND** its bytes equal a one-pass encode of the captured frames
- Check: `app/FroggersSurfaceTests.cpp: a_stopped_take_is_encoded_off_the_message_thread_to_the_same_bytes` covers the bytes clause; the 33,333,333 ns and one-tick clauses have no check yet

### Requirement: Arming a take never touches the buffer while the audio thread writes it
WHEN Record is armed, re-armed, or stopped and armed again, THE app SHALL clear and resize the capture buffer and reset its frame count only after the audio thread has stopped writing the previous take, and the new take SHALL begin at its first frame with no leading silence carried over. The audio thread SHALL still never allocate, and a Record press SHALL still be refused while the transport is stopped.

#### Scenario: Stop and re-arm against a running transport
- **WHEN** one thread stops and re-arms Record in a loop while the audio thread runs blocks with the transport running
- **THEN** a thread-sanitizer build reports no data race on the capture buffer or its frame count
- Check: none in the gate; the change's Record task runs its thread-sanitizer probe and records no race where the unfixed tree reports two

### Requirement: A standalone take has no time limit
WHEN recording on the standalone, THE app SHALL write the take to a file in `<dataRoot>/takes/` while it records, through a ring holding 10 seconds of stereo audio, with memory use that does not grow with its length, and SHALL NOT stop it for its length. The audio thread SHALL NOT wait for the disk. A file under 4 GB SHALL be a plain WAV, and a larger one SHALL be written as RF64 (EBU Tech 3306) stating its true length. WHEN the ring fills, recording SHALL stop with the note "Recording stopped: the disk could not keep up."; WHEN the disk is full, with "Recording stopped: the disk is full."; on any other write failure, with "Recording stopped: the take could not be written."; and in each case the file offered SHALL open and hold every frame written. Saving SHALL move the file to the chosen place off the UI thread, SHALL replace an existing file there only once the whole take is in place, and SHALL report success once the take is at the chosen place; cancelling SHALL delete it, and quitting mid-take SHALL stop it and keep it in `takes/` with its header stating every frame written, as a crash leaves it. A file SHALL hold only whole frames. The header on disk SHALL be refreshed about once a second while recording, so a take read before it stops, or left by a crash, opens. Stopping a take SHALL always finish it: frames captured up to the stop SHALL be kept, and a take that captured no frame SHALL export nothing and leave no file.

#### Scenario: Past the old limit, in constant memory
- **WHEN** 31 minutes of frames at 48 kHz are pushed through the capture into a sink that counts what it receives
- **THEN** recording is still running, the sink received every frame, and the capture's allocated bytes after 31 minutes equal those after 1 minute and are at most 10 × 48000 × 2 × 4 bytes plus 64 KB
- Check: `app/FroggersRecordToDiskTests.cpp`, `a_desktop_take_runs_past_thirty_minutes_in_constant_memory`

#### Scenario: A take under 4 GB is a plain WAV
- **WHEN** a take of 1000 stereo frames is written to a real file and stopped
- **THEN** the file begins `RIFF`, `WAVE`, its RIFF and data sizes equal the bytes written, and it holds no `ds64` chunk
- Check: `app/FroggersRecordToDiskTests.cpp`, `a_take_under_4_gb_is_a_plain_wav`

#### Scenario: Past 4 GB
- **WHEN** a take of 2^30 + 7 stereo frames, 4 GiB and 28 bytes of data, is written to a sink that keeps only the header bytes and a count
- **THEN** the header begins `RF64`, its RIFF and data size fields hold 0xFFFFFFFF, and its `ds64` chunk states a data size of 4 × (2^30 + 7) and a sample count of 2^30 + 7
- Check: `app/FroggersRecordToDiskTests.cpp`, `a_take_past_4_gb_is_written_as_rf64_with_its_true_length`

#### Scenario: The disk fills
- **WHEN** the sink refuses further data as a full disk does, partway through a take
- **THEN** recording stops, the export's note is "Recording stopped: the disk is full.", and its file opens with a header stating exactly the frames the sink accepted
- **AND** when the sink accepted part of a frame, the file's size is exactly the 80-byte header plus 4 bytes per whole frame accepted
- Check: `app/FroggersRecordToDiskTests.cpp`, `a_full_disk_stops_the_take_and_keeps_every_frame_written`

#### Scenario: The disk falls behind
- **WHEN** the sink blocks while the audio thread keeps pushing blocks for more than 10 seconds of audio
- **THEN** every push returns without waiting, recording stops with the note "Recording stopped: the disk could not keep up.", and once the sink resumes the file holds every frame the ring held
- **AND** both channels of every frame in the file equal the pushed samples converted to 16 bits
- Check: `app/FroggersRecordToDiskTests.cpp`, `a_disk_that_falls_behind_stops_the_take_without_blocking_the_audio_thread`

#### Scenario: A take longer than the ring keeps every sample in order
- **WHEN** 25 seconds of stereo frames at 48 kHz, each channel a distinct ramp, are pushed in 256-frame blocks into a take written to a real file while its writer drains
- **THEN** the file's data equals the pushed samples converted to 16 bits, frame for frame, on both channels
- Check: `app/FroggersRecordToDiskTests.cpp`, `a_take_longer_than_the_ring_keeps_every_sample_in_order`

#### Scenario: A take read while it records opens
- **WHEN** a take written to a real file has had frames pushed for more than 2 seconds of wall time and is read from disk before it stops
- **THEN** its header's RIFF size equals 72 plus its data size, its data size is a nonzero multiple of 4, and it states no more frames than were pushed
- Check: `app/FroggersRecordToDiskTests.cpp`, `a_take_read_while_recording_has_a_header_that_opens`

#### Scenario: Crossing 4 GB mid-take rewrites the header in place
- **WHEN** 2^30 + 7 stereo frames are pushed into a sink that records every header write
- **THEN** every header is 80 bytes, every header written while the data was 4 GiB minus 72 bytes or less begins `RIFF` with a `JUNK` chunk, and at least one header written before the take stopped begins `RF64` with a `ds64` chunk
- Check: `app/FroggersRecordToDiskTests.cpp`, `crossing_4_gb_mid_take_rewrites_the_header_as_rf64`

#### Scenario: Any other write failure
- **WHEN** the sink fails with an error other than a full disk partway through a take
- **THEN** recording stops, the export's note is "Recording stopped: the take could not be written.", and its file opens with a header stating exactly the frames the sink accepted
- **AND** the real file sink reports a write that fails with `ENOSPC` or `EDQUOT` as a full disk, and any other error as another failure
- Check: `app/FroggersRecordToDiskTests.cpp`, `another_write_failure_stops_the_take_with_its_note`, `the_file_sink_reports_enospc_and_edquot_as_a_full_disk`

#### Scenario: A standalone take that ends itself reaches the host
- **WHEN** the app records on the standalone into a sink that fills, and no stop is pressed
- **THEN** the engine's next tick hands the host one export naming the take's file, with the note "Recording stopped: the disk is full."
- **AND** arming a new take while an earlier one is still draining hands both to the host, the earlier first
- Check: `app/FroggersSurfaceTests.cpp`, `a_standalone_take_that_ends_itself_is_handed_over_without_a_stop_press`, `arming_while_a_take_drains_hands_over_both_in_order`

#### Scenario: Stop always finishes the take
- **WHEN** Record is armed and stopped before any block captured a frame
- **THEN** nothing is exported, `takes/` is empty and the take's writer thread has ended
- **AND** when a block is in flight as Stop is pressed, the export holds that block's frames
- Check: `app/FroggersSurfaceTests.cpp`, `a_take_stopped_before_its_first_frame_leaves_nothing_behind`, `a_block_in_flight_at_stop_is_kept`

#### Scenario: Saving never blocks the UI and never damages an existing file
- **WHEN** a take naming a file is completed with a destination, with none (cancel), and with a destination whose save fails
- **THEN** the take is moved, deleted, and kept with its path reported, respectively, and completion is reported on a thread other than the caller's while the caller returns at once
- **AND** a copy that fails partway over an existing destination leaves that destination's bytes unchanged
- **AND** a copy that succeeds but cannot remove the take reports success
- Check: `External/Sheaf/projects/synth/tests/runtime_file_service_tests.cpp`, `TestCompleteFileExportMovesDeletesOrKeepsOffTheCallingThread`, `TestFileExportCopyNeverDamagesTheDestination`, `TestFileExportCopyThatCannotRemoveTheTakeStillSucceeds`

#### Scenario: A sample that is not a number is silence
- **WHEN** NaN is converted to 16 bits
- **THEN** the result is 0
- Check: `app/FroggersSurfaceTests.cpp`, `float_to_pcm16_scales_by_32767_and_clamps_to_full_scale`

#### Scenario: Save moves, cancel deletes, quit keeps
- **WHEN** a file export naming a file is saved to a chosen place, and another is cancelled
- **THEN** the first file is at the chosen place and gone from `takes/`, and the second is gone
- **AND** destroying the app mid-take leaves exactly one take in `takes/`, whose header states a data size of 4 bytes per frame recorded up to the quit, a nonzero frame count
- Check: `External/Sheaf/projects/synth/tests/runtime_file_service_tests.cpp`, `TestFileExportNamingAFileMovesOnSaveAndDeletesOnCancel`; `app/FroggersRecordToDiskTests.cpp`, `quitting_mid_take_keeps_the_take_with_its_length`

### Requirement: The browser keeps a 60-minute limit and stores 16-bit stereo
THE browser build, which the Android app also runs, SHALL capture both output channels as 16-bit samples in memory, in one buffer laid out as the finished WAV file, so that stopping makes no second copy (R3). It SHALL stop a take at its limit, 60 minutes, or above 48 kHz the whole minutes whose samples fit in 768 MiB, with the note "Recording stopped at the N-minute limit." naming that limit, and SHALL offer it as a stereo WAV download. WHEN the buffer cannot be allocated, arming SHALL be refused with the notice "Cannot record: there is not enough memory for a take." and the app SHALL keep running.

#### Scenario: The browser capture
- **WHEN** the capture runs in its in-memory mode at 44.1 and 48 kHz for 60 minutes and 1 second of frames
- **THEN** it stops at 60 minutes with the note "Recording stopped at the 60-minute limit.", its take buffer is at most 80 + 60 × 60 × rate × 4 bytes plus 64 KB, and everything the capture allocates is at most that plus the 10-second ring
- **AND** at 96 and 192 kHz its limit is 34 and 17 minutes, and the note names that limit
- Check: `app/FroggersRecordToDiskTests.cpp`, `the_browser_capture_keeps_its_limit_and_stores_16_bit_stereo`

#### Scenario: Stopping a browser take makes no second copy
- **WHEN** a 1-minute in-memory take is stopped and its export taken
- **THEN** no allocation larger than 64 KB happens between the stop and the export being taken, and the export's bytes are the WAV file
- Check: `app/FroggersRecordToDiskTests.cpp`, `stopping_a_browser_take_makes_no_second_copy`

#### Scenario: Not enough memory refuses the take
- **WHEN** the in-memory buffer cannot be allocated
- **THEN** Record is refused with "Cannot record: there is not enough memory for a take.", no take is armed, and the next Record press tries again
- Check: `app/FroggersRecordToDiskTests.cpp`, `a_browser_take_that_cannot_be_allocated_is_refused`

#### Scenario: The browser download is stereo
- **WHEN** Play, Record and Record are clicked in the browser build
- **THEN** the downloaded WAV states two channels
- Check: `app/browser/e2e/recording.spec.mjs`, `a stopped recording downloads under today's date`

