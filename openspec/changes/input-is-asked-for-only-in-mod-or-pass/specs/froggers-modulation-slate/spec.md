## MODIFIED Requirements

### Requirement: External-audio sources stay present but inert when unavailable
The two external-audio modulation sources SHALL connect only on the operator's
affirmative act, and declining SHALL be a real and default choice.

When no external audio input is routed, the two external-audio modulation
sources SHALL be marked **not connected**. They SHALL remain present in the
slate, SHALL be inert, SHALL render as disconnected, and SHALL NOT be
randomized. They SHALL NOT be hidden, and the slate SHALL NOT change size.

**Availability is defined by the host's affirmative routed signal, and a
host-opened device is not enough.** The app SHALL request two audio input
channels, mixed to mono, and SHALL derive the sources' connected state exclusively from the
host's routed signal — which reports routed only when the operator
affirmatively selected an input (device selection in the standalone and
browser; explicit bus routing in a DAW) — never from a channel or device
merely existing. A platform-default device the host opened unasked SHALL
derive not-routed and SHALL NOT connect the sources. The connected state SHALL
be written once per routing transition, from the host's change notification,
never recomputed per sample from channel presence.

**The external-input mode can also leave them disconnected.** A routed input
SHALL connect the two sources only while the host's external-input mode is Mod.
In None and in Pass the sources SHALL be marked not connected exactly as when no
input is routed: present, inert, rendered as disconnected, never randomized, the
slate unchanged in size and order (app-external-pass-through, R3).

**Requesting an input channel SHALL NOT open an input device.** A host SHALL
NOT open a capture device on the strength of an application's requested
channel count. It SHALL open one only when the operator has selected a device,
and SHALL then open the channels the application requested.

**Declining input SHALL be a real choice, and SHALL be the default.** Every
host that presents an input selection SHALL offer an explicit no-input option,
SHALL start on it, and SHALL treat any other selection as the operator's
affirmative act. Where the app offers an external-input mode, None is that
option: the host SHALL start in None and SHALL offer input devices only in Mod
and Pass, where a device chosen on an earlier launch is the operator's choice. A host SHALL NOT present "whatever the system provides" as an
input choice at all: an unnamed device that resolves to a real microphone is
indistinguishable from a choice nobody made. Output device selection is
unaffected and keeps its system-default entry.

**A persisted input selection SHALL NOT survive a change in what it means.**
When a host reads stored state written before declining became expressible, it
SHALL treat any input device name it finds as unset and start declined, because
a name recorded when there was no way to say no is not evidence that anyone
said yes. Stored output device selections are unaffected.

**A disconnected source SHALL render as a disabled control, not as nothing.**
While not connected, the two external-audio cells SHALL hold their grid
positions and SHALL draw a visibly de-emphasised encoder — carrying no value
readout and no modulation or gesture indicators, so it reads as present and
unavailable rather than as adjustable.

The de-emphasis SHALL be an explicit neutral colour rather than a dimming of
the source's own. A disconnected source publishes no colour, so there is
nothing to dim: scaling its published value leaves the cell drawn exactly as a
connected one would be. The disabled cell is drained of hue while a connected
cell carries its source's, which is what distinguishes them on screen.

A disabled cell draws no value arc, and that is not an omission: the arc is a
per-voice layer and a disconnected source publishes no voices. It SHALL NOT be
given a synthesised voice to draw one, which would report a value it does not
have.

They SHALL carry no press or drag action and no depth parameter while
disconnected, so there is no edit to accept. Visibility is a rendering choice
and SHALL NOT make a disconnected source reachable: nothing about the disabled
rendering may create an action, a parameter, or a randomization candidate.

The rendering SHALL be the surface's own choice rather than a change to the
shared encoder drawing, so that no other application's disconnected cells
change appearance.

#### Scenario: Disconnection is the inert state, not a removal
- **WHEN** no input is routed
- **THEN** both sources are marked not connected
- **THEN** their grid cells are still present, carrying no depth parameter
- **THEN** those cells carry no press or drag action

#### Scenario: A disconnected cell is drawn, and drawn as unavailable
- **WHEN** the modulation view shows a source that is not connected
- **THEN** that cell emits draw commands rather than none
- **AND** it is visibly de-emphasised against a connected cell in the same view,
  drawn in a neutral colour where the connected cell carries its source's
- **AND** it shows no value readout

#### Scenario: Drawing it does not make it reachable
- **WHEN** a disconnected cell is pressed or dragged
- **THEN** no action is dispatched and no depth parameter is created

#### Scenario: A host-opened default device does not count as routed
- **WHEN** the host has opened a platform-default input device without any operator selection
- **THEN** the routed signal reports not routed
- **THEN** both external-audio sources stay disconnected and contribute no modulation

#### Scenario: Requesting a channel opens no device
- **WHEN** an application requesting one input channel starts
- **THEN** the host has no input device open
- **THEN** the input diagnostic reports the requested count with zero active

#### Scenario: An upgraded install starts declined
- **WHEN** a host loads stored state written before no-input was a choice
- **AND** that state names an input device
- **THEN** the input selection reads as no input and no device is opened
- **THEN** the stored output device selection is still honored

#### Scenario: The operator can decline input, and starts declined
- **WHEN** a host that selects input devices is opened
- **THEN** the external-input mode reads None and no input device is open
- **THEN** both external-audio sources are disconnected
- **WHEN** the operator chooses Mod and selects an actual device
- **THEN** that device is opened with the requested input channels
- **THEN** the routed signal reports routed
- **WHEN** the operator selects no input again, or None
- **THEN** the input device is closed and the routed signal reports not routed

#### Scenario: Routing connects the sources in place
- **WHEN** the operator affirmatively routes an input and the host's routed signal reports routed
- **THEN** both sources are marked connected
- **THEN** their depth parameters materialize on next use, in the same cell positions

#### Scenario: Pass leaves both external sources disconnected
- **WHEN** an input is routed and the external-input mode is Pass, then Mod, then None
- **THEN** both sources are not connected in Pass, connected in Mod, and not connected in None
- Check: `app/FroggersHeadlessTests.cpp`, `external_input_mode_decides_connected_and_pass_while_routed`.

<!-- RESTATES-EXCEPT
a host that selects input devices is opened for the first time
  keeps: a host that selects input devices is opened
the input selection reads as no input
  keeps: none
the operator selects an actual device
  keeps: selects an actual device
the operator selects no input again
  keeps: the operator selects no input again
-->
