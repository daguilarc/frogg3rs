# Record for as long as the disk allows, in stereo

Status: approved for implementation on 2026-12-21 (R2). P1 to P3 are decided below by what other apps do, as Diego's standing ruling R45 in `loop-page` asks.

## Why

Record stops itself at 30 minutes, so a longer session is lost from that point. It also folds a stereo instrument to mono. The limit exists because the whole take is held in memory: about 345 MB is reserved when Record is armed, and a second copy is made to encode it.

## Ruling

| Id | Date | Diego's words |
|---|---|---|
| R1 | 2026-12-19 | "we might want to uncap the recording time possible with froggers (on the non-vst of course) and let a wav that is too big to save as the user's problem if they accidentally leave it recording for a million hours or whatever" |
| R2 | 2026-12-21 | "record to disk should have been implemented by now, this was an oversight you must now correct" |
| R3 | 2026-12-21 | "ok, raise the browser build's ceiling to an hour then" |

## Decided by convention (R2, and R45 in `loop-page`)

| Id | Question | Answer |
|---|---|---|
| P1 | Record in stereo? | Yes, on every host that records: a DAW records a stereo instrument as a stereo file. |
| P2 | Does the browser keep a limit? | Yes, 60 minutes (R3). Its memory ceiling is 2 GB, and writing to disk there is separate work. An hour of 16-bit stereo is 691 MB at 48 kHz, so the take's WAV bytes are the capture buffer itself, with no second copy, and the take never holds more than 768 MiB of samples: above 48 kHz the limit is the whole minutes that fit (34 at 96 kHz, 17 at 192 kHz). |
| P3 | What about files past 4 GB? | Switch that file to RF64, the large-file form of WAV standardised as EBU Tech 3306. A file under 4 GB stays a plain WAV. |

## How it works

- The audio thread copies each block's two output channels into a lock-free ring that holds 10 seconds of stereo audio at the device rate, and never waits. A writer thread drains it to a file as 16-bit PCM, using the same float-to-16-bit conversion as today's encoder.
- The take file lives in `<dataRoot>/takes/` (the host-injected `RuntimeDataPaths::dataRoot`), so tests use scratch paths. When recording stops the writer patches the header with the true length, RF64 past 4 GB, then hands the host a `synth::FileExport` that names the file instead of carrying bytes.
- Sheaf's `FileExport` gains a file path. The standalone's save step moves that file to the chosen place, copying across volumes, and deletes it on cancel. The browser keeps exports by bytes.
- If the ring fills, the take stops with the note "Recording stopped: the disk could not keep up." If a write fails because the disk is full, the note is "Recording stopped: the disk is full." Any other write failure gives "Recording stopped: the take could not be written." In each case the file holds every frame written and opens.
- Quitting mid-take stops the take and keeps it in `takes/` with its true length, as a crash leaves it, because a recording app does not throw away captured audio on quit. The manual says where to look; nothing deletes it.
- The browser stores the take in memory as 16-bit stereo, in a buffer laid out as the finished WAV file, and stops it at 60 minutes, or at the whole minutes that fit in 768 MiB above 48 kHz, with a note naming that limit.

## What changes

- On the standalone desktop app the take is written to a file as it records, with no time limit. The Android app runs the browser build, so it keeps the browser's limit. The audio thread hands samples to a writer thread and never waits for the disk.
- When it stops, the save dialog opens as today and the file is moved to the chosen place. Cancelling deletes it, as cancelling loses the take today.
- If the disk fills, or the disk falls too far behind, recording stops, keeps what was written and says why.
- The browser stores 16-bit stereo samples, so its 60-minute limit takes 691 MB at 48 kHz.

| 16-bit, 48 kHz | Per hour | Time to 4 GB |
|---|---|---|
| Mono (today) | 346 MB | 12.4 h |
| Stereo | 691 MB | 6.2 h |

Past 4 GB the current encoder's size field wraps and the file would state the wrong length. Nothing reaches that today because of the limit; removing the limit makes it reachable.

## Impact

`app/FroggersAppCore.hpp` (capture and encoder), `app/FroggersMain.cpp` (save dialog), and Sheaf's file export, which carries bytes today and needs to carry a file path. The plugin does not record and is unaffected.
