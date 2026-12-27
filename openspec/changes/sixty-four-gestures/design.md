# Design

## D1. What a patch stores

Can an inactive gesture's value matter? Yes, in two ways, both read from `ParameterModulation.cpp`:

- `ComputeRawCenter` mixes the values of both scenes when the gesture is active in either.
- Arming (`HandleIncDec`, `HandleSetAbsolute`) overwrites only the scene the blend is on. The other scene's old value is heard when the blend moves.

So a gesture is stored when it is active in any scene, or when its value in any scene differs from the value a revert gives it (the parameter's default). Everything else is exactly what loading already produces, because `LoadParameterValuesFromJSON` reverts every parameter first.

```
"gestures": { "63": { "values": [0.25, 0.8], "active": [true, false] } }
```

The key is left out when a knob has nothing stored. `gestureValues` and `gestureActive` are gone. An entry whose index is not a gesture this build has, or whose arrays are not one per scene, is skipped.

`RevertAllToDefault` is where gestures are cleared on load. `LoadValuesFromJSON` does not repeat it.

An older build opening a new patch finds neither old key, so it loads every knob and depth with no gestures. A new build opening an older patch does the same.

## D2. Who owns recording

`ParameterManager` does, on the audio thread, because it already owns selection, fader positions and every parameter. The button only says which job was pressed.

| Message | Press | Release |
|---|---|---|
| `GesturePad(g)` | Clear held: clear g. g empty: record g. Otherwise: g on becomes off, off becomes on | Ends a recording this pad began |
| `GestureRecord(g)` | Clear held: clear g. Otherwise start or stop recording g | Ends the recording this press began, if a knob was turned during the press |
| `HoldGestureClear` | clear is held | clear is released |
| `StepGestureRow(g)` | of the eight gestures from g, turns off what is on and turns on the next written one, wrapping | nothing |

Recording g selects it and holds it fully up, so a turn goes to the gesture and not the knob's own value. The position it had is kept and put back when a Record Gesture button ends it; a fader moved meanwhile updates the kept position. A pad always ends off, even when a fader shares its gesture; the fader takes over when next moved.

While a knob is in a recording gesture, only recording gestures move it. It joins at the setting it sounds at, so the joining click moves nothing, and no other gesture on that knob is changed by the turn.

A held or latched button must not outlive the row it is on. Rebuilding the rows ends every recording and lets go of clear, and so do New and loading a patch. A job that ends on release is not offered as a shifted job, because the release of a shifted button sends its ordinary job's release. An unplugged controller keeps clear held until the button is pressed and released again, as Shift does.

Clearing g takes every knob and depth out of it in every scene, puts its stored values back to default, sets its position to 0 and ends any recording of it.

"Empty" is read from the parameters, not remembered, so Reset, loading and New need no extra bookkeeping.

## D3. Lights

One written-gestures mask is published with the rest of the UI state. A pad is dark when empty, dim green when written, green when on, red while recording. A row arrow is lit when its row has something. The clear button is dim red, and red while held. The UC4 is sent a note for its record buttons, so a button set to external display stays lit while recording.

## D4. Gesture numbers

Pads are numbered from the top left, 0 to 63. The UC4 uses 56 to 63 for its vertical faders, alone as well as in the stack. Its horizontal fader is the scene blend (R17). One set of numbers means there is one UC4 preset rather than two, and a patch made with the UC4 alone plays the same in the stack.

## D5. A stack is a list of presets

`MidiAppCatalog::deviceStacks` names presets the catalog already has. The selector offers a stack after the devices. Adding it adds one ordinary row per device, bound to that device's ports, all in one commit. Each row keeps its own preset, so Restore, renaming and unplugging work as they do now. A device that already has a row from the same preset is left as it is. If all of them do, nothing is added and the status line says so.

## D6. Squares

Up to 16 gestures: unchanged positions. More: the first 15 by number, and a sixteenth square reading "+N". Measured: with 17 the third row starts one square above the dial's centre, where the modulator squares are; with 64 it runs six squares into them.

White on `Color::Grey` (128,128,128) as the square draws it measures 4.51:1, above the 4.5:1 asked of small text.
