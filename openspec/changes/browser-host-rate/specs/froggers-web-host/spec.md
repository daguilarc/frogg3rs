## MODIFIED Requirements

### Requirement: The new app is the public web build

The published Froggers website SHALL be served by the new Sheaf app's browser build. The previously deployed web application SHALL no longer be built or deployed. The same app type SHALL serve the desktop host, the Sheaf launcher package, and the public site. The browser build SHALL select the host-rate DSP configuration at compile time. The desktop audio engine configuration SHALL continue to use the separate four-to-one engine/matrix cadence.

<!-- RESTATES-EXCEPT
the app core contains no branch selecting between them
  keeps: all three are produced from the same app type
-->

#### Scenario: The site serves the new app

- **WHEN** a visitor loads the published site
- **THEN** the new Sheaf app loads and audio runs
- **THEN** no artifact of the previous web application is served

#### Scenario: One app type with two rate configurations

- **WHEN** the desktop build, the Sheaf catalog package, and the public site are compared
- **THEN** all three are produced from the same app type
- **AND** the catalog and site use the browser host-rate configuration

## ADDED Requirements

### Requirement: The browser uses Sheaf host-rate processing

The browser SHALL advance the shared audio chain and editable parameter model once per audio-device frame, preserving Fuego ordering, live stopped edits, held stopped modulation sources, local oscillator and Drive oversampling, host-rate recording, and the current Filter topology and controls. The native four-to-one converter and output FIR remain subject to their existing acceptance and formal contracts.

#### Scenario: Nonaligned browser blocks preserve the host rate

- **WHEN** a browser configuration processes three 37-frame blocks at a 48 kHz host rate
- **THEN** the audio chain and editable matrix each advance 111 samples
- **AND** recording reports 48 kHz

#### Scenario: Browser Play uses the shared Filter and transport

- **WHEN** a user activates audio and presses Play in the default browser patch
- **THEN** the ordinary Sheaf AudioWorklet produces finite audible output
- **AND** Stop releases to silence, with live parameter edits available before restarting.
