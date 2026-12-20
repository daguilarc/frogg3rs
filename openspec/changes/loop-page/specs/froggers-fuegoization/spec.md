## MODIFIED Requirements

### Requirement: Fuegoization is applied on the parameter filtering seam
Global **Crunchy** and per-bank **Crispy** SHALL be applied by overwriting each parameter's cached knob value between the parameter processing phase-1 and phase-2 steps, using the same seam Sheaf exposes for parameter filtering. Fuegoization SHALL NOT be applied inside the DSP modules and SHALL NOT be applied twice. This governs parameter values. A LooP column's Crispy scrambles the starting point and loudness of its loop's grains inside the loop player, and is defined by `froggers-loop-page`.

<!-- RESTATES-EXCEPT
exactly one application point exists
  keeps: on the phase-1 to phase-2 seam
-->

#### Scenario: Fuego reaches the DSP
- **WHEN** global Crunchy is raised from zero
- **THEN** the value consumed by the DSP for an affected parameter differs from its unfuegoized value
- **THEN** the parameter is warped exactly once per processing block

#### Scenario: Single application point
- **WHEN** the fuego application sites are enumerated
- **THEN** exactly one application point to parameter values exists, on the phase-1 to phase-2 seam

### Requirement: Global Crunchy receives no fuegoization
Ordinary parameters SHALL receive both the global Crunchy stage and their bank's Crispy stage. A bank's Crispy control SHALL receive only the global Crunchy stage. The global Crunchy control itself, being the source of the warp, SHALL receive neither stage. The LooP page's parameters SHALL receive neither stage.

#### Scenario: Crunchy's own value is never warped
- **WHEN** global Crunchy is at any value
- **THEN** Crunchy's own displayed and consumed value is never warped by either stage

#### Scenario: Raising Crunchy does not alter Crunchy's own value
- **WHEN** global Crunchy is raised from zero
- **THEN** Crunchy's own value changes only by the amount the operator dialed in
- **THEN** no fuegoization is applied on top of that dialed-in value

#### Scenario: LooP is outside the cascade
- **WHEN** global Crunchy and every page's Crispy are swept
- **THEN** no LooP parameter value changes
- Check: not yet delivered
