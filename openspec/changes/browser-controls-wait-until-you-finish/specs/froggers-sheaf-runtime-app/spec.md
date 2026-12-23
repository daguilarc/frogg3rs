## ADDED Requirements

### Requirement: A text field takes effect when the player finishes it
On every host, a text field SHALL send its text once per edit, when the player presses Enter, leaves the field or uses another control, and SHALL NOT send text that is still being typed. Text waiting in a field SHALL be sent before the other control's action.

#### Scenario: A half-typed number is never sent
- **WHEN** the browser player selects the text of a field reading 12 and types 74
- **THEN** no action is sent until Enter is pressed, and then exactly one is sent, carrying 74
- Check: `External/Sheaf/projects/synth/browser/tests/ui-backend.spec.ts`, `sends a text field once, when it is finished`.

#### Scenario: Using another control finishes the field first
- **WHEN** the browser player types in one field and then uses another control that does not take focus from it
- **THEN** the field's text is sent, and then the other control's action
- Check: `External/Sheaf/projects/synth/browser/tests/ui-backend.spec.ts`, `sends a waiting text field before another control acts`.

### Requirement: A control follows the app once the player lets go
On every host, a slider SHALL show the app's current value whenever the player is not holding it and a selector SHALL show the app's current choice whenever no choice of the player's is waiting for an answer. Keyboard focus alone SHALL NOT keep either from following the app. A value the player has just set SHALL NOT be replaced by one the app sent before it knew of the change.

#### Scenario: A released slider follows
- **WHEN** the browser player drags the BPM slider, releases it, the app answers, and the app then reports 90
- **THEN** the thumb and the number both read 90
- Check: `External/Sheaf/projects/synth/browser/tests/ui-backend.spec.ts`, `a released slider follows the app`.

#### Scenario: A refused choice is shown as refused
- **WHEN** the browser player picks an output, the app answers, and the app then reports System Default
- **THEN** the selector shows System Default
- Check: `External/Sheaf/projects/synth/browser/tests/ui-backend.spec.ts`, `an answered selector follows the app`.

#### Scenario: A late frame does not undo a fresh choice
- **WHEN** the browser player sets a slider or a selector and a frame carrying the old value arrives before the app has answered
- **THEN** the control keeps the player's value
- Check: `External/Sheaf/projects/synth/browser/tests/ui-backend.spec.ts`, `an unanswered control keeps the player's value`.
