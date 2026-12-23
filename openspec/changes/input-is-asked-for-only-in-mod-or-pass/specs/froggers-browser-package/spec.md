## MODIFIED Requirements

### Requirement: A visitor can reach a microphone from a page that has never been granted one

The browser host SHALL provide a route, taken by the operator, from a page
holding no capture permission to a page holding one. The route SHALL be
reachable using only what the interface offers.

Enumeration alone cannot satisfy this: a page without permission enumerates
input devices whose label and identifier are both empty, and those SHALL NOT be
presented as named devices. So the route SHALL be an explicit request for
access: choosing Mod or Pass in "Use input as", and **Allow Microphone** for
asking again while the mode is still one of those. In None the page SHALL offer
no such action.

Requesting access SHALL NOT leave a capture device open. A permission prompt
necessarily opens a device for the interval the browser requires; that interval
SHALL end when the request settles. The input selection SHALL remain at No Input
unless a device was chosen earlier, because earning a label is not choosing a
device; one chosen earlier SHALL then be opened.

Where the route would achieve nothing — permission already held, or no input
device present — it SHALL NOT be offered.

A denied request SHALL be reported to the operator.

#### Scenario: An unpermitted page can ask
- **WHEN** Mod or Pass is chosen on a page holding no capture permission
- **THEN** that results in a permission request
- Check: `app/browser/e2e/audio-devices.spec.mjs`, `choosing Mod or Pass is what asks for the microphone`.

#### Scenario: Granting fills the list without choosing anything
- **WHEN** the operator grants access and had chosen no device before
- **THEN** the Input control lists the devices by name
- **AND** the selection is still No Input
- **AND** no capture stream is left running

#### Scenario: Denial is not silent
- **WHEN** the operator denies the request
- **THEN** the Audio page reports it

#### Scenario: The page still asks for nothing on its own
- **WHEN** the page is opened and "Use input as" is left at None
- **THEN** no permission request has been raised, and nothing on the page can raise one
- Check: `app/browser/e2e/audio-devices.spec.mjs`, `in None nothing on the page can ask for the microphone`.

#### Scenario: Changing back to None while the browser is asking
- **WHEN** Mod or Pass is chosen, and None is chosen before the browser's prompt is answered
- **THEN** whatever the answer, no microphone is kept and no further prompt appears while the mode is None
- **AND** a later request for a microphone still runs
- Check: `External/Sheaf/projects/synth/browser/tests/audio-flow.spec.ts`, `a request the player has since replaced neither prompts nor keeps a microphone`; `External/Sheaf/projects/synth/browser/tests/activation-lease.spec.ts`, `a page that cannot route output still finishes the microphone permission step`.

<!-- RESTATES-EXCEPT
a page holding no capture permission is opened
  keeps: a page holding no capture permission
the interface offers an action that requests capture access
  keeps: none
taking that action results in a permission request
  keeps: results in a permission request
the operator grants access through that action
  keeps: the operator grants access
the page is opened and the operator does nothing
  keeps: the page is opened
no permission request has been raised
  keeps: no permission request has been raised
-->
