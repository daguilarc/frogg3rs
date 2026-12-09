#pragma once

// synth_froggers::FroggersApp -- outer composed application.
//
// `FroggersApp`'s class body is split in two the same
// way apps/braid-4 splits Braid4Core.hpp / Braid4UI.hpp / Braid4.hpp:
//   - FroggersAppCore.hpp: Config()/Init()/PrepareToPlay()/ProcessBlock()
//     and every DSP/parameter-model member -- the full
//     `synth::SynthApplicationCore` contract, plus
//     `ApplyAppCommand`, the audio-thread hook Sheaf's message bus calls for
//     each of the app's own commands -- see that file's header comment for
//     the command/value/publication rule every cross-thread member follows.
//   - FroggersUiSurface.hpp: the portable `synth::ui::Surface` -- the real
//     layout (scopes, chrome band, 16-slot grid, in-place mod-detail swap).
//
// `synth_froggers::FroggersApp` (this file) composes them exactly like
// Braid4.hpp composes Braid4Core + Braid4UiSurface: it derives from
// FroggersAppCore, adds only the FroggersUiSurface member, and wires
// `Init()` to call `ui_.Attach(context, this)`. Every existing test TU's
// `#include "Froggers.hpp"` / `synth_rig::SynthRig<synth_froggers::
// FroggersApp>` / `synth_froggers::FroggersApp` compiles and runs
// against this file's own public surface (Config/Init/PrepareToPlay/
// ProcessBlock/ProcessFrame/PortableSurface, plus every test
// accessor), split across a base class and
// this thin derived one.
//
// This header (and everything it includes) is the app core: it must never
// include a JUCE header. The launcher-registration path
// (FroggersRegistration.hpp) is allowed to reach JUCE; this file
// is not.

#include "FroggersAppCore.hpp"
#include "FroggersMidiCatalog.hpp"
#include "FroggersUiSurface.hpp"

#include "synth/AppConcepts.hpp"
#include "synth/RuntimePages.hpp"  // PageControls::Field, the Audio page's own form style

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace synth_froggers {

class FroggersApp final : public FroggersAppCore {
public:
    void Init(synth::AppContext* context) {
        FroggersAppCore::Init(context);
        // Wires the portable surface to this app's
        // context/state, the same call Braid4.hpp makes
        // (`ui_.Attach(context, this)`).
        ui_.Attach(context, this);
        ui_.SetInputModeSelectedCallback([this](std::string_view optionId) {
            for (const InputModeOption& option : kInputModeOptions) {
                if (optionId == option.id) {
                    audioPageInputMode_ = option.mode;
                    SetExternalInputMode(option.mode);
                }
            }
        });
    }

    synth::ui::Surface& PortableSurface() { return ui_; }

    // The Audio page's "Use input as" row (R14; Sheaf sru-70): None, Mod or
    // Pass for the input chosen above it. Standalone, browser and phone only;
    // the plugin shows IN: instead and has no Audio page. Not saved between
    // launches (Sheaf offers these hosts no app-state store): every launch
    // starts in Mod, the behaviour before this mode existed, so Pass is never
    // on by itself.
    synth::ui::Subtree AudioPageSection(synth::ui::Bounds) {
        std::vector<synth::ui::ControlOption> options;
        std::string selected;
        for (const InputModeOption& option : kInputModeOptions) {
            options.push_back({option.id, option.label});
            if (option.mode == audioPageInputMode_) selected = option.id;
        }
        synth::ui::Builder builder;
        builder.Rootless();
        builder.ComboBox(FroggersActions::kInputMode, std::move(options), selected,
                         synth::ui::Action::Named(FroggersActions::kInputMode),
                         synth::runtime_ui::PageControls::Field("Use input as"));
        return builder.BuildSubtree();
    }

    synth::MidiAppCatalog MidiCatalog() const { return FroggersMidiCatalog(); }

private:
    struct InputModeOption {
        const char* id;
        const char* label;
        ExternalInputMode mode;
    };
    static constexpr std::array<InputModeOption, 3> kInputModeOptions{{
        {"none", "None", ExternalInputMode::None},
        {"mod", "Mod", ExternalInputMode::Mod},
        {"pass", "Pass", ExternalInputMode::Pass},
    }};

    FroggersUiSurface ui_;
    // Message thread: what the Audio page's selector shows.
    ExternalInputMode audioPageInputMode_ = ExternalInputMode::Mod;
};

static_assert(synth::SynthApplication<FroggersApp>,
              "FroggersApp must satisfy the full synth::SynthApplication concept "
              "(SynthApplicationCore + PortableSurface())");
static_assert(synth::HasAudioPageSection<FroggersApp>,
              "FroggersApp supplies the Audio page's input-mode row (Sheaf sru-70)");
static_assert(synth::HasMidiCatalog<FroggersApp>,
              "FroggersApp must satisfy synth::HasMidiCatalog (MidiCatalog() -> "
              "synth::MidiAppCatalog)");

}  // namespace synth_froggers
