#pragma once

// synth_froggers::FroggersParameterModel builds the Sheaf-side parameter/bank
// graph: one ParameterManager, one mono ParameterGroup; six banks sharing
// one BankSlot, each bank holding one page's fourteen parameters
// at slots 0-13, a local Crispy at slot 14, and the single shared global
// Crunchy Parameter at slot 15 in every bank. See FroggersBankLayouts()
// below for the per-page parameter lists. The encoder ring shows the
// *processed* value -- the per-sample ProcessSamplePhase1/2 loop this class
// drives, wired into FroggersApp::ProcessBlock in Froggers.hpp, is exactly
// what makes SceneCenter/blend interpolation reach that published ring
// state.
//
// ApplyFuegoSeam() below is called from
// ProcessSample() between ParameterGroup::ProcessSamplePhase1() and
// ProcessSamplePhase2() -- the exact seam Braid uses for its own per-sample
// filtering (External/Sheaf/projects/synth/apps/braid-4/Braid4Core.hpp:
// ProcessParameterPhase1 ->
// FilterParameterCaches -> ProcessParameterPhase2, filtering implementation
// inside FilterParameterCaches). This is the ONE fuego application point: see ApplyFuegoSeam()'s
// own comment.
//
// Scope:
//   * This file does not wire modulation sources. ParameterGroupConfig::
//     numModulators is set to 15 to match the slate's shape, but none of the
//     15 sources are SetModulationSource()'d here (that is
//     FroggersModulationSlate::RegisterSources()'s job) -- every slot's
//     ModulatorMetadata stays default {connected=false} until that class
//     runs, and Modulators::UpdateModValues() / Parameter's route-processing
//     are documented no-ops for unconnected slots
//     (`Modulators::UpdateModValues`, External/Sheaf/projects/synth/src/ParameterModulation.cpp),
//     so driving the sample loop below is safe regardless of registration
//     order.
//   * This file does not build UI layout. FroggersUiSurface.hpp does that;
//     this header only builds the Sheaf-side parameter/bank graph.
//
// Per-parameter `defaultValue` is set explicitly below, per parameter, where
// the ordinary struct default of 0.0f would be inaudible or otherwise wrong
// (see each entry's own comment in FroggersBankLayouts()); `range` stays at
// ParameterConfig's own default (RangeKind::Unipolar) throughout.

#include "dsp/Fuegoize.hpp"
#include "dsp/LoopBank.hpp"

#include "synth/RateSeparatedParameters.hpp"
#include "synth/AppContext.hpp"
#include "synth/Color.hpp"
#include "synth/ParameterModulation.hpp"

#include <array>
#include <cstddef>
#include <limits>
#include <cstdint>
#include <string>

namespace synth_froggers {

// Which v2 page each bank corresponds to; also this bank's index into
// FroggersParameterModel's own bank array (and, since it is the only bank
// creator on this ParameterManager, ParameterManager::BankAt()'s index too).
enum class FroggersBankId : std::size_t {
    Audio = 0,
    Envelope = 1,
    Filter = 2,
    Drive = 3,
    Delay = 4,
    Reverb = 5,
};

// Audio-bank slot layout for a given VCO: pitch at its own index, shape
// at +3, phase mod at +6, ring mod at +9 -- one named grouping shared by
// ProcessBlock's vcoDrive lambda and RouteAudioSample's VCO loop below,
// rather than each hand-writing the same offsets.
enum class VcoSlotRole : std::size_t { Pitch = 0, Shape = 3, PhaseMod = 6, RingMod = 9 };
constexpr std::size_t AudioSlot(std::size_t vco, VcoSlotRole role) {
    return vco + static_cast<std::size_t>(role);
}

inline constexpr std::size_t kFroggersPageCount = 6;
inline constexpr std::size_t kFroggersParamsPerBank = 14;  // bank slots 0-13
inline constexpr std::size_t kFroggersSlotsPerBank = 16;  // bank slots 0-15
inline constexpr std::size_t kFroggersCrispySlot = 14;
inline constexpr std::size_t kFroggersCrunchySlot = 15;
// The LooP page's position in Sheaf's published selection: its bank is
// created after the six page banks (openspec/specs/froggers-loop-page).
inline constexpr std::size_t kFroggersLoopPageIndex = kFroggersPageCount;

// Display position is independent of the stored bank identity.
inline constexpr std::array<FroggersBankId, kFroggersPageCount> kFroggersDisplayOrder{{
    FroggersBankId::Audio, FroggersBankId::Envelope, FroggersBankId::Drive,
    FroggersBankId::Filter, FroggersBankId::Delay, FroggersBankId::Reverb}};

inline std::size_t FroggersBankAtDisplayPosition(std::size_t position) {
    return static_cast<std::size_t>(kFroggersDisplayOrder[position]);
}
inline std::size_t FroggersDisplayPosition(std::size_t bankId) {
    return static_cast<std::size_t>(std::find(kFroggersDisplayOrder.begin(), kFroggersDisplayOrder.end(),
        static_cast<FroggersBankId>(bankId)) - kFroggersDisplayOrder.begin());
}


struct FroggersParamSpec {
    const char* name;
    const char* shortName;
    // The ordinary struct default (0.0f) is a DSP-wiring concern per
    // parameter -- most page parameters leave it as-is; the entries below
    // that need a different value say why at their own call site.
    // dsp::VcoAdsrState/MixOscVoices treats the Envelope
    // bank's Sustain knob as a literal target level (0..1, clamped), not an
    // ExpMap-style knob with a nonzero floor like every other bank's
    // parameters -- so leaving it at the ordinary 0.0f default means the
    // ASR permanently holds at zero level regardless of gate state,
    // silencing every VCO. Since nothing in this app
    // introduces a note-on/gate gesture, and a freshly-started app
    // must make sound with no user input,
    // the three Sustain parameters below are given a nonzero
    // default (1.0f, full level) here; Attack/Release stay at the ordinary
    // 0.0f (their ExpMap floor, `VcoAdsrState::kMinTimeSeconds`, is already
    // a fast-but-nonzero time, so 0.0f there is an "instant on" default, not
    // a silencing one).
    float defaultValue = 0.0f;
};

struct FroggersBankLayout {
    FroggersBankId id;
    const char* name;
    synth::Color color;
    std::array<FroggersParamSpec, kFroggersParamsPerBank> params;
};

// Independently re-derived from
// b9a8199^:desktop-v2/Source/V2DesktopPageDisplayNames.hpp's forHostPageRow
// (:125-164): grid rows < 7 come from kHostRowGrid[gridPage][row]
// (:148-155, gridPage = hostPage-1 for hostPage in [1,4]), rows 7-9 from
// kExpansionTailRowLabels[gridPage][row-7] (:156-159). kHostRowGrid's row
// arrays are 8 wide with a trailing index-7 "Crispy" that forHostPageRow
// never reads (documented dead data in the same file's
// comment above kAudioRowLabels) -- NOT copied wholesale here.
// Audio (hostPage 0) instead comes from kAudioRowLabels (7
// entries: rows 0-5 used, row 6 is Audio's own dead local Crispy) with the
// three Shape (VCO morph) controls added as ordinary on-grid slots
// (they are a separate global axis in v2,
// b9a8199^:desktop-v2/Source/manifest/FroggersV2AppManifest.hpp:118-125,
// folded onto the grid here -- a different parameter from Drive's own
// "Shape" wavefolder control). Envelope (hostPage 5) comes from
// kEnvelopeRowLabels (:81-86, 10 entries: rows 0-8 used, row 9 is Envelope's
// dead local Crispy).
//
// Stored bank identities remain Audio, Envelope, Filter, Drive, Delay, Reverb.
// The separate display-order table follows the audible signal path.
// Each bank has fourteen page controls before Crispy and Crunchy.
inline const std::array<FroggersBankLayout, kFroggersPageCount>& FroggersBankLayouts() {
    static const std::array<FroggersBankLayout, kFroggersPageCount> layouts{{
        {FroggersBankId::Audio, "Audio", synth::Color::Red, {{
            // Each VCO's exponential pitch map (A0 to A6, A5, A4; dsp::Vco::kPitchMaxHz)
            // places these normalized defaults at 110, 220 and 330 Hz respectively.
            {"VCO1", "VCO1", 1.0f / 3.0f}, {"VCO2", "VCO2", 0.6f}, {"VCO3", "VCO3", 0.8962406252f},
            {"Shape 1", "Shp1"}, {"Shape 2", "Shp2"}, {"Shape 3", "Shp3"},
            // Named "Ph.mod N", not "Phase mod N": three whitespace-separated
            // tokens don't compress
            // to one 14-segment line under the two-line splitter's
            // trailing-single-digit rule (FroggersUiSurface.hpp's
            // SplitFourteenSegmentLines) the way "word + index" names do --
            // see that function's own citation. Long `name` only;
            // `shortName`/slot/default all unchanged.
            {"Ph.mod 1", "PM1"}, {"Ph.mod 2", "PM2"}, {"Ph.mod 3", "PM3"},
            // Ring Mod: the ordinary
            // unset 0.0f default already sits at/below each Ring Mod knob's
            // own zero floor (dsp::Vco::kRingModFloor, 0.05f) -- a fresh
            // launch's ring-mod amount is exactly 0 (dsp::Vco::
            // RingModDepthScale(0.0f) == 0), so it sounds identical to
            // patches with no ring modulation at all. No explicit default
            // needed here.
            // Named "Ringmod N", not "Ring mod N" -- same reasoning as
            // "Ph.mod N" above. Long `name` only; `shortName`/slot/default
            // unchanged.
            {"Ringmod 1", "RM1"}, {"Ringmod 2", "RM2"}, {"Ringmod 3", "RM3"},
            {"Balance Y", "BalY", 0.5f}, {"Balance X", "BalX", 0.5f},
        }}},
        {FroggersBankId::Envelope, "Envelope", synth::Color::Green, {{
            {"Attack VCO1", "A1"}, {"Decay VCO1", "D1"}, {"Sustain VCO1", "S1", 1.0f}, {"Release VCO1", "R1"},
            // Release VCO2 rests at 3 o'clock and Release VCO3 at 12 o'clock: the
            // knob sweeps 270 degrees from 7:30, so those are five sixths and one
            // half of the travel. Release VCO1 stays at the floor.
            {"Attack VCO2", "A2"}, {"Decay VCO2", "D2"}, {"Sustain VCO2", "S2", 1.0f}, {"Release VCO2", "R2", 5.0f / 6.0f},
            {"Attack VCO3", "A3"}, {"Decay VCO3", "D3"}, {"Sustain VCO3", "S3", 1.0f}, {"Release VCO3", "R3", 0.5f},
            {"Curve", "Curv"}, {"Grace", "Grac"},
        }}},
        {FroggersBankId::Filter, "Filter", synth::Color::Blue, {{
            {"Cutoff 1", "Cut1", 1.0f}, {"Res 1", "Res1"}, {"Morph 1", "Mrph1"},
            {"Keytrk 1", "Key1", 0.5f}, {"Mix 1", "Mix1", 1.0f},
            // Stored identities preserve offset/feedback values in old patches.
            {"Comb offset", "CmbDly"}, {"Comb tune", "CmbTun"}, {"Comb feedback", "CmbFb", 0.5f},
            {"Comb LP", "CmbLP"}, {"Comb drive", "CmbDrv", 0.5f},
            {"Cutoff 2", "Cut2", 1.0f}, {"Res 2", "Res2"}, {"Morph 2", "Mrph2", 1.0f}, {"Mix 2", "Mix2", 1.0f},
        }}},
        {FroggersBankId::Drive, "Drive", synth::Color::Orange, {{
            {"Wet/Dry", "Wet"}, {"Gain", "Gain"}, {"Shape", "Shape"}, {"SRR 1", "SRR1"},
            {"SRR 2", "SRR2"}, {"XOR", "XOR"}, {"Bit depth", "BitDp"}, {"Fuzz", "Fuzz"},
            // Default knob 0.86f -- MEASURED (dsp/Drive.hpp's
            // DriveBlendPhase::Process, Wet/Dry 0.25, Gain 0.5, 220 Hz): the
            // knob whose break frequency lands on 220 Hz itself, where the
            // allpass rotates its own input by exactly -90 degrees and the
            // wet path -- already close to antiphase with dry at this Gain
            // setting -- lands in quadrature with it instead of cancelling
            // (knob 0, today's old default) or reinforcing it (knob 1). Only
            // matters once Wet/Dry is off its own floor -- at Wet/Dry 0 this
            // stage returns dry exactly regardless of Phase, so the app's
            // registered default patch is unaffected by this default moving.
            {"Phase", "Phase", 0.86f},
            // Anti-alias brightness default knob 1.0f -- the crossfade's
            // ALL-GRIT end (dsp/Drive.hpp's Oversampler2x::SetAntiAliasBrightness,
            // cleanMix = 1 - knob^1.5), bit-identical to what shipped before the
            // knob was repurposed into a clean/grit crossfade, so no
            // existing preset changes until it is moved off this end.
            // Feedback default knob 0.0f -- SetFeedback's
            // `kMaxFeedbackCoefficient * knob` mapping reproduces exactly
            // 0.0f (no feedback) there -- see FrogBlock::SetFeedback's own
            // comment (dsp/Drive.hpp).
            {"Anti-alias brightness", "ABrt", 1.0f}, {"Feedback", "Fb", 0.0f},
            // Fold default knob 0.5f -- ExpMapCompute(16,1,·) reproduces
            // the fixed 4.0f divisor literal exactly at knob==0.5f -- see
            // SetFold's own comment (dsp/Drive.hpp).
            {"Fold", "Fold", 0.5f},
            // Default knob 1.0f -- ExpMapCompute(0.02,1.0,1.0) == 1.0
            // exactly, an exact-identity (bypass) alpha, see SetTone's own
            // comment (dsp/Drive.hpp).
            // Symmetry default knob 0.5f -- SetSymmetry's bipolar
            // `0.02f * (2*knob - 1)` mapping reproduces exactly 0.0f (no
            // offset) at the knob's own CENTRE, not its floor -- see
            // FrogBlock::SetSymmetry's own comment (dsp/Drive.hpp).
            {"Tone", "Tone", 1.0f}, {"Symmetry", "Sym", 0.5f},
        }}},
        {FroggersBankId::Delay, "Delay", synth::Color::Rgb(255, 105, 180), {{
            {"Wet/dry", "Wet"}, {"Send", "Send"}, {"Delay time", "DlyTm"},
            // Default knob 0.5f -- Spread is bipolar and reads both channels
            // at the Delay time at noon (DelayParams::dwid, dsp/Delay.hpp).
            {"Feedback", "Fb"}, {"Spread", "Sprd", 0.5f}, {"Freeze", "Frze"},
            {"Shift", "Shft"}, {"Reverse blend", "Rev"}, {"Diffusion", "Diff"},
            // Default knob 0.5f -- FbDr's
            // ExpMapCompute(0.25,4,·) reproduces unity (1.0f) exactly at
            // 0.5f, and Harm's linear map gives a ratio of exactly 11/8
            // there -- see each setter's own comment (dsp/Delay.hpp).
            {"Feedback drive", "FbDr", 0.5f},
            // Default knob 1.0f -- FbTn's alpha reaches an exact
            // bypass (1.0f) at knob 1.0f (same idiom as Drive's Tone
            // above). Ping-pong's default 0.0f crosses nothing and feeds
            // both lines, an exact identity (StereoDelay::pong).
            {"Feedback tone", "FbTn", 1.0f}, {"Harmony", "Harm", 0.5f},
            {"Ping-pong", "PONG", 0.0f},
            // Default knob 0.0f -- SetCrush's own mapping gives
            // freq==1.01 (>= 1.0f) at knob 0.0f, SampleRateReducer's exact
            // bypass branch, i.e. no crushing.
            {"Crush", "Crsh", 0.0f},
        }}},
        {FroggersBankId::Reverb, "Reverb", synth::Color::Cyan, {{
            {"Wet/dry", "Wet"}, {"Send", "Send"}, {"Room size", "Room"}, {"Decay", "Decay"},
            {"Pre-delay", "PreDly"}, {"Damping", "Damp"}, {"Stereo width", "Width"},
            {"Density", "Dens"}, {"Mod", "Mod"}, {"Hold", "Hold"},
            // Default knob 0.5f for
            // TkDv/Tilt/Tund -- TkDv's ExpMapCompute(0.25,4,·) reproduces
            // unity (1.0f) exactly, Tilt's centre crossfade weight is exactly
            // 0.0f, Tund's (2*knob-1) offset is exactly 0 samples -- all at
            // knob==0.5f -- see each constant's own comment (dsp/Reverb.hpp).
            // Grit defaults 0.0f -- dsp::DigitalReorganizer::SetFlip/SetHash
            // both reduce to flip==0/hashBits==0 at knob 0.0f, its own exact
            // bypass (same file).
            {"Tank drive", "TkDv", 0.5f}, {"Grit", "Grit", 0.0f},
            {"Tilt", "Tilt", 0.5f}, {"Tuned", "Tund", 0.5f},
        }}},
    }};
    return layouts;
}

// Crunchy is a single fixed global-control colour in every bank (it
// cannot take on each bank's colour -- it is one shared Parameter with one
// baseColor). Distinct from all six bank colours above.
inline synth::Color FroggersCrunchyColor() { return synth::Color::Yellow; }

// Every gesture's square is this one colour: the number tells gestures apart.
// No modulator source is grey, and white text reads on it.
inline const synth::Color kFroggersGestureColor = synth::Color::Grey;

class FroggersParameterModel {
public:
    // ParameterGroupConfig{numVoices=1, numModulators=15,
    // numScenes=..., maxParameters=...} (External/Sheaf/projects/synth/include/synth/ParameterModulation.hpp).
    static constexpr std::size_t kNumVoices = 1;
    static constexpr std::size_t kNumModulators = 15;  // The slate's source count (FroggersModulationSlate registers all 15).
    // Two scenes, matching apps/braid-4's convention (`Braid4Core::Init`,
    // External/Sheaf/projects/synth/apps/braid-4/Braid4Core.hpp)
    // and the single scene-blend slider the surface uses for
    // the chrome band -- one scene *pair*.
    //
    // The COUNT (two scenes, one
    // blend) still matches Braid 4, but the SCENE BUTTONS' behaviour no
    // longer does. Braid 4's own S1/S2 (apps/braid-4/Braid4UiModel.hpp:
    // 402-404) dispatch `SetLessSelectedScene`, which reassigns which stored
    // scene occupies the less-weighted endpoint and never touches the
    // blend -- at either blend extreme, pressing the button that already
    // owns the dominant endpoint does nothing audible. This app's own
    // buttons (FroggersUiSurface.hpp's AppendChromeBand/HandleAction) push
    // `MessageIn::SetSceneBlend(0.0f/1.0f)` directly instead, so pressing
    // either one is always audible. This is a deliberate product decision,
    // not an oversight -- do not "restore" Braid 4's convention here.
    static constexpr std::size_t kNumScenes = 2;
    // Every gesture Sheaf's GestureMask has a bit for. Each parameter and each
    // modulation depth reserves a value per scene for all of them, so this
    // costs memory; a patch stores only the gestures a knob holds something
    // for, so an unused gesture adds nothing to it.
    static constexpr std::size_t kNumGestures = std::numeric_limits<synth::GestureMask>::digits;
    // Sized for the 107 top-level parameters this class itself registers (6
    // banks x 14 page
    // parameters + 6 per-bank Crispy + 1 shared Crunchy = 91, then the LooP
    // page's 16) plus a little slack. Modulation-depth parameters (up to 1365 level-1, 91 x 15, plus
    // more at deeper levels) are deliberately NOT sized for here -- that growth
    // rides ParameterGroup's own storage-batch request mechanism
    // (RequestParameterStorageBatch / ParameterMessageOutBus, or the direct
    // provisioning FroggersModulationSlate::Init() does) instead; out of
    // this class's own "parameter/bank model only" scope.
    static constexpr std::size_t kMaxParameters = 112;

    // Attaches the Filter bank's bump/comb
    // transfer-function visualizers as underlays via
    // `ParameterConfig::visualizer`'s per-parameter underlay
    // mechanism (distinct from
    // `ModulatorMetadata::visualizer`, which is for modulation
    // SOURCES, not ordinary page parameters). Both default to nullptr so
    // every existing bare-ParameterManager test fixture (which does not care
    // about visualizer wiring) is unaffected. The two live DSP objects these
    // visualizers sample (FroggersApp's `filterChain_.peak`/`.comb`) are
    // owned by FroggersApp, a different object than this class -- so the
    // visualizer objects themselves are FroggersApp's own members,
    // constructed before FroggersApp::Init() calls this method, and simply
    // passed in here rather than owned by this class.
    void Init(synth::ParameterManager& manager, synth::ui::Visualizer* peakVisualizer = nullptr,
              synth::ui::Visualizer* combVisualizer = nullptr, synth::ui::Visualizer* mainVisualizer = nullptr) {
        manager_ = &manager;
        // Must precede CreateGroup: SetGestureCount refuses once the manager
        // owns a group, and this is the only group Froggers creates.
        manager.SetGestureCount(kNumGestures);
        // Left unset, a gesture's colour is Color::Off and its square draws
        // black.
        for (std::size_t gestureIx = 0; gestureIx < kNumGestures; ++gestureIx) {
            manager.GestureMetadataAt(gestureIx).gestureColor = kFroggersGestureColor;
        }
        group_ = &manager.CreateGroup({
            .numVoices = kNumVoices,
            .numModulators = kNumModulators,
            .numScenes = kNumScenes,
            .maxParameters = kMaxParameters,
            .modulationBlendMode = synth::ModulationBlendMode::kAttenuverter,
        });

        // Crunchy is ONE Parameter, created before any bank so
        // the identical pointer can be registered into all six banks below.
        const synth::ParameterId crunchyId = manager.RegisterParameter(*group_, synth::ParameterConfig{
            .name = "Crunchy",
            .shortName = "Crnchy",
            .baseColor = FroggersCrunchyColor(),
            .modulationTargetKind = synth::ModulationTargetKind::kOneWayAmount,
        });
        crunchy_ = &manager.ParameterById(crunchyId);

        // One shared BankSlot, 16 physical encoders (slots 0-15),
        // matching Braid4Core's wiring order (create slot -> add physical
        // encoders before any Bank::RegisterParameters call, since that call
        // requires an associated slot with a full physical layout already
        // present -- `Bank::RegisterParameters`,
        // External/Sheaf/projects/synth/src/ParameterModulation.cpp).
        slot_ = &manager.CreateBankSlot();
        for (synth::PhysicalEncoderId encoderId = 0; encoderId < kFroggersSlotsPerBank; ++encoderId) {
            slot_->AddPhysicalEncoder(encoderId);
        }

        const auto& layouts = FroggersBankLayouts();
        for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
            const FroggersBankLayout& layout = layouts[bankIx];

            synth::Bank& bank = manager.CreateBank();
            bank.SetBankColor(layout.color);
            // BankSlot::SelectBank associates a bank with this slot the
            // first time it is selected (Bank::AssociateSlot, idempotent for
            // repeated association with the same slot -- it throws only on
            // a *different* slot, External/Sheaf/projects/synth/src/ParameterModulation.cpp)
            // without permanently making it the *active* bank -- the final
            // SelectBank call after this loop sets the real default.
            slot_->SelectBank(&bank);

            // Fourteen page parameters at offset 0, this bank's
            // colour on every one of them (Bank::BankColor() itself renders
            // nothing; encoder colour reads
            // only ParameterConfig::baseColor).
            //
            // STRUCTURAL FACT: ParameterManager::RegisterParameter
            // enforces GLOBAL name uniqueness across the whole manager
            // (`parameterNames_`, External/Sheaf/projects/synth/src/ParameterModulation.cpp) --
            // a stricter check than Bank::RegisterParameters's
            // own per-call-only duplicate check
            // (also in External/Sheaf/projects/synth/src/ParameterModulation.cpp). The per-page labels are page-LOCAL in the
            // original product and genuinely repeat across pages ("Wet/dry"
            // and "Send" are each both a Reverb and a Delay row) -- confirmed
            // by the independent re-derivation above, not an invented
            // collision. A verbatim Parameter::Name() per spec.name would
            // throw "duplicate parameter name" the second page registers
            // "Wet/dry" or "Send". Resolution: qualify the internal,
            // global-namespace Name() with the bank name ("Reverb Wet/dry" /
            // "Delay Wet/dry"), while leaving ShortName() -- the field the
            // encoder grid actually renders (`EncoderDrawStateFromParameter`,
            // External/Sheaf/projects/synth/include/synth/EncoderDraw.hpp) -- as the
            // authentic, page-local, possibly-repeated label the original
            // product uses. This changes no on-screen text and no
            // parameter's identity/semantics; it only disambiguates the
            // internal name Sheaf uses for its own bookkeeping (and, later,
            // patch JSON keys).
            std::array<synth::Parameter*, kFroggersParamsPerBank> pageParams{};
            for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
                const FroggersParamSpec& spec = layout.params[paramIx];
                const std::string qualifiedName = std::string(layout.name) + " " + spec.name;
                synth::ui::Visualizer* visualizer = nullptr;
                if (layout.id == FroggersBankId::Filter) {
                    visualizer = paramIx <= 4 ? mainVisualizer : paramIx <= 9 ? combVisualizer : peakVisualizer;
                }
                const synth::ParameterId id = manager.RegisterParameter(*group_, synth::ParameterConfig{
                    .name = qualifiedName,
                    .shortName = spec.shortName,
                    .defaultValue = spec.defaultValue,
                    .baseColor = layout.color,
                    .visualizer = visualizer,
                });
                pageParams[paramIx] = &manager.ParameterById(id);
            }
            bank.RegisterParameters(pageParams, /*offset=*/0);

            // Local Crispy at slot 14, this bank's colour
            // (Crispy is per-bank and DOES take the bank colour, unlike
            // Crunchy). Named "<Bank> Crispy" for global uniqueness across
            // the ParameterManager's flat name space -- the six banks each
            // have their own Crispy Parameter object (unlike Crunchy).
            const std::string crispyName = std::string(layout.name) + " Crispy";
            const synth::ParameterId crispyId = manager.RegisterParameter(*group_, synth::ParameterConfig{
                .name = crispyName,
                .shortName = "Crispy",
                .baseColor = layout.color,
                .modulationTargetKind = synth::ModulationTargetKind::kOneWayAmount,
            });
            synth::Parameter* crispyParam = &manager.ParameterById(crispyId);
            std::array<synth::Parameter*, 1> crispyArr{crispyParam};
            bank.RegisterParameters(crispyArr, kFroggersCrispySlot);

            // The SAME Crunchy Parameter* at slot 15 in every
            // bank. Bank::RegisterParameters's duplicate-visible-name check
            // only looks within the span passed to a single call
            // (`Bank::RegisterParameters`, External/Sheaf/projects/synth/src/ParameterModulation.cpp), so
            // one call per bank registering this shared pointer never
            // collides with itself, and there is no Parameter->Bank
            // back-pointer anywhere to object to the same Parameter
            // appearing in six banks.
            std::array<synth::Parameter*, 1> crunchyArr{crunchy_};
            bank.RegisterParameters(crunchyArr, kFroggersCrunchySlot);

            banks_[bankIx] = &bank;
            crispy_[bankIx] = crispyParam;
            for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
                pageParameters_[bankIx][paramIx] = pageParams[paramIx];
            }
        }

        // The LooP page's bank, registered after every existing parameter so
        // their ids stay 0..90. All 16 knobs are yellow like Crunchy (R2).
        // Its Loop row reads "LOOP 1" (R30) and the rows below end in the
        // loop number with no space (R29). These parameters are outside
        // the fuego cascade: ApplyFuegoSeam() walks the six page banks only.
        {
            synth::Bank& bank = manager.CreateBank();
            bank.SetBankColor(FroggersCrunchyColor());
            slot_->SelectBank(&bank);
            static constexpr const char* kRowNames[dsp::kLoopColumns] = {"Loop", "Speed", "Crispy", "Pull"};
            static constexpr const char* kRowLabels[dsp::kLoopColumns] = {"LOOP ", "SPEED", "CRISPY", "PULL"};
            for (std::size_t slot = 0; slot < kFroggersSlotsPerBank; ++slot) {
                const std::size_t row = slot / dsp::kLoopColumns;
                const std::string number = std::to_string(slot % dsp::kLoopColumns + 1);
                const synth::ParameterId id = manager.RegisterParameter(*group_, synth::ParameterConfig{
                    .name = std::string("LooP ") + kRowNames[row] + " " + number,
                    .shortName = std::string(kRowLabels[row]) + number,
                    .defaultValue = dsp::kLoopRowDefaults[row],
                    .baseColor = FroggersCrunchyColor(),
                });
                loopParameters_[slot] = &manager.ParameterById(id);
            }
            bank.RegisterParameters(loopParameters_, /*offset=*/0);
            loopBank_ = &bank;
        }

        // Default active bank -- a starting
        // selection; the surface control that actually drives bank
        // selection lives in FroggersUiSurface.hpp.
        slot_->SelectBank(banks_[0]);

        // Scenes wired, two endpoints matching kNumScenes above.
        // Blend defaults to 0.0 (pure left/scene-0), matching
        // this class's own `SceneState::blend` default
        // (External/Sheaf/projects/synth/include/synth/ParameterModulation.hpp).
        manager.SetSceneEndpoints(0, 1);
    }

    // Drives every top-level parameter's per-sample scene-blend
    // interpolation and UI-display slew (the change reaches the
    // published ring state), plus the fuego seam
    // between the two group-wide phases -- mirroring Braid's
    // ProcessParameterPhase1() -> FilterParameterCaches() ->
    // ProcessParameterPhase2() (External/Sheaf/projects/synth/apps/braid-4/Braid4Core.hpp). Safe to call every
    // sample regardless of how many of the 15 modulation sources are
    // connected,
    // because UpdateModValues()/route processing are no-ops for unconnected
    // modulator slots.
    void ProcessSample(std::uint64_t sampleIndex) {
        group_->UpdateModValues();
        group_->ProcessSamplePhase1(sampleIndex);
        ApplyFuegoSeam();
        SmoothPageKnobs();
        group_->ProcessSamplePhase2();
    }

    // The hardware's own knob smoothing: a one-pole at 1000 Hz
    // (src/core/RuntimeParam.hpp), so a knob gets 63% of the way to a new value
    // in 0.16 ms at any rate. ProcessSample() applies it and passes knobs
    // through until this is called. ProcessEngineSample() needs none: Sheaf's
    // bridge already low-passes every knob on its way to the engine rate.
    void ConfigureKnobSmoothing(float sampleRate) {
        constexpr float kKnobSmoothingHz = 1000.0f;
        for (auto& bank : knobSmoothers_) {
            for (dsp::OnePoleLowPass& smoother : bank) smoother.SetAlphaFromNatFreq(kKnobSmoothingHz / sampleRate);
        }
        knobSmoothingConfigured_ = true;
        knobSmoothersStarted_ = false;
    }

    void ConfigureEngineRate() { rateSeparated_.Configure(*group_); }
    void ProcessEngineSample(std::uint64_t controlSample, std::size_t phase, bool advanceSources) {
        rateSeparated_.ProcessSample(*group_, controlSample, phase, [this] { ApplyFuegoSeam(); }, advanceSources);
    }
    const synth::RateSeparatedParameters& RateProcessing() const { return rateSeparated_; }

    synth::ParameterGroup& Group() { return *group_; }
    const synth::ParameterGroup& Group() const { return *group_; }
    synth::BankSlot& Slot() { return *slot_; }
    synth::Bank& BankAt(std::size_t bankIx) { return *banks_.at(bankIx); }
    synth::Bank& BankAt(FroggersBankId id) { return BankAt(static_cast<std::size_t>(id)); }
    synth::Parameter& PageParameter(std::size_t bankIx, std::size_t paramIx) {
        return *pageParameters_.at(bankIx).at(paramIx);
    }
    synth::Parameter& PageParameter(FroggersBankId bankId, std::size_t paramIx) {
        return PageParameter(static_cast<std::size_t>(bankId), paramIx);
    }
    synth::Parameter& Crispy(std::size_t bankIx) { return *crispy_.at(bankIx); }
    synth::Parameter& Crispy(FroggersBankId bankId) { return Crispy(static_cast<std::size_t>(bankId)); }
    synth::Parameter& Crunchy() { return *crunchy_; }
    // The LooP page's bank: slot = row * 4 + column (openspec/specs/
    // froggers-loop-page). It is not one of the six page banks.
    synth::Bank& LoopBank() { return *loopBank_; }
    synth::Parameter& LoopParameter(dsp::LoopRow row, std::size_t column) {
        return *loopParameters_.at(static_cast<std::size_t>(row) * dsp::kLoopColumns + column);
    }
    synth::Parameter& LoopParameterAtSlot(std::size_t slot) { return *loopParameters_.at(slot); }

private:
    synth::RateSeparatedParameters rateSeparated_;
    // The ONE fuego application
    // point -- called once per control frame (or by the single-rate ProcessSample API), between
    // group_->ProcessSamplePhase1() (which just wrote each parameter's raw,
    // modulated value into its cached-knob slot via ProcessLitePhase1's
    // `currentKnobValues_[v] = GetRaw(v)`) and group_->ProcessSamplePhase2()
    // (which slews UIDisplayCenter toward whatever the cache holds now).
    // Mirrors Braid's FilterParameterCaches() (External/Sheaf/projects/synth/apps/braid-4/Braid4Core.hpp): read
    // Parameter::CachedKnobValue(), transform, write back with
    // Parameter::ReplaceCachedKnobValue() -- so the fuegoized value is what
    // both a future DSP consumer and the UI-display slew inherit, with
    // no separate write path.
    //
    // Row identity: each parameter's 0-based slot
    // index within its 16-slot bank -- page params are rows 0-13, Crispy is
    // row kFroggersCrispySlot (14) in every bank. Crunchy is the shared
    // global control (not itself keyed to a "row" here).
    //
    // Voice index is always 0 -- this app's mono model (kNumVoices == 1).
    void ApplyFuegoSeam() {
        constexpr std::size_t kVoiceIx = 0;

        // Global
        // Crunchy receives NO fuego stage at all. It is the source of the
        // warp, and warping Crunchy by Crunchy is self-referential; the
        // cascade (the retired simulator's f236915^:sim/V2FuegoStack.hpp:9-23) only defines the treatment of
        // ordinary parameters (both stages) and of a Crispy control (global
        // stage only, src/core/Page.hpp:203-207) -- it says nothing about
        // Crunchy itself now that it is on the grid at slot 15. This
        // is an INFERENCE from the v2 Crispy-row precedent, not a traced
        // fact. Implemented as
        // specified: simply never call ReplaceCachedKnobValue() on
        // crunchy_ here, so its cached value stays exactly what
        // ProcessLitePhase1 already wrote (the raw, unwarped value).
        const float globalCrunchy = crunchy_->CachedKnobValue(kVoiceIx);

        for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
            synth::Parameter& crispy = *crispy_[bankIx];
            const float crispyPreFuego = crispy.CachedKnobValue(kVoiceIx);

            // A Crispy control receives ONLY the global stage --
            // it is itself Crunchy-warped before use as the per-bank
            // cascade key below (the retired simulator's f236915^:sim/V2FuegoStack.hpp:9-23's ApplyGlobal
            // call on crispyKnobPreFuego; v2 wiring proof at
            // src/core/Page.hpp:203-207). This is also exactly the value a
            // DSP/UI consumer of the Crispy parameter itself would read.
            const float crispyAfterCrunchy = synth_froggers::dsp::FuegoStack::ApplyGlobal(
                crispyPreFuego, globalCrunchy, static_cast<uint8_t>(kFroggersCrispySlot));
            crispy.ReplaceCachedKnobValue(kVoiceIx, crispyAfterCrunchy);

            // Ordinary (page) parameters get both stages -- global
            // Crunchy then this bank's Crispy -- via the full musical-row
            // cascade (the retired simulator's f236915^:sim/V2FuegoStack.hpp:14-23). Passing crispyPreFuego
            // (not crispyAfterCrunchy) matches ApplyMusicalRow's own
            // signature: it re-derives the Crunchy-warped Crispy value
            // internally from the pre-fuego knob, identically to the
            // crispy.ReplaceCachedKnobValue() call just above.
            for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
                synth::Parameter& param = *pageParameters_[bankIx][paramIx];
                const float raw = param.CachedKnobValue(kVoiceIx);
                const float fuegoized = synth_froggers::dsp::FuegoStack::ApplyMusicalRow(
                    raw, globalCrunchy, crispyPreFuego,
                    static_cast<uint8_t>(paramIx), static_cast<uint8_t>(kFroggersCrispySlot));
                param.ReplaceCachedKnobValue(kVoiceIx, fuegoized);
            }
        }
    }

    // Runs after Fuego, whose output jumps even where the knob itself moves
    // smoothly. The first sample is taken as it is, so nothing glides in.
    void SmoothPageKnobs() {
        if (!knobSmoothingConfigured_) return;
        constexpr std::size_t kVoiceIx = 0;
        // A one-pole can stop a rounding error short of its target (up to
        // 2e-6 at 192 kHz), and some knobs have an exact bypass at an end of
        // their travel.
        constexpr float kSettled = 1.0e-5f;
        for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
            for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
                synth::Parameter& param = *pageParameters_[bankIx][paramIx];
                dsp::OnePoleLowPass& smoother = knobSmoothers_[bankIx][paramIx];
                const float target = param.CachedKnobValue(kVoiceIx);
                if (!knobSmoothersStarted_ || std::fabs(smoother.Process(target) - target) < kSettled) {
                    smoother.output = target;
                }
                param.ReplaceCachedKnobValue(kVoiceIx, smoother.output);
            }
        }
        knobSmoothersStarted_ = true;
    }

    std::array<std::array<dsp::OnePoleLowPass, kFroggersParamsPerBank>, kFroggersPageCount> knobSmoothers_{};
    bool knobSmoothingConfigured_ = false;
    bool knobSmoothersStarted_ = false;

    synth::ParameterManager* manager_ = nullptr;
    synth::ParameterGroup* group_ = nullptr;
    synth::BankSlot* slot_ = nullptr;
    synth::Parameter* crunchy_ = nullptr;
    synth::Bank* loopBank_ = nullptr;
    std::array<synth::Parameter*, kFroggersSlotsPerBank> loopParameters_{};
    std::array<synth::Bank*, kFroggersPageCount> banks_{};
    std::array<synth::Parameter*, kFroggersPageCount> crispy_{};
    std::array<std::array<synth::Parameter*, kFroggersParamsPerBank>, kFroggersPageCount> pageParameters_{};
};

}  // namespace synth_froggers
