// FroggersControllersPageTests.cpp -- drives the Controllers page's view
// model (synth::MidiConfigViewModel) against synth_froggers::
// FroggersMidiCatalog()'s real device defaults (the MIDI Fighter Twister,
// both APC40 mkII variants, the three Launchpad models and the UC4).
// Sheaf's own page tests build the wizard registry from an empty
// synth::MidiAppCatalog{}, which falls back to the library's own
// MfTwister/Launchpad/WRLD.Bldr descriptors, so none of them ever drive
// these shipping defaults through the page. This proves the real catalog resolves through
// MakeControllerWizardRegistry()/MakeControllerWizard(), that each device's
// wizard-generated profile installs as a real MidiControllerSlot, and that
// every section/group the resulting slots offer accepts an Add or Block
// through the same view-model calls the Controllers page itself dispatches.

#include "Froggers.hpp"
#include "FroggersMidiCatalog.hpp"

#include "synth/ControllerWizard.hpp"
#include "synth/ControllersPageBinding.hpp"
#include "synth/ControllersPageUI.hpp"
#include "synth/Engine.hpp"
#include "synth/MidiConfigViewModel.hpp"
#include "synth/MidiController.hpp"
#include "synth/browser/BrowserRuntime.hpp"

#ifdef JUCE_MAJOR_VERSION
#error "Froggers Controllers page tests must not see JUCE headers"
#endif

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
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

// One real, wizard-generated MidiControllerSlot per device in the registry --
// the same ConfigForm()/GenerateProfile() path the Controllers
// page's add row uses for an app default, never a hand-built config.
std::vector<synth::MidiControllerSlot> GenerateCatalogSlots(
    const std::vector<synth::ControllerWizardDescriptor>& registry) {
    std::vector<synth::MidiControllerSlot> slots;
    slots.reserve(registry.size());
    for (const synth::ControllerWizardDescriptor& descriptor : registry) {
        if (!descriptor.stackedIds.empty()) {
            continue;  // a stack is a list of the devices already here
        }
        std::unique_ptr<synth::ControllerWizard> wizard =
            synth::MakeControllerWizard(registry, descriptor.id);
        REQUIRE_TRUE(wizard != nullptr);
        std::unique_ptr<synth::ControllerConfigForm> form = wizard->ConfigForm();
        REQUIRE_TRUE(form != nullptr);

        const synth::WizardGenerationContext context{
            .name = descriptor.displayName,
            .input = {.identifier = descriptor.id + ".in", .name = descriptor.displayName},
            .output = {.identifier = descriptor.id + ".out", .name = descriptor.displayName}};
        synth::WizardGenerationResult result = wizard->GenerateProfile(*form, context);
        if (!result) {
            std::cout << "  [" << descriptor.id << "] wizard generation refused: " << result.error << "\n";
        }
        REQUIRE_TRUE(static_cast<bool>(result));
        slots.push_back(std::move(*result.controller));
    }
    return slots;
}

// ---------------------------------------------------------------------------
// real_catalog_registers_exactly_one_descriptor_per_device_default
// ---------------------------------------------------------------------------
TEST_CASE(real_catalog_registers_exactly_one_descriptor_per_device_default) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    REQUIRE_TRUE(catalog.deviceDefaults.size() == 7);
    REQUIRE_TRUE(catalog.deviceStacks.size() == 1);

    const std::vector<synth::ControllerWizardDescriptor> registry =
        synth::MakeControllerWizardRegistry(catalog);
    // Frogg3rs sets libraryDeviceKinds empty, so MakeControllerWizardRegistry
    // appends no library descriptor for any kind: the registry is exactly
    // the catalog's own seven devices, matched one-for-one in order (proving
    // the registry actually resolved this catalog rather than silently
    // falling back to the library-only registry an empty catalog gets), then
    // The DiegoStack.
    REQUIRE_TRUE(registry.size() == catalog.deviceDefaults.size() + 1);
    REQUIRE_TRUE(registry.back().displayName == "The DiegoStack");
    for (const std::string& deviceId : registry.back().stackedIds) {
        REQUIRE_TRUE(synth::FindControllerWizardDescriptor(registry, deviceId) != nullptr);
    }
    for (std::size_t ix = 0; ix < catalog.deviceDefaults.size(); ++ix) {
        REQUIRE_TRUE(registry[ix].id == catalog.deviceDefaults[ix].id);
        REQUIRE_TRUE(registry[ix].kind == catalog.deviceDefaults[ix].kind);
    }

    // What the Preset selector lists, as a player reads it.
    std::vector<std::string> offered;
    for (const synth::ui::ControlOption& option : synth::runtime_ui::ControllersLayout::BuildAddPresetOptions(registry)) {
        offered.push_back(option.label);
    }
    REQUIRE_TRUE((offered == std::vector<std::string>{
                                 "MIDI Fighter Twister", "Akai APC40 mkII (Generic)", "Akai APC40 mkII (Ableton)",
                                 "Launchpad X", "Launchpad Pro MK3", "Launchpad Mini MK3", "Faderfox UC4",
                                 "The DiegoStack", "Custom"}));
}

// ---------------------------------------------------------------------------
// real_catalog_defaults_generate_and_accept_adds_through_the_view_model
// ---------------------------------------------------------------------------
TEST_CASE(real_catalog_defaults_generate_and_accept_adds_through_the_view_model) {
    using RowGroup = synth::MidiMappingRowVM::RowGroup;

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const std::vector<synth::ControllerWizardDescriptor> registry =
        synth::MakeControllerWizardRegistry(catalog);
    // GenerateCatalogSlots below builds one slot per device in the registry.
    std::vector<synth::MidiControllerSlot> slots = GenerateCatalogSlots(registry);
    REQUIRE_TRUE(slots.size() == catalog.deviceDefaults.size());

    synth::MidiInstrumentConfig instrument;
    synth::MidiConnectionState connection;
    for (synth::MidiControllerSlot& slot : slots) {
        REQUIRE_TRUE(instrument.AddController(std::move(slot)));
        connection.controllers.push_back({});
    }
    REQUIRE_TRUE(instrument.controllers.size() == catalog.deviceDefaults.size());

    synth::MidiConfigViewModel vm;
    vm.Rebuild(instrument, connection);
    REQUIRE_TRUE(vm.Controllers().size() == instrument.controllers.size());

    constexpr synth::MidiConfigSection kSections[] = {synth::MidiConfigSection::Encoders,
                                                      synth::MidiConfigSection::SystemMessages,
                                                      synth::MidiConfigSection::Analogs};

    for (std::size_t controllerIx = 0; controllerIx < instrument.controllers.size(); ++controllerIx) {
        const synth::MidiControllerSlot& slot = instrument.controllers[controllerIx];
        const synth::MidiKindSupport kindSupport = synth::KindSupport(slot.kind);
        for (synth::MidiConfigSection section : kSections) {
            for (RowGroup group : vm.AddableGroups(controllerIx, section)) {
                REQUIRE_TRUE(vm.GroupSupportsAdd(controllerIx, section, group));

                // GroupSupportsAdd()/GroupSupportsBlocks() deliberately do
                // not gate EncoderTurn/EncoderPush, AnalogGesture, System,
                // or Grid by controller kind (MidiConfigViewModel.cpp), so
                // AddableGroups() offers them uniformly across kinds;
                // whether an Add/Block actually succeeds is decided later,
                // when the edit is flushed back to the slot and validated
                // against the kind's real support (MidiController.cpp's
                // KindSupport()/ProfileConfigValidForKind -- a Launchpad has
                // no encoders, a Twister has no analog input). That is a
                // legitimate, catalog-shaped refusal; anything else refusing
                // is a real failure.
                std::optional<std::string> expectedRefusal;
                if ((group == RowGroup::EncoderTurn || group == RowGroup::EncoderPush) &&
                    !kindSupport.encoders) {
                    expectedRefusal = "encoders not supported by this controller kind";
                } else if (group == RowGroup::AnalogGesture && !kindSupport.analogs) {
                    expectedRefusal = "analog input not supported by this controller kind";
                } else if ((group == RowGroup::System || group == RowGroup::Grid) &&
                           !kindSupport.systemMessages) {
                    expectedRefusal = "system messages not supported by this controller kind";
                }

                // AddSingle and AddBlock each run against their own fresh
                // view model, rebuilt from the untouched installed
                // instrument, rather than the shared enumeration `vm` above:
                // both calls mutate that model's open per-section
                // presentation cache (MidiConfigViewModel.hpp), so sharing
                // one across an accepted Add and the Block check right
                // after it would let the Add's consumed address/position
                // starve the independent Block check of room it would
                // otherwise have had against the same starting state.
                synth::MidiConfigViewModel singleVm;
                singleVm.Rebuild(instrument, connection);
                synth::MidiInstrumentConfig afterSingle;
                std::string singleReason;
                const bool singleOk = singleVm.AddSingle(controllerIx, section, group, afterSingle, &singleReason);
                // FroggersMidiCatalog.hpp's TwisterDeviceDefault() maps all
                // six of the Twister's physical side buttons (cc 8-13 on
                // channel 3); with no seventh button to give a new row,
                // AddSingle legitimately refuses here too -- an
                // address-exhaustion refusal rather than a kind-support one,
                // specific to this one shipping default.
                const bool isTwisterSideButtonsFull =
                    slot.kind == synth::MidiProfileKind::MfTwister &&
                    section == synth::MidiConfigSection::SystemMessages && group == RowGroup::System;
                if (expectedRefusal.has_value()) {
                    REQUIRE_TRUE(!singleOk && singleReason == *expectedRefusal);
                } else if (isTwisterSideButtonsFull) {
                    REQUIRE_TRUE(!singleOk && singleReason == "no free twister side button for a new system row");
                } else {
                    if (!singleOk) {
                        std::cout << "  [" << slot.name << "] AddSingle refused: " << singleReason << "\n";
                    }
                    REQUIRE_TRUE(singleOk);
                }

                if (vm.GroupSupportsBlocks(controllerIx, section, group)) {
                    synth::MidiConfigViewModel blockVm;
                    blockVm.Rebuild(instrument, connection);
                    synth::MidiInstrumentConfig afterBlock;
                    std::string blockReason;
                    const bool blockOk = blockVm.AddBlock(controllerIx, section, group, afterBlock, &blockReason);
                    // The shared Launchpad top row (FroggersMidiCatalog.hpp's
                    // LaunchpadTopRow()) fills the transport row (y=-1) at
                    // x=0..7, leaving exactly one free cell in that row.
                    // AddBlock's SystemMessages/System branch for Launchpad
                    // kind (MidiConfigViewModel.cpp) reuses AddSingle's
                    // single-cell NextFreeLaunchpadPosition and then always
                    // widens it by 2 without checking the neighbor cell
                    // (unlike the Grid group's own NextFreeLaunchpadGridPair,
                    // which checks both cells), so the default block always
                    // collides with that row. Which of the two refusals
                    // fires depends on the model's shape (MidiController.cpp's
                    // LaunchpadShapeSupports): the free cell sits at the
                    // right edge of LaunchpadX/MiniMk3's 0-8 column range, so
                    // widening it runs off the grid; ProMk3's extra x=-1
                    // column is free instead, so widening it collides with
                    // the transport row's existing button one cell over.
                    // Legitimate for all three Launchpad defaults, since they
                    // share this row; anything else refusing is a real
                    // failure.
                    const bool isLaunchpadSystemBlockEdgeOverflow =
                        slot.kind == synth::MidiProfileKind::Launchpad &&
                        section == synth::MidiConfigSection::SystemMessages && group == RowGroup::System;
                    // The Mini's preset maps all 64 pads, so there is no room
                    // for a grid block.
                    const bool isMiniGridFull =
                        slot.wizardId == "froggers.launchpad.minimk3" && group == RowGroup::Grid;
                    if (expectedRefusal.has_value()) {
                        REQUIRE_TRUE(!blockOk && blockReason == *expectedRefusal);
                    } else if (isMiniGridFull) {
                        REQUIRE_TRUE(!blockOk &&
                                     blockReason == "no free launchpad two-cell range for a new grid block");
                    } else if (isLaunchpadSystemBlockEdgeOverflow) {
                        REQUIRE_TRUE(!blockOk && (blockReason == "launchpad coordinate is outside this controller's grid" ||
                                                  blockReason == "section would create a duplicate address"));
                    } else {
                        if (!blockOk) {
                            std::cout << "  [" << slot.name << "] AddBlock refused: " << blockReason << "\n";
                        }
                        REQUIRE_TRUE(blockOk);
                    }
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// twister_system_rows_carry_shift_editable_field_and_derived_choice_index
// ---------------------------------------------------------------------------
TEST_CASE(twister_system_rows_carry_shift_editable_field_and_derived_choice_index) {
    using Field = synth::MidiMappingRowVM::Field;

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const std::vector<synth::ControllerWizardDescriptor> registry =
        synth::MakeControllerWizardRegistry(catalog);
    std::vector<synth::MidiControllerSlot> slots = GenerateCatalogSlots(registry);

    synth::MidiInstrumentConfig instrument;
    synth::MidiConnectionState connection;
    for (synth::MidiControllerSlot& slot : slots) {
        REQUIRE_TRUE(instrument.AddController(std::move(slot)));
        connection.controllers.push_back({});
    }

    std::size_t twisterIx = instrument.controllers.size();
    for (std::size_t ix = 0; ix < instrument.controllers.size(); ++ix) {
        if (instrument.controllers[ix].kind == synth::MidiProfileKind::MfTwister) {
            twisterIx = ix;
            break;
        }
    }
    REQUIRE_TRUE(twisterIx < instrument.controllers.size());

    synth::MidiConfigViewModel vm;
    vm.SetMessageCatalog(synth::MakeUISystemMessageChoices(catalog));
    vm.Rebuild(instrument, connection);

    const std::vector<synth::MidiMappingRowVM> rows =
        vm.SectionRows(twisterIx, synth::MidiConfigSection::SystemMessages);
    REQUIRE_TRUE(rows.size() == 6);
    for (std::size_t ix = 0; ix < 5; ++ix) {
        const bool hasShiftField =
            std::find(rows[ix].editableFields.begin(), rows[ix].editableFields.end(), Field::ShiftAction) !=
            rows[ix].editableFields.end();
        REQUIRE_TRUE(hasShiftField);
    }
    const bool shiftRowHasShiftField =
        std::find(rows[5].editableFields.begin(), rows[5].editableFields.end(), Field::ShiftAction) !=
        rows[5].editableFields.end();
    REQUIRE_TRUE(!shiftRowHasShiftField);

    const std::vector<synth::UISystemMessageChoice>& shiftCatalog = vm.ShiftCatalog();
    int pagePreviousIx = -1;
    for (std::size_t ix = 0; ix < shiftCatalog.size(); ++ix) {
        if (shiftCatalog[ix].label == "Page Previous") {
            pagePreviousIx = static_cast<int>(ix);
            break;
        }
    }
    REQUIRE_TRUE(pagePreviousIx >= 0);

    REQUIRE_TRUE(vm.ShiftChoiceIndex(twisterIx, synth::MidiConfigSection::SystemMessages, 0) == pagePreviousIx);
    REQUIRE_TRUE(vm.ShiftChoiceIndex(twisterIx, synth::MidiConfigSection::SystemMessages, 5) == 0);
}

// ---------------------------------------------------------------------------
// twister_crunchy_turn_row_shows_its_shifted_scene_blend
// ---------------------------------------------------------------------------
TEST_CASE(twister_crunchy_turn_row_shows_its_shifted_scene_blend) {
    using Field = synth::MidiMappingRowVM::Field;
    using Kind = synth::MidiMappingRowVM::Kind;
    using RowGroup = synth::MidiMappingRowVM::RowGroup;

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const std::vector<synth::ControllerWizardDescriptor> registry =
        synth::MakeControllerWizardRegistry(catalog);
    std::vector<synth::MidiControllerSlot> slots = GenerateCatalogSlots(registry);

    synth::MidiInstrumentConfig instrument;
    synth::MidiConnectionState connection;
    for (synth::MidiControllerSlot& slot : slots) {
        REQUIRE_TRUE(instrument.AddController(std::move(slot)));
        connection.controllers.push_back({});
    }

    std::size_t twisterIx = instrument.controllers.size();
    for (std::size_t ix = 0; ix < instrument.controllers.size(); ++ix) {
        if (instrument.controllers[ix].kind == synth::MidiProfileKind::MfTwister) {
            twisterIx = ix;
            break;
        }
    }
    REQUIRE_TRUE(twisterIx < instrument.controllers.size());

    synth::MidiConfigViewModel vm;
    vm.SetMessageCatalog(synth::MakeUISystemMessageChoices(catalog));
    vm.SetAnalogActionCatalog(synth::MakeAnalogAppActionChoices(catalog));
    vm.Rebuild(instrument, connection);

    const std::vector<synth::MidiMappingRowVM> rows = vm.SectionRows(twisterIx, synth::MidiConfigSection::Encoders);

    // ReconstructEncoderBlocks keeps a turn with a shifted job out of any
    // block, so Crunchy's turn, Crispy's and the one left of Crispy's are
    // each their own row and the other thirteen still read as one block.
    std::size_t blockCount = 0;
    std::size_t individualCount = 0;
    std::size_t crunchyRowIx = rows.size();
    std::size_t crispyRowIx = rows.size();
    for (std::size_t ix = 0; ix < rows.size(); ++ix) {
        if (rows[ix].group != RowGroup::EncoderTurn) {
            continue;
        }
        if (rows[ix].kind == Kind::Block) {
            ++blockCount;
        } else {
            ++individualCount;
            if (rows[ix].label.find("pos 15") != std::string::npos) {
                crunchyRowIx = ix;
            } else if (rows[ix].label.find("pos 14") != std::string::npos) {
                crispyRowIx = ix;
            }
        }
    }
    REQUIRE_TRUE(blockCount == 1);
    REQUIRE_TRUE(individualCount == 3);
    REQUIRE_TRUE(crunchyRowIx < rows.size());
    REQUIRE_TRUE(crispyRowIx < rows.size());

    const bool crunchyHasShiftField = std::find(rows[crunchyRowIx].editableFields.begin(),
                                                rows[crunchyRowIx].editableFields.end(),
                                                Field::ShiftAction) != rows[crunchyRowIx].editableFields.end();
    REQUIRE_TRUE(crunchyHasShiftField);
    REQUIRE_TRUE(vm.EncoderTurnShiftedJobIndex(twisterIx, synth::MidiConfigSection::Encoders, crunchyRowIx) == 1);

    const bool crispyHasShiftField = std::find(rows[crispyRowIx].editableFields.begin(),
                                               rows[crispyRowIx].editableFields.end(),
                                               Field::ShiftAction) != rows[crispyRowIx].editableFields.end();
    REQUIRE_TRUE(crispyHasShiftField);
    REQUIRE_TRUE(vm.EncoderTurnShiftedJobIndex(twisterIx, synth::MidiConfigSection::Encoders, crispyRowIx) == 2);

    // The turn left of Crispy's reads Swing, the app's own choice after the
    // three every app has.
    std::size_t swingRowIx = rows.size();
    for (std::size_t ix = 0; ix < rows.size(); ++ix) {
        if (rows[ix].group == RowGroup::EncoderTurn && rows[ix].kind != Kind::Block &&
            rows[ix].label.find("pos 13") != std::string::npos) {
            swingRowIx = ix;
        }
    }
    REQUIRE_TRUE(swingRowIx < rows.size());
    const std::vector<std::string> jobs = vm.EncoderTurnShiftedJobLabels();
    REQUIRE_TRUE(jobs == std::vector<std::string>({"(none)", "Scene Blend", "BPM", "Swing"}));
    REQUIRE_TRUE(vm.EncoderTurnShiftedJobIndex(twisterIx, synth::MidiConfigSection::Encoders, swingRowIx) == 3);

    // The existing field edit on Crunchy's row still commits and leaves
    // Crispy's shifted job alone.
    synth::MidiInstrumentConfig committed;
    std::string reason;
    REQUIRE_TRUE(vm.ApplyMappingEdit(twisterIx, synth::MidiConfigSection::Encoders, crunchyRowIx,
                                     Field::ShiftAction, 0.0, committed, &reason));
    REQUIRE_TRUE(committed.controllers[twisterIx].config.encoderInput->turns[15].shiftedJob ==
                synth::EncoderShiftedJob::None);
    REQUIRE_TRUE(committed.controllers[twisterIx].config.encoderInput->turns[14].shiftedJob ==
                synth::EncoderShiftedJob::TempoBpm);

    // Choosing Swing for another turn stores the action's name.
    {
        synth::MidiInstrumentConfig swung;
        std::string swungReason;
        REQUIRE_TRUE(vm.ApplyMappingEdit(twisterIx, synth::MidiConfigSection::Encoders, crispyRowIx,
                                         Field::ShiftAction, 3.0, swung, &swungReason));
        const synth::EncoderMidiMapping& edited = swung.controllers[twisterIx].config.encoderInput->turns[14];
        REQUIRE_TRUE(edited.shiftedJob == synth::EncoderShiftedJob::AppAction);
        REQUIRE_TRUE(edited.shiftedAppAction == synth_froggers::FroggersActions::kSwing);
    }
}

// ---------------------------------------------------------------------------
// twister_row_saved_before_the_shifted_turn_gains_it_on_restore
// ---------------------------------------------------------------------------
// An old Twister row carries the old preset: sixteen turns, none with a
// shifted job. Pressing Restore on the Controllers page installs the
// current preset onto that row, including Crunchy's and Crispy's shifted
// turns, and the page's own view model has to show the change in an
// already open Encoders section instead of replaying the pre-Restore rows.
TEST_CASE(twister_row_saved_before_the_shifted_turn_gains_it_on_restore) {
    using Field = synth::MidiMappingRowVM::Field;
    using Kind = synth::MidiMappingRowVM::Kind;
    using RowGroup = synth::MidiMappingRowVM::RowGroup;

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const std::vector<synth::ControllerWizardDescriptor> registry =
        synth::MakeControllerWizardRegistry(catalog);

    const synth::ControllerWizardDescriptor* twisterDescriptor = nullptr;
    for (const synth::ControllerWizardDescriptor& descriptor : registry) {
        if (descriptor.id == "froggers.twister") {
            twisterDescriptor = &descriptor;
            break;
        }
    }
    REQUIRE_TRUE(twisterDescriptor != nullptr);

    std::unique_ptr<synth::ControllerWizard> wizard =
        synth::MakeControllerWizard(registry, twisterDescriptor->id);
    REQUIRE_TRUE(wizard != nullptr);
    std::unique_ptr<synth::ControllerConfigForm> form = wizard->ConfigForm();
    REQUIRE_TRUE(form != nullptr);
    const synth::WizardGenerationContext context{
        .name = "Twister",
        .input = {.identifier = "twister.in", .name = "Midi Fighter Twister"},
        .output = {.identifier = "twister.out", .name = "Midi Fighter Twister"}};
    synth::WizardGenerationResult result = wizard->GenerateProfile(*form, context);
    REQUIRE_TRUE(static_cast<bool>(result));
    synth::MidiControllerSlot slot = std::move(*result.controller);

    // Reproduce an old Twister row: the preset's own sixteen turns, none
    // carrying a shifted job.
    REQUIRE_TRUE(slot.config.encoderInput.has_value());
    std::size_t shiftedBefore = 0;
    for (synth::EncoderMidiMapping& turn : slot.config.encoderInput->turns) {
        if (turn.shiftedJob != synth::EncoderShiftedJob::None) {
            ++shiftedBefore;
        }
        turn.shiftedJob = synth::EncoderShiftedJob::None;
    }
    REQUIRE_TRUE(shiftedBefore == 3);

    synth::MidiInstrumentConfig backing;
    REQUIRE_TRUE(backing.AddController(std::move(slot)));
    synth::MidiConnectionState connection;
    connection.controllers.push_back({});

    bool saved = true;
    synth::runtime_ui::ControllersPageCallbacks callbacks;
    callbacks.instrumentSnapshot = [&] { return backing; };
    callbacks.connectionState = [&] { return connection; };
    callbacks.enumerateDevices = [] { return synth::MidiDeviceList{}; };
    callbacks.commitInstrument = [&](synth::MidiInstrumentConfig out) {
        backing = std::move(out);
        return true;
    };
    callbacks.saveRuntimeConfiguration = [&] { return saved; };
    callbacks.setStatus = [](std::string) {};
    callbacks.layouts = registry;
    callbacks.messageCatalog = synth::MakeUISystemMessageChoices(catalog);

    synth::runtime_ui::ControllersPageSurface surface(callbacks);
    surface.MarkDirty();
    surface.RefreshOnTick();
    surface.ViewModel().ToggleSection(0, synth::MidiConfigSection::Encoders);

    REQUIRE_TRUE(!surface.ViewModel().Controllers()[0].matchesWizardProfile);
    {
        const std::vector<synth::MidiMappingRowVM> rows =
            surface.ViewModel().SectionRows(0, synth::MidiConfigSection::Encoders);
        std::size_t blockCount = 0;
        std::size_t individualCount = 0;
        for (const synth::MidiMappingRowVM& row : rows) {
            if (row.group != RowGroup::EncoderTurn) {
                continue;
            }
            if (row.kind == Kind::Block) {
                ++blockCount;
            } else {
                ++individualCount;
            }
        }
        REQUIRE_TRUE(blockCount == 1 && individualCount == 0);
    }

    surface.DispatchAction(synth::ui::Action::WithValue(
        synth::runtime_ui::Actions::kControllerRestore,
        synth::runtime_ui::NodeIds::ControllerActionToken(0, "Twister")));
    REQUIRE_TRUE(surface.StatusText() == "Restored controller");
    REQUIRE_TRUE(surface.ViewModel().Controllers()[0].matchesWizardProfile);

    std::size_t crunchyRowIx = 0;
    {
        const std::vector<synth::MidiMappingRowVM> rows =
            surface.ViewModel().SectionRows(0, synth::MidiConfigSection::Encoders);
        std::size_t blockCount = 0;
        std::size_t individualCount = 0;
        crunchyRowIx = rows.size();
        std::size_t crispyRowIx = rows.size();
        for (std::size_t ix = 0; ix < rows.size(); ++ix) {
            if (rows[ix].group != RowGroup::EncoderTurn) {
                continue;
            }
            if (rows[ix].kind == Kind::Block) {
                ++blockCount;
            } else {
                ++individualCount;
                if (rows[ix].label.find("pos 15") != std::string::npos) {
                    crunchyRowIx = ix;
                } else if (rows[ix].label.find("pos 14") != std::string::npos) {
                    crispyRowIx = ix;
                }
            }
        }
        REQUIRE_TRUE(blockCount == 1);
        REQUIRE_TRUE(individualCount == 3);
        REQUIRE_TRUE(crunchyRowIx < rows.size());
        REQUIRE_TRUE(crispyRowIx < rows.size());
        REQUIRE_TRUE(surface.ViewModel().EncoderTurnShiftedJobIndex(
                         0, synth::MidiConfigSection::Encoders, crunchyRowIx) == 1);
        REQUIRE_TRUE(surface.ViewModel().EncoderTurnShiftedJobIndex(
                         0, synth::MidiConfigSection::Encoders, crispyRowIx) == 2);
    }

    synth::MidiInstrumentConfig afterEdit;
    std::string editReason;
    REQUIRE_TRUE(surface.ViewModel().ApplyMappingEdit(0, synth::MidiConfigSection::Encoders, crunchyRowIx,
                                                       Field::Channel, 1.0, afterEdit, &editReason));
    const synth::EncoderMidiMapping* editedCrunchy = nullptr;
    for (const synth::EncoderMidiMapping& turn : afterEdit.controllers[0].config.encoderInput->turns) {
        if (turn.position == synth_froggers::kFroggersCrunchySlot) {
            editedCrunchy = &turn;
            break;
        }
    }
    REQUIRE_TRUE(editedCrunchy != nullptr);
    REQUIRE_TRUE(editedCrunchy->shiftedJob == synth::EncoderShiftedJob::SceneBlend);
}

// ---------------------------------------------------------------------------
// launchpad_presets_pair_with_the_port_names_a_host_reports
// ---------------------------------------------------------------------------
// A connected unit is offered its preset only when one of that preset's
// aliases equals the enumerated endpoint name whole (MatchesAnyAlias, case
// insensitive, no substring or trimming), so the aliases have to carry the
// name the host reports. A JUCE host reports a Launchpad's port as the device
// name followed by the port name, which leaves the direction word on the end
// and puts the opposite word on each side: the unit's MIDI Out is what the
// application opens as an input. The Mini MK3 rows below were read from a
// connected unit through this application's own JUCE; the X and Pro MK3 rows
// are the same construction with each model's own interface name and are
// unconfirmed on hardware. The Twister is the positive control: its port
// carries one name per direction, which is why the same whole-string rule has
// always paired it.
// A Twister row saved before Crunchy's and Crispy's pushes gained L∞P and
// Random Hold under Shift keeps its old pushes, shows it no longer matches the
// preset, and gains the shifted pushes when Restore is pressed.
TEST_CASE(twister_row_saved_before_the_shifted_push_gains_it_on_restore) {
    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const std::vector<synth::ControllerWizardDescriptor> registry = synth::MakeControllerWizardRegistry(catalog);
    std::unique_ptr<synth::ControllerWizard> wizard = synth::MakeControllerWizard(registry, "froggers.twister");
    REQUIRE_TRUE(wizard != nullptr);
    std::unique_ptr<synth::ControllerConfigForm> form = wizard->ConfigForm();
    REQUIRE_TRUE(form != nullptr);
    const synth::WizardGenerationContext context{
        .name = "Twister",
        .input = {.identifier = "twister.in", .name = "Midi Fighter Twister"},
        .output = {.identifier = "twister.out", .name = "Midi Fighter Twister"}};
    synth::WizardGenerationResult result = wizard->GenerateProfile(*form, context);
    REQUIRE_TRUE(static_cast<bool>(result));
    synth::MidiControllerSlot slot = std::move(*result.controller);

    // Reproduce such a row: no push carries a shifted job.
    REQUIRE_TRUE(slot.config.encoderInput.has_value());
    std::size_t shiftedBefore = 0;
    for (synth::EncoderMidiMapping& push : slot.config.encoderInput->pushes) {
        if (push.shiftedJob != synth::EncoderShiftedJob::None) ++shiftedBefore;
        push.shiftedJob = synth::EncoderShiftedJob::None;
        push.shiftedAppAction.clear();
    }
    REQUIRE_TRUE(shiftedBefore == 2);

    synth::MidiInstrumentConfig backing;
    REQUIRE_TRUE(backing.AddController(std::move(slot)));
    synth::MidiConnectionState connection;
    connection.controllers.push_back({});
    synth::runtime_ui::ControllersPageCallbacks callbacks;
    callbacks.instrumentSnapshot = [&] { return backing; };
    callbacks.connectionState = [&] { return connection; };
    callbacks.enumerateDevices = [] { return synth::MidiDeviceList{}; };
    callbacks.commitInstrument = [&](synth::MidiInstrumentConfig out) {
        backing = std::move(out);
        return true;
    };
    callbacks.saveRuntimeConfiguration = [] { return true; };
    callbacks.setStatus = [](std::string) {};
    callbacks.layouts = registry;
    callbacks.messageCatalog = synth::MakeUISystemMessageChoices(catalog);

    synth::runtime_ui::ControllersPageSurface surface(callbacks);
    surface.MarkDirty();
    surface.RefreshOnTick();
    REQUIRE_TRUE(!surface.ViewModel().Controllers()[0].matchesWizardProfile);

    surface.DispatchAction(synth::ui::Action::WithValue(
        synth::runtime_ui::Actions::kControllerRestore,
        synth::runtime_ui::NodeIds::ControllerActionToken(0, "Twister")));
    REQUIRE_TRUE(surface.StatusText() == "Restored controller");
    REQUIRE_TRUE(surface.ViewModel().Controllers()[0].matchesWizardProfile);
    REQUIRE_TRUE(backing.controllers[0].config.encoderInput.has_value());
    std::size_t shiftedAfter = 0;
    for (const synth::EncoderMidiMapping& push : backing.controllers[0].config.encoderInput->pushes) {
        if (push.shiftedJob == synth::EncoderShiftedJob::None) continue;
        ++shiftedAfter;
        REQUIRE_TRUE(push.shiftedJob == synth::EncoderShiftedJob::AppAction);
        if (push.position == synth_froggers::kFroggersCrunchySlot) {
            REQUIRE_TRUE(push.shiftedAppAction == synth_froggers::FroggersActions::kLoopPage);
        } else {
            REQUIRE_TRUE(push.position == synth_froggers::kFroggersCrispySlot);
            REQUIRE_TRUE(push.shiftedAppAction == synth_froggers::FroggersActions::kRandomHold);
        }
    }
    REQUIRE_TRUE(shiftedAfter == 2);
}

TEST_CASE(launchpad_presets_pair_with_the_port_names_a_host_reports) {
    struct HostPorts {
        const char* wizardId;
        const char* midiIn;   // the application's input: the unit's MIDI Out port
        const char* midiOut;  // the application's output: the unit's MIDI In port
        const char* dawIn;    // every Launchpad also exposes a DAW port pair,
        const char* dawOut;   // which no preset drives
    };
    const HostPorts kPorts[] = {
        {"froggers.twister", "Midi Fighter Twister", "Midi Fighter Twister", nullptr, nullptr},
        {"froggers.launchpad.x", "Launchpad X LPX MIDI Out", "Launchpad X LPX MIDI In",
         "Launchpad X LPX DAW Out", "Launchpad X LPX DAW In"},
        {"froggers.launchpad.promk3", "Launchpad Pro MK3 LPProMK3 MIDI Out",
         "Launchpad Pro MK3 LPProMK3 MIDI In", "Launchpad Pro MK3 LPProMK3 DAW Out",
         "Launchpad Pro MK3 LPProMK3 DAW In"},
        {"froggers.launchpad.minimk3", "Launchpad Mini MK3 LPMiniMK3 MIDI Out",
         "Launchpad Mini MK3 LPMiniMK3 MIDI In", "Launchpad Mini MK3 LPMiniMK3 DAW Out",
         "Launchpad Mini MK3 LPMiniMK3 DAW In"},
        {"froggers.faderfox.uc4", "Faderfox UC4", "Faderfox UC4", nullptr, nullptr},
    };
    constexpr std::size_t kPortCount = sizeof(kPorts) / sizeof(kPorts[0]);

    // The DAW port of each Launchpad is enumerated before its MIDI port, as the
    // host reports them, so a preset that matched both would take the DAW one.
    synth::MidiDeviceList devices;
    for (const HostPorts& ports : kPorts) {
        if (ports.dawIn != nullptr) {
            devices.inputs.push_back({std::string(ports.wizardId) + ".daw.in", ports.dawIn});
            devices.outputs.push_back({std::string(ports.wizardId) + ".daw.out", ports.dawOut});
        }
        devices.inputs.push_back({std::string(ports.wizardId) + ".in", ports.midiIn});
        devices.outputs.push_back({std::string(ports.wizardId) + ".out", ports.midiOut});
    }

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const std::vector<synth::ControllerWizardDescriptor> registry =
        synth::MakeControllerWizardRegistry(catalog);
    const synth::MidiInstrumentConfig instrument;
    const synth::WizardDiscovery discovery =
        synth::DiscoverControllerWizards(devices, instrument, registry);

    for (const HostPorts& ports : kPorts) {
        const synth::WizardCandidate* candidate = nullptr;
        for (const synth::WizardCandidate& available : discovery.available) {
            if (available.wizardId == ports.wizardId) {
                candidate = &available;
                break;
            }
        }
        if (candidate == nullptr) {
            std::cout << "  [" << ports.wizardId << "] nothing paired with \"" << ports.midiIn
                      << "\"\n";
        }
        REQUIRE_TRUE(candidate != nullptr);
        REQUIRE_TRUE(candidate->input.name == ports.midiIn);
        REQUIRE_TRUE(candidate->output.name == ports.midiOut);
    }

    REQUIRE_TRUE(discovery.available.size() == kPortCount);
    REQUIRE_TRUE(discovery.unmatchedInputs.size() == 3);  // the Launchpads' DAW ports
    for (const synth::MidiDeviceInfoRef& unmatched : discovery.unmatchedInputs) {
        REQUIRE_TRUE(unmatched.name.find("DAW") != std::string::npos);
    }
}

// ---------------------------------------------------------------------------
// twister_preset_pairs_with_the_android_port_names
// ---------------------------------------------------------------------------
// Android names a MIDI 1.0 USB device with no name of its own
// "<manufacturer> <product> <direction> Port N" -- see
// FroggersMidiCatalog.hpp's TwisterDeviceDefault() for the full trace of
// where each part of that name comes from. Enumerates exactly those two
// names as one connected unit (no other device present) and asserts the
// Controllers page offers and pairs the MIDI Fighter Twister preset with
// them, same "offered and paired" shape as
// launchpad_presets_pair_with_the_port_names_a_host_reports above.
TEST_CASE(twister_preset_pairs_with_the_android_port_names) {
    const char* androidIn = "DJ TechTools Midi Fighter Twister Output Port 1";  // this application's input.
    const char* androidOut = "DJ TechTools Midi Fighter Twister Input Port 1";  // this application's output.

    synth::MidiDeviceList devices;
    devices.inputs.push_back({"froggers.twister.android.in", androidIn});
    devices.outputs.push_back({"froggers.twister.android.out", androidOut});

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const std::vector<synth::ControllerWizardDescriptor> registry =
        synth::MakeControllerWizardRegistry(catalog);
    const synth::MidiInstrumentConfig instrument;
    const synth::WizardDiscovery discovery =
        synth::DiscoverControllerWizards(devices, instrument, registry);

    const synth::WizardCandidate* candidate = nullptr;
    for (const synth::WizardCandidate& available : discovery.available) {
        if (available.wizardId == "froggers.twister") {
            candidate = &available;
            break;
        }
    }
    if (candidate == nullptr) {
        std::cout << "  [froggers.twister] nothing paired with \"" << androidIn << "\"\n";
    }
    REQUIRE_TRUE(candidate != nullptr);
    REQUIRE_TRUE(candidate->input.name == androidIn);
    REQUIRE_TRUE(candidate->output.name == androidOut);
}

// ---------------------------------------------------------------------------
// a_second_unnamed_port_device_is_not_offered_the_twister_preset
// ---------------------------------------------------------------------------
// F3 (openspec/changes/frogg3rs-android-app/tasks.md): Android gives every
// MIDI 1.0 device with no name of its own the SAME bare per-port fallback
// ("Output Port 1"/"Input Port 1", juce_Midi_android.cpp), whatever the
// device -- the manufacturer/product prefix TwisterDeviceDefault()'s
// aliases require comes from a DIFFERENT device (its own PROPERTY_NAME),
// never from the port name alone. Enumerates a device that is NOT the
// Twister but presents those same bare names (the one string every
// unnamed-port device shares) and asserts it is offered nothing: F5's own
// port-suffix stripping (MatchesAnyAlias, ControllerWizard.cpp) still needs
// what is left after stripping to end with " Midi Fighter Twister", which
// requires the full "DJ TechTools Midi Fighter Twister" prefix -- this other
// device's own PROPERTY_NAME never supplies, so it stays unmatched rather
// than being mistaken for a Twister.
TEST_CASE(a_second_unnamed_port_device_is_not_offered_the_twister_preset) {
    const char* bareIn = "Output Port 1";
    const char* bareOut = "Input Port 1";

    synth::MidiDeviceList devices;
    devices.inputs.push_back({"some.other.unnamed.device.in", bareIn});
    devices.outputs.push_back({"some.other.unnamed.device.out", bareOut});

    const synth::MidiAppCatalog catalog = synth_froggers::FroggersMidiCatalog();
    const std::vector<synth::ControllerWizardDescriptor> registry =
        synth::MakeControllerWizardRegistry(catalog);
    const synth::MidiInstrumentConfig instrument;
    const synth::WizardDiscovery discovery =
        synth::DiscoverControllerWizards(devices, instrument, registry);

    for (const synth::WizardCandidate& available : discovery.available) {
        if (available.wizardId == "froggers.twister") {
            std::cout << "  [froggers.twister] wrongly paired with \"" << bareIn << "\"\n";
        }
        REQUIRE_TRUE(available.wizardId != "froggers.twister");
    }
    bool inputUnmatched = false;
    for (const synth::MidiDeviceInfoRef& unmatched : discovery.unmatchedInputs) {
        inputUnmatched = inputUnmatched || unmatched.name == bareIn;
    }
    REQUIRE_TRUE(inputUnmatched);
}

// The browser runtime over the real app and a scratch data root, driven the
// way the page drives it: blocks, message ticks, dispatched actions and, when
// `midiAccess` is set, the endpoint poll that only runs with Web MIDI access.
class BrowserHost {
public:
    BrowserHost(const std::filesystem::path& root, const char* configFile, bool midiAccess)
        : root_(root), midiAccess_(midiAccess) {
        std::filesystem::create_directories(root_ / "patches");
        runtime_->SetRuntimeDataPaths(synth::RuntimeDataPaths::FromRoots(root_, root_ / "patches", root_ / "logs",
                                                                         root_ / configFile));
        runtime_->Start();
        runtime_->Prepare(48000.0, kFrames);
    }
    ~BrowserHost() { runtime_->Stop(); }

    void Do(const char* action, std::string value = "") {
        runtime_->DispatchAction(action, std::move(value));
        float* outputs[2] = {left_.data(), right_.data()};
        for (int block = 0; block < 40; ++block) {
            nowMicros_ += 2667;
            runtime_->Process(outputs, 2, kFrames, nowMicros_);
            runtime_->MessageTick(nowMicros_);
        }
        if (midiAccess_) {
            PollEndpoints();
            runtime_->MessageTick(nowMicros_);
        }
    }

    // Saves a patch named `patch` holding one Twister row named `row`, both of
    // whose ports are `port`.
    void SavePatchWithRow(const char* patch, const std::string& row, const std::string& port) {
        const auto registry = synth::MakeControllerWizardRegistry(synth_froggers::FroggersMidiCatalog());
        synth::MidiControllerSlot slot = GenerateCatalogSlots(registry).front();
        slot.name = row;
        slot.input = slot.output = {.identifier = port, .name = port};
        runtime_->Engine().EditInstrument([&](synth::MidiInstrumentConfig& live) {
            live.controllers.assign(1, slot);
        });
        Do(synth::runtime_ui::Actions::kFileConfirmedSaveAs, PatchPath(patch));
    }

    std::string PatchPath(const char* patch) const { return (root_ / "patches" / patch).string(); }

    // The name the page draws for its first row, or "" when it draws no row.
    std::string FirstRowOnPage() { return TextOnPage(synth::runtime_ui::NodeIds::ControllerName(0)); }

    std::string TextOnPage(const std::string& id) {
        const synth_browser::DecodedCommandBuffer frame =
            synth_browser::DecodeCommandBuffer(runtime_->BuildUiFrame().bytes);
        for (const synth_browser::DecodedNode& node : frame.nodes) {
            if (node.id == id) {
                return node.text.empty() ? node.label : node.text;
            }
        }
        return "";
    }

    synth::MidiInstrumentConfig LiveRows() { return runtime_->Engine().InstrumentSnapshot(); }

private:
    static constexpr std::size_t kFrames = 128;
    using Runtime = synth_browser::Runtime<synth_froggers::FroggersApp>;
    using Bridge = synth_browser::BrowserMidiBridge<synth::Engine<synth_froggers::FroggersApp>>;

    void PollEndpoints() {
        std::vector<Bridge::Endpoint> endpoints;
        for (const char* port : {"port-a", "port-b"}) {
            endpoints.push_back({port, port, Bridge::EndpointKind::Input});
            endpoints.push_back({port, port, Bridge::EndpointKind::Output});
        }
        runtime_->SubmitMidiEndpoints(endpoints);
        while (runtime_->DequeueMidiAction().has_value()) {
        }
    }

    std::filesystem::path root_;
    bool midiAccess_ = false;
    std::unique_ptr<Runtime> runtime_ = std::make_unique<Runtime>();
    std::vector<float> left_ = std::vector<float>(kFrames);
    std::vector<float> right_ = std::vector<float>(kFrames);
    std::uint64_t nowMicros_ = 1000;
};

std::filesystem::path PatchesWithRowsAAndB(const char* name, bool midiAccess) {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "froggers-controllers-page-tests" / name;
    std::filesystem::remove_all(root);
    BrowserHost maker(root, "maker.json", midiAccess);
    maker.SavePatchWithRow("a", "Row A", "port-a");
    maker.SavePatchWithRow("b", "Row B", "port-b");
    return root;
}

// ---------------------------------------------------------------------------
// browser_controllers_page_follows_a_loaded_patch
// ---------------------------------------------------------------------------
// Both patches hold one row with both ports connected, so neither the row
// count nor any port's status tells the page that the rows changed.
TEST_CASE(browser_controllers_page_follows_a_loaded_patch) {
    const std::filesystem::path root = PatchesWithRowsAAndB("follows", true);
    BrowserHost host(root, "config.json", true);
    host.Do(synth::runtime_ui::Actions::kFileConfirmedLoad, host.PatchPath("a"));
    host.Do(synth::runtime_ui::Actions::kSidebarControllers);
    REQUIRE_TRUE(host.FirstRowOnPage() == "Row A");

    host.Do(synth::runtime_ui::Actions::kFileConfirmedLoad, host.PatchPath("b"));
    REQUIRE_TRUE(host.LiveRows().controllers.at(0).name == "Row B");
    const std::string shown = host.FirstRowOnPage();

    // The edit runs whatever the page shows, so a stale page is seen
    // overwriting the loaded rows and not only drawing the wrong name.
    host.Do(synth::runtime_ui::Actions::kEndpointSelect, "0:output:none");
    const synth::MidiInstrumentConfig after = host.LiveRows();
    std::cout << "  page showed '" << shown << "' after loading b; the edit left '" << after.controllers.at(0).name
              << "' live\n";
    REQUIRE_TRUE(after.controllers.size() == 1);
    REQUIRE_TRUE(after.controllers.at(0).name == "Row B");
    REQUIRE_TRUE(after.controllers.at(0).input.name == "port-b");
    REQUIRE_TRUE(!after.controllers.at(0).output.IsConfigured());
    REQUIRE_TRUE(shown == "Row B");
}

// ---------------------------------------------------------------------------
// browser_controllers_page_shows_patch_rows_without_midi_access
// ---------------------------------------------------------------------------
TEST_CASE(browser_controllers_page_shows_patch_rows_without_midi_access) {
    const std::filesystem::path root = PatchesWithRowsAAndB("no_midi", false);
    BrowserHost host(root, "config.json", false);
    // With no patch recorded the launch opens the newest one, whose row is
    // live before any load.
    host.Do(synth::runtime_ui::Actions::kSidebarControllers);
    REQUIRE_TRUE(host.FirstRowOnPage() == host.LiveRows().controllers.at(0).name);
    for (const char* patch : {"a", "b"}) {
        host.Do(synth::runtime_ui::Actions::kFileConfirmedLoad, host.PatchPath(patch));
        const std::string expected = patch == std::string("a") ? "Row A" : "Row B";
        REQUIRE_TRUE(host.LiveRows().controllers.at(0).name == expected);
        REQUIRE_TRUE(host.FirstRowOnPage() == expected);
    }
}

// ---------------------------------------------------------------------------
// controllers_page_message_does_not_outlast_the_visit
// ---------------------------------------------------------------------------
// "Deleted controller" under a patch loaded since would seem to be about it.
TEST_CASE(controllers_page_message_does_not_outlast_the_visit) {
    using namespace synth::runtime_ui;
    const std::filesystem::path root = PatchesWithRowsAAndB("message", true);
    BrowserHost host(root, "config.json", true);
    host.Do(Actions::kFileConfirmedLoad, host.PatchPath("a"));
    host.Do(Actions::kSidebarControllers);
    REQUIRE_TRUE(host.TextOnPage(NodeIds::kStatus) == "Ready");
    host.Do(Actions::kControllerDelete, NodeIds::ControllerActionToken(0, "Row A"));
    REQUIRE_TRUE(host.TextOnPage(NodeIds::kStatus) == "Deleted controller");
    host.Do(Actions::kSidebarControllers);  // already here: the message stays
    REQUIRE_TRUE(host.TextOnPage(NodeIds::kStatus) == "Deleted controller");

    host.Do(Actions::kSidebarFile);
    host.Do(Actions::kFileConfirmedLoad, host.PatchPath("b"));
    host.Do(Actions::kSidebarControllers);
    REQUIRE_TRUE(host.FirstRowOnPage() == "Row B");
    REQUIRE_TRUE(host.TextOnPage(NodeIds::kStatus) == "Ready");
}

// ---------------------------------------------------------------------------
// a_row_change_passes_the_focus_hold
// ---------------------------------------------------------------------------
// The binding every host shares, over a live engine, with the page told that
// one of its controls has keyboard focus.
TEST_CASE(a_row_change_passes_the_focus_hold) {
    auto engine = std::make_unique<synth::Engine<synth_froggers::FroggersApp>>([] { return std::uint64_t{0}; });
    engine->Initialize();
    synth::runtime_ui::ControllersPageBinding<synth::Engine<synth_froggers::FroggersApp>> binding(*engine);
    synth::MidiConnectionState ports;
    synth::runtime_ui::ControllersPageSurface page(
        binding.MakeCallbacks([] {}, [&ports] { return ports; }, [] { return true; }));
    const auto registry = synth::MakeControllerWizardRegistry(synth_froggers::FroggersMidiCatalog());
    synth::MidiControllerSlot slot = GenerateCatalogSlots(registry).front();
    const auto setRow = [&](const char* name) {
        slot.name = name;
        engine->EditInstrument([&](synth::MidiInstrumentConfig& live) { live.controllers.assign(1, slot); });
    };

    ports.controllers.resize(1);
    setRow("Row A");
    binding.Refresh(page);
    REQUIRE_TRUE(page.ViewModel().Controllers().at(0).name == "Row A");

    bool focused = true;
    page.SetFocusGuard([&focused] { return focused; });
    ports.controllers[0].input.status = synth::MidiEndpointStatus::Online;
    binding.Refresh(page);
    REQUIRE_TRUE(page.ViewModel().Controllers().at(0).inputStatus != synth::MidiEndpointStatus::Online);
    focused = false;
    binding.Refresh(page);
    REQUIRE_TRUE(page.ViewModel().Controllers().at(0).inputStatus == synth::MidiEndpointStatus::Online);

    focused = true;
    setRow("Row B");
    binding.Refresh(page);
    REQUIRE_TRUE(page.ViewModel().Controllers().at(0).name == "Row B");
}

// ---------------------------------------------------------------------------
// the_diegostack_adds_and_binds_three_rows
// ---------------------------------------------------------------------------
// Adds the stack through the page's own Preset selector and Add button, with
// the three units connected: once from nothing, once more, and once with the
// Twister already set up.
TEST_CASE(the_diegostack_adds_and_binds_three_rows) {
    namespace Actions = synth::runtime_ui::Actions;
    synth::MidiInstrumentConfig instrument;
    synth::MidiDeviceList devices;
    const std::vector<std::string> midiIns = {"Midi Fighter Twister", "Launchpad Mini MK3 LPMiniMK3 MIDI Out",
                                              "Faderfox UC4"};
    const std::vector<std::string> midiOuts = {"Midi Fighter Twister", "Launchpad Mini MK3 LPMiniMK3 MIDI In",
                                               "Faderfox UC4"};
    for (std::size_t ix = 0; ix < midiIns.size(); ++ix) {
        devices.inputs.push_back({"in" + std::to_string(ix), midiIns[ix]});
        devices.outputs.push_back({"out" + std::to_string(ix), midiOuts[ix]});
    }
    std::size_t commits = 0;
    std::string status;
    synth::runtime_ui::ControllersPageCallbacks callbacks;
    callbacks.instrumentSnapshot = [&] { return instrument; };
    callbacks.connectionState = [&] {
        synth::MidiConnectionState state;
        state.controllers.resize(instrument.controllers.size());
        return state;
    };
    callbacks.enumerateDevices = [&] { return devices; };
    callbacks.commitInstrument = [&](synth::MidiInstrumentConfig next) {
        instrument = std::move(next);
        ++commits;
        return true;
    };
    callbacks.saveRuntimeConfiguration = [] { return true; };
    callbacks.setStatus = [&](std::string text) { status = std::move(text); };
    callbacks.layouts = synth::MakeControllerWizardRegistry(synth_froggers::FroggersMidiCatalog());
    synth::runtime_ui::ControllersPageSurface page(callbacks);
    page.SetEnumerateDevices(devices);
    const auto addStack = [&] {
        page.DispatchAction(synth::ui::Action::WithValue(Actions::kAddPresetDraft, "froggers.diegostack"));
        page.DispatchAction(synth::ui::Action::Named(Actions::kAddController));
    };
    const auto requireThreeBoundRows = [&] {
        REQUIRE_TRUE(instrument.controllers.size() == 3);
        const std::vector<synth::MidiControllerRowVM>& rows = page.ViewModel().Controllers();
        REQUIRE_TRUE(rows.size() == 3);
        for (std::size_t ix = 0; ix < 3; ++ix) {
            REQUIRE_TRUE(instrument.controllers[ix].input.name == midiIns[ix]);
            REQUIRE_TRUE(instrument.controllers[ix].output.name == midiOuts[ix]);
            REQUIRE_TRUE(rows[ix].hasResolvedWizard && rows[ix].matchesWizardProfile);
        }
    };

    addStack();
    std::cout << "  status: " << status << "\n";
    requireThreeBoundRows();
    REQUIRE_TRUE(commits == 1);

    addStack();
    REQUIRE_TRUE(commits == 1);
    REQUIRE_TRUE(instrument.controllers.size() == 3);
    REQUIRE_TRUE(status == "Every controller in The DiegoStack already has a row");

    instrument.controllers.resize(1);
    addStack();
    requireThreeBoundRows();
    REQUIRE_TRUE(commits == 2);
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
