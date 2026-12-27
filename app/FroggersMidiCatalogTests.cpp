// FroggersMidiCatalogTests.cpp -- proves the app's MIDI catalog
// (FroggersMidiCatalog.hpp) actually reaches the screen's own state: every
// catalog action, pushed as a MIDI message on Engine::MidiBus() and dispatched
// through the message thread exactly as a real controller would, moves the
// same observable the screen's own HandleAction branch moves; a MIDI encoder
// push drills in the same way the on-screen press does, and never opens the
// library's own modulation view; the catalog names every action the screen
// routes and nothing else; and the three device defaults validate against the
// library's per-kind support and address exactly the documented controls.
//
// Drives a real synth_froggers::FroggersApp through synth_rig::SynthRig, same
// convention as FroggersSurfaceTests.cpp -- pushing on the MIDI bus and
// letting the rig's own per-block message-thread tick carry the dispatch
// through, rather than calling FroggersUiSurface::HandleAction directly,
// since the MIDI catalog's index-based dispatch (Engine::MessageThreadTick)
// is what is under test here.

#include "Froggers.hpp"
#include "FroggersMidiCatalog.hpp"
#include "FroggersParameters.hpp"
#include "FroggersUiSurface.hpp"
#include "support/SynthRig.hpp"

#include "synth/ControllerWizard.hpp"
#include "synth/MidiAppCatalog.hpp"
#include "synth/MidiConfigViewModel.hpp"
#include "synth/MidiController.hpp"
#include "synth/ParameterModulation.hpp"

#ifdef JUCE_MAJOR_VERSION
#error "Froggers MIDI catalog tests must not see JUCE headers"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

struct TestCase {
    const char* name;
    void (*fn)();
};

std::vector<TestCase>& Registry() {
    static std::vector<TestCase> tests;
    return tests;
}

struct Register {
    Register(const char* name, void (*fn)()) {
        Registry().push_back({name, fn});
    }
};

#define TEST_CASE(name)                     \
    void name();                            \
    Register reg_##name(#name, &name);      \
    void name()

#define REQUIRE_TRUE(expr)                                                       \
    do {                                                                         \
        if (!(expr)) {                                                          \
            std::ostringstream oss;                                             \
            oss << __FILE__ << ":" << __LINE__ << " requirement failed: " #expr; \
            throw std::runtime_error(oss.str());                                \
        }                                                                        \
    } while (false)

// Same shape as REQUIRE_TRUE, but the failure text names the catalog entry
// (action and value) under test, so a failing entry reads e.g.
// "froggers.bank.select 3: ...".
// A gesture's own CC-driven value smooths toward its target rather than
// jumping (see the gesture's own analog input smoothing), so a reading
// taken shortly after moving the Gestures CC can sit a hair off its settled
// limit; GetRaw comparisons that follow a CC move use this instead of exact
// equality, while SceneCenter (a plain committed write, never smoothed)
// keeps exact comparisons throughout.
bool NearlyEqual(float a, float b, float epsilon = 1e-3f) {
    return std::fabs(a - b) < epsilon;
}

void RequireForAction(const synth::MidiAppAction& entry, bool condition, const std::string& what) {
    if (!condition) {
        std::ostringstream oss;
        oss << entry.action << " " << entry.value << ": " << what;
        throw std::runtime_error(oss.str());
    }
}

// Looks up one device default by id, for the Launchpad-specific tests below
// that check one named preset at a time rather than walking the whole
// catalog by position. Throws (failing the calling test) when the id is
// missing, so a typo in a preset's id shows up at the lookup site.
const synth::MidiAppDeviceDefault& RequireDeviceDefault(const synth::MidiAppCatalog& catalog,
                                                          const std::string& id) {
    for (const synth::MidiAppDeviceDefault& device : catalog.deviceDefaults) {
        if (device.id == id) {
            return device;
        }
    }
    throw std::runtime_error("device default not found: " + id);
}

struct LaunchpadPresetId {
    const char* id;
    synth::LaunchpadController controller;
};

constexpr LaunchpadPresetId kLaunchpadPresetIds[] = {
    {"froggers.launchpad.x", synth::LaunchpadController::LaunchpadX},
    {"froggers.launchpad.promk3", synth::LaunchpadController::LaunchpadProMk3},
    {"froggers.launchpad.minimk3", synth::LaunchpadController::LaunchpadMiniMk3},
};

synth::RuntimeDataPaths UseScratchRuntimeDataPaths(const char* testName) {
    const std::filesystem::path dataRoot =
        std::filesystem::temp_directory_path() / "froggers-midi-catalog-tests" / testName;
    std::filesystem::remove_all(dataRoot);
    synth::RuntimeDataPaths paths = synth::RuntimeDataPaths::FromDataRoot(dataRoot);
    std::filesystem::create_directories(paths.patchesRoot);
    return paths;
}

// Generous margin for the two-hop settle a dispatched action needs: the
// message-thread tick that runs the app's HandleAction branch (immediate for
// a direct atomic write, e.g. FreezeLatched), then the following block's own
// bus drain for anything HandleAction only queued (a pushed MessageIn::
// Start/Stop/AppCommand the audio thread applies), plus the display atomics
// ProcessBlock() publishes at the end of that block.
constexpr std::size_t kSettleBlocks = 6;

using Rig = synth_rig::SynthRig<synth_froggers::FroggersApp>;

void PushAppAction(Rig& rig, std::size_t catalogIx, float value) {
    REQUIRE_TRUE(rig.Engine().MidiBus().Push(synth::MessageIn::AppAction(0, catalogIx, value)));
    rig.RunBlocks(kSettleBlocks);
}

std::vector<float> SnapshotAllParams(synth_froggers::FroggersApp& app) {
    std::vector<float> values;
    values.reserve(synth_froggers::kFroggersPageCount * synth_froggers::kFroggersParamsPerBank);
    for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount; ++bankIx) {
        for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot) {
            values.push_back(app.Parameters().PageParameter(bankIx, slot).SceneCenter(0));
        }
    }
    return values;
}

// ---------------------------------------------------------------------------
// midi_app_action_walk_moves_the_state_the_screen_moves
// ---------------------------------------------------------------------------
//
// Observables used per action (the same state HandleAction's own branch
// moves, read straight off the app/engine rather than re-deriving it):
//   Play              -- the engine's clock diagnostics read Running,
//                        FreezeLatched() false
//   Stop              -- the engine's clock diagnostics read Stopped
//   Freeze            -- FreezeLatched() toggles true (Stop, just before it
//                        in catalog order, always clears the latch first)
//   Record            -- after an inline Play push, RecordArmed() true, then
//                        false after a second Record push
//   Randomize All/Page -- some FroggersParameterModel value changes
//   Reset All/Page     -- every checked value returns to its startup-patch
//                        default (RandomizeAll/Page, earlier in the same
//                        catalog order, is what dirtied it)
//   Page Previous/Next -- ActivePageIndex() moves by -1/+1 mod page count
//   Page N              -- ActivePageIndex() == N
//   Scene 1/2           -- Manager().Scene().blend reads 0.0/1.0
//   BPM                 -- the engine's clock diagnostics read the midpoint
//                          of [kFroggersBpmMin, kFroggersBpmMax] for value
//                          0.5
TEST_CASE(midi_app_action_walk_moves_the_state_the_screen_moves) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("app_action_walk"));
    rig.RunBlocks(4);

    synth_froggers::FroggersApp& app = rig.Application();
    const synth::MidiAppCatalog catalog = app.MidiCatalog();

    // Every startup-patch default, captured before any action runs, so the
    // Reset checks below compare against what a fresh launch actually shows.
    const std::vector<float> defaultValues = SnapshotAllParams(app);

    for (std::size_t ix = 0; ix < catalog.actions.size(); ++ix) {
        const synth::MidiAppAction& entry = catalog.actions[ix];

        if (entry.action == synth_froggers::FroggersActions::kPlay) {
            PushAppAction(rig, ix, 0.0f);
            RequireForAction(entry, synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()),
                              "must start the transport");
            RequireForAction(entry, !app.FreezeLatched(), "must clear the Freeze latch");
        } else if (entry.action == synth_froggers::FroggersActions::kStop) {
            PushAppAction(rig, ix, 0.0f);
            RequireForAction(entry, !synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()),
                              "must stop the transport");
        } else if (entry.action == synth_froggers::FroggersActions::kFreeze) {
            PushAppAction(rig, ix, 0.0f);
            RequireForAction(entry, app.FreezeLatched(), "must toggle the Freeze latch on");
        } else if (entry.action == synth_froggers::FroggersActions::kRecord) {
            const std::optional<std::size_t> playIx =
                synth::FindMidiAppAction(catalog, synth_froggers::FroggersActions::kPlay, "");
            REQUIRE_TRUE(playIx.has_value());
            PushAppAction(rig, *playIx, 0.0f);
            RequireForAction(entry, synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()),
                              "Play must be running before Record is tested");

            PushAppAction(rig, ix, 0.0f);
            RequireForAction(entry, app.RecordArmed(), "first Record must arm recording");
            PushAppAction(rig, ix, 0.0f);
            RequireForAction(entry, !app.RecordArmed(), "second Record must stop recording");
        } else if (entry.action == synth_froggers::FroggersActions::kRandomizeAll ||
                   entry.action == synth_froggers::FroggersActions::kRandomizePage) {
            const std::vector<float> before = SnapshotAllParams(app);
            PushAppAction(rig, ix, 0.0f);
            const std::vector<float> after = SnapshotAllParams(app);
            bool anyDifference = false;
            for (std::size_t i = 0; i < before.size(); ++i) {
                if (std::fabs(before[i] - after[i]) > 1.0e-6f) {
                    anyDifference = true;
                    break;
                }
            }
            RequireForAction(entry, anyDifference, "must change at least one parameter value");
        } else if (entry.action == synth_froggers::FroggersActions::kRandomHold) {
            PushAppAction(rig, ix, 0.0f);
            RequireForAction(entry, rig.Engine().Manager().RandomHeld(), "must switch Random Hold on");
            PushAppAction(rig, ix, 0.0f);
            RequireForAction(entry, !rig.Engine().Manager().RandomHeld(), "must switch Random Hold off again");
        } else if (entry.action == synth_froggers::FroggersActions::kResetAll) {
            float maxAbsDeltaBefore = 0.0f;
            {
                const std::vector<float> current = SnapshotAllParams(app);
                for (std::size_t i = 0; i < current.size(); ++i) {
                    maxAbsDeltaBefore = std::max(maxAbsDeltaBefore, std::fabs(current[i] - defaultValues[i]));
                }
            }
            RequireForAction(entry, maxAbsDeltaBefore > 0.01f,
                              "the preceding Randomize entries must have moved something away from default first");

            PushAppAction(rig, ix, 0.0f);
            float maxAbsDeltaAfter = 0.0f;
            {
                const std::vector<float> current = SnapshotAllParams(app);
                for (std::size_t i = 0; i < current.size(); ++i) {
                    maxAbsDeltaAfter = std::max(maxAbsDeltaAfter, std::fabs(current[i] - defaultValues[i]));
                }
            }
            RequireForAction(entry, maxAbsDeltaAfter < 1.0e-6f, "must return every page to its default values");
        } else if (entry.action == synth_froggers::FroggersActions::kResetPage) {
            // Dirty the current page again first -- a reset measured against
            // a page that never moved would prove nothing.
            const std::optional<std::size_t> randomizePageIx =
                synth::FindMidiAppAction(catalog, synth_froggers::FroggersActions::kRandomizePage, "");
            REQUIRE_TRUE(randomizePageIx.has_value());
            PushAppAction(rig, *randomizePageIx, 0.0f);

            const std::size_t bankIx = app.ActivePageIndex();
            const std::size_t base = bankIx * synth_froggers::kFroggersParamsPerBank;
            float maxAbsDeltaBefore = 0.0f;
            for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot) {
                maxAbsDeltaBefore = std::max(
                    maxAbsDeltaBefore,
                    std::fabs(app.Parameters().PageParameter(bankIx, slot).SceneCenter(0) - defaultValues[base + slot]));
            }
            RequireForAction(entry, maxAbsDeltaBefore > 0.01f, "Randomize Page must have moved something first");

            PushAppAction(rig, ix, 0.0f);
            float maxAbsDeltaAfter = 0.0f;
            for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot) {
                maxAbsDeltaAfter = std::max(
                    maxAbsDeltaAfter,
                    std::fabs(app.Parameters().PageParameter(bankIx, slot).SceneCenter(0) - defaultValues[base + slot]));
            }
            RequireForAction(entry, maxAbsDeltaAfter < 1.0e-6f, "must return the current page to its default values");
        } else if (entry.action == synth_froggers::FroggersActions::kPagePrevious) {
            const std::size_t before = app.ActivePageIndex();
            PushAppAction(rig, ix, 0.0f);
            const std::size_t expected =
                (before + synth_froggers::kFroggersPageCount - 1) % synth_froggers::kFroggersPageCount;
            RequireForAction(entry, app.ActivePageIndex() == expected, "must move to the previous page");
        } else if (entry.action == synth_froggers::FroggersActions::kPageNext) {
            const std::size_t before = app.ActivePageIndex();
            PushAppAction(rig, ix, 0.0f);
            const std::size_t expected = (before + 1) % synth_froggers::kFroggersPageCount;
            RequireForAction(entry, app.ActivePageIndex() == expected, "must move to the next page");
        } else if (entry.action == synth_froggers::FroggersActions::kPageSelect) {
            PushAppAction(rig, ix, 0.0f);
            const std::size_t expected = static_cast<std::size_t>(std::stoul(entry.value));
            RequireForAction(entry, app.ActivePageIndex() == expected, "must select the named page");
        } else if (entry.action == synth_froggers::FroggersActions::kLoopPage) {
            PushAppAction(rig, ix, 0.0f);
            RequireForAction(entry,
                             synth_froggers::FroggersVisiblePageIndex(rig.Engine().Context()) ==
                                 synth_froggers::kFroggersLoopPageIndex,
                             "must show the LooP page");
        } else if (entry.action == synth_froggers::FroggersActions::kSceneSelect) {
            PushAppAction(rig, ix, 0.0f);
            const float expected = entry.value == "0" ? 0.0f : 1.0f;
            RequireForAction(entry, std::fabs(rig.Engine().Manager().Scene().blend - expected) < 1.0e-6f,
                              "must set the scene blend to its named extreme");
        } else if (entry.action == synth_froggers::FroggersActions::kBpm) {
            PushAppAction(rig, ix, 0.5f);
            const double expected = static_cast<double>(synth_froggers::kFroggersBpmMin) +
                                    0.5 * static_cast<double>(synth_froggers::kFroggersBpmMax -
                                                              synth_froggers::kFroggersBpmMin);
            RequireForAction(entry,
                              std::fabs(rig.Engine().Context().clockDiagnostics->Snapshot().currentBpm - expected) <
                                  0.5,
                              "must set the displayed tempo to the midpoint of its range");
        } else if (entry.action == synth_froggers::FroggersActions::kSwing) {
            PushAppAction(rig, ix, 0.5f);
            RequireForAction(entry, app.SwingPercent() == 25.0f, "must set Swing to the midpoint of its range");
        } else {
            PushAppAction(rig, ix, 0.0f);
            RequireForAction(entry, false, "no observable wired for this action in the test");
        }
    }
}

// ---------------------------------------------------------------------------
// midi_encoder_push_drills_like_the_screen_press
// ---------------------------------------------------------------------------
TEST_CASE(midi_encoder_push_drills_like_the_screen_press) {
    const std::array<std::size_t, 4> expectedLevels = {1, 2, 3, 3};

    // (DrillLevel(), ShowingModulation()) after each of the four presses --
    // recorded for both paths and compared step by step below, rather than
    // asserted against a fixed expectation, so the two paths are proven
    // identical rather than each merely matching a guess. Both are expected
    // to show the modulation view once drilled in (level > 0): that is the
    // correct, in-sync rendering signal, not the desync the catalog fixes
    // (the pre-fix defect was the view opening while DrillLevel() stayed at
    // 0, not the view being open at level > 0).
    using StepPair = std::pair<std::size_t, bool>;
    std::array<StepPair, 4> midiSteps{};
    std::array<StepPair, 4> screenSteps{};

    {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("encoder_push_midi"));
        rig.RunBlocks(4);
        synth_froggers::FroggersApp& app = rig.Application();

        for (std::size_t i = 0; i < expectedLevels.size(); ++i) {
            REQUIRE_TRUE(rig.Engine().MidiBus().Push(synth::MessageIn::ParamPush(0, /*slotIx=*/0, /*position=*/3)));
            rig.RunBlocks(kSettleBlocks);
            REQUIRE_TRUE(app.DrillLevel() == expectedLevels[i]);
            midiSteps[i] = {app.DrillLevel(), app.ActiveDrillIn().BankRef().ShowingModulation()};
        }
    }

    {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("encoder_press_direct"));
        rig.RunBlocks(4);
        synth_froggers::FroggersApp& app = rig.Application();

        for (std::size_t i = 0; i < expectedLevels.size(); ++i) {
            app.PortableSurface().DispatchAction(
                synth::ui::Action::WithValue(synth_froggers::FroggersActions::kEncoderPress, "3"));
            rig.RunBlocks(kSettleBlocks);
            REQUIRE_TRUE(app.DrillLevel() == expectedLevels[i]);
            screenSteps[i] = {app.DrillLevel(), app.ActiveDrillIn().BankRef().ShowingModulation()};
        }
    }

    for (std::size_t i = 0; i < midiSteps.size(); ++i) {
        std::ostringstream oss;
        oss << "step " << i << ": MIDI push gave (" << midiSteps[i].first << ", "
            << (midiSteps[i].second ? "true" : "false") << ") but the screen's own encoder press gave ("
            << screenSteps[i].first << ", " << (screenSteps[i].second ? "true" : "false") << ")";
        if (midiSteps[i] != screenSteps[i]) {
            throw std::runtime_error(oss.str());
        }
    }
}

// ---------------------------------------------------------------------------
// catalog_names_every_front_screen_action
// ---------------------------------------------------------------------------
TEST_CASE(catalog_names_every_front_screen_action) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();

    std::set<std::string> catalogActionNames;
    for (const synth::MidiAppAction& entry : catalog.actions) {
        catalogActionNames.insert(entry.action);
    }

    // Every FroggersActions constant, minus the seven that are not
    // MIDI-mappable actions -- each with the reason it is excluded:
    std::set<std::string> screenActionNames = {
        synth_froggers::FroggersActions::kPlay,          synth_froggers::FroggersActions::kStop,
        synth_froggers::FroggersActions::kFreeze,        synth_froggers::FroggersActions::kRecord,
        synth_froggers::FroggersActions::kRandomizeAll,  synth_froggers::FroggersActions::kRandomizePage,
        synth_froggers::FroggersActions::kResetAll,      synth_froggers::FroggersActions::kResetPage,
        synth_froggers::FroggersActions::kPageSelect,    synth_froggers::FroggersActions::kPagePrevious,
        synth_froggers::FroggersActions::kPageNext,      synth_froggers::FroggersActions::kSceneSelect,
        synth_froggers::FroggersActions::kBpm,           synth_froggers::FroggersActions::kSwing,
        synth_froggers::FroggersActions::kLoopPage,      synth_froggers::FroggersActions::kRandomHold,
    };
    // kSwingTurn       -- what an encoder turn aimed at kSwing dispatches, not a listed action.
    // kSceneBlend      -- offered as the library's own analog Scene Blend kind, not an app action.
    // kEncoderPress    -- the catalog's own encoderPressAction, not a listed action.
    // kEncoderDrag     -- the screen's mouse route into the library's ParamIncDec.
    // kInputSelect     -- the plugin host's input picker, not offered.
    // kViewportWidth   -- the browser shell's reported viewport width, not a control.
    // kViewportMobileWeb -- browser phone identity, not a MIDI control.
    REQUIRE_TRUE(screenActionNames.count(synth_froggers::FroggersActions::kSceneBlend) == 0);
    REQUIRE_TRUE(screenActionNames.count(synth_froggers::FroggersActions::kEncoderPress) == 0);
    REQUIRE_TRUE(screenActionNames.count(synth_froggers::FroggersActions::kEncoderDrag) == 0);
    REQUIRE_TRUE(screenActionNames.count(synth_froggers::FroggersActions::kInputSelect) == 0);
    REQUIRE_TRUE(screenActionNames.count(synth_froggers::FroggersActions::kViewportWidth) == 0);
    REQUIRE_TRUE(screenActionNames.count(synth_froggers::FroggersActions::kViewportMobileWeb) == 0);

    REQUIRE_TRUE(catalogActionNames == screenActionNames);
    REQUIRE_TRUE(catalog.encoderPressAction == synth_froggers::FroggersActions::kEncoderPress);
}

// ---------------------------------------------------------------------------
// catalog_names_the_bpm_action_as_its_tempo_action
// ---------------------------------------------------------------------------
TEST_CASE(catalog_names_the_bpm_action_as_its_tempo_action) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    REQUIRE_TRUE(catalog.tempoAction == synth_froggers::FroggersActions::kBpm);

    const std::optional<std::size_t> tempoActionIx =
        synth::FindMidiAppAction(catalog, catalog.tempoAction, "");
    REQUIRE_TRUE(tempoActionIx.has_value());
    const synth::MidiAppAction& tempoAction = catalog.actions[*tempoActionIx];
    REQUIRE_TRUE(tempoAction.analogRange.has_value());
    REQUIRE_TRUE(tempoAction.analogRange->first == synth_froggers::kFroggersBpmMin);
    REQUIRE_TRUE(tempoAction.analogRange->second == synth_froggers::kFroggersBpmMax);
}

// ---------------------------------------------------------------------------
// device_defaults_are_valid_and_address_exactly_the_documented_controls
// ---------------------------------------------------------------------------
TEST_CASE(device_defaults_are_valid_and_address_exactly_the_documented_controls) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    REQUIRE_TRUE(catalog.deviceDefaults.size() == 7);

    // Every default must validate against the same per-kind validator the
    // runtime uses (MidiInstrumentConfig::AddController's own check).
    for (const synth::MidiAppDeviceDefault& device : catalog.deviceDefaults) {
        synth::MidiControllerSlot slot;
        slot.name = device.id;
        slot.kind = device.kind;
        slot.config = device.config;
        std::string reason;
        const bool valid = synth::SlotValidForKind(slot, &reason);
        if (!valid) {
            std::cout << "  [" << device.id << "] validator reason: " << reason << "\n";
        }
        REQUIRE_TRUE(valid);
    }

    const synth::MidiAppDeviceDefault& twister = catalog.deviceDefaults[0];
    const synth::MidiAppDeviceDefault& generic = catalog.deviceDefaults[1];
    const synth::MidiAppDeviceDefault& ableton = catalog.deviceDefaults[2];

    REQUIRE_TRUE(twister.id == "froggers.twister");
    REQUIRE_TRUE(generic.id == "froggers.apc40.generic");
    REQUIRE_TRUE(ableton.id == "froggers.apc40.ableton");
    REQUIRE_TRUE(twister.id != generic.id);
    REQUIRE_TRUE(twister.id != ableton.id);
    REQUIRE_TRUE(generic.id != ableton.id);

    // --- Twister -----------------------------------------------------
    REQUIRE_TRUE(twister.kind == synth::MidiProfileKind::MfTwister);
    REQUIRE_TRUE(twister.config.encoderInput.has_value());
    REQUIRE_TRUE(twister.config.encoderInput->turns.size() == 16);
    REQUIRE_TRUE(twister.config.encoderInput->pushes.size() == 16);

    // Exactly three Twister turns carry a shifted job: Crunchy's, Scene
    // blend; Crispy's, Tempo; and the one left of Crispy's, Swing. Every other turn carries none. Exactly one push does:
    // Crunchy's, L∞P (R46); every other push carries none.
    std::size_t twisterShiftedTurnCount = 0;
    std::optional<synth::EncoderShiftedJob> crunchyShiftedJob;
    std::optional<synth::EncoderShiftedJob> crispyShiftedJob;
    for (const synth::EncoderMidiMapping& turn : twister.config.encoderInput->turns) {
        if (turn.position == synth_froggers::kFroggersCrunchySlot) {
            crunchyShiftedJob = turn.shiftedJob;
        } else if (turn.position == synth_froggers::kFroggersCrispySlot) {
            crispyShiftedJob = turn.shiftedJob;
        } else if (turn.position == 13) {
            REQUIRE_TRUE(turn.shiftedJob == synth::EncoderShiftedJob::AppAction);
            REQUIRE_TRUE(turn.shiftedAppAction == synth_froggers::FroggersActions::kSwing);
        } else {
            REQUIRE_TRUE(turn.shiftedJob == synth::EncoderShiftedJob::None);
        }
        if (turn.shiftedJob != synth::EncoderShiftedJob::None) {
            ++twisterShiftedTurnCount;
        }
    }
    REQUIRE_TRUE(twisterShiftedTurnCount == 3);
    REQUIRE_TRUE(crunchyShiftedJob.has_value() && *crunchyShiftedJob == synth::EncoderShiftedJob::SceneBlend);
    REQUIRE_TRUE(crispyShiftedJob.has_value() && *crispyShiftedJob == synth::EncoderShiftedJob::TempoBpm);
    // Printed explicitly, not inferred from the count above: a loop that
    // assigns one slot and silently drops the other must not pass unnoticed.
    // What is printed is what the REQUIRE_TRUE calls above actually proved
    // for each slot -- its exact shifted job, not merely that it is set --
    // since a bare non-None check would be strictly weaker than that.
    std::cout << "Twister Crunchy slot (" << synth_froggers::kFroggersCrunchySlot
              << ") shiftedJob == SceneBlend: "
              << (*crunchyShiftedJob == synth::EncoderShiftedJob::SceneBlend) << "\n";
    std::cout << "Twister Crispy slot (" << synth_froggers::kFroggersCrispySlot
              << ") shiftedJob == TempoBpm: "
              << (*crispyShiftedJob == synth::EncoderShiftedJob::TempoBpm) << "\n";
    std::size_t twisterShiftedPushCount = 0;
    for (const synth::EncoderMidiMapping& push : twister.config.encoderInput->pushes) {
        if (push.position == synth_froggers::kFroggersCrunchySlot) {
            REQUIRE_TRUE(push.shiftedJob == synth::EncoderShiftedJob::AppAction);
            REQUIRE_TRUE(push.shiftedAppAction == synth_froggers::FroggersActions::kLoopPage);
            ++twisterShiftedPushCount;
        } else if (push.position == synth_froggers::kFroggersCrispySlot) {
            REQUIRE_TRUE(push.shiftedJob == synth::EncoderShiftedJob::AppAction);
            REQUIRE_TRUE(push.shiftedAppAction == synth_froggers::FroggersActions::kRandomHold);
            ++twisterShiftedPushCount;
        } else {
            REQUIRE_TRUE(push.shiftedJob == synth::EncoderShiftedJob::None);
        }
    }
    REQUIRE_TRUE(twisterShiftedPushCount == 2);

    REQUIRE_TRUE(!twister.config.analogInput.has_value());
    REQUIRE_TRUE(twister.config.openSysEx.empty());
    REQUIRE_TRUE(twister.config.systemMessages.size() == 6);

    const std::vector<std::string> twisterOrder = {
        synth_froggers::FroggersActions::kPageNext, synth_froggers::FroggersActions::kPlay,
        synth_froggers::FroggersActions::kFreeze, synth_froggers::FroggersActions::kSceneSelect,
        synth_froggers::FroggersActions::kRandomizePage,
    };
    const std::vector<std::string> twisterValues = {"", "", "", "0", ""};
    const std::vector<std::string> twisterShiftedAction = {
        synth_froggers::FroggersActions::kPagePrevious, synth_froggers::FroggersActions::kStop,
        synth_froggers::FroggersActions::kResetPage, synth_froggers::FroggersActions::kSceneSelect,
        synth_froggers::FroggersActions::kRandomizeAll,
    };
    const std::vector<std::string> twisterShiftedValue = {"", "", "", "1", ""};
    for (std::size_t ix = 0; ix < twisterOrder.size(); ++ix) {
        const synth::MidiControllerSystemMessageAssociation& assoc = twister.config.systemMessages[ix];
        REQUIRE_TRUE(assoc.control.has_value());
        REQUIRE_TRUE(assoc.control->channel == 3);
        REQUIRE_TRUE(assoc.control->cc == static_cast<std::uint8_t>(8 + ix));
        REQUIRE_TRUE(assoc.control->type == synth::MidiControlType::Cc);
        REQUIRE_TRUE(assoc.appAction == twisterOrder[ix]);
        REQUIRE_TRUE(assoc.appActionValue == twisterValues[ix]);
        REQUIRE_TRUE(assoc.outputFeedback == false);
        REQUIRE_TRUE(assoc.shiftedPress.has_value());
        REQUIRE_TRUE(assoc.shiftedPress->type == synth::MessageIn::Type::AppAction);
        REQUIRE_TRUE(assoc.shiftedAppAction == twisterShiftedAction[ix]);
        REQUIRE_TRUE(assoc.shiftedAppActionValue == twisterShiftedValue[ix]);
        REQUIRE_TRUE(synth::FindMidiAppAction(catalog, assoc.appAction, assoc.appActionValue).has_value());
        REQUIRE_TRUE(
            synth::FindMidiAppAction(catalog, assoc.shiftedAppAction, assoc.shiftedAppActionValue).has_value());
    }

    const synth::MidiControllerSystemMessageAssociation& twisterShift = twister.config.systemMessages[5];
    REQUIRE_TRUE(twisterShift.control.has_value());
    REQUIRE_TRUE(twisterShift.control->channel == 3);
    REQUIRE_TRUE(twisterShift.control->cc == 13);
    REQUIRE_TRUE(twisterShift.control->type == synth::MidiControlType::Cc);
    REQUIRE_TRUE(twisterShift.press.type == synth::MessageIn::Type::Shift);
    REQUIRE_TRUE(twisterShift.press.boolValue == true);
    REQUIRE_TRUE(twisterShift.release.has_value());
    REQUIRE_TRUE(twisterShift.release->type == synth::MessageIn::Type::Shift);
    REQUIRE_TRUE(twisterShift.release->boolValue == false);
    REQUIRE_TRUE(!twisterShift.shiftedPress.has_value());
    REQUIRE_TRUE(twisterShift.outputFeedback == false);

    REQUIRE_TRUE(std::count(catalog.libraryKinds.begin(), catalog.libraryKinds.end(),
                            synth::UISystemMessage::Shift) == 1);

    // --- the two APC40 defaults ---------------------------------------
    REQUIRE_TRUE(generic.kind == synth::MidiProfileKind::Generic);
    REQUIRE_TRUE(ableton.kind == synth::MidiProfileKind::Generic);
    REQUIRE_TRUE(generic.inputAliases == ableton.inputAliases);
    REQUIRE_TRUE(generic.outputAliases == ableton.outputAliases);

    using ControlTuple = std::tuple<int, int, int, std::string, std::string>;
    const int kNote = static_cast<int>(synth::MidiControlType::Note);

    std::set<ControlTuple> expectedSystemMessages;
    expectedSystemMessages.insert({0, 98, kNote, "", ""});  // SHIFT -> Hold Drill (a library kind, no app action).
    expectedSystemMessages.insert({0, 91, kNote, synth_froggers::FroggersActions::kPlay, ""});
    expectedSystemMessages.insert({0, 92, kNote, synth_froggers::FroggersActions::kStop, ""});
    expectedSystemMessages.insert({0, 93, kNote, synth_froggers::FroggersActions::kRecord, ""});
    expectedSystemMessages.insert({0, 82, kNote, synth_froggers::FroggersActions::kSceneSelect, "0"});
    expectedSystemMessages.insert({0, 83, kNote, synth_froggers::FroggersActions::kSceneSelect, "1"});
    expectedSystemMessages.insert({0, 97, kNote, synth_froggers::FroggersActions::kPagePrevious, ""});
    expectedSystemMessages.insert({0, 96, kNote, synth_froggers::FroggersActions::kPageNext, ""});
    expectedSystemMessages.insert({0, 62, kNote, synth_froggers::FroggersActions::kRandomizePage, ""});
    expectedSystemMessages.insert({0, 63, kNote, synth_froggers::FroggersActions::kRandomizeAll, ""});
    expectedSystemMessages.insert({0, 64, kNote, synth_froggers::FroggersActions::kResetPage, ""});
    expectedSystemMessages.insert({0, 65, kNote, synth_froggers::FroggersActions::kResetAll, ""});
    expectedSystemMessages.insert({0, 81, kNote, synth_froggers::FroggersActions::kFreeze, ""});
    for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount; ++bankIx) {
        expectedSystemMessages.insert(
            {static_cast<int>(bankIx), 52, kNote, synth_froggers::FroggersActions::kPageSelect, std::to_string(synth_froggers::FroggersBankAtDisplayPosition(bankIx))});
    }

    for (const synth::MidiAppDeviceDefault* device : {&generic, &ableton}) {
        REQUIRE_TRUE(device->config.encoderInput.has_value());
        REQUIRE_TRUE(device->config.encoderInput->mode == synth::EncoderMode::Absolute);
        REQUIRE_TRUE(device->config.encoderInput->turns.size() == 16);
        REQUIRE_TRUE(device->config.encoderInput->pushes.empty());
        for (std::size_t ix = 0; ix < 8; ++ix) {
            const synth::EncoderMidiMapping& mapping = device->config.encoderInput->turns[ix];
            REQUIRE_TRUE(mapping.control.channel == 0);
            REQUIRE_TRUE(mapping.control.cc == static_cast<std::uint8_t>(48 + ix));
            REQUIRE_TRUE(mapping.position == ix);
            REQUIRE_TRUE(mapping.shiftedJob == synth::EncoderShiftedJob::None);
        }
        for (std::size_t ix = 0; ix < 8; ++ix) {
            const synth::EncoderMidiMapping& mapping = device->config.encoderInput->turns[8 + ix];
            REQUIRE_TRUE(mapping.control.channel == 0);
            REQUIRE_TRUE(mapping.control.cc == static_cast<std::uint8_t>(16 + ix));
            REQUIRE_TRUE(mapping.position == 8 + ix);
            REQUIRE_TRUE(mapping.shiftedJob == synth::EncoderShiftedJob::None);
        }

        REQUIRE_TRUE(device->config.analogInput.has_value());
        REQUIRE_TRUE(device->config.analogInput->sceneBlend.has_value());
        REQUIRE_TRUE(device->config.analogInput->sceneBlend->channel == 0);
        REQUIRE_TRUE(device->config.analogInput->sceneBlend->cc == 15);
        REQUIRE_TRUE(device->config.analogInput->appActions.size() == 1);
        REQUIRE_TRUE(device->config.analogInput->appActions[0].control.channel == 0);
        REQUIRE_TRUE(device->config.analogInput->appActions[0].control.cc == 14);
        REQUIRE_TRUE(device->config.analogInput->appActions[0].appAction == synth_froggers::FroggersActions::kBpm);

        REQUIRE_TRUE(device->config.systemMessages.size() == 19);
        std::set<ControlTuple> actual;
        bool foundHoldDrill = false;
        for (const synth::MidiControllerSystemMessageAssociation& assoc : device->config.systemMessages) {
            REQUIRE_TRUE(assoc.control.has_value());
            REQUIRE_TRUE(assoc.control->type == synth::MidiControlType::Note);
            REQUIRE_TRUE(!assoc.shiftedPress.has_value());
            actual.insert({assoc.control->channel, assoc.control->cc, static_cast<int>(assoc.control->type),
                           assoc.appAction, assoc.appActionValue});
            if (assoc.control->channel == 0 && assoc.control->cc == 98) {
                foundHoldDrill = true;
                REQUIRE_TRUE(assoc.press.type == synth::MessageIn::Type::HoldDrill);
                REQUIRE_TRUE(assoc.press.boolValue == true);
                REQUIRE_TRUE(assoc.release.has_value());
                REQUIRE_TRUE(assoc.release->type == synth::MessageIn::Type::HoldDrill);
                REQUIRE_TRUE(assoc.release->boolValue == false);
            }
        }
        REQUIRE_TRUE(foundHoldDrill);
        REQUIRE_TRUE(actual == expectedSystemMessages);
    }

    REQUIRE_TRUE(generic.config.openSysEx.empty());
    const std::vector<std::vector<std::uint8_t>> expectedSysEx = {
        {0xF0, 0x47, 0x7F, 0x29, 0x60, 0x00, 0x04, 0x41, 0x09, 0x07, 0x01, 0xF7}};
    REQUIRE_TRUE(ableton.config.openSysEx == expectedSysEx);
}

// ---------------------------------------------------------------------------
// twister_shift_turns_crunchys_knob_into_the_scene_blend
// ---------------------------------------------------------------------------
//
// Installs the real Twister device default as the app's own controller slot
// 0 and feeds it exactly the raw bytes a Twister sends (SendMidi reaches
// Engine::MidiInputProcessor(0), the same per-controller chain a connected
// device's port would feed): Shift down (channel 3 CC 13, 127), encoder 16
// turned clockwise (channel 0 CC 15, 65 -- decodes as +1 step, per
// EncoderMidiInProcessor::DecodeDelta's Signed7Bit ticks = value - 64), Shift
// up (0), then the same encoder turned clockwise again.
TEST_CASE(twister_shift_turns_crunchys_knob_into_the_scene_blend) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("twister_shift_crunchy"));
    rig.RunBlocks(4);
    synth_froggers::FroggersApp& app = rig.Application();

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const synth::MidiAppDeviceDefault& twister = RequireDeviceDefault(catalog, "froggers.twister");

    synth::MidiControllerSlot slot;
    slot.name = twister.id;
    slot.kind = twister.kind;
    slot.config = twister.config;
    synth::MidiInstrumentConfig instrument;
    REQUIRE_TRUE(instrument.AddController(std::move(slot)));
    rig.InstallInstrumentForTest(std::move(instrument));

    constexpr float kTurnStep = 1.0f / 128.0f;  // EncoderMidiInConfig's default turnStep
    const float blendBefore = rig.Engine().Manager().Scene().blend;
    const float crunchyBefore = app.Parameters().Crunchy().GetRaw(0);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 127));  // Shift down
    rig.SendMidi(0, synth::BasicMidi::CC(0, 0, 15, 65));   // encoder 16 clockwise, shifted
    rig.RunBlocks(kSettleBlocks);

    const float blendAfterShiftedTurn = rig.Engine().Manager().Scene().blend;
    REQUIRE_TRUE(blendAfterShiftedTurn == std::clamp(blendBefore + kTurnStep, 0.0f, 1.0f));
    REQUIRE_TRUE(app.Parameters().Crunchy().GetRaw(0) == crunchyBefore);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 0));   // Shift up
    rig.SendMidi(0, synth::BasicMidi::CC(0, 0, 15, 65));  // encoder 16 clockwise, unshifted
    rig.RunBlocks(kSettleBlocks);

    REQUIRE_TRUE(rig.Engine().Manager().Scene().blend == blendAfterShiftedTurn);
    REQUIRE_TRUE(app.Parameters().Crunchy().GetRaw(0) > crunchyBefore);
}

// ---------------------------------------------------------------------------
// twister_shift_turns_crispys_knob_into_the_tempo
// ---------------------------------------------------------------------------
//
// Same convention as twister_shift_turns_crunchys_knob_into_the_scene_blend,
// on the encoder that moves Crispy (position kFroggersCrispySlot, channel 0
// CC 14).
TEST_CASE(twister_shift_turns_crispys_knob_into_the_tempo) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("twister_shift_crispy"));
    rig.RunBlocks(4);
    synth_froggers::FroggersApp& app = rig.Application();

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const synth::MidiAppDeviceDefault& twister = RequireDeviceDefault(catalog, "froggers.twister");

    synth::MidiControllerSlot slot;
    slot.name = twister.id;
    slot.kind = twister.kind;
    slot.config = twister.config;
    synth::MidiInstrumentConfig instrument;
    REQUIRE_TRUE(instrument.AddController(std::move(slot)));
    rig.InstallInstrumentForTest(std::move(instrument));

    const double tempoBefore = rig.Engine().Clock().TempoBpm();
    const float crispyBefore =
        app.Parameters().Crispy(synth_froggers::FroggersBankId::Audio).GetRaw(0);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 127));  // Shift down
    rig.SendMidi(0, synth::BasicMidi::CC(0, 0, 14, 65));   // encoder 15 clockwise, shifted
    rig.RunBlocks(kSettleBlocks);

    const double tempoAfterShiftedTurn = rig.Engine().Clock().TempoBpm();
    REQUIRE_TRUE(tempoAfterShiftedTurn > tempoBefore);
    REQUIRE_TRUE(app.Parameters().Crispy(synth_froggers::FroggersBankId::Audio).GetRaw(0) == crispyBefore);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 0));   // Shift up
    rig.SendMidi(0, synth::BasicMidi::CC(0, 0, 14, 65));  // encoder 15 clockwise, unshifted
    rig.RunBlocks(kSettleBlocks);

    REQUIRE_TRUE(rig.Engine().Clock().TempoBpm() == tempoAfterShiftedTurn);
    REQUIRE_TRUE(app.Parameters().Crispy(synth_froggers::FroggersBankId::Audio).GetRaw(0) > crispyBefore);
}

// ---------------------------------------------------------------------------
// twister_shift_turns_the_knob_left_of_crispy_into_swing
// ---------------------------------------------------------------------------
TEST_CASE(twister_shift_turns_the_knob_left_of_crispy_into_swing) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("twister_shift_swing"));
    rig.RunBlocks(4);
    synth_froggers::FroggersApp& app = rig.Application();

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const synth::MidiAppDeviceDefault& twister = RequireDeviceDefault(catalog, "froggers.twister");
    synth::MidiControllerSlot slot;
    slot.name = twister.id;
    slot.kind = twister.kind;
    slot.config = twister.config;
    synth::MidiInstrumentConfig instrument;
    REQUIRE_TRUE(instrument.AddController(std::move(slot)));
    rig.InstallInstrumentForTest(std::move(instrument));

    const auto turn = [&rig](std::uint8_t value) {
        rig.SendMidi(0, synth::BasicMidi::CC(0, 0, 13, value));
        rig.RunBlocks(kSettleBlocks);
    };
    const auto slot13 = [&app] {
        return app.Parameters().PageParameter(synth_froggers::FroggersBankId::Audio, 13).GetRaw(0);
    };
    const float parameterBefore = slot13();
    REQUIRE_TRUE(app.SwingPercent() == 0.0f);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 127));  // Shift down
    turn(63);  // one detent back, at the bottom
    REQUIRE_TRUE(app.SwingPercent() == 0.0f);
    turn(65);  // one detent on
    REQUIRE_TRUE(app.SwingPercent() == 1.0f);
    app.SetSwingPercent(synth_froggers::kFroggersSwingMax);
    turn(65);  // one detent on, at the top
    REQUIRE_TRUE(app.SwingPercent() == synth_froggers::kFroggersSwingMax);
    REQUIRE_TRUE(slot13() == parameterBefore);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 0));  // Shift up
    turn(parameterBefore > 0.5f ? 63 : 65);
    REQUIRE_TRUE(app.SwingPercent() == synth_froggers::kFroggersSwingMax);
    REQUIRE_TRUE(slot13() != parameterBefore);
}

// ---------------------------------------------------------------------------
// twister_shift_and_crunchys_push_press_the_loop_button
// ---------------------------------------------------------------------------
//
// R46 (openspec/changes/loop-page): with Shift held, pushing Crunchy's
// encoder (encoder 16: channel 1 CC 15 on the Twister) presses L∞P, which
// opens the LooP page and, pressed again there, returns to the page before.
// With Shift released the same push is Crunchy's ordinary push, which opens
// its modulation view and leaves the page alone.
TEST_CASE(twister_shift_and_crunchys_push_press_the_loop_button) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("twister_shift_crunchy_push"));
    rig.RunBlocks(4);
    synth_froggers::FroggersApp& app = rig.Application();

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const synth::MidiAppDeviceDefault& twister = RequireDeviceDefault(catalog, "froggers.twister");
    synth::MidiControllerSlot slot;
    slot.name = twister.id;
    slot.kind = twister.kind;
    slot.config = twister.config;
    synth::MidiInstrumentConfig instrument;
    REQUIRE_TRUE(instrument.AddController(std::move(slot)));
    rig.InstallInstrumentForTest(std::move(instrument));

    const auto page = [&rig] { return synth_froggers::FroggersVisiblePageIndex(rig.Engine().Context()); };
    const auto pushCrunchy = [&rig] {
        rig.SendMidi(0, synth::BasicMidi::CC(0, 1, 15, 127));
        rig.SendMidi(0, synth::BasicMidi::CC(0, 1, 15, 0));
        rig.RunBlocks(kSettleBlocks);
    };
    const std::size_t pageBefore = page();
    REQUIRE_TRUE(pageBefore != synth_froggers::kFroggersLoopPageIndex);
    REQUIRE_TRUE(app.DrillLevel() == 0);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 127));  // Shift down
    pushCrunchy();
    REQUIRE_TRUE(page() == synth_froggers::kFroggersLoopPageIndex);
    REQUIRE_TRUE(app.DrillLevel() == 0);
    pushCrunchy();
    REQUIRE_TRUE(page() == pageBefore);
    REQUIRE_TRUE(app.DrillLevel() == 0);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 0));  // Shift up
    pushCrunchy();
    REQUIRE_TRUE(page() == pageBefore);
    REQUIRE_TRUE(app.DrillLevel() == 1);
}

// ---------------------------------------------------------------------------
// twister_shifted_tempo_turn_stops_at_each_end_of_the_range
// ---------------------------------------------------------------------------
TEST_CASE(twister_shifted_tempo_turn_stops_at_each_end_of_the_range) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("twister_shift_tempo_range"));
    rig.RunBlocks(4);

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const synth::MidiAppDeviceDefault& twister = RequireDeviceDefault(catalog, "froggers.twister");

    synth::MidiControllerSlot slot;
    slot.name = twister.id;
    slot.kind = twister.kind;
    slot.config = twister.config;
    synth::MidiInstrumentConfig instrument;
    REQUIRE_TRUE(instrument.AddController(std::move(slot)));
    rig.InstallInstrumentForTest(std::move(instrument));

    REQUIRE_TRUE(rig.Engine().Clock().SetTempoBpm(synth_froggers::kFroggersBpmMin));
    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 127));  // Shift down
    rig.SendMidi(0, synth::BasicMidi::CC(0, 0, 14, 63));   // encoder 15 counter-clockwise, shifted
    rig.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(rig.Engine().Clock().TempoBpm() == synth_froggers::kFroggersBpmMin);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 0, 14, 65));  // encoder 15 clockwise, shifted
    rig.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(rig.Engine().Clock().TempoBpm() > synth_froggers::kFroggersBpmMin);

    REQUIRE_TRUE(rig.Engine().Clock().SetTempoBpm(synth_froggers::kFroggersBpmMax));
    rig.SendMidi(0, synth::BasicMidi::CC(0, 0, 14, 65));  // encoder 15 clockwise, shifted
    rig.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(rig.Engine().Clock().TempoBpm() == synth_froggers::kFroggersBpmMax);
}

// ---------------------------------------------------------------------------
// twister_shifted_tempo_turn_moves_the_tempo_the_same_on_every_page
// ---------------------------------------------------------------------------
TEST_CASE(twister_shifted_tempo_turn_moves_the_tempo_the_same_on_every_page) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("twister_shift_tempo_pages"));
    rig.RunBlocks(4);
    synth_froggers::FroggersApp& app = rig.Application();

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const synth::MidiAppDeviceDefault& twister = RequireDeviceDefault(catalog, "froggers.twister");

    synth::MidiControllerSlot slot;
    slot.name = twister.id;
    slot.kind = twister.kind;
    slot.config = twister.config;
    synth::MidiInstrumentConfig instrument;
    REQUIRE_TRUE(instrument.AddController(std::move(slot)));
    rig.InstallInstrumentForTest(std::move(instrument));

    const double tempoBefore = rig.Engine().Clock().TempoBpm();
    const float audioCrispyBefore =
        app.Parameters().Crispy(synth_froggers::FroggersBankId::Audio).GetRaw(0);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 127));  // Shift down
    rig.SendMidi(0, synth::BasicMidi::CC(0, 0, 14, 65));   // encoder 15 clockwise, shifted
    rig.RunBlocks(kSettleBlocks);
    const double firstRise = rig.Engine().Clock().TempoBpm() - tempoBefore;
    REQUIRE_TRUE(firstRise > 0.0);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 0));  // Shift up before switching pages
    rig.RunBlocks(kSettleBlocks);

    const double tempoBeforeSecondTurn = rig.Engine().Clock().TempoBpm();
    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 8, 127));  // Page Next, unshifted
    rig.RunBlocks(kSettleBlocks);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 127));  // Shift down
    rig.SendMidi(0, synth::BasicMidi::CC(0, 0, 14, 65));   // encoder 15 clockwise, shifted
    rig.RunBlocks(kSettleBlocks);
    const double secondRise = rig.Engine().Clock().TempoBpm() - tempoBeforeSecondTurn;
    REQUIRE_TRUE(std::fabs(secondRise - firstRise) < 1e-6);

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 0));  // Shift up
    rig.SendMidi(0, synth::BasicMidi::CC(0, 0, 14, 65));  // encoder 15 clockwise, unshifted, new page
    rig.RunBlocks(kSettleBlocks);

    REQUIRE_TRUE(app.Parameters().Crispy(synth_froggers::FroggersBankId::Audio).GetRaw(0) == audioCrispyBefore);
}

// ---------------------------------------------------------------------------
// twister_row_mapped_to_gesture_1_fires_the_gesture_on_the_rig
// ---------------------------------------------------------------------------
//
// The Twister default's six side buttons are all assigned; this repurposes
// the Shift button (channel 3 CC 13) as Hold Gesture Select for gesture 1
// through the same view-model route BuildHeldGestureButtonFixture uses for
// a Custom controller's rows, so this exercises the real preset-editing
// path a Twister row would take on this app. Holding it selects gesture 1
// (never gesture 0, which a gestureIx defaulted to 0 would also satisfy),
// releasing it deselects. Fails with the row left unmapped (message kind
// reverted to its Shift default): the CC then does nothing to
// SelectedGestureMask().
TEST_CASE(twister_row_mapped_to_gesture_1_fires_the_gesture_on_the_rig) {
    using Field = synth::MidiMappingRowVM::Field;

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const std::vector<synth::UISystemMessageChoice> messageCatalog = synth::MakeUISystemMessageChoices(catalog);
    const auto holdGestureSelectIt = std::find_if(
        messageCatalog.begin(), messageCatalog.end(),
        [](const synth::UISystemMessageChoice& choice) {
            return choice.message == synth::UISystemMessage::HoldGestureSelect;
        });
    REQUIRE_TRUE(holdGestureSelectIt != messageCatalog.end());
    const double holdGestureSelectMessageIx =
        static_cast<double>(std::distance(messageCatalog.begin(), holdGestureSelectIt));

    const synth::MidiAppDeviceDefault& twister = RequireDeviceDefault(catalog, "froggers.twister");
    synth::MidiControllerSlot slot;
    slot.name = twister.id;
    slot.kind = twister.kind;
    slot.config = twister.config;
    synth::MidiInstrumentConfig instrument;
    REQUIRE_TRUE(instrument.AddController(std::move(slot)));

    synth::MidiConnectionState connection;
    connection.controllers.push_back({});

    synth::MidiConfigViewModel vm;
    vm.SetMessageCatalog(messageCatalog);
    vm.Rebuild(instrument, connection);

    // Row 5 is the Shift button (channel 3, CC 13) in TwisterDeviceDefault's
    // own systemMessages order (FroggersMidiCatalog.hpp). Both edits below
    // apply to this same open row presentation -- Rebuild() updates the
    // model's persisted snapshot but does not reshape an already-open row,
    // so the second edit runs against the same vm without an intervening
    // Rebuild.
    constexpr std::size_t kShiftRowIx = 5;
    std::string reason;
    synth::MidiInstrumentConfig withKind;
    REQUIRE_TRUE(vm.ApplyMappingEdit(0, synth::MidiConfigSection::SystemMessages, kShiftRowIx, Field::MessageKind,
                                      holdGestureSelectMessageIx, withKind, &reason));

    synth::MidiInstrumentConfig withGesture1;
    REQUIRE_TRUE(vm.ApplyMappingEdit(0, synth::MidiConfigSection::SystemMessages, kShiftRowIx, Field::MessageArg,
                                      1.0, withGesture1, &reason));

    // Found by address rather than by kShiftRowIx: ApplyMappingEdit writes
    // its output config with edited rows reordered ahead of untouched
    // stock ones, so the row's position in `withGesture1` is not
    // kShiftRowIx itself.
    const auto& outputRows = withGesture1.controllers[0].config.systemMessages;
    const auto rowIt = std::find_if(outputRows.begin(), outputRows.end(),
                                     [](const synth::MidiControllerSystemMessageAssociation& candidate) {
                                         return candidate.control.has_value() && candidate.control->channel == 3 &&
                                                candidate.control->cc == 13;
                                     });
    REQUIRE_TRUE(rowIt != outputRows.end());
    const synth::MidiControllerSystemMessageAssociation& row = *rowIt;
    REQUIRE_TRUE(row.press.gestureIx == 1);

    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("twister_gesture_1"));
    rig.RunBlocks(4);
    rig.InstallInstrumentForTest(withGesture1);

    REQUIRE_TRUE(rig.Engine().Manager().SelectedGestureMask() == 0u);
    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 127));
    rig.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(rig.Engine().Manager().SelectedGestureMask() == (synth::GestureMask{1} << 1));

    rig.SendMidi(0, synth::BasicMidi::CC(0, 3, 13, 0));
    rig.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(rig.Engine().Manager().SelectedGestureMask() == 0u);
}

// ---------------------------------------------------------------------------
// launchpad_defaults_open_sysex_is_programmer_mode
// ---------------------------------------------------------------------------
TEST_CASE(launchpad_defaults_open_sysex_is_programmer_mode) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();

    const std::vector<std::vector<std::uint8_t>> expectedX = {
        {0xF0, 0x00, 0x20, 0x29, 0x02, 0x0C, 0x0E, 0x01, 0xF7}};
    REQUIRE_TRUE(RequireDeviceDefault(catalog, "froggers.launchpad.x").config.openSysEx == expectedX);

    const std::vector<std::vector<std::uint8_t>> expectedProMk3 = {
        {0xF0, 0x00, 0x20, 0x29, 0x02, 0x0E, 0x00, 0x11, 0x00, 0x00, 0xF7}};
    REQUIRE_TRUE(RequireDeviceDefault(catalog, "froggers.launchpad.promk3").config.openSysEx == expectedProMk3);

    const std::vector<std::vector<std::uint8_t>> expectedMiniMk3 = {
        {0xF0, 0x00, 0x20, 0x29, 0x02, 0x0D, 0x0E, 0x01, 0xF7}};
    REQUIRE_TRUE(RequireDeviceDefault(catalog, "froggers.launchpad.minimk3").config.openSysEx == expectedMiniMk3);
}

// ---------------------------------------------------------------------------
// launchpad_defaults_positions_carry_their_own_controller
// ---------------------------------------------------------------------------
TEST_CASE(launchpad_defaults_positions_carry_their_own_controller) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();

    for (const LaunchpadPresetId& preset : kLaunchpadPresetIds) {
        const synth::MidiAppDeviceDefault& device = RequireDeviceDefault(catalog, preset.id);
        REQUIRE_TRUE(!device.config.systemMessages.empty());
        for (const synth::MidiControllerSystemMessageAssociation& assoc : device.config.systemMessages) {
            REQUIRE_TRUE(assoc.launchpadPosition.has_value());
            REQUIRE_TRUE(assoc.launchpadPosition->controller == preset.controller);
            REQUIRE_TRUE(!assoc.shiftedPress.has_value());
        }
    }
}

// ---------------------------------------------------------------------------
// launchpad_defaults_pad_actions_resolve_against_the_catalog
// ---------------------------------------------------------------------------
TEST_CASE(launchpad_defaults_pad_actions_resolve_against_the_catalog) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();

    for (const LaunchpadPresetId& preset : kLaunchpadPresetIds) {
        const synth::MidiAppDeviceDefault& device = RequireDeviceDefault(catalog, preset.id);
        for (const synth::MidiControllerSystemMessageAssociation& assoc : device.config.systemMessages) {
            if (assoc.press.type != synth::MessageIn::Type::AppAction) {
                continue;  // a library job, with no app action to resolve
            }
            const std::optional<std::size_t> ix =
                synth::FindMidiAppAction(catalog, assoc.appAction, assoc.appActionValue);
            if (!ix.has_value()) {
                std::ostringstream oss;
                oss << preset.id << ": pad action does not resolve against the catalog: \"" << assoc.appAction
                    << "\" \"" << assoc.appActionValue << "\"";
                throw std::runtime_error(oss.str());
            }
        }
    }
}

// ---------------------------------------------------------------------------
// launchpad_defaults_page_column_covers_every_page
// ---------------------------------------------------------------------------
TEST_CASE(launchpad_defaults_page_column_covers_every_page) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();

    for (const LaunchpadPresetId& preset : kLaunchpadPresetIds) {
        if (preset.controller == synth::LaunchpadController::LaunchpadMiniMk3) {
            continue;  // its column steps and clears gestures instead
        }
        const synth::MidiAppDeviceDefault& device = RequireDeviceDefault(catalog, preset.id);
        std::size_t pagePadCount = 0;
        for (const synth::MidiControllerSystemMessageAssociation& assoc : device.config.systemMessages) {
            if (assoc.appAction != synth_froggers::FroggersActions::kPageSelect) {
                continue;
            }
            REQUIRE_TRUE(assoc.launchpadPosition.has_value());
            REQUIRE_TRUE(assoc.launchpadPosition->x == 8);
            REQUIRE_TRUE(assoc.launchpadPosition->y == static_cast<int>(pagePadCount));
            REQUIRE_TRUE(assoc.appActionValue == std::to_string(synth_froggers::FroggersBankAtDisplayPosition(pagePadCount)));
            ++pagePadCount;
        }
        REQUIRE_TRUE(pagePadCount == synth_froggers::kFroggersPageCount);
    }
}

// ---------------------------------------------------------------------------
// launchpad_defaults_are_registered_with_expected_ids_and_kind
// ---------------------------------------------------------------------------
TEST_CASE(launchpad_defaults_are_registered_with_expected_ids_and_kind) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();

    for (const LaunchpadPresetId& preset : kLaunchpadPresetIds) {
        const synth::MidiAppDeviceDefault& device = RequireDeviceDefault(catalog, preset.id);
        REQUIRE_TRUE(device.kind == synth::MidiProfileKind::Launchpad);
        // The model the profile records is what the Controllers page's Variant
        // selector shows and what a row added to this preset is stamped from,
        // so a preset that left it at the default would read as a Launchpad X
        // row however its pads are addressed.
        REQUIRE_TRUE(device.config.launchpadModel == preset.controller);
    }
    REQUIRE_TRUE(RequireDeviceDefault(catalog, "froggers.launchpad.x").displayName == "Launchpad X");
    REQUIRE_TRUE(RequireDeviceDefault(catalog, "froggers.launchpad.promk3").displayName == "Launchpad Pro MK3");
    REQUIRE_TRUE(RequireDeviceDefault(catalog, "froggers.launchpad.minimk3").displayName == "Launchpad Mini MK3");
}

// Builds a Custom (Generic-kind) controller with one System row (Hold
// Gesture Select, gesture 0) and one Analogs Gestures row (gesture 0),
// through the view model's own AddSingle/ApplyMappingEdit route -- the same
// production path the Controllers page's own "+" buttons and combo edits
// dispatch. Returns the two rows' own channel/cc addresses (read back from
// the built config, not assumed), so a caller can drive them with
// SynthRig::SendMidi.
struct HeldGestureButtonFixture {
    synth::MidiInstrumentConfig instrument;
    synth::MidiControlAddress systemAddress;   // Hold Gesture Select row
    synth::MidiControlAddress analogAddress;   // Gestures row (gesture 0)
};

HeldGestureButtonFixture BuildHeldGestureButtonFixture() {
    using RowGroup = synth::MidiMappingRowVM::RowGroup;
    using Field = synth::MidiMappingRowVM::Field;

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const std::vector<synth::UISystemMessageChoice> messageCatalog = synth::MakeUISystemMessageChoices(catalog);
    const auto holdGestureSelectIt = std::find_if(
        messageCatalog.begin(), messageCatalog.end(),
        [](const synth::UISystemMessageChoice& choice) {
            return choice.message == synth::UISystemMessage::HoldGestureSelect;
        });
    if (holdGestureSelectIt == messageCatalog.end()) {
        throw std::runtime_error("catalog offers no Hold Gesture Select choice");
    }
    const double holdGestureSelectMessageIx =
        static_cast<double>(std::distance(messageCatalog.begin(), holdGestureSelectIt));

    synth::MidiInstrumentConfig instrument;
    synth::MidiControllerSlot slot;
    slot.name = "custom";
    slot.kind = synth::MidiProfileKind::Generic;
    if (!instrument.AddController(std::move(slot))) {
        throw std::runtime_error("could not add a Custom controller");
    }
    synth::MidiConnectionState connection;
    connection.controllers.push_back({});

    synth::MidiConfigViewModel vm;
    vm.SetMessageCatalog(messageCatalog);
    vm.Rebuild(instrument, connection);

    // A System row, Hold Gesture Select, gesture 0 (the row's own default
    // argument -- see a_gesture_row_past_the_app_gestures_is_refused above).
    synth::MidiInstrumentConfig afterSystemAdd;
    std::string reason;
    if (!vm.AddSingle(0, synth::MidiConfigSection::SystemMessages, RowGroup::System, afterSystemAdd, &reason)) {
        throw std::runtime_error("AddSingle(System) refused: " + reason);
    }
    vm.SetMessageCatalog(messageCatalog);
    vm.Rebuild(afterSystemAdd, connection);

    synth::MidiInstrumentConfig withKind;
    if (!vm.ApplyMappingEdit(0, synth::MidiConfigSection::SystemMessages, 0, Field::MessageKind,
                             holdGestureSelectMessageIx, withKind, &reason)) {
        throw std::runtime_error("ApplyMappingEdit(MessageKind) refused: " + reason);
    }
    vm.SetMessageCatalog(messageCatalog);
    vm.Rebuild(withKind, connection);

    // An Analogs Gestures row, gesture 0, on a different CC. The System and
    // Analog sections each pick their own row's default address
    // independently (NextFreeGenericAddress/NextFreeCc, MidiConfigViewModel.cpp),
    // starting from channel 0 cc 0 in both -- so a fresh Generic controller's
    // first row of each kind collides on the same wire address; moved to
    // channel 1 here so SynthRig::SendMidi can address each row on its own.
    synth::MidiInstrumentConfig withAnalogAdded;
    if (!vm.AddSingle(0, synth::MidiConfigSection::Analogs, RowGroup::AnalogGesture, withAnalogAdded, &reason)) {
        throw std::runtime_error("AddSingle(AnalogGesture) refused: " + reason);
    }
    vm.SetMessageCatalog(messageCatalog);
    vm.Rebuild(withAnalogAdded, connection);

    synth::MidiInstrumentConfig withAnalog;
    if (!vm.ApplyMappingEdit(0, synth::MidiConfigSection::Analogs, 0, Field::Channel, 1.0, withAnalog, &reason)) {
        throw std::runtime_error("ApplyMappingEdit(Analog Channel) refused: " + reason);
    }

    const synth::MidiControllerSystemMessageAssociation& systemRow = withAnalog.controllers[0].config.systemMessages[0];
    if (!systemRow.control.has_value()) {
        throw std::runtime_error("Hold Gesture Select row has no control address");
    }
    const synth::AnalogMidiMapping& analogRow = withAnalog.controllers[0].config.analogInput->gestures[0];
    if (analogRow.gestureIx != 0) {
        throw std::runtime_error("Analogs Gestures row did not default to gesture 0");
    }

    HeldGestureButtonFixture fixture;
    fixture.instrument = std::move(withAnalog);
    fixture.systemAddress = *systemRow.control;
    fixture.analogAddress = analogRow.control;
    return fixture;
}

// ---------------------------------------------------------------------------
// held_gesture_button_collects_knobs_and_the_gesture_control_moves_them
// ---------------------------------------------------------------------------
//
// Through the production route (BuildHeldGestureButtonFixture, above): a
// System row bound to Hold Gesture Select for gesture 0, and an Analogs
// Gestures row bound to gesture 0. Knobs A and B (bank Audio, positions 0
// and 1) are turned twice each through the UI bus while the button is held
// and the gesture value is at 1.0 (Gestures CC 127) -- the first turn only
// arms membership (Parameter::HandleIncDec returns after arming, so it
// moves nothing), the second turn moves the gesture's own target since the
// gesture's weight is 1.0 there. Knob C (position 2) is never turned and
// never joins. Fails with the catalog's HoldGestureSelect line removed
// (BuildHeldGestureButtonFixture then throws, since AddSingle/
// ApplyMappingEdit can never reach that message kind).
TEST_CASE(held_gesture_button_collects_knobs_and_the_gesture_control_moves_them) {
    const HeldGestureButtonFixture fixture = BuildHeldGestureButtonFixture();

    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("held_gesture_button"));
    rig.RunBlocks(4);
    rig.InstallInstrumentForTest(fixture.instrument);

    synth_froggers::FroggersApp& app = rig.Application();
    // Envelope, not Audio: the Audio bank's default patch carries six
    // factory cross-VCO pitch-modulation depths (LCH-03), which would make
    // GetRaw drift on its own and defeat a settled reading; Envelope's page
    // parameters carry no default depths.
    constexpr std::size_t kBankIx = 1;  // Envelope
    constexpr std::size_t kSlotIx = 0;  // SynthRig::Turn's physical slot -- Frogg3rs has one.
    rig.SelectBank(kSlotIx, kBankIx);
    rig.RunBlocks(4);
    synth::Parameter& knobA = app.Parameters().PageParameter(kBankIx, 0);
    synth::Parameter& knobB = app.Parameters().PageParameter(kBankIx, 1);
    synth::Parameter& knobC = app.Parameters().PageParameter(kBankIx, 2);

    // Extra settle margin after moving the Gestures CC: the gesture's own
    // value smooths toward its new target rather than jumping, so a reading
    // taken right at kSettleBlocks can still be a hair short of the limit.
    constexpr std::size_t kGestureSettleBlocks = 60;

    // SceneCenter is the unweighted base a turn commands; GetRaw is what the
    // screen reads -- SceneCenter blended with the gesture target by the
    // gesture's own weight (Parameter::ComputeRawCenter). At weight 1.0
    // (Gestures CC 127) a member's GetRaw tracks its gesture target and
    // SceneCenter never moves; at weight 0.0 (CC 0) GetRaw collapses back to
    // SceneCenter.
    const float preA = knobA.GetRaw(0);
    const float preB = knobB.GetRaw(0);
    const float preC = knobC.GetRaw(0);
    REQUIRE_TRUE(knobA.SceneCenter(0) == preA);

    rig.SendMidi(0, synth::BasicMidi::CC(0, fixture.analogAddress.channel, fixture.analogAddress.cc, 127));
    rig.SendMidi(0, synth::BasicMidi::CC(0, fixture.systemAddress.channel, fixture.systemAddress.cc, 127));
    rig.RunBlocks(kGestureSettleBlocks);
    REQUIRE_TRUE(rig.Engine().Manager().SelectedGestureMask() == 1u);

    rig.Turn(kSlotIx, 0, 0.1f);  // A: arms, moves nothing
    rig.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(knobA.GestureActive(0, 0));
    REQUIRE_TRUE(NearlyEqual(knobA.GetRaw(0), preA));
    rig.Turn(kSlotIx, 0, 0.1f);  // A: second turn, weight 1.0 -> moves the gesture target only
    rig.RunBlocks(kSettleBlocks);

    rig.Turn(kSlotIx, 1, 0.1f);  // B: arms, moves nothing
    rig.RunBlocks(kSettleBlocks);
    rig.Turn(kSlotIx, 1, 0.1f);  // B: second turn
    rig.RunBlocks(kSettleBlocks);

    rig.SendMidi(0, synth::BasicMidi::CC(0, fixture.systemAddress.channel, fixture.systemAddress.cc, 0));  // release
    rig.RunBlocks(kSettleBlocks);

    const float aAt127 = knobA.GetRaw(0);
    const float bAt127 = knobB.GetRaw(0);
    REQUIRE_TRUE(!NearlyEqual(aAt127, preA));
    REQUIRE_TRUE(!NearlyEqual(bAt127, preB));
    REQUIRE_TRUE(NearlyEqual(knobC.GetRaw(0), preC));
    // Neither member's own base ever moved -- every turn's delta went to
    // the gesture target instead, since the gesture's weight was 1.0
    // throughout both members' turns.
    REQUIRE_TRUE(knobA.SceneCenter(0) == preA);
    REQUIRE_TRUE(knobB.SceneCenter(0) == preB);

    rig.SendMidi(0, synth::BasicMidi::CC(0, fixture.analogAddress.channel, fixture.analogAddress.cc, 0));
    rig.RunBlocks(kGestureSettleBlocks);
    REQUIRE_TRUE(NearlyEqual(knobA.GetRaw(0), preA));
    REQUIRE_TRUE(NearlyEqual(knobB.GetRaw(0), preB));
    REQUIRE_TRUE(NearlyEqual(knobC.GetRaw(0), preC));

    // With the button released and the gesture back at full weight, A moves
    // again -- membership, once joined, is shared by every later turn
    // whether the button is held or not.
    rig.SendMidi(0, synth::BasicMidi::CC(0, fixture.analogAddress.channel, fixture.analogAddress.cc, 127));
    rig.RunBlocks(kGestureSettleBlocks);
    rig.Turn(kSlotIx, 0, 0.1f);
    rig.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(!NearlyEqual(knobA.GetRaw(0), aAt127));
    REQUIRE_TRUE(knobA.SceneCenter(0) == preA);

    rig.SendMidi(0, synth::BasicMidi::CC(0, fixture.analogAddress.channel, fixture.analogAddress.cc, 0));
    rig.RunBlocks(kGestureSettleBlocks);
    REQUIRE_TRUE(NearlyEqual(knobA.GetRaw(0), preA));
}

// ---------------------------------------------------------------------------
// randomize_with_a_gesture_button_held_adds_what_it_writes
// ---------------------------------------------------------------------------
//
// Through the same held-button setup as the case above, then
// synth_froggers::detail::RandomizeParameterModulationDepths -- the actual
// production function a modulation view's own Randomize All calls per
// visible parameter -- on knob A directly. A depth it materializes is a
// brand-new Parameter whose first-ever write is this randomize call, so
// Parameter::HandleIncDec's "first write only arms" rule (exercised above)
// applies to it identically: the drawn depths join gesture 0 and their own
// SceneCenter stays neutral (0.0f). This case goes red if the drawn depths
// are written through SceneCenter (a plain assignment) instead of through
// RandomizeVisibleValue/HandleIncDec's arm-then-share route.
TEST_CASE(randomize_with_a_gesture_button_held_adds_what_it_writes) {
    const HeldGestureButtonFixture fixture = BuildHeldGestureButtonFixture();

    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("randomize_gesture_held"));
    rig.RunBlocks(4);
    rig.InstallInstrumentForTest(fixture.instrument);

    synth_froggers::FroggersApp& app = rig.Application();
    constexpr std::size_t kBankIx = 1;  // Envelope
    constexpr std::size_t kSlotIx = 0;
    rig.SelectBank(kSlotIx, kBankIx);
    rig.RunBlocks(4);
    synth::Parameter& knobA = app.Parameters().PageParameter(kBankIx, 0);
    REQUIRE_TRUE(!knobA.GestureActive(0, 0));

    rig.SendMidi(0, synth::BasicMidi::CC(0, fixture.analogAddress.channel, fixture.analogAddress.cc, 127));
    rig.SendMidi(0, synth::BasicMidi::CC(0, fixture.systemAddress.channel, fixture.systemAddress.cc, 127));
    rig.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(rig.Engine().Manager().SelectedGestureMask() == 1u);

    const bool partial = synth_froggers::detail::RandomizeParameterModulationDepths(rig.Engine().Manager(), knobA,
                                                                                   /*minimumSources=*/1);
    REQUIRE_TRUE(!partial);
    rig.RunBlocks(kSettleBlocks);

    const std::span<const synth::ModulatorMetadata> metadata = knobA.Group().GetModulators().Metadata();
    std::size_t materialized = 0;
    for (std::size_t modIx = 0; modIx < metadata.size(); ++modIx) {
        synth::Parameter* depth = knobA.ModulationDepthParameter(modIx);
        if (depth == nullptr) {
            continue;
        }
        ++materialized;
        // The randomize's own draw is this depth's first-ever write: it
        // joins gesture 0 and stays neutral
        // (synth_froggers::detail::kNeutralModulationDepthCenter, a depth's
        // own "no effect" center) in both scenes -- the arm-only rule, not a
        // value change.
        REQUIRE_TRUE(depth->GestureActive(0, 0));
        REQUIRE_TRUE(depth->GestureActive(1, 0));
        REQUIRE_TRUE(depth->SceneCenter(0) == synth_froggers::detail::kNeutralModulationDepthCenter);
        REQUIRE_TRUE(depth->SceneCenter(1) == synth_froggers::detail::kNeutralModulationDepthCenter);
    }
    REQUIRE_TRUE(materialized > 0);

    // The gesture as a whole moved nothing on knob A itself: the randomize
    // targeted the depths, not knob A's own base.
    REQUIRE_TRUE(!knobA.GestureActive(0, 0));
}

// ---------------------------------------------------------------------------
// gesture_is_part_of_the_patch
// ---------------------------------------------------------------------------
//
// Builds gesture 0 with knobs A and B as members (same held-button, double-
// turn sequence as held_gesture_button_..., above), saves through the File
// page's own route (SynthRig::SavePatchAs, the same PatchManager call the
// page's Save dispatches -- SynthRig.hpp's own header comment), and opens
// it through the File page's Load (SynthRig::LoadPatch) in a second, fresh
// rig that never saw this instrument. Checked directly against
// Parameter::GestureActive/GestureValue -- the two fields
// Parameter::ToValueJSON writes into a patch (gesture-trace.md, "What it
// stores") -- rather than a live MIDI reading, so the assertion is exactly
// what the patch file carries, independent of the fresh rig's own (absent)
// controller mapping.
TEST_CASE(gesture_is_part_of_the_patch) {
    const HeldGestureButtonFixture fixture = BuildHeldGestureButtonFixture();

    const std::filesystem::path patchDir =
        std::filesystem::temp_directory_path() / "froggers-midi-catalog-tests" / "gesture_is_part_of_the_patch";
    std::filesystem::remove_all(patchDir);  // SavePatchAs requires patchDir to not already exist.

    Rig builder(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("gesture_is_part_of_the_patch_builder"));
    builder.RunBlocks(4);
    builder.InstallInstrumentForTest(fixture.instrument);

    constexpr std::size_t kBankIx = 1;  // Envelope
    constexpr std::size_t kSlotIx = 0;
    builder.SelectBank(kSlotIx, kBankIx);
    builder.RunBlocks(4);
    synth::Parameter& knobA = builder.Application().Parameters().PageParameter(kBankIx, 0);
    synth::Parameter& knobB = builder.Application().Parameters().PageParameter(kBankIx, 1);

    builder.SendMidi(0, synth::BasicMidi::CC(0, fixture.systemAddress.channel, fixture.systemAddress.cc, 127));
    builder.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(builder.Engine().Manager().SelectedGestureMask() == 1u);

    builder.Turn(kSlotIx, 0, 0.1f);
    builder.RunBlocks(kSettleBlocks);
    builder.Turn(kSlotIx, 0, 0.1f);
    builder.RunBlocks(kSettleBlocks);
    builder.Turn(kSlotIx, 1, 0.1f);
    builder.RunBlocks(kSettleBlocks);
    builder.Turn(kSlotIx, 1, 0.1f);
    builder.RunBlocks(kSettleBlocks);

    builder.SendMidi(0, synth::BasicMidi::CC(0, fixture.systemAddress.channel, fixture.systemAddress.cc, 0));
    builder.RunBlocks(kSettleBlocks);

    REQUIRE_TRUE(knobA.GestureActive(0, 0));
    REQUIRE_TRUE(knobB.GestureActive(0, 0));
    const float gestureValueA = knobA.GestureValue(0, 0);
    const float gestureValueB = knobB.GestureValue(0, 0);

    const synth_rig::RigPatchStatus saveStatus = builder.SavePatchAs(patchDir);
    REQUIRE_TRUE(saveStatus == synth_rig::RigPatchStatus::Written);
    const std::optional<std::filesystem::path> versionFile = synth::LatestPatchVersion(patchDir);
    REQUIRE_TRUE(versionFile.has_value());

    Rig opener(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("gesture_is_part_of_the_patch_opener"));
    opener.RunBlocks(4);
    const synth_rig::RigPatchStatus loadStatus = opener.LoadPatch(*versionFile);
    REQUIRE_TRUE(loadStatus == synth_rig::RigPatchStatus::Ok);

    synth::Parameter& openedA = opener.Application().Parameters().PageParameter(kBankIx, 0);
    synth::Parameter& openedB = opener.Application().Parameters().PageParameter(kBankIx, 1);
    REQUIRE_TRUE(openedA.GestureActive(0, 0));
    REQUIRE_TRUE(openedB.GestureActive(0, 0));
    REQUIRE_TRUE(openedA.GestureValue(0, 0) == gestureValueA);
    REQUIRE_TRUE(openedB.GestureValue(0, 0) == gestureValueB);
}

// ---------------------------------------------------------------------------
// gesture_squares_are_one_readable_colour_no_modulator_uses
// ---------------------------------------------------------------------------
//
// Reads the colours FroggersParameterModel::Init installs. White text is
// checked against the square as AppendBadge draws it: the colour at 0.9 alpha
// over its (32, 34, 36) shell, at the 4.5:1 WCAG AA asks of small text.
TEST_CASE(gesture_squares_are_one_readable_colour_no_modulator_uses) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("gesture_colours"));
    rig.RunBlocks(4);
    synth::ParameterManager& manager = rig.Engine().Manager();
    REQUIRE_TRUE(manager.GestureCount() == 64);
    const synth::Color color = manager.GestureMetadataAt(0).gestureColor;
    for (std::size_t gestureIx = 0; gestureIx < manager.GestureCount(); ++gestureIx) {
        REQUIRE_TRUE(manager.GestureMetadataAt(gestureIx).gestureColor == color);
    }

    const auto linear = [](float channel) {
        const float c = channel / 255.0f;
        return c <= 0.03928f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    const auto drawn = [](std::uint8_t channel, float shell) { return 0.9f * channel + 0.1f * shell; };
    const float luminance = 0.2126f * linear(drawn(color.r, 32.0f)) + 0.7152f * linear(drawn(color.g, 34.0f)) +
                            0.0722f * linear(drawn(color.b, 36.0f));
    const float contrast = 1.05f / (luminance + 0.05f);
    std::cout << "  white on a gesture square: " << contrast << ":1\n";
    REQUIRE_TRUE(contrast >= 4.5f);

    synth::Parameter& anyParameter = rig.Application().Parameters().PageParameter(0, 0);
    for (const synth::ModulatorMetadata& source : anyParameter.Group().GetModulators().Metadata()) {
        REQUIRE_TRUE(color != source.sourceColor);
    }
}

// ---------------------------------------------------------------------------
// a_knob_in_a_gesture_draws_its_gesture_dot
// ---------------------------------------------------------------------------
//
// Joins knob A to gesture 0 directly (Parameter::SetGestureActive, the same
// flag Parameter::HandleIncDec's arm step sets), then builds the parameter
// page's own draw commands the production route builds
// (Parameter::UIState -> synth::ui::EncoderDrawStateFromParameter ->
// synth::ui::BuildEncoderDrawCommands, FroggersUiSurface.hpp's own
// AppendEncoderCell), and asserts one of them (the gesture badge
// AppendBadge appends, EncoderDraw.hpp) is filled in gesture 0's own colour
// (its r/g/b -- AppendBadge scales the badge's own alpha by 0.9, so alpha
// is not compared). Fails with the colour assignment removed: gesture 0's
// colour is then Color::Off (0,0,0,255), the same r/g/b as the badge's own
// black stroke and near-black shell, but never as its OWN FillRoundedRect
// (see AppendBadge), so no command actually matches Off either -- proving
// the assertion needs a real, non-default colour, not merely "some colour."
TEST_CASE(a_knob_in_a_gesture_draws_its_gesture_dot) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("gesture_badge_draw"));
    rig.RunBlocks(4);

    constexpr std::size_t kBankIx = 1;  // Envelope
    constexpr std::size_t kSlotIx = 0;
    rig.SelectBank(kSlotIx, kBankIx);
    rig.RunBlocks(4);

    synth::Parameter& knobA = rig.Application().Parameters().PageParameter(kBankIx, 0);
    knobA.SetGestureActive(0, 0, true);
    knobA.SetGestureActive(1, 0, true);
    rig.RunBlocks(kSettleBlocks);

    const synth::ParameterManager::UIState& uiState = rig.UIState();
    const synth::Parameter::UIState& cell = uiState.slots[kSlotIx].cells[0];
    const synth::ui::EncoderDrawState drawState = synth::ui::EncoderDrawStateFromParameter(cell);
    REQUIRE_TRUE(drawState.gesturesAffectingMask != 0);
    REQUIRE_TRUE(!drawState.gestureColors.empty());
    const synth::Color gesture0Color = drawState.gestureColors[0];
    REQUIRE_TRUE(gesture0Color != synth::Color::Off);

    const synth::ui::Bounds nodeExtent{0.0f, 0.0f, 120.0f, 120.0f};
    const std::vector<synth::ui::DrawCommand> commands = synth::ui::BuildEncoderDrawCommands(drawState, nodeExtent);
    REQUIRE_TRUE(!commands.empty());

    bool foundGestureBadge = false;
    for (const synth::ui::DrawCommand& command : commands) {
        if (command.color.r == gesture0Color.r && command.color.g == gesture0Color.g &&
            command.color.b == gesture0Color.b) {
            foundGestureBadge = true;
            break;
        }
    }
    REQUIRE_TRUE(foundGestureBadge);
}

// ---------------------------------------------------------------------------
// The gesture presets, driven through the MIDI each unit sends
// ---------------------------------------------------------------------------

// Rows for the named presets, in the order given, so a preset's position in
// `ids` is its controller index.
synth::MidiInstrumentConfig InstrumentFromPresets(const std::vector<std::string>& ids) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    synth::MidiInstrumentConfig instrument;
    for (const std::string& id : ids) {
        const synth::MidiAppDeviceDefault& device = RequireDeviceDefault(catalog, id);
        synth::MidiControllerSlot slot;
        slot.name = device.displayName;
        slot.kind = device.kind;
        slot.wizardId = device.id;
        slot.config = device.config;
        REQUIRE_TRUE(instrument.AddController(std::move(slot)));
    }
    return instrument;
}

struct GestureRig {
    Rig rig;
    explicit GestureRig(const char* name, const std::vector<std::string>& presets)
        : rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths(name)) {
        rig.RunBlocks(4);
        rig.InstallInstrumentForTest(InstrumentFromPresets(presets));
        rig.SelectBank(0, 1);  // Envelope
        rig.RunBlocks(kSettleBlocks);
    }
    // SelectBank above moves only Sheaf's slot. A press goes to the page the app
    // itself is on, so a test that presses knobs selects Envelope here too.
    void ShowKnobPage() { Press(synth_froggers::FroggersActions::kPageSelect, "1"); }
    void Press(const char* action, const char* value) {
        rig.Application().PortableSurface().DispatchAction(synth::ui::Action::WithValue(action, value));
        rig.RunBlocks(kSettleBlocks);
    }
    synth::Parameter& Knob(std::size_t position) {
        return rig.Application().Parameters().PageParameter(1, position);
    }
    synth::ParameterManager& Manager() { return rig.Engine().Manager(); }
    void Send(std::size_t controllerIx, const synth::BasicMidi& midi) {
        rig.SendMidi(controllerIx, midi);
        rig.RunBlocks(kSettleBlocks);
    }
    // The first detent joins the knob to what is recording and moves nothing;
    // the second moves it.
    void TurnTwice(std::size_t position, float delta) {
        rig.Turn(0, position, delta);
        rig.RunBlocks(kSettleBlocks);
        rig.Turn(0, position, delta);
        rig.RunBlocks(kSettleBlocks);
    }
};

// Programmer mode layout, Launchpad Mini MK3 Programmer's Reference Manual
// page 10: pads 11 to 88 as notes, the right column as CC 89 down to 19.
synth::BasicMidi MiniPad(std::size_t gestureIx, bool down) {
    const std::size_t note = 81 - 10 * (gestureIx / 8) + gestureIx % 8;
    return synth::BasicMidi::Note(0, 0, static_cast<std::uint8_t>(note), down ? 127 : 0);
}
synth::BasicMidi MiniColumn(std::size_t row, bool down) {
    return synth::BasicMidi::CC(0, 0, static_cast<std::uint8_t>(89 - 10 * row), down ? 127 : 0);
}
constexpr std::size_t kStopSoloMuteRow = 7;

// Factory setup 01 with its first fader group, UC4 user manual version 3.
synth::BasicMidi Uc4Fader(std::size_t fader, std::uint8_t value) {
    return synth::BasicMidi::CC(0, 0, static_cast<std::uint8_t>(fader == 9 ? 112 : 31 + fader), value);
}
synth::BasicMidi Uc4Green(std::size_t button, bool down) {
    const std::uint8_t note = static_cast<std::uint8_t>(63 + button);
    return down ? synth::BasicMidi::Note(0, 0, note, 127) : synth::BasicMidi::NoteOff(0, 0, note);
}
synth::BasicMidi Uc4EncoderPush(std::size_t encoder, bool down) {
    const std::uint8_t note = static_cast<std::uint8_t>(encoder - 1);
    return down ? synth::BasicMidi::Note(0, 0, note, 127) : synth::BasicMidi::NoteOff(0, 0, note);
}

const std::vector<std::string> kMiniOnly = {"froggers.launchpad.minimk3"};
const std::vector<std::string> kUc4Only = {"froggers.faderfox.uc4"};

synth::Color LightFor(Rig& rig, const synth::MessageIn& message) {
    return synth::SystemMessageOutputInfo(&rig.UIState()).Evaluate(message).color;
}

// A pad records while it is held, is off once released, and each later press
// switches it.
TEST_CASE(launchpad_pad_records_while_held_and_then_switches) {
    GestureRig t("launchpad_pad_records", kMiniOnly);
    constexpr std::size_t kPad = 10;
    const synth::MessageIn padMessage = synth::MessageIn::GesturePad(0, kPad, true);
    synth::Parameter& knob = t.Knob(0);
    synth::Parameter& untouched = t.Knob(1);
    const float base = knob.SceneCenter(0);

    REQUIRE_TRUE(LightFor(t.rig, padMessage) == synth::Color::Off);
    t.Send(0, MiniPad(kPad, true));
    REQUIRE_TRUE(LightFor(t.rig, padMessage) == synth::Color::Red);
    t.TurnTwice(0, 0.2f);
    const float recorded = knob.GestureValue(0, kPad);
    REQUIRE_TRUE(std::fabs(recorded - base) > 0.1f);
    REQUIRE_TRUE(knob.SceneCenter(0) == base);
    REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), recorded));

    t.Send(0, MiniPad(kPad, false));
    REQUIRE_TRUE(t.Manager().SelectedGestureMask() == 0);
    REQUIRE_TRUE(!untouched.GestureActive(0, kPad));
    REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), base));
    REQUIRE_TRUE(LightFor(t.rig, padMessage) == synth::Color::Green.AdjustBrightness(0.25f));

    for (const float expected : {recorded, base, recorded}) {
        t.Send(0, MiniPad(kPad, true));
        t.Send(0, MiniPad(kPad, false));
        REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), expected));
        REQUIRE_TRUE(knob.GestureValue(0, kPad) == recorded);
    }
    REQUIRE_TRUE(LightFor(t.rig, padMessage) == synth::Color::Green);
}

// Held Stop/Solo/Mute deletes what is pressed, out of both scenes and out of
// modulation depths, and nothing else.
TEST_CASE(launchpad_stop_solo_mute_deletes_the_next_pad) {
    GestureRig t("launchpad_clear", kMiniOnly);
    synth::Parameter& knob = t.Knob(0);
    synth::Parameter* depth = knob.EnsureModulationDepth(2);
    REQUIRE_TRUE(depth != nullptr);
    for (const std::size_t gestureIx : {std::size_t{4}, std::size_t{5}}) {
        for (const std::size_t sceneIx : {std::size_t{0}, std::size_t{1}}) {
            for (synth::Parameter* parameter : {&knob, depth}) {
                parameter->GestureValue(sceneIx, gestureIx) = 0.9f;
                parameter->SetGestureActive(sceneIx, gestureIx, true);
            }
        }
    }
    t.Send(0, MiniPad(4, true));
    t.Send(0, MiniPad(4, false));
    REQUIRE_TRUE(t.Manager().GestureValue(4) == 1.0f);

    t.Send(0, MiniColumn(kStopSoloMuteRow, true));
    t.Send(0, MiniPad(4, true));
    t.Send(0, MiniPad(4, false));
    t.Send(0, MiniColumn(kStopSoloMuteRow, false));
    REQUIRE_TRUE(t.Manager().GesturesInUse() == synth::GestureMask{1} << 5);
    REQUIRE_TRUE(t.Manager().GestureValue(4) == 0.0f);

    // With the button up again the emptied pad records.
    t.Send(0, MiniPad(4, true));
    REQUIRE_TRUE(t.Manager().GestureRecording(4));
    t.Send(0, MiniPad(4, false));
    REQUIRE_TRUE(!t.Manager().GestureRecording(4));
}

TEST_CASE(launchpad_arrow_steps_its_row_and_wraps) {
    GestureRig t("launchpad_arrow", kMiniOnly);
    // Every arrow turns on its own row's gesture.
    for (std::size_t row = 0; row < kStopSoloMuteRow; ++row) {
        const std::size_t gestureIx = row * 8 + row;
        t.Knob(0).SetGestureActive(0, gestureIx, true);
        t.Send(0, MiniColumn(row, true));
        t.Send(0, MiniColumn(row, false));
        REQUIRE_TRUE(t.Manager().GestureValue(gestureIx) == 1.0f);
        t.Manager().ClearGesture(gestureIx);
    }
    // Row 3 holds gestures 16 to 23. 40 is in another row and stays on.
    for (const std::size_t gestureIx : {17, 20, 23, 40}) {
        t.Knob(0).SetGestureActive(0, gestureIx, true);
    }
    t.Send(0, MiniPad(40, true));
    t.Send(0, MiniPad(40, false));
    for (const std::size_t expected : {17, 20, 23, 17}) {
        t.Send(0, MiniColumn(2, true));
        t.Send(0, MiniColumn(2, false));
        for (std::size_t gestureIx = 16; gestureIx < 24; ++gestureIx) {
            REQUIRE_TRUE(t.Manager().GestureValue(gestureIx) == (gestureIx == expected ? 1.0f : 0.0f));
        }
        REQUIRE_TRUE(t.Manager().GestureValue(40) == 1.0f);
    }
}

// Recording works with the fader at the bottom, and the fader's own position
// is what applies afterwards, even one it was moved to meanwhile.
TEST_CASE(uc4_button_records_for_its_fader) {
    GestureRig t("uc4_record", kUc4Only);
    struct Control { std::size_t fader; std::size_t gestureIx; };
    std::size_t position = 0;
    for (const Control control : {Control{1, 56}, Control{8, 63}}) {
        const auto button = [&](bool down) { return Uc4Green(control.fader, down); };
        synth::Parameter& knob = t.Knob(position);
        const float base = knob.SceneCenter(0);
        const float step = base > 0.5f ? -0.2f : 0.2f;  // away from the nearer end stop
        std::cout << "  knob " << position << " starts at " << base << "\n";
        t.Send(0, button(true));
        t.Send(0, button(false));
        REQUIRE_TRUE(t.Manager().GestureRecording(control.gestureIx));
        t.TurnTwice(position, step);
        REQUIRE_TRUE(knob.SceneCenter(0) == base);
        const float recorded = knob.GestureValue(0, control.gestureIx);
        REQUIRE_TRUE(std::fabs(recorded - base) > 0.1f);
        t.Send(0, Uc4Fader(control.fader, 1));
        t.Send(0, button(true));
        t.Send(0, button(false));
        REQUIRE_TRUE(!t.Manager().GestureRecording(control.gestureIx));
        REQUIRE_TRUE(NearlyEqual(t.Manager().GestureValue(control.gestureIx), 1.0f / 127.0f));
        t.Send(0, Uc4Fader(control.fader, 0));
        REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), base));
        t.Send(0, Uc4Fader(control.fader, 127));
        REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), recorded));
        ++position;
    }
}

// Held like a pad: the recording ends when the button is let go, and the fader
// applies at once. A press with no knob turned in it is a tap and keeps
// recording, also right after a hold.
TEST_CASE(uc4_button_held_while_a_knob_turns_stops_on_release) {
    GestureRig t("uc4_hold", kUc4Only);
    struct Control { std::size_t fader; std::size_t gestureIx; };
    std::size_t position = 0;
    for (const Control control : {Control{1, 56}, Control{8, 63}}) {
        const auto button = [&](bool down) { return Uc4Green(control.fader, down); };
        synth::Parameter& knob = t.Knob(position);
        const float base = knob.SceneCenter(0);
        const float step = base > 0.5f ? -0.2f : 0.2f;
        // The second round holds the button on a gesture that is already written.
        float recorded = base;
        for (int round = 0; round < 2; ++round) {
            t.Send(0, button(true));
            t.TurnTwice(position, round == 0 ? step : step / 2.0f);
            REQUIRE_TRUE(t.Manager().GestureRecording(control.gestureIx));
            t.Send(0, button(false));
            REQUIRE_TRUE(!t.Manager().GestureRecording(control.gestureIx));
            REQUIRE_TRUE(knob.SceneCenter(0) == base);
            REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), base));
            REQUIRE_TRUE(std::fabs(knob.GestureValue(0, control.gestureIx) - recorded) > 0.05f);
            recorded = knob.GestureValue(0, control.gestureIx);
        }
        t.Send(0, Uc4Fader(control.fader, 127));
        REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), recorded));
        t.Send(0, Uc4Fader(control.fader, 0));
        REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), base));

        t.Send(0, button(true));
        t.Send(0, button(false));
        REQUIRE_TRUE(t.Manager().GestureRecording(control.gestureIx));
        t.TurnTwice(position, step / 4.0f);
        t.Send(0, button(true));
        t.Send(0, button(false));
        REQUIRE_TRUE(!t.Manager().GestureRecording(control.gestureIx));
        ++position;
    }
}

// A row saved before the hold existed carries no release: it still taps.
TEST_CASE(a_record_button_saved_without_a_release_still_taps) {
    GestureRig t("uc4_saved_row", kUc4Only);
    synth::MidiInstrumentConfig instrument = InstrumentFromPresets(kUc4Only);
    for (synth::MidiControllerSystemMessageAssociation& button : instrument.controllers[0].config.systemMessages) {
        if (button.press.type == synth::MessageIn::Type::GestureRecord) {
            button.press.hasBoolValue = false;
            button.press.boolValue = false;
            button.release = std::nullopt;
        }
    }
    t.rig.InstallInstrumentForTest(instrument);
    t.rig.RunBlocks(kSettleBlocks);
    t.Send(0, Uc4Green(1, true));
    t.TurnTwice(0, 0.2f);
    t.Send(0, Uc4Green(1, false));
    REQUIRE_TRUE(t.Manager().GestureRecording(56));
    t.Send(0, Uc4Green(1, true));
    REQUIRE_TRUE(!t.Manager().GestureRecording(56));
}

// The Twister's encoder pushes are CC on channel 2 (1 counted from 0).
void PushTwisterEncoder(Rig& rig, std::size_t controllerIx, std::uint8_t position) {
    rig.SendMidi(controllerIx, synth::BasicMidi::CC(0, 1, position, 127));
    rig.SendMidi(controllerIx, synth::BasicMidi::CC(0, 1, position, 0));
    rig.RunBlocks(kSettleBlocks);
}

void TapUc4Encoder8(GestureRig& t, std::size_t controllerIx) {
    t.Send(controllerIx, Uc4EncoderPush(8, true));
    t.Send(controllerIx, Uc4EncoderPush(8, false));
}

// The presets' rows, with encoder 8 of the UC4 mapped by hand to Hold Random:
// on only while it is down.
void MapUc4Encoder8ToHoldRandom(GestureRig& t, const std::vector<std::string>& ids, std::size_t controllerIx) {
    const synth::MidiControlAddress encoder8{.channel = 0, .cc = 7, .type = synth::MidiControlType::Note};
    synth::MidiInstrumentConfig instrument = InstrumentFromPresets(ids);
    std::size_t mapped = 0;
    for (synth::MidiControllerSystemMessageAssociation& button :
         instrument.controllers[controllerIx].config.systemMessages) {
        if (button.control == encoder8) {
            button = synth::MakeUISystemMessageAssociation(
                {.label = {}, .message = synth::UISystemMessage::HoldRandom}, 0);
            button.control = encoder8;
            ++mapped;
        }
    }
    REQUIRE_TRUE(mapped == 1);
    t.rig.InstallInstrumentForTest(instrument);
    t.rig.RunBlocks(kSettleBlocks);
}

// A push of the UC4's encoder 8 switches Random Hold on, and it stays on when
// the encoder is let go: a Twister push randomizes its knob and opens nothing,
// until encoder 8 is pushed again.
TEST_CASE(uc4_encoder_8_switches_random_hold) {
    GestureRig t("uc4_random_hold", {"froggers.twister", "froggers.faderfox.uc4"});
    t.ShowKnobPage();
    synth_froggers::FroggersApp& app = t.rig.Application();
    const auto pushKnob = [&] { PushTwisterEncoder(t.rig, 0, 0); };
    const float was = t.Knob(0).SceneCenter(0);
    TapUc4Encoder8(t, 1);
    REQUIRE_TRUE(t.Manager().RandomHeld());
    pushKnob();
    REQUIRE_TRUE(app.DrillLevel() == 0);
    const float drawn = t.Knob(0).SceneCenter(0);
    REQUIRE_TRUE(drawn != was);
    TapUc4Encoder8(t, 1);
    REQUIRE_TRUE(!t.Manager().RandomHeld());
    pushKnob();
    REQUIRE_TRUE(app.DrillLevel() == 1);
    REQUIRE_TRUE(t.Knob(0).SceneCenter(0) == drawn);
}

// What a push does is settled when it is made. The message thread gets to it some
// blocks later, by when a Hold Random button may have been let go, or first pressed.
TEST_CASE(a_push_does_what_random_hold_said_when_it_was_made) {
    const std::vector<std::string> ids = {"froggers.twister", "froggers.faderfox.uc4"};
    for (const bool heldAtPush : {true, false}) {
        GestureRig t(heldAtPush ? "push_then_let_go" : "push_then_hold", ids);
        MapUc4Encoder8ToHoldRandom(t, ids, 1);
        t.ShowKnobPage();
        const float was = t.Knob(0).SceneCenter(0);
        if (heldAtPush) t.Send(1, Uc4EncoderPush(8, true));
        t.rig.SendMidi(0, synth::BasicMidi::CC(0, 1, 0, 127));
        t.rig.SendMidi(1, Uc4EncoderPush(8, !heldAtPush));
        t.rig.RunBlocks(kSettleBlocks);
        REQUIRE_TRUE(t.Manager().RandomHeld() == !heldAtPush);
        REQUIRE_TRUE((t.Knob(0).SceneCenter(0) != was) == heldAtPush);
        REQUIRE_TRUE(t.rig.Application().DrillLevel() == (heldAtPush ? 0 : 1));
    }
}

TEST_CASE(twister_shift_and_crispys_push_switch_random_hold) {
    GestureRig t("twister_random_hold", {"froggers.twister"});
    t.ShowKnobPage();
    const auto pushCrispy = [&] {
        PushTwisterEncoder(t.rig, 0, synth_froggers::kFroggersCrispySlot);
    };
    t.Send(0, synth::BasicMidi::CC(0, 3, 13, 127));  // Shift down
    pushCrispy();
    REQUIRE_TRUE(t.Manager().RandomHeld());
    pushCrispy();
    REQUIRE_TRUE(!t.Manager().RandomHeld());
    pushCrispy();
    t.Send(0, synth::BasicMidi::CC(0, 3, 13, 0));  // Shift up
    REQUIRE_TRUE(t.Manager().RandomHeld());
    const float was = t.rig.Application().Parameters().Crispy(1).SceneCenter(0);
    pushCrispy();
    REQUIRE_TRUE(t.rig.Application().Parameters().Crispy(1).SceneCenter(0) != was);
    REQUIRE_TRUE(t.rig.Application().DrillLevel() == 0);
}

// Switched on from the Twister, Random Hold leaves its knobs turning, Crunchy's
// among them. A turn moves the knob as it does with the switch off.
TEST_CASE(knobs_turn_while_random_hold_is_on) {
    GestureRig t("random_hold_turns", {"froggers.twister"});
    t.ShowKnobPage();
    t.Send(0, synth::BasicMidi::CC(0, 3, 13, 127));  // Shift down
    PushTwisterEncoder(t.rig, 0, synth_froggers::kFroggersCrispySlot);
    t.Send(0, synth::BasicMidi::CC(0, 3, 13, 0));  // Shift up
    synth::Parameter& crunchy = t.rig.Application().Parameters().Crunchy();
    for (const std::uint8_t position : {std::uint8_t{0}, static_cast<std::uint8_t>(synth_froggers::kFroggersCrunchySlot)}) {
        const synth::Parameter& knob = position == 0 ? t.Knob(0) : crunchy;
        const auto turnUp = [&] {
            const float was = knob.SceneCenter(0);
            t.Send(0, synth::BasicMidi::CC(0, 0, position, 65));
            return knob.SceneCenter(0) - was;
        };
        REQUIRE_TRUE(t.Manager().RandomHeld());
        const float on = turnUp();
        REQUIRE_TRUE(on > 0.0f);
        t.Manager().SetRandomHeld(false);
        REQUIRE_TRUE(NearlyEqual(turnUp(), on));
        t.Manager().SetRandomHeld(true);
    }
}

// One press during a recording goes into the gesture, modulation included, and
// the knob's own settings are back when the recording stops. The button itself
// is not part of it: playing the gesture leaves Random Hold off.
TEST_CASE(a_random_hold_press_is_recorded_and_the_button_is_not) {
    GestureRig t("random_hold_recorded", kUc4Only);
    t.ShowKnobPage();
    synth::Parameter& knob = t.Knob(0);
    const float base = knob.SceneCenter(0);
    // The patch's own modulation, two levels deep.
    synth::Parameter* own = knob.EnsureModulationDepth(2);
    REQUIRE_TRUE(own != nullptr);
    synth::Parameter* ownBelow = own->EnsureModulationDepth(3);
    REQUIRE_TRUE(ownBelow != nullptr);
    for (synth::Parameter* depth : {own, ownBelow}) depth->SceneCenter(0) = depth->SceneCenter(1) = 0.8f;
    t.rig.RunBlocks(kSettleBlocks);

    t.Send(0, Uc4Green(1, true));
    t.Send(0, Uc4Green(1, false));
    REQUIRE_TRUE(t.Manager().GestureRecording(56));
    TapUc4Encoder8(t, 0);
    t.Press(synth_froggers::FroggersActions::kEncoderPress, "0");
    TapUc4Encoder8(t, 0);
    REQUIRE_TRUE(knob.SceneCenter(0) == base);
    const float recorded = knob.GestureValue(0, 56);
    REQUIRE_TRUE(knob.GestureActive(0, 56) && recorded != base);
    std::size_t recordedDepths = 0;
    for (std::size_t modIx = 0; modIx < synth_froggers::FroggersParameterModel::kNumModulators; ++modIx) {
        const synth::Parameter* depth = knob.ModulationDepthParameter(modIx);
        recordedDepths += depth != nullptr && depth->GestureActive(0, 56) &&
                          !NearlyEqual(depth->GestureValue(0, 56), 0.5f);
    }
    REQUIRE_TRUE(recordedDepths > 0);

    t.Send(0, Uc4Green(1, true));
    t.Send(0, Uc4Green(1, false));
    REQUIRE_TRUE(!t.Manager().GestureRecording(56));
    REQUIRE_TRUE(own->SceneCenter(0) == 0.8f && ownBelow->SceneCenter(0) == 0.8f);
    REQUIRE_TRUE(knob.SceneCenter(0) == base);
    t.Send(0, Uc4Fader(1, 127));
    REQUIRE_TRUE(!t.Manager().RandomHeld());
    REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), recorded));
}

// Every setting a gesture gives the knob's modulation, at any level, counting
// the ones the patch set and the gesture does not silence.
std::size_t PatchDepthsLeftSounding(const synth::Parameter& parameter, std::size_t gestureIx) {
    std::size_t left = 0;
    for (std::size_t modIx = 0; modIx < synth_froggers::FroggersParameterModel::kNumModulators; ++modIx) {
        const synth::Parameter* depth = parameter.ModulationDepthParameter(modIx);
        if (depth == nullptr) continue;
        left += !NearlyEqual(depth->SceneCenter(0), 0.5f) && !depth->GestureActive(0, gestureIx);
        left += PatchDepthsLeftSounding(*depth, gestureIx);
    }
    return left;
}

// However many levels a recorded press on the knob or on its page's button draws,
// the gesture replaces all the modulation the patch gave the knob, down to the
// third level.
TEST_CASE(a_recorded_random_hold_press_silences_the_patchs_deeper_modulation) {
    namespace FroggersActions = synth_froggers::FroggersActions;
    for (const char* action : {FroggersActions::kEncoderPress, FroggersActions::kPageSelect}) {
        GestureRig t("random_hold_recorded_deep", kUc4Only);
        t.ShowKnobPage();
        synth::Parameter& knob = t.Knob(0);
        synth::Parameter* depth = &knob;
        for (const std::size_t source : {std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            depth = depth->EnsureModulationDepth(source);
            REQUIRE_TRUE(depth != nullptr);
            depth->SceneCenter(0) = depth->SceneCenter(1) = 0.8f;
        }
        t.rig.RunBlocks(kSettleBlocks);
        REQUIRE_TRUE(PatchDepthsLeftSounding(knob, 56) == 3);
        t.Send(0, Uc4Green(1, true));
        t.Send(0, Uc4Green(1, false));
        TapUc4Encoder8(t, 0);
        for (int press = 0; press < 40; ++press) {
            t.Press(action, action == FroggersActions::kEncoderPress ? "0" : "1");
            REQUIRE_TRUE(PatchDepthsLeftSounding(knob, 56) == 0);
        }
    }
}

// The horizontal fader is the scene blend and no gesture. Encoders 5 and
// 8 are the only pushes with a job: the others start no recording, hold nothing
// and leave a written gesture alone.
TEST_CASE(uc4_horizontal_fader_blends_scenes_and_other_pushes_do_nothing) {
    GestureRig t("uc4_scene_fader", kUc4Only);
    t.Knob(0).SetGestureActive(0, 55, true);
    t.Knob(0).SetGestureActive(0, 57, true);
    for (const int position : {127, 64, 0}) {
        t.Send(0, Uc4Fader(9, static_cast<std::uint8_t>(position)));
        REQUIRE_TRUE(NearlyEqual(t.Manager().Scene().blend, static_cast<float>(position) / 127.0f));
        REQUIRE_TRUE(t.Manager().GestureValue(55) == 0.0f);
    }
    for (const std::size_t encoder : {1, 2, 3, 4, 6, 7}) {
        t.Send(0, Uc4EncoderPush(encoder, true));
        REQUIRE_TRUE(!t.Manager().RandomHeld());
        REQUIRE_TRUE(t.Manager().RecordingGestures() == 0);
        t.Send(0, Uc4Green(2, true));
        REQUIRE_TRUE(t.Manager().GestureRecording(57));
        t.Send(0, Uc4Green(2, false));
        t.Send(0, Uc4Green(2, true));
        t.Send(0, Uc4Green(2, false));
        REQUIRE_TRUE(t.Manager().RecordingGestures() == 0);
        t.Send(0, Uc4EncoderPush(encoder, false));
    }
}

TEST_CASE(uc4_encoder_5_deletes_while_held) {
    GestureRig t("uc4_clear", kUc4Only);
    for (const std::size_t gestureIx : {56, 57, 58}) {
        t.Knob(0).SetGestureActive(0, gestureIx, true);
    }
    t.Send(0, Uc4EncoderPush(5, true));
    for (const std::size_t button : {1, 2}) {
        t.Send(0, Uc4Green(button, true));
        t.Send(0, Uc4Green(button, false));
    }
    t.Send(0, Uc4EncoderPush(5, false));
    REQUIRE_TRUE(t.Manager().GesturesInUse() == synth::GestureMask{1} << 58);
    // Let go, a button records again instead of deleting.
    t.Send(0, Uc4Green(3, true));
    REQUIRE_TRUE(t.Manager().GesturesInUse() == synth::GestureMask{1} << 58);
    REQUIRE_TRUE(t.Manager().GestureRecording(58));
}

// Every green button is the gesture of the fader above it, and is sent its own
// note back while that gesture records. An empty pad is sent black.
TEST_CASE(gesture_buttons_are_sent_their_lights) {
    struct Sink final : synth::IMidiOutputSink {
        std::vector<std::vector<std::uint8_t>> sent;
        void Send(const synth::BasicMidi& midi) override { sent.push_back(midi.raw); }
        bool Has(const std::vector<std::uint8_t>& raw) const {
            return std::find(sent.begin(), sent.end(), raw) != sent.end();
        }
    };
    GestureRig t("gesture_lights", kUc4Only);
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const auto lightsOf = [&](const char* id) {
        Sink sink;
        synth::MidiSender sender;
        sender.SetSink(0, &sink);
        sender.Start();
        synth::MidiControllerProfileResult profile = synth::CreateMidiControllerProfile(
            RequireDeviceDefault(catalog, id).config, nullptr, &sender, &t.rig.UIState());
        for (const auto& output : profile.outputs) {
            output->Process();
        }
        REQUIRE_TRUE(sender.FlushForTests(std::chrono::milliseconds(2000)));
        sender.ClearSinkSync(0);
        sender.Stop();
        return sink;
    };
    for (std::uint8_t button = 1; button <= 8; ++button) {
        const std::uint8_t note = static_cast<std::uint8_t>(63 + button);
        const std::size_t gestureIx = 55 + button;
        t.Send(0, Uc4Green(button, true));
        REQUIRE_TRUE(t.Manager().RecordingGestures() == synth::GestureMask{1} << gestureIx);
        REQUIRE_TRUE(lightsOf("froggers.faderfox.uc4").Has({0x90, note, 127}));
        t.Send(0, Uc4Green(button, true));
        REQUIRE_TRUE(t.Manager().RecordingGestures() == 0);
        REQUIRE_TRUE(lightsOf("froggers.faderfox.uc4").Has({0x80, note, 0}));
    }
    const std::vector<std::uint8_t> dark =
        synth::LaunchpadColorSysex(0, synth::LaunchpadController::LaunchpadMiniMk3, 3, 2, synth::Color::Off).raw;
    REQUIRE_TRUE(lightsOf("froggers.launchpad.minimk3").Has(dark));
    t.Knob(0).SetGestureActive(0, 19, true);  // the pad at column 3, row 2
    t.rig.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(!lightsOf("froggers.launchpad.minimk3").Has(dark));
}

// A knob another raised gesture already moves: recording starts from where the
// knob sounds, the joining detent moves nothing, and neither that gesture nor
// the knob's own setting changes.
TEST_CASE(recording_changes_only_the_gesture_being_recorded) {
    for (const bool absolute : {false, true}) {
        for (const float otherPosition : {0.5f, 1.0f}) {
            GestureRig t("recording_isolated", kUc4Only);
            synth::Parameter& knob = t.Knob(0);
            const float base = knob.SceneCenter(0);
            knob.GestureValue(0, 56) = 0.3f;
            knob.SetGestureActive(0, 56, true);
            t.Manager().SetGestureValue(56, otherPosition);
            t.rig.RunBlocks(kSettleBlocks);
            const float before = knob.GetRaw(0);

            t.Send(0, Uc4Green(2, true));
            if (absolute) {
                knob.HandleSetAbsolute(t.Manager().Scene(), 0.95f);
            } else {
                t.rig.Turn(0, 0, 0.2f);
                t.rig.RunBlocks(kSettleBlocks);
                REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), before));
                t.rig.Turn(0, 0, 0.2f);
            }
            t.rig.RunBlocks(kSettleBlocks);
            const float expected = absolute ? 0.95f : before + 0.2f;
            REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), expected));
            REQUIRE_TRUE(NearlyEqual(knob.GestureValue(0, 57), expected));
            REQUIRE_TRUE(knob.GestureValue(0, 56) == 0.3f);
            REQUIRE_TRUE(knob.SceneCenter(0) == base);
            t.Send(0, Uc4Green(2, true));
            REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), before));
        }
    }
}

// One Randomize All while a pad is held is the whole gesture: knobs and depths
// go to what it drew, and letting go brings back every setting of the patch,
// the depths it had included.
TEST_CASE(randomize_all_while_recording_is_captured_in_one_press) {
    GestureRig t("randomize_recorded", kMiniOnly);
    synth_froggers::FroggersParameterModel& model = t.rig.Application().Parameters();
    // A depth of the patch's own, which Randomize All would otherwise zero.
    synth::Parameter* own = t.Knob(0).EnsureModulationDepth(2);
    REQUIRE_TRUE(own != nullptr);
    own->SceneCenter(0) = own->SceneCenter(1) = 0.8f;
    t.rig.RunBlocks(kSettleBlocks);

    struct Setting { synth::Parameter* parameter; std::array<float, 2> centers; };
    std::vector<Setting> before;
    const auto remember = [&](synth::Parameter& parameter) {
        before.push_back({&parameter, {parameter.SceneCenter(0), parameter.SceneCenter(1)}});
    };
    for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount; ++bankIx) {
        for (std::size_t slotIx = 0; slotIx < synth_froggers::kFroggersParamsPerBank; ++slotIx) {
            synth::Parameter& knob = model.PageParameter(bankIx, slotIx);
            remember(knob);
            for (std::size_t modIx = 0; modIx < synth_froggers::FroggersParameterModel::kNumModulators; ++modIx) {
                if (synth::Parameter* depth = knob.ModulationDepthParameter(modIx)) {
                    remember(*depth);
                }
            }
        }
    }

    t.Send(0, MiniPad(7, true));
    t.rig.Application().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
    t.rig.RunBlocks(kSettleBlocks);
    std::size_t movedKnobs = 0;
    std::size_t drawnDepths = 0;
    for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount; ++bankIx) {
        for (std::size_t slotIx = 0; slotIx < synth_froggers::kFroggersParamsPerBank; ++slotIx) {
            synth::Parameter& knob = model.PageParameter(bankIx, slotIx);
            movedKnobs += knob.GestureActive(0, 7) && !NearlyEqual(knob.GestureValue(0, 7), knob.SceneCenter(0));
            for (std::size_t modIx = 0; modIx < synth_froggers::FroggersParameterModel::kNumModulators; ++modIx) {
                const synth::Parameter* depth = knob.ModulationDepthParameter(modIx);
                drawnDepths += depth != nullptr && depth->GestureActive(0, 7) &&
                               !NearlyEqual(depth->GestureValue(0, 7), 0.5f);
            }
        }
    }
    std::cout << "  one press moved " << movedKnobs << " knobs and drew " << drawnDepths << " depths\n";
    REQUIRE_TRUE(movedKnobs > 70);
    REQUIRE_TRUE(drawnDepths > 0);
    const float recorded = t.Knob(1).GestureValue(0, 7);

    t.Send(0, MiniPad(7, false));
    for (const Setting& setting : before) {
        REQUIRE_TRUE(setting.parameter->SceneCenter(0) == setting.centers[0]);
        REQUIRE_TRUE(setting.parameter->SceneCenter(1) == setting.centers[1]);
    }
    REQUIRE_TRUE(own->GestureActive(0, 7));
    REQUIRE_TRUE(t.Manager().GesturesInUse() == synth::GestureMask{1} << 7);
    t.Send(0, MiniPad(7, true));
    t.Send(0, MiniPad(7, false));
    REQUIRE_TRUE(t.Manager().GestureValue(7) == 1.0f);
    REQUIRE_TRUE(t.Knob(1).GestureValue(0, 7) == recorded);
}

// Pressing Randomize All again while a gesture records replaces what the last
// press drew instead of adding to it, and a knob's modulation badges are the
// depths at work now: a gesture's show while it records or is on, and go when
// it is off.
TEST_CASE(randomize_rounds_while_recording_do_not_pile_up) {
    GestureRig t("randomize_rounds", kMiniOnly);
    synth_froggers::FroggersParameterModel& model = t.rig.Application().Parameters();
    const auto randomize = [&] {
        t.rig.Application().PortableSurface().DispatchAction(
            synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
        t.rig.RunBlocks(kSettleBlocks);
    };
    const auto set = [](float value) { return !NearlyEqual(value, 0.5f); };
    const auto setIn = [&](const synth::Parameter& depth, std::size_t gestureIx) {
        return (depth.GestureActive(0, gestureIx) && set(depth.GestureValue(0, gestureIx))) ||
               (depth.GestureActive(1, gestureIx) && set(depth.GestureValue(1, gestureIx)));
    };
    const auto forEachDepth = [&](auto&& visit) {
        for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount; ++bankIx) {
            for (std::size_t slotIx = 0; slotIx < synth_froggers::kFroggersParamsPerBank; ++slotIx) {
                synth::Parameter& knob = model.PageParameter(bankIx, slotIx);
                for (std::size_t modIx = 0; modIx < synth_froggers::FroggersParameterModel::kNumModulators; ++modIx) {
                    if (synth::Parameter* depth = knob.ModulationDepthParameter(modIx)) {
                        visit(knob, modIx, *depth);
                    }
                }
            }
        }
    };
    // `gesture` is the one recording or fully on, if any: it decides every depth
    // in it, and the patch decides the rest.
    const auto requireBadgesAreDepthsAtWork = [&](const char* when, std::optional<std::size_t> gesture) {
        std::size_t badges = 0;
        std::size_t atWork = 0;
        forEachDepth([&](synth::Parameter& knob, std::size_t modIx, synth::Parameter& depth) {
            synth::Parameter::UIState ui(knob.Group().Config().numVoices);
            knob.PopulateUIState(ui);
            const bool badge = ((ui.modulatorsAffectingMask.load() >> modIx) & 1u) != 0;
            bool works = false;
            for (const std::size_t sceneIx : {std::size_t{0}, std::size_t{1}}) {
                works = works || set(gesture.has_value() && depth.GestureActive(sceneIx, *gesture)
                                         ? depth.GestureValue(sceneIx, *gesture)
                                         : depth.SceneCenter(sceneIx));
            }
            badges += badge;
            atWork += works;
            REQUIRE_TRUE(badge == works);
        });
        std::cout << "  " << when << ": " << badges << " badges\n";
        REQUIRE_TRUE(badges > 0 && badges == atWork);
        return badges;
    };

    // Depths of the patch's own, which the gesture has to silence.
    randomize();
    requireBadgesAreDepthsAtWork("patch", std::nullopt);

    t.Send(0, MiniPad(7, true));
    for (int round = 0; round < 6; ++round) {
        randomize();
        requireBadgesAreDepthsAtWork("recording", 7);
        // A depth no longer drawn stays in the gesture only to silence one the
        // patch has set.
        std::size_t leftOver = 0;
        forEachDepth([&](synth::Parameter&, std::size_t, synth::Parameter& depth) {
            leftOver += depth.GestureActive(0, 7) && !setIn(depth, 7) && !set(depth.SceneCenter(0)) &&
                        !set(depth.SceneCenter(1));
        });
        REQUIRE_TRUE(leftOver == 0);
    }
    t.Send(0, MiniPad(7, false));

    std::vector<std::pair<synth::Parameter*, std::array<float, 2>>> recorded;
    forEachDepth([&](synth::Parameter&, std::size_t, synth::Parameter& depth) {
        if (setIn(depth, 7)) {
            recorded.push_back({&depth, {depth.GestureValue(0, 7), depth.GestureValue(1, 7)}});
        }
    });
    REQUIRE_TRUE(!recorded.empty());

    // Ordinary rounds replace the patch's own depths and leave the gesture's.
    for (int round = 0; round < 6; ++round) {
        randomize();
        requireBadgesAreDepthsAtWork("gesture off", std::nullopt);
    }

    // Recorded over a gesture that is on, what the new one did not draw is
    // silent in it, not left to the other gesture.
    t.Send(0, MiniPad(7, true));
    t.Send(0, MiniPad(7, false));
    REQUIRE_TRUE(t.Manager().GestureValue(7) == 1.0f);
    requireBadgesAreDepthsAtWork("gesture on", 7);
    t.Send(0, MiniPad(9, true));
    randomize();
    randomize();
    requireBadgesAreDepthsAtWork("recording a second gesture", 9);
    for (const auto& [depth, values] : recorded) {
        REQUIRE_TRUE(depth->GestureActive(0, 9) && depth->GestureActive(1, 9));
        REQUIRE_TRUE(depth->GestureValue(0, 7) == values[0]);
        REQUIRE_TRUE(depth->GestureValue(1, 7) == values[1]);
    }
}

// The same for modulation drawn a level down, inside a knob's modulation view:
// the next Randomize All from the page leaves none of it in the gesture that
// recorded it. With nothing recording, a reroll keeps what is set there.
TEST_CASE(randomize_all_replaces_what_the_recording_drew_a_level_down) {
    for (const bool recording : {true, false}) {
        GestureRig t("randomize_level_down", kMiniOnly);
        const auto dispatch = [&](synth::ui::Action action) {
            t.rig.Application().PortableSurface().DispatchAction(std::move(action));
            t.rig.RunBlocks(kSettleBlocks);
        };
        const auto secondLevelSet = [&] {
            std::size_t count = 0;
            constexpr std::size_t kSources = synth_froggers::FroggersParameterModel::kNumModulators;
            for (std::size_t ix = 0; ix < synth_froggers::kFroggersPageCount * kSources; ++ix) {
                synth::Parameter* depth = t.rig.Application().Parameters().PageParameter(ix / kSources, 0)
                                              .ModulationDepthParameter(ix % kSources);
                for (std::size_t subIx = 0; depth != nullptr && subIx < kSources; ++subIx) {
                    const synth::Parameter* sub = depth->ModulationDepthParameter(subIx);
                    for (const std::size_t sceneIx : {std::size_t{0}, std::size_t{1}}) {
                        count += sub != nullptr && (!NearlyEqual(sub->SceneCenter(sceneIx), 0.5f) ||
                                                    sub->GestureActive(sceneIx, 7));
                    }
                }
            }
            return count;
        };
        if (recording) {
            t.Send(0, MiniPad(7, true));
        }
        std::size_t drawn = 0;
        for (int round = 0; round < 20 && drawn == 0; ++round) {
            dispatch(synth::ui::Action::WithValue(synth_froggers::FroggersActions::kEncoderPress, "0"));
            dispatch(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
            drawn = secondLevelSet();
            dispatch(synth::ui::Action::WithValue(synth_froggers::FroggersActions::kEncoderPress, "15"));
        }
        REQUIRE_TRUE(drawn > 0);
        dispatch(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
        std::cout << "  " << (recording ? "recording" : "not recording") << ": " << drawn << " settings a level down, then "
                  << secondLevelSet() << "\n";
        REQUIRE_TRUE(secondLevelSet() == (recording ? 0 : drawn));
    }
}

// Reset All empties a gesture whose pad was on. Recorded again, it is off when
// the pad is let go.
TEST_CASE(a_pad_recorded_again_after_reset_all_is_off_when_released) {
    GestureRig t("pad_after_reset", kMiniOnly);
    const auto press = [&](std::size_t pad) {
        t.Send(0, MiniPad(pad, true));
        t.Send(0, MiniPad(pad, false));
    };
    t.Send(0, MiniPad(5, true));
    t.TurnTwice(0, 0.2f);
    t.Send(0, MiniPad(5, false));
    press(5);
    REQUIRE_TRUE(t.Manager().GestureValue(5) == 1.0f);
    t.rig.Application().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kResetAll));
    t.rig.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(t.Manager().GesturesInUse() == 0);
    t.Send(0, MiniPad(5, true));
    t.TurnTwice(0, 0.2f);
    t.Send(0, MiniPad(5, false));
    REQUIRE_TRUE(t.Manager().GesturesInUse() == synth::GestureMask{1} << 5);
    REQUIRE_TRUE(t.Manager().GestureValue(5) == 0.0f);
    REQUIRE_TRUE(NearlyEqual(t.Knob(0).GetRaw(0), t.Knob(0).SceneCenter(0)));
}

// Nothing leaves delete, Random Hold or a recording on without a button to end it: a
// shifted button cannot have a job that ends on release, and removing the row
// lets go of what it held.
TEST_CASE(held_buttons_cannot_stick) {
    synth::MidiConfigViewModel vm;
    vm.SetMessageCatalog(synth::MakeUISystemMessageChoices(synth_froggers::FroggersMidiCatalog()));
    REQUIRE_TRUE(vm.ShiftCatalog().size() > 1);
    for (const synth::UISystemMessageChoice& choice : vm.ShiftCatalog()) {
        REQUIRE_TRUE(!synth::MakeUISystemMessageAssociation(choice).release.has_value());
    }

    const std::vector<std::string> ids = {"froggers.faderfox.uc4", "froggers.launchpad.minimk3"};
    GestureRig t("gesture_buttons_stick", ids);
    MapUc4Encoder8ToHoldRandom(t, ids, 0);
    t.Knob(0).SetGestureActive(0, 3, true);
    t.Send(0, Uc4Green(1, true));
    t.Send(1, MiniColumn(kStopSoloMuteRow, true));
    t.Send(0, Uc4EncoderPush(8, true));
    REQUIRE_TRUE(t.Manager().GestureRecording(56) && t.Manager().RandomHeld());
    t.rig.InstallInstrumentForTest(InstrumentFromPresets(kMiniOnly));
    t.rig.RunBlocks(kSettleBlocks);
    REQUIRE_TRUE(!t.Manager().RandomHeld());
    REQUIRE_TRUE(t.Manager().RecordingGestures() == 0);
    REQUIRE_TRUE(t.Manager().SelectedGestureMask() == 0);
    t.Send(0, MiniPad(3, true));
    REQUIRE_TRUE(t.Manager().GesturesInUse() == synth::GestureMask{1} << 3);
}

TEST_CASE(stack_pad_and_fader_share_a_gesture) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    REQUIRE_TRUE(catalog.deviceStacks.size() == 1);
    GestureRig t("stack_shares", catalog.deviceStacks[0].deviceIds);
    constexpr std::size_t kTwister = 0, kMini = 1, kUc4 = 2;
    synth::Parameter& knob = t.Knob(3);
    const float base = knob.SceneCenter(0);
    t.Send(kMini, MiniPad(58, true));
    // Encoder 4 clockwise on the Twister: channel 1, CC 3, value 41H.
    for (int detent = 0; detent < 40; ++detent) {
        t.Send(kTwister, synth::BasicMidi::CC(0, 0, 3, 0x41));
    }
    t.Send(kMini, MiniPad(58, false));
    const float recorded = knob.GestureValue(0, 58);
    REQUIRE_TRUE(std::fabs(recorded - base) > 0.1f);
    REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), base));
    t.Send(kUc4, Uc4Fader(3, 127));
    REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), recorded));

    // A tap on the empty pad does not end what the UC4 is recording.
    t.Send(kUc4, Uc4Green(4, true));
    t.Send(kMini, MiniPad(59, true));
    t.Send(kMini, MiniPad(59, false));
    REQUIRE_TRUE(t.Manager().GestureRecording(59));

    // The UC4 ends what a held pad records, then records again. Letting the
    // pad go does not end that second recording.
    t.Send(kMini, MiniPad(60, true));
    t.Send(kUc4, Uc4Green(5, true));
    t.Send(kUc4, Uc4Green(5, false));
    REQUIRE_TRUE(!t.Manager().GestureRecording(60));
    t.Send(kUc4, Uc4Green(5, true));
    t.Send(kMini, MiniPad(60, false));
    REQUIRE_TRUE(t.Manager().GestureRecording(60));
}

// A row built by hand on the last gesture: Hold Gesture Select and a Gestures
// row, both numbered 63.
TEST_CASE(gesture_63_records_and_plays) {
    GestureRig t("gesture_63", kUc4Only);
    synth::MidiInstrumentConfig instrument;
    synth::MidiControllerSlot slot;
    slot.name = "Custom";
    slot.kind = synth::MidiProfileKind::Generic;
    synth::MidiControllerSystemMessageAssociation hold =
        synth::MakeUISystemMessageAssociation({.label = {}, .message = synth::UISystemMessage::HoldGestureSelect}, 63);
    hold.control = synth::MidiControlAddress{.channel = 0, .cc = 20};
    slot.config.systemMessages.push_back(hold);
    slot.config.analogInput = synth::AnalogMidiInConfig{};
    slot.config.analogInput->gestures.push_back({.control = {.channel = 0, .cc = 21}, .gestureIx = 63});
    REQUIRE_TRUE(instrument.AddController(std::move(slot)));
    t.rig.InstallInstrumentForTest(instrument);
    t.rig.RunBlocks(4);

    synth::Parameter& knob = t.Knob(0);
    const float base = knob.SceneCenter(0);
    t.Send(0, synth::BasicMidi::CC(0, 0, 21, 127));
    t.Send(0, synth::BasicMidi::CC(0, 0, 20, 127));
    t.TurnTwice(0, 0.2f);
    t.Send(0, synth::BasicMidi::CC(0, 0, 20, 0));
    REQUIRE_TRUE(knob.GestureActive(0, 63));
    REQUIRE_TRUE(knob.GesturesInUse() == synth::GestureMask{1} << 63);
    REQUIRE_TRUE(std::fabs(knob.GetRaw(0) - base) > 0.1f);
    t.Send(0, synth::BasicMidi::CC(0, 0, 21, 0));
    REQUIRE_TRUE(NearlyEqual(knob.GetRaw(0), base));
}

// Saved through the File page's route and opened over an instance whose own
// gestures are in use. Values left behind on the scene a gesture is not in are
// compared too: they are heard when the blend moves.
TEST_CASE(a_patch_restores_its_gestures_and_clears_the_rest) {
    struct Entry { bool onDepth; std::size_t sceneIx; std::size_t gestureIx; float value; bool active; };
    const std::vector<Entry> entries = {
        {false, 0, 0, 0.11f, true}, {false, 1, 0, 0.93f, false}, {false, 0, 63, 0.22f, true},
        {false, 1, 63, 0.77f, true}, {true, 1, 31, 0.33f, true}, {true, 0, 12, 0.44f, false},
    };
    const auto parameterFor = [](GestureRig& t, bool onDepth) -> synth::Parameter& {
        return onDepth ? *t.Knob(0).EnsureModulationDepth(2) : t.Knob(0);
    };
    const std::filesystem::path patchDir =
        std::filesystem::temp_directory_path() / "froggers-midi-catalog-tests" / "a_patch_restores_its_gestures";
    std::filesystem::remove_all(patchDir);

    GestureRig saver("patch_gestures_saver", kMiniOnly);
    for (const Entry& entry : entries) {
        synth::Parameter& parameter = parameterFor(saver, entry.onDepth);
        parameter.GestureValue(entry.sceneIx, entry.gestureIx) = entry.value;
        parameter.SetGestureActive(entry.sceneIx, entry.gestureIx, entry.active);
    }
    REQUIRE_TRUE(saver.rig.SavePatchAs(patchDir) == synth_rig::RigPatchStatus::Written);
    const std::optional<std::filesystem::path> version = synth::LatestPatchVersion(patchDir);
    REQUIRE_TRUE(version.has_value());

    GestureRig opener("patch_gestures_opener", kMiniOnly);
    for (const std::size_t gestureIx : {1, 40, 63}) {
        for (std::size_t position = 0; position < 3; ++position) {
            opener.Knob(position).GestureValue(1, gestureIx) = 0.66f;
            opener.Knob(position).SetGestureActive(1, gestureIx, true);
        }
    }
    REQUIRE_TRUE(opener.rig.LoadPatch(*version) == synth_rig::RigPatchStatus::Ok);
    for (const Entry& entry : entries) {
        synth::Parameter& parameter = parameterFor(opener, entry.onDepth);
        REQUIRE_TRUE(parameter.GestureValue(entry.sceneIx, entry.gestureIx) == entry.value);
        REQUIRE_TRUE(parameter.GestureActive(entry.sceneIx, entry.gestureIx) == entry.active);
    }
    const auto bit = [](std::size_t gestureIx) { return synth::GestureMask{1} << gestureIx; };
    REQUIRE_TRUE(opener.Manager().GesturesInUse() == (bit(0) | bit(63) | bit(31)));
    REQUIRE_TRUE(opener.Knob(1).GesturesInUse() == 0);
    REQUIRE_TRUE(opener.Knob(1).GestureValue(1, 40) == saver.Knob(1).GestureValue(1, 40));
}

// ---------------------------------------------------------------------------
// catalog_offers_hold_gesture_select
// ---------------------------------------------------------------------------
//
// FroggersControllersPageTests.cpp's own convention for a System row's
// offered targets: SetMessageCatalog(MakeUISystemMessageChoices(catalog))
// against a real synth::MidiConfigViewModel, then read the choices back.
// Fails with the FroggersMidiCatalog.hpp libraryKinds line above removed,
// since HoldGestureSelect is then absent from every catalog.libraryKinds
// entry MakeUISystemMessageChoices draws from.
TEST_CASE(catalog_offers_hold_gesture_select) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();

    synth::MidiConfigViewModel vm;
    vm.SetMessageCatalog(synth::MakeUISystemMessageChoices(catalog));

    const std::vector<synth::UISystemMessageChoice>& choices = vm.MessageCatalog();
    const bool offersHoldGestureSelect =
        std::find_if(choices.begin(), choices.end(), [](const synth::UISystemMessageChoice& choice) {
            return choice.message == synth::UISystemMessage::HoldGestureSelect;
        }) != choices.end();
    REQUIRE_TRUE(offersHoldGestureSelect);
}

// ---------------------------------------------------------------------------
// a_gesture_row_past_the_app_gestures_is_refused
// ---------------------------------------------------------------------------
//
// The library's own cap (viewmodel_tests.cpp's
// GestureFieldPastTheAppsGesturesIsRefused), driven through Frogg3rs's
// gesture count, so the first number refused is the first the app lacks.
TEST_CASE(a_gesture_row_past_the_app_gestures_is_refused) {
    using RowGroup = synth::MidiMappingRowVM::RowGroup;
    using Field = synth::MidiMappingRowVM::Field;

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const std::vector<synth::UISystemMessageChoice> messageCatalog = synth::MakeUISystemMessageChoices(catalog);
    const auto holdGestureSelectIx = std::find_if(
        messageCatalog.begin(), messageCatalog.end(),
        [](const synth::UISystemMessageChoice& choice) {
            return choice.message == synth::UISystemMessage::HoldGestureSelect;
        });
    REQUIRE_TRUE(holdGestureSelectIx != messageCatalog.end());
    const double holdGestureSelectMessageIx =
        static_cast<double>(std::distance(messageCatalog.begin(), holdGestureSelectIx));

    // (a) A Gestures row's GestureIx field refuses 64.
    {
        synth::MidiInstrumentConfig instrument;
        synth::MidiControllerSlot slot;
        slot.name = "custom";
        slot.kind = synth::MidiProfileKind::Generic;
        synth::AnalogMidiInConfig analog;
        analog.gestures.push_back(synth::AnalogMidiMapping{
            .control = synth::MidiControlAddress{.channel = 0, .cc = 0}, .gestureIx = 0});
        slot.config.analogInput = analog;
        REQUIRE_TRUE(instrument.AddController(std::move(slot)));
        synth::MidiConnectionState connection;
        connection.controllers.push_back({});

        synth::MidiConfigViewModel vm;
        vm.Rebuild(instrument, connection);
        vm.SetGestureCount(synth_froggers::FroggersParameterModel::kNumGestures);

        synth::MidiInstrumentConfig out;
        std::string reason;
        REQUIRE_TRUE(!vm.ApplyMappingEdit(0, synth::MidiConfigSection::Analogs, 0, Field::GestureIx, 64.0, out,
                                          &reason));
        REQUIRE_TRUE(reason == "gesture must be an integer 0-63");
        REQUIRE_TRUE(out.controllers.empty());
        REQUIRE_TRUE(instrument.controllers[0].config.analogInput->gestures[0].gestureIx == 0);
        REQUIRE_TRUE(vm.ApplyMappingEdit(0, synth::MidiConfigSection::Analogs, 0, Field::GestureIx, 63.0, out,
                                         &reason));
    }

    // (b) A Hold Gesture Select row's argument refuses 64.
    {
        synth::MidiInstrumentConfig instrument;
        synth::MidiControllerSlot slot;
        slot.name = "custom";
        slot.kind = synth::MidiProfileKind::Generic;
        REQUIRE_TRUE(instrument.AddController(std::move(slot)));
        synth::MidiConnectionState connection;
        connection.controllers.push_back({});

        synth::MidiConfigViewModel vm;
        vm.SetMessageCatalog(messageCatalog);
        vm.Rebuild(instrument, connection);

        synth::MidiInstrumentConfig afterAdd;
        std::string reason;
        REQUIRE_TRUE(vm.AddSingle(0, synth::MidiConfigSection::SystemMessages, RowGroup::System, afterAdd, &reason));
        vm.SetMessageCatalog(messageCatalog);
        vm.Rebuild(afterAdd, connection);

        synth::MidiInstrumentConfig withKind;
        REQUIRE_TRUE(vm.ApplyMappingEdit(0, synth::MidiConfigSection::SystemMessages, 0, Field::MessageKind,
                                         holdGestureSelectMessageIx, withKind, &reason));
        vm.SetMessageCatalog(messageCatalog);
        vm.Rebuild(withKind, connection);
        vm.SetGestureCount(synth_froggers::FroggersParameterModel::kNumGestures);

        synth::MidiInstrumentConfig out;
        REQUIRE_TRUE(!vm.ApplyMappingEdit(0, synth::MidiConfigSection::SystemMessages, 0, Field::MessageArg, 64.0, out,
                                          &reason));
        REQUIRE_TRUE(reason == "gesture must be an integer 0-63");
        REQUIRE_TRUE(withKind.controllers[0].config.systemMessages[0].press.gestureIx == 0);
    }
}

}  // namespace

int main() {
    int failed = 0;
    for (const auto& test : Registry()) {
        try {
            test.fn();
            std::cout << "[PASS] " << test.name << "\n";
        } catch (const std::exception& ex) {
            ++failed;
            std::cerr << "[FAIL] " << test.name << ": " << ex.what() << "\n";
        }
    }
    return failed == 0 ? 0 : 1;
}
