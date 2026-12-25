# Design

## D1. State

Sheaf's `ParameterManager` holds it (`RandomHeld`), and publishes it in the UI state. The screen button sends `ToggleRandom`. The presets' controller buttons do what the screen button does (P2, R14). The library's Hold Random job, on while its button is down, can be mapped by hand. Nothing in Froggers keeps a second copy.

## D2. What a press does

`FroggersAppCore::ApplyAppCommand`, `kEncoderPress`, is where every press arrives, from the screen or a controller. While Random Hold is on it rerolls the pressed cell instead of opening a view or recording a loop.

Sheaf's own Random press is not used: it changes only the value, and measures its change from the modulated value, which piles up at the ends of the range (see `PressBankWithRandomValue`).

1. Draw how many levels hold modulation, L, from 1 to 3 (D3).
2. Clear every level below the pressed cell. While a gesture records, the clear goes into the recording by the existing rules.
3. Draw the cell's value: evenly for a knob, by the existing depth law for a depth.
4. Fill each level below the cell down to L. Source counts and depth sizes use the existing Randomize All laws. Below the first level, at least one and on average about half of the depths just drawn get modulation of their own.

A depth's level is its place under its knob, so a level 1 depth pressed in its view fills levels 2 to L, and a level 3 depth gets only a value. A Loop knob gets only a value. Both scenes are written, as the other Randomize buttons do.

## D3. How many levels

Tickets 7, 19 and 12 of 38 for 1, 2 and 3 levels: 18.4%, 50%, 31.6%. The geometric mean is 2.0007. An even split either side of 2 (1:2:1) gives 1.861.

## D4. What Sheaf's state does elsewhere

- Page buttons: Froggers selects banks through `BankSlot::SelectBank`, which ignores the state, so R9 is handled in `ApplyAppCommand`, at `kPageSelect` and `kLoopPage`. Values come from Randomize Page's own `RandomizePageKnobs` on the named bank and not Sheaf's `ApplyModifierToTopLevel`, which would reach Crunchy and has the pile-up described in D2. Modulation is D8. The arrows keep calling `SelectPage`.
- `FroggersModulationDrillIn::Back` and `Refresh` replay presses through `Bank::HandlePress`, which applies the state to each. With it on, connecting an input while a view is open would close the view and move the knob. `PressEncoder` therefore switches the state off around the press it hands to Sheaf and puts it back, which covers both replays and the last cell.
- `ParamIncDec` and `ParamSetAbsolute` go through while it is on (R13): `ParameterManager::ModifierDropsTurns` drops them only under Reset and Random Mod.

A controller's press goes to the message thread and back before it is applied, up to 33 ms later, and the state may have changed by then. So Sheaf stamps the press with the state when it is made, and the app applies it by the stamp. Rebuilding the controller rows lets go of the state, since the release of a held button may never come. Restoring a session in the plugin does too, because it ends by selecting the saved page.

## D5. Recording

Values go through `HandleSetAbsolute`, which joins a recording gesture and writes it in one press. The state is not a parameter, so no gesture or patch stores it.

## D6. Controllers

| Unit | Free |
|---|---|
| Twister | No side button. Under Shift, every encoder push but Crunchy's |
| Launchpad Mini | Nothing: 64 pads, 8 in the column and 8 in the top row all have jobs |
| UC4 | Encoder pushes 1, 2, 3, 4, 6 and 7 |

Push 7 is by push 8, which records. Push 6 is by push 5, which deletes.

## D7. Colours

The button swaps its background and text colours while on. Sheaf's `selected` only brightens a button, so the swap uses the colours a control may carry itself.

## D8. A page button's modulation

`RandomHoldPage` (P7) draws which of the page's knobs get modulation with Randomize All's own draw: one roll of the density die, then that many knobs, each with Randomize All's source count and depth sizes. It covers what Randomize All covers on that page, so the 14 knobs, or Speed, Crispy and Pull on the LooP page. A page's Crispy gets a new value and keeps the modulation it has.

It clears as a pressed knob does (D2), every level, and not as Randomize All does. Randomize All leaves second-level depths in the patch, where they would sound again under a newly drawn first level, and takes them out of a recording.

An open view stays open, on its page or another. Sheaf keeps the depths a view shows when it recycles neutral ones.
