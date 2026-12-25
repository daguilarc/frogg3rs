#pragma once

// synth_froggers::FroggersMidiCatalog -- the app's MIDI catalog: the
// actions a controller can dispatch (transport, randomize/reset, page and
// scene selection, BPM), the library kinds the Controllers page keeps
// around for this app (parameter inc/dec, absolute set, push, scene blend,
// hold drill, shift, the gesture jobs), and the device defaults offered from
// the Controllers page's Preset dropdown -- MIDI Fighter Twister, Akai APC40
// mkII (Generic), Akai APC40 mkII (Ableton), Launchpad X, Launchpad Pro
// MK3, Launchpad Mini MK3 and Faderfox UC4. Choosing one adds a row with its
// mappings; The DiegoStack adds the Twister's, the Mini's and the UC4's rows
// together; Custom adds an empty Generic row instead.
//
// Twister: the manual's Utility settings must match this default --
// every encoder set to relative (Enc 3FH/41H, not the factory absolute
// setting), all six side buttons set to CC Hold (127 on press, 0 on
// release, not the factory bank-switch behaviour on the middle pair), and
// Bank Side Buttons unchecked so the side buttons keep this default's CC
// addresses whatever Twister bank is lit. The six side buttons are five
// paired jobs -- a press and a shifted press held under Shift -- plus
// Shift itself: left column top to bottom Page Next/Page Previous,
// Play/Stop, Freeze/Reset Page; right column Scene 1/Scene 2, Randomize
// Page/Randomize All; Shift sits at the bottom right. CC Hold is required
// on every side button because the release is what ends Shift. The
// encoder that moves Crunchy (position kFroggersCrunchySlot) carries a
// shifted job too: while Shift is held, turning it moves the scene blend
// instead and Crunchy does not move; released, the same turn moves
// Crunchy again. The encoder that moves Crispy (position
// kFroggersCrispySlot) carries a shifted job as well: while Shift is
// held, turning it moves the tempo instead and Crispy does not move,
// whichever parameter page is on screen; released, the same turn moves
// Crispy again. The encoder left of Crispy's carries the third: while Shift
// is held, turning it moves Swing instead, on every page. Two pushes have a
// shifted job: Crunchy's opens the LooP page and Crispy's switches Random Hold.
//
// APC40 mkII (Generic): the unit's eight device knobs follow whichever
// Track Select button is lit (track 1 = channel 0), so Track 1 must stay
// selected -- pressing another track moves those eight knobs to another
// channel and they stop responding to this default until Track 1 is
// pressed again. The Ableton default exists to avoid that caveat: it
// opens with a connect-time message that keeps the unit's sixteen knobs
// on channel 0 regardless of which track is selected. The cost is that
// every button LED on the unit is host-controlled in that mode, and this
// default sends none, so its buttons stay dark; Generic mode lights its
// own buttons and rings itself.

#include "FroggersParameters.hpp"
#include "FroggersUiSurface.hpp"

#include "synth/MidiAppCatalog.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace synth_froggers {

namespace {

// A momentary control that fires one app action on press and nothing on
// release. The dispatched action's catalog index is resolved by the
// engine at runtime, not stored here. When shiftedAction is non-empty, the
// button fires that second action instead while a Shift button on the
// same controller is held.
inline synth::MidiControllerSystemMessageAssociation AppActionButton(synth::MidiControlAddress address,
                                                                       std::string action, std::string value,
                                                                       std::string shiftedAction = {},
                                                                       std::string shiftedValue = {}) {
    synth::MidiControllerSystemMessageAssociation association;
    association.control = address;
    association.press = synth::MessageIn::AppAction(0, 0, 0.0f);
    association.release = std::nullopt;
    association.outputFeedback = false;
    association.appAction = std::move(action);
    association.appActionValue = std::move(value);
    if (!shiftedAction.empty()) {
        association.shiftedPress = synth::MessageIn::AppAction(0, 0, 0.0f);
        association.shiftedAppAction = std::move(shiftedAction);
        association.shiftedAppActionValue = std::move(shiftedValue);
    }
    return association;
}

// A momentary control that holds a state while pressed and releases it on
// lift: Hold Drill on the APC40, Shift on the Twister. `kind` is one of
// those two; each call site passes it as a literal.
inline synth::MidiControllerSystemMessageAssociation HeldButton(synth::MidiControlAddress address,
                                                                  synth::UISystemMessage kind) {
    const bool drill = kind == synth::UISystemMessage::HoldDrill;
    synth::MidiControllerSystemMessageAssociation association;
    association.control = address;
    association.press = drill ? synth::MessageIn::HoldDrill(0, true) : synth::MessageIn::Shift(0, true);
    association.release = drill ? synth::MessageIn::HoldDrill(0, false) : synth::MessageIn::Shift(0, false);
    association.outputFeedback = false;
    return association;
}

// A button that does one of the library's own jobs, with the press, release and
// light the Controllers page itself gives that job. The caller gives the
// address. `gestureIx` matters only to a gesture job.
inline synth::MidiControllerSystemMessageAssociation LibraryButton(synth::UISystemMessage kind,
                                                                   std::size_t gestureIx) {
    return synth::MakeUISystemMessageAssociation({.label = {}, .message = kind}, gestureIx);
}

inline synth::MidiAppDeviceDefault TwisterDeviceDefault() {
    synth::MidiAppDeviceDefault device;
    device.id = "froggers.twister";
    device.displayName = "MIDI Fighter Twister";
    device.kind = synth::MidiProfileKind::MfTwister;
    // "Midi Fighter Twister" is the library's own descriptor alias
    // (ControllerWizard.cpp's file-local kMfTwisterAlias, not exported from
    // a header), matching the desktop USB product string the firmware
    // reports. On Android, a MIDI 1.0 USB device with no name of its own
    // exposes one ALSA/USB MIDI port per direction, and Android names each
    // "<manufacturer> <product> Output Port N" (rawMidi Direction OUTPUT --
    // i.e. FROM the device, which is this application's INPUT) or "...
    // Input Port N" (INTO the device, this application's OUTPUT); "DJ
    // TechTools" is the Twister's own USB manufacturer string, "Midi
    // Fighter Twister" its product string. That direction-suffix handling
    // lives in MatchesAnyAlias itself (ControllerWizard.cpp), which also
    // accepts a reported name that, after removing a trailing " Output Port
    // N"/" Input Port N", ends with " " followed by one of these aliases --
    // so the single desktop-shaped alias below is enough for every preset in
    // this catalog, including this one, on Android too; no device needs its
    // own Android-specific alias string added here. See
    // FroggersControllersPageTests.cpp's own
    // launchpad_presets_pair_with_the_port_names_a_host_reports for the
    // same direction-flip rule applied to every other class-compliant
    // controller this catalog offers.
    device.inputAliases = {"Midi Fighter Twister"};
    device.outputAliases = {"Midi Fighter Twister"};

    synth::MidiControllerProfileConfig config;
    config.encoderInput = synth::EncoderMidiInConfig::TwisterDefault(0);
    // Crunchy's own turn gets a second job under Shift: the scene blend.
    // Crispy's own turn gets a second job under Shift too: the tempo. Both
    // are found by slot, not by writing a CC number into this preset again.
    // The loop does not break on the first match: Crispy (position 14)
    // comes before Crunchy (position 15) in turn order, so breaking early
    // would stop at Crispy and silently leave Crunchy's shifted job unset.
    // The knob left of Crispy gets Swing, whichever parameter it holds.
    constexpr std::size_t kSwingSlot = kFroggersCrispySlot - 1;
    for (synth::EncoderMidiMapping& turn : config.encoderInput->turns) {
        if (turn.position == kFroggersCrunchySlot) {
            turn.shiftedJob = synth::EncoderShiftedJob::SceneBlend;
        }
        if (turn.position == kFroggersCrispySlot) {
            turn.shiftedJob = synth::EncoderShiftedJob::TempoBpm;
        }
        if (turn.position == kSwingSlot) {
            turn.shiftedJob = synth::EncoderShiftedJob::AppAction;
            turn.shiftedAppAction = FroggersActions::kSwing;
        }
    }
    // The Twister has no spare side button, so under Shift Crunchy's push
    // presses L∞P and Crispy's push presses Random Hold, beside their shifted
    // turns.
    for (synth::EncoderMidiMapping& push : config.encoderInput->pushes) {
        if (push.position == kFroggersCrunchySlot || push.position == kFroggersCrispySlot) {
            push.shiftedJob = synth::EncoderShiftedJob::AppAction;
            push.shiftedAppAction =
                push.position == kFroggersCrunchySlot ? FroggersActions::kLoopPage : FroggersActions::kRandomHold;
        }
    }
    config.encoderOutput = synth::EncoderMidiOutConfig::TwisterDefault(0);
    config.systemMessages = {
        AppActionButton(synth::MidiControlAddress{.channel = 3, .cc = 8}, FroggersActions::kPageNext, "",
                         FroggersActions::kPagePrevious, ""),
        AppActionButton(synth::MidiControlAddress{.channel = 3, .cc = 9}, FroggersActions::kPlay, "",
                         FroggersActions::kStop, ""),
        AppActionButton(synth::MidiControlAddress{.channel = 3, .cc = 10}, FroggersActions::kFreeze, "",
                         FroggersActions::kResetPage, ""),
        AppActionButton(synth::MidiControlAddress{.channel = 3, .cc = 11}, FroggersActions::kSceneSelect, "0",
                         FroggersActions::kSceneSelect, "1"),
        AppActionButton(synth::MidiControlAddress{.channel = 3, .cc = 12}, FroggersActions::kRandomizePage, "",
                         FroggersActions::kRandomizeAll, ""),
        HeldButton(synth::MidiControlAddress{.channel = 3, .cc = 13}, synth::UISystemMessage::Shift),
    };
    device.config = std::move(config);
    return device;
}

// The two APC40 mkII defaults share this control table; the Ableton
// default is built from the Generic one, adding only the connect-time
// SysEx message, so the two tables stay one definition.
inline synth::MidiControllerProfileConfig Apc40BaseConfig() {
    std::vector<synth::EncoderMidiMapping> turns;
    for (std::size_t ix = 0; ix < 8; ++ix) {
        turns.push_back({.control = {.channel = 0, .cc = static_cast<std::uint8_t>(48 + ix)},
                         .slotIx = 0,
                         .position = ix});
    }
    for (std::size_t ix = 0; ix < 8; ++ix) {
        turns.push_back({.control = {.channel = 0, .cc = static_cast<std::uint8_t>(16 + ix)},
                         .slotIx = 0,
                         .position = 8 + ix});
    }

    auto note = [](std::uint8_t number) {
        return synth::MidiControlAddress{.channel = 0, .cc = number, .type = synth::MidiControlType::Note};
    };
    std::vector<synth::MidiControllerSystemMessageAssociation> messages;
    messages.push_back(HeldButton(note(98), synth::UISystemMessage::HoldDrill));
    messages.push_back(AppActionButton(note(91), FroggersActions::kPlay, ""));
    messages.push_back(AppActionButton(note(92), FroggersActions::kStop, ""));
    messages.push_back(AppActionButton(note(93), FroggersActions::kRecord, ""));
    messages.push_back(AppActionButton(note(82), FroggersActions::kSceneSelect, "0"));
    messages.push_back(AppActionButton(note(83), FroggersActions::kSceneSelect, "1"));
    messages.push_back(AppActionButton(note(97), FroggersActions::kPagePrevious, ""));
    messages.push_back(AppActionButton(note(96), FroggersActions::kPageNext, ""));
    messages.push_back(AppActionButton(note(62), FroggersActions::kRandomizePage, ""));
    messages.push_back(AppActionButton(note(63), FroggersActions::kRandomizeAll, ""));
    messages.push_back(AppActionButton(note(64), FroggersActions::kResetPage, ""));
    messages.push_back(AppActionButton(note(65), FroggersActions::kResetAll, ""));
    messages.push_back(AppActionButton(note(81), FroggersActions::kFreeze, ""));
    for (std::size_t ix = 0; ix < kFroggersPageCount; ++ix) {
        messages.push_back(AppActionButton(
            synth::MidiControlAddress{.channel = static_cast<std::uint8_t>(ix),
                                      .cc = 52,
                                      .type = synth::MidiControlType::Note},
            FroggersActions::kPageSelect, std::to_string(FroggersBankAtDisplayPosition(ix))));
    }

    synth::MidiControllerProfileConfig config;
    config.encoderInput = synth::EncoderMidiInConfig{.mode = synth::EncoderMode::Absolute, .turns = std::move(turns)};
    config.systemMessages = std::move(messages);
    config.analogInput = synth::AnalogMidiInConfig{
        .sceneBlend = synth::MidiControlAddress{.channel = 0, .cc = 15},
        .appActions = {{synth::MidiControlAddress{.channel = 0, .cc = 14}, FroggersActions::kBpm, ""}},
    };
    return config;
}

inline synth::MidiAppDeviceDefault Apc40GenericDeviceDefault() {
    synth::MidiAppDeviceDefault device;
    device.id = "froggers.apc40.generic";
    device.displayName = "Akai APC40 mkII (Generic)";
    device.kind = synth::MidiProfileKind::Generic;
    device.inputAliases = {"APC40 mkII"};
    device.outputAliases = {"APC40 mkII"};
    device.config = Apc40BaseConfig();
    return device;
}

inline synth::MidiAppDeviceDefault Apc40AbletonDeviceDefault() {
    synth::MidiAppDeviceDefault device = Apc40GenericDeviceDefault();
    device.id = "froggers.apc40.ableton";
    device.displayName = "Akai APC40 mkII (Ableton)";
    device.config.openSysEx = {{0xF0, 0x47, 0x7F, 0x29, 0x60, 0x00, 0x04, 0x41, 0x09, 0x07, 0x01, 0xF7}};
    return device;
}

// A momentary control that fires one app action on press and nothing on
// release, addressed by Launchpad grid position rather than a MIDI control
// address -- the pad-addressed sibling of AppActionButton above.
inline synth::MidiControllerSystemMessageAssociation LaunchpadPadButton(synth::LaunchpadController controller,
                                                                         int x, int y, std::string action,
                                                                         std::string value) {
    synth::MidiControllerSystemMessageAssociation association;
    association.launchpadPosition = synth::LaunchpadGridPosition{.controller = controller, .x = x, .y = y};
    association.press = synth::MessageIn::AppAction(0, 0, 0.0f);
    association.release = std::nullopt;
    association.outputFeedback = false;
    association.appAction = std::move(action);
    association.appActionValue = std::move(value);
    return association;
}

// The transport/randomize/reset/scene row above the pad grid, the same on all
// three Launchpad models. What the grid and the column beside it do differs:
// AppendLaunchpadPageColumn or AppendLaunchpadGestureGrid below.
inline std::vector<synth::MidiControllerSystemMessageAssociation> LaunchpadTopRow(
    synth::LaunchpadController controller) {
    return {
        LaunchpadPadButton(controller, 0, -1, FroggersActions::kPlay, ""),
        LaunchpadPadButton(controller, 1, -1, FroggersActions::kStop, ""),
        LaunchpadPadButton(controller, 2, -1, FroggersActions::kFreeze, ""),
        LaunchpadPadButton(controller, 3, -1, FroggersActions::kRecord, ""),
        LaunchpadPadButton(controller, 4, -1, FroggersActions::kSceneSelect, "0"),
        LaunchpadPadButton(controller, 5, -1, FroggersActions::kSceneSelect, "1"),
        LaunchpadPadButton(controller, 6, -1, FroggersActions::kRandomizePage, ""),
        LaunchpadPadButton(controller, 7, -1, FroggersActions::kResetPage, ""),
    };
}

// Launchpad X and Pro MK3: the column beside the grid selects pages, and the
// grid is left unmapped.
inline void AppendLaunchpadPageColumn(synth::LaunchpadController controller,
                                      std::vector<synth::MidiControllerSystemMessageAssociation>& associations) {
    for (std::size_t ix = 0; ix < kFroggersPageCount; ++ix) {
        associations.push_back(LaunchpadPadButton(controller, 8, static_cast<int>(ix), FroggersActions::kPageSelect,
                                                    std::to_string(FroggersBankAtDisplayPosition(ix))));
    }
}

inline constexpr std::size_t kLaunchpadGridSide = 8;
static_assert(kLaunchpadGridSide == synth::ParameterManager::kGestureRowLength &&
              kLaunchpadGridSide * kLaunchpadGridSide == FroggersParameterModel::kNumGestures);

// Launchpad Mini MK3: pads are gestures 0 to 63 from the top left. The arrow
// beside each of the first seven rows steps through that row's gestures. The
// eighth button of that column is the unit's Stop/Solo/Mute, and it deletes.
inline void AppendLaunchpadGestureGrid(synth::LaunchpadController controller,
                                       std::vector<synth::MidiControllerSystemMessageAssociation>& associations) {
    const auto add = [&](std::size_t x, std::size_t y, synth::UISystemMessage kind, std::size_t gestureIx = 0) {
        associations.push_back(LibraryButton(kind, gestureIx));
        associations.back().launchpadPosition = synth::LaunchpadGridPosition{
            .controller = controller, .x = static_cast<int>(x), .y = static_cast<int>(y)};
    };
    for (std::size_t y = 0; y < kLaunchpadGridSide; ++y) {
        const std::size_t firstGestureIx = y * kLaunchpadGridSide;
        for (std::size_t x = 0; x < kLaunchpadGridSide; ++x) {
            add(x, y, synth::UISystemMessage::GesturePad, firstGestureIx + x);
        }
        if (y + 1 < kLaunchpadGridSide) {
            add(kLaunchpadGridSide, y, synth::UISystemMessage::StepGestureRow, firstGestureIx);
        } else {
            add(kLaunchpadGridSide, y, synth::UISystemMessage::HoldGestureClear);
        }
    }
}

// The three Launchpad presets below share the top row, the kind and the shape
// of everything else, so one helper builds every descriptor. The aliases are per direction: a
// Launchpad's two endpoints carry the direction word in their names, and it
// is the opposite word on each side, so the application's input is the
// unit's MIDI Out.
inline synth::MidiAppDeviceDefault LaunchpadDeviceDefault(synth::LaunchpadController controller, std::string id,
                                                           std::string displayName,
                                                           std::vector<std::string> inputAliases,
                                                           std::vector<std::string> outputAliases,
                                                           std::vector<std::uint8_t> programmerModeSysEx) {
    synth::MidiAppDeviceDefault device;
    device.id = std::move(id);
    device.displayName = std::move(displayName);
    device.kind = synth::MidiProfileKind::Launchpad;
    device.inputAliases = std::move(inputAliases);
    device.outputAliases = std::move(outputAliases);

    synth::MidiControllerProfileConfig config;
    config.launchpadModel = controller;
    config.systemMessages = LaunchpadTopRow(controller);
    if (controller == synth::LaunchpadController::LaunchpadMiniMk3) {
        AppendLaunchpadGestureGrid(controller, config.systemMessages);
    } else {
        AppendLaunchpadPageColumn(controller, config.systemMessages);
    }
    config.openSysEx = {std::move(programmerModeSysEx)};
    device.config = std::move(config);
    return device;
}

// The MIDI interface, not the DAW interface: the manuals state Programmer
// Mode uses the MIDI interface, and no alias here names a DAW port. A JUCE
// host reports each port as the device name, a space, and the port name, so
// the name to match is "<product> <interface name> In" or "... Out" -- the
// application's input being the unit's MIDI Out. The Mini MK3's two names
// were read from a connected unit; the other two models' are the same
// construction with each model's own interface name and are unconfirmed on
// hardware, which is why each list keeps the shorter forms behind the full
// one for a host that reports one of those instead.
inline synth::MidiAppDeviceDefault LaunchpadXDeviceDefault() {
    return LaunchpadDeviceDefault(synth::LaunchpadController::LaunchpadX, "froggers.launchpad.x", "Launchpad X",
                                   {"Launchpad X LPX MIDI Out", "LPX MIDI", "Launchpad X LPX MIDI",
                                    "Launchpad X"},
                                   {"Launchpad X LPX MIDI In", "LPX MIDI", "Launchpad X LPX MIDI",
                                    "Launchpad X"},
                                   {0xF0, 0x00, 0x20, 0x29, 0x02, 0x0C, 0x0E, 0x01, 0xF7});
}

inline synth::MidiAppDeviceDefault LaunchpadProMk3DeviceDefault() {
    return LaunchpadDeviceDefault(
        synth::LaunchpadController::LaunchpadProMk3, "froggers.launchpad.promk3", "Launchpad Pro MK3",
        {"Launchpad Pro MK3 LPProMK3 MIDI Out", "LPProMK3 MIDI", "Launchpad Pro MK3 LPProMK3 MIDI",
         "Launchpad Pro MK3"},
        {"Launchpad Pro MK3 LPProMK3 MIDI In", "LPProMK3 MIDI", "Launchpad Pro MK3 LPProMK3 MIDI",
         "Launchpad Pro MK3"},
        {0xF0, 0x00, 0x20, 0x29, 0x02, 0x0E, 0x00, 0x11, 0x00, 0x00, 0xF7});
}

inline synth::MidiAppDeviceDefault LaunchpadMiniMk3DeviceDefault() {
    return LaunchpadDeviceDefault(
        synth::LaunchpadController::LaunchpadMiniMk3, "froggers.launchpad.minimk3", "Launchpad Mini MK3",
        {"Launchpad Mini MK3 LPMiniMK3 MIDI Out", "LPMiniMK3 MIDI",
         "Launchpad Mini MK3 LPMiniMK3 MIDI", "Launchpad Mini MK3"},
        {"Launchpad Mini MK3 LPMiniMK3 MIDI In", "LPMiniMK3 MIDI",
         "Launchpad Mini MK3 LPMiniMK3 MIDI", "Launchpad Mini MK3"},
        {0xF0, 0x00, 0x20, 0x29, 0x02, 0x0D, 0x0E, 0x01, 0xF7});
}

// Faderfox UC4, factory setup 01 with its first encoder and fader groups (user manual version 3, "Factory
// settings"): everything on channel 1, faders 1 to 8 on CC 32 to 39, the
// horizontal fader 9 on CC 112, the green buttons on notes 64 to 71, encoder
// pushes 1 to 8 on notes 0 to 7. The unit's Shift and Edit keys send no MIDI,
// so encoder pushes 8 and 5, the two nearest them, do those jobs. Push 7
// switches Random Hold: 6 is beside 5, which deletes.
//
// The gesture numbers put each vertical fader on the Launchpad pad in the
// same column of the bottom row, and the horizontal fader on the pad that ends
// the row above, so the two units work the same gestures in The DiegoStack.
inline synth::MidiAppDeviceDefault FaderfoxUc4DeviceDefault() {
    constexpr std::size_t kVerticalFaders = 8;
    constexpr std::size_t kFirstVerticalGesture = FroggersParameterModel::kNumGestures - kVerticalFaders;
    constexpr std::size_t kHorizontalGesture = kFirstVerticalGesture - 1;

    synth::MidiAppDeviceDefault device;
    device.id = "froggers.faderfox.uc4";
    device.displayName = "Faderfox UC4";
    device.kind = synth::MidiProfileKind::Generic;
    device.inputAliases = {"Faderfox UC4"};
    device.outputAliases = {"Faderfox UC4"};

    synth::AnalogMidiInConfig faders;
    const auto addButton = [&device](std::size_t note, synth::UISystemMessage kind, std::size_t gestureIx = 0) {
        device.config.systemMessages.push_back(LibraryButton(kind, gestureIx));
        device.config.systemMessages.back().control = synth::MidiControlAddress{
            .channel = 0, .cc = static_cast<std::uint8_t>(note), .type = synth::MidiControlType::Note};
    };
    for (std::size_t ix = 0; ix < kVerticalFaders; ++ix) {
        faders.gestures.push_back({.control = {.channel = 0, .cc = static_cast<std::uint8_t>(32 + ix)},
                                   .gestureIx = kFirstVerticalGesture + ix});
        addButton(64 + ix, synth::UISystemMessage::GestureRecord, kFirstVerticalGesture + ix);
    }
    faders.gestures.push_back({.control = {.channel = 0, .cc = 112}, .gestureIx = kHorizontalGesture});
    addButton(7, synth::UISystemMessage::GestureRecord, kHorizontalGesture);
    addButton(4, synth::UISystemMessage::HoldGestureClear);
    device.config.systemMessages.push_back(AppActionButton(
        synth::MidiControlAddress{.channel = 0, .cc = 6, .type = synth::MidiControlType::Note},
        FroggersActions::kRandomHold, ""));
    device.config.analogInput = std::move(faders);
    return device;
}

}  // namespace

inline synth::MidiAppCatalog FroggersMidiCatalog() {
    synth::MidiAppCatalog catalog;
    catalog.actions = {
        {FroggersActions::kPlay, "", "Play", std::nullopt},
        {FroggersActions::kStop, "", "Stop", std::nullopt},
        {FroggersActions::kFreeze, "", "Freeze", std::nullopt},
        {FroggersActions::kRecord, "", "Record", std::nullopt},
        {FroggersActions::kRandomizeAll, "", "Randomize All", std::nullopt},
        {FroggersActions::kRandomizePage, "", "Randomize Page", std::nullopt},
        {FroggersActions::kRandomHold, "", "Random Hold", std::nullopt},
        {FroggersActions::kResetAll, "", "Reset All", std::nullopt},
        {FroggersActions::kResetPage, "", "Reset Page", std::nullopt},
        {FroggersActions::kPagePrevious, "", "Page Previous", std::nullopt},
        {FroggersActions::kPageNext, "", "Page Next", std::nullopt},
    };
    for (std::size_t ix = 0; ix < kFroggersPageCount; ++ix) {
        catalog.actions.push_back(
            {FroggersActions::kPageSelect, std::to_string(FroggersBankAtDisplayPosition(ix)), "Page " + std::to_string(ix + 1), std::nullopt});
    }
    // The LooP page (openspec/specs/froggers-loop-page). A loop is cleared
    // by a double press of its knob, which needs no entry (R40).
    catalog.actions.push_back({FroggersActions::kLoopPage, "", "LooP", std::nullopt});
    catalog.actions.push_back({FroggersActions::kSceneSelect, "0", "Scene 1", std::nullopt});
    catalog.actions.push_back({FroggersActions::kSceneSelect, "1", "Scene 2", std::nullopt});
    catalog.actions.push_back(
        {FroggersActions::kBpm, "", "BPM", std::make_pair(kFroggersBpmMin, kFroggersBpmMax)});
    catalog.actions.push_back({FroggersActions::kSwing, "", "Swing",
                               std::make_pair(kFroggersSwingMin, kFroggersSwingMax), FroggersActions::kSwingTurn});

    catalog.libraryKinds = {
        synth::UISystemMessage::ParamIncDec,
        synth::UISystemMessage::ParamSetAbsolute,
        synth::UISystemMessage::ParamPush,
        synth::UISystemMessage::SetSceneBlend,
        synth::UISystemMessage::HoldDrill,
        synth::UISystemMessage::Shift,
        // Random Hold while the button is down. The Random Hold action above
        // switches it on or off instead.
        synth::UISystemMessage::HoldRandom,
        // Lets a System row hold a button that selects a gesture while
        // held, so a Gestures row bound to the same gesture number can be
        // grouped by that button (Sheaf's own gesture-membership
        // mechanism -- see FroggersMidiCatalogTests.cpp). No
        // ToggleGestureSelect: Frogg3rs offers only the hold form.
        synth::UISystemMessage::HoldGestureSelect,
        synth::UISystemMessage::GesturePad,
        synth::UISystemMessage::GestureRecord,
        synth::UISystemMessage::HoldGestureClear,
        synth::UISystemMessage::StepGestureRow,
    };
    catalog.encoderPressAction = FroggersActions::kEncoderPress;
    catalog.tempoAction = FroggersActions::kBpm;
    catalog.patchCarriesMappings = true;
    // Frogg3rs offers only its own presets: no library device (MF Twister,
    // Launchpad, WRLD.Bldr) is appended for a kind its own device defaults
    // below do not cover.
    catalog.libraryDeviceKinds = {};
    catalog.deviceDefaults = {
        TwisterDeviceDefault(),
        Apc40GenericDeviceDefault(),
        Apc40AbletonDeviceDefault(),
        LaunchpadXDeviceDefault(),
        LaunchpadProMk3DeviceDefault(),
        LaunchpadMiniMk3DeviceDefault(),
        FaderfoxUc4DeviceDefault(),
    };
    catalog.deviceStacks = {
        {.id = "froggers.diegostack",
         .displayName = "The DiegoStack",
         .deviceIds = {"froggers.twister", "froggers.launchpad.minimk3", "froggers.faderfox.uc4"}},
    };
    return catalog;
}

}  // namespace synth_froggers
