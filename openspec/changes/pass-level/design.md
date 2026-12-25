# Design

## D1. The patches folder

`BrowserPersistence::start` made the folders and then loaded the stored copy. Loading IDBFS removes every local entry that the stored copy lacks, so on a first visit it removed all of them, and the message "Could not read patch root" followed. The stored copy never got them either, so later visits did the same. The folders are now made after the load. On a return visit they are there already, and Emscripten says so with an `ErrnoError`, which is not an `Error` and carries only the number 20.

## D2. The limit's levels and gain

Measured on what enters `PassLevelLimit` over 24 Randomize All patches, 334 notes at random gaps, levels, pitches and phases, half with the transport running.

- Some patches hold a note back in Drive or Filter and let it out in one spike up to 25 ms after the gate opens. A follower that takes 2 ms to rise let it through, up to 28 dB over the input. The followers now rise at once, and no sample passes twice the input's level.
- The gain followed every ripple of two moving levels, which roughened the start of a note. It still falls at once, and comes back over 20 ms. Of 5, 10, 20, 40 and 50 ms, 20 is the longest that does not take the start of a note away.
- When the gate opens on silent VCOs the limit takes hold whole. It used to take hold with the 5 ms fade, and a driven page is loud before that is over.

## D3. The VCOs' level

With the VCOs sounding, the output's follower holds their level when the gate opens, and at its 100 ms release a soft note was held down for up to 22 dB between 50 and 100 ms. It now remembers no further back than a third of the time the gate has been open, up to the same 100 ms.

## D4. The compressor

- It sits after the gate and the feedback guard, which read the input as it comes, and before the chain (R2).
- Target (R4, R5): the enveloped VCO mix on the default patch peaks at 0.715 where the input joins it, before Drive. The input's dry share is 7/12, so an input peak of 1.23 matches it. The target is a constant. It does not follow the VCOs, which are often silent.
- Peaks are matched to peaks, so a settled note drives Drive about as hard. A loud one passes the target for its first millisecond or so. With an input peaking at about 0.3, the note's first quarter second is 2 dB under the VCOs at the output. Without the compressor it was 14 dB under.
- The cap is 4, or 12 dB. At 8, a loop at a gain of 0.2 howled on the default patch with the transport stopped; at 4 it takes 0.5.
- Nothing is turned down: an input cannot peak above 1.

## D5. The boost and a howl

The feedback guard acts above 0.5 on the input as it comes, where only a howl stays. With the boost a loop can howl under that. On the default patch, with Delay and Reverb dry, loops that are quiet without the boost hold about -9 dBFS with it: at gains of 0.5 and 0.7 with the transport stopped, and at 0.4 to 0.7 with it running. A cap of 2 still leaves one, at 0.7. Headphones, or an instrument on a line input, make no loop.

Tried and taken out: dropping the boost once the input's level had not fallen for a second, on the belief that a howl holds its level and playing falls. Both halves are wrong. With the transport running, the ring with the VCOs makes a howl pulse, and it went on. Four plucks a second that ring into each other never fall far enough, and lost 12 dB after a second.

So the boost is off where the loop is most likely, a phone's own microphone (R6). The page already tells the app that it runs on a phone (`kViewportMobileWeb`). The browser host knows the name of the input it opened, and Sheaf's `InputRoutingSignal` now carries it to the app. `IsPhoneOwnMicrophone` takes a name for the phone's own unless it says USB, wired or Bluetooth, as Chrome on Android names what is plugged in or paired. A wrong guess that way costs loudness, and the other way costs a howl.

## D6. Proof

`PassLevel.lean`: with the limit holding, no sample leaves above twice the input's level, whatever the page made of it; the recovering gain never passes the wanted one; the boost is never under 1 nor over the cap. How the parts sound together is settled by running them.
