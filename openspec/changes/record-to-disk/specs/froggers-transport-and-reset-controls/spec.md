## MODIFIED Requirements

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

## ADDED Requirements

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
