// FroggersModulationTests.cpp -- covers the modulation slate and drill-in:
// slate registration / depth materialization / drill-in level cap /
// external-audio inertness, disconnected sources never being randomized,
// randomize semantics, and the default patch.
//
// Most checks here use a bare synth::ParameterManager + FroggersParameterModel
// + FroggersModulationSlate directly (matching FroggersParameterModelTests.cpp's
// structural-check convention) -- no Engine/SynthRig needed: they are
// queryable through Bank/Parameter/ParameterGroup's own public API without
// real audio-thread block pumping. FroggersHeadlessTests.cpp already covers
// the FroggersApp::ProcessBlock/PrepareToPlay wiring end-to-end. Reset All's
// "matches a fresh launch after a real operator session" checks are the
// exception: those drive a real synth_froggers::FroggersApp through
// synth_rig::SynthRig and its actual FroggersUiSurface action routing (the
// same convention FroggersSurfaceTests.cpp uses throughout), since what they
// assert is the end-to-end result of presses, not one helper call in
// isolation.

#include "Froggers.hpp"
#include "FroggersModulation.hpp"
#include "FroggersParameters.hpp"
#include "FroggersUiSurface.hpp"
#include "support/SynthRig.hpp"

#include "synth/Json.hpp"
#include "synth/ParameterModulation.hpp"
#include "synth/PortableUI.hpp"

#ifdef JUCE_MAJOR_VERSION
#error "Froggers modulation tests must not see JUCE headers"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace synth_froggers;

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

#define REQUIRE_NEAR(actual, expected, tolerance)                                          \
    do {                                                                                    \
        const float actualValue = (actual);                                                \
        const float expectedValue = (expected);                                             \
        if (!(std::fabs(actualValue - expectedValue) <= (tolerance))) {                     \
            std::ostringstream oss;                                                         \
            oss << __FILE__ << ":" << __LINE__ << " requirement failed: " #actual " (="      \
                << actualValue << ") not within " << (tolerance) << " of " #expected " (="   \
                << expectedValue << ")";                                                     \
            throw std::runtime_error(oss.str());                                            \
        }                                                                                    \
    } while (false)

// Small fixture: manager + model + slate, ready to Step(). `extraDepthCapacity`
// lets a test deliberately shrink storage to exercise the CanAllocate()
// exhaustion / partial-randomize path, exercised indirectly here via the
// ceiling test below.
struct Fixture {
    synth::ParameterManager manager;
    FroggersParameterModel model;
    FroggersModulationSlate slate;

    explicit Fixture(std::size_t extraDepthCapacity = FroggersModulationSlate::kDepthParameterStorageCapacity) {
        model.Init(manager);
        slate.Init(model.Group(), extraDepthCapacity);
        slate.Prepare(48000.0);
    }

    // Connectedness is set directly via the standalone
    // SetExternalAudioConnected(bool) setter rather than derived from
    // `externalAudioSample` -- Step() itself keeps the two independent
    // (see Step()'s own comment: the sample is ignored entirely while
    // disconnected), so this fixture mirrors that split rather than
    // collapsing it. `externalAudioSample` defaults to 0.0f: every one of
    // this file's ~24 StepOnce(...) callers that does not pass one is
    // unaffected (0.0f normalizes to exactly the same 0.5f/0.0f pair those
    // callers already asserted before external audio was ever driven from
    // real input).
    void StepOnce(bool externalConnected = false, float externalAudioSample = 0.0f) {
        FroggersModulationSlate::VcoDrive drive{0.5f, 0.5f, 0.0f};
        slate.SetExternalAudioConnected(externalConnected);
        // Step() takes a trailing transportQuarterNotes parameter;
        // std::nullopt here reproduces this file's original behavior exactly
        // (no clock plan -> no tick -> no RandomShLane::Increment() call --
        // see StepClockDrivenLanes's own has_value() guard), since this file
        // is not about clock-driven advance at all (that is
        // FroggersMarblesClockTests.cpp).
        slate.Step(drive, drive, drive, std::nullopt, externalAudioSample);
    }
};

// Diego loses the requested depth law if amounts are sampled in knob space,
// or entropy is shared. Green: every finite script is consumed in order and
// independent long-double coordinates reach the existing public curve.
// What one Randomize All press reaches at the first level: the six pages'
// 84 parameters, then LooP's Speed, Crispy and Pull on four loops (R17 to
// R19 in openspec/changes/loop-page/proposal.md). LooP's 16 knob values are
// drawn after the pages' values.
constexpr std::size_t kRandomizedTargets = kFroggersPageCount * kFroggersParamsPerBank + 3 * dsp::kLoopColumns;
constexpr std::size_t kLoopKnobs = 4 * dsp::kLoopColumns;

struct RandomEvents {
    struct Event { char kind; std::size_t maximum; double value; };
    std::vector<Event> events;
    std::size_t cursor = 0;
    void Coin(float value) { events.push_back({'c', 0, value}); }
    void Index(std::size_t maximum, std::size_t value) { events.push_back({'i', maximum, double(value)}); }
    void Value(float value) { events.push_back({'v', 0, value}); }
    double Take(char kind, std::size_t maximum = 0) {
        REQUIRE_TRUE(cursor < events.size());
        const auto event = events[cursor++];
        REQUIRE_TRUE(event.kind == kind);
        REQUIRE_TRUE(event.maximum == maximum);
        REQUIRE_TRUE(kind != 'i' || event.value < maximum);
        return event.value;
    }
    void Bind(synth::ParameterManager& manager) {
        manager.SetRandomSource([this] { return float(Take('v')); },
            [this] { return float(Take('c')); },
            [this](std::size_t maximum) { return std::size_t(Take('i', maximum)); });
    }
    void Done() const { REQUIRE_TRUE(cursor == events.size()); }
    // Independent ticket oracle for the bounded two-sided geometric law.
    void Count(std::size_t minimum, std::size_t maximum, std::size_t desired) {
        const int mode = int(std::clamp(std::size_t{2}, minimum, maximum));
        const int radius = std::max(mode - int(minimum), int(maximum) - mode);
        std::size_t total = 0, ticket = 0;
        for (std::size_t c = minimum; c <= maximum; ++c) {
            const auto weight = std::size_t(std::ldexp(1.0, radius - std::abs(int(c) - mode)));
            if (c < desired) ticket += weight;
            total += weight;
        }
        Index(total, ticket);
    }
    void Target(std::size_t eligible, std::size_t minimum, std::size_t, std::size_t count,
                synth::ModulationTargetKind kind = synth::ModulationTargetKind::kBipolar) {
        if (eligible == 0) return;
        Count(std::min(minimum, eligible), eligible, count);
        for (std::size_t source = 0; source < count; ++source) {
            Index(eligible - source, eligible - source - 1);
            Depth(0, kind, 1);
            Depth(0, kind, 1);
        }
    }
    void PageAll(std::size_t face, std::size_t eligible, const std::vector<std::size_t>& counts,
                 std::size_t crispyCount = 0, std::size_t loopCrispyCount = 0) {
        Index(4, face);
        Count(0, kFroggersPageCount, crispyCount);
        for (std::size_t i = 0; i < crispyCount; ++i) Index(kFroggersPageCount - i, 0);
        Count(0, dsp::kLoopColumns, loopCrispyCount);
        for (std::size_t i = 0; i < loopCrispyCount; ++i) Index(dsp::kLoopColumns - i, 0);
        for (std::size_t bank = 0; bank < kFroggersPageCount; ++bank) {
            for (std::size_t slot = 0; slot < kFroggersParamsPerBank; ++slot) Value(0.3f);
            if (bank < crispyCount) Value(0.3f);
        }
        for (std::size_t slot = 0; slot < kLoopKnobs - dsp::kLoopColumns + loopCrispyCount; ++slot) Value(0.3f);
        const std::size_t selected = std::count_if(counts.begin(), counts.end(), [](auto c) { return c > 0; });
        // Counts are specified in target-pick order; zeroes are unselected.
        constexpr std::size_t kOutcomes = kRandomizedTargets + 1;
        const std::size_t within = 4 * selected >= face * kOutcomes ? 4 * selected - face * kOutcomes : 0;
        REQUIRE_TRUE(within < kOutcomes && (face * kOutcomes + within) / 4 == selected);
        Index(kOutcomes, within);
        std::size_t picked = 0;
        for (auto count : counts) {
            if (count == 0) continue;
            Index(kRandomizedTargets - picked++, 0);
            Target(eligible, 1, 0, count);
        }
        Index(std::size_t{1} << 32, (std::size_t{1} << 32) - 1);
    }

    void Depth(std::size_t exponent, synth::ModulationTargetKind kind, std::size_t sign) {
        for (std::size_t i = 0; i < exponent; ++i) Coin(0.9f);
        Coin(0.1f);
        if (kind == synth::ModulationTargetKind::kBipolar) Index(2, sign);
    }
};

float ReferenceDepthInput(std::size_t exponent, synth::ModulationTargetKind kind, std::size_t sign) {
    const long double magnitude = std::ldexp(1.0L, -int(exponent));
    const long double base = synth::kModulationDepthTargetBase;
    const long double a = std::log1p((base - 1) * magnitude) / std::log(base);
    return float(kind == synth::ModulationTargetKind::kBipolar
        ? (1 + (sign == 0 ? -a : a)) / 2 : a);
}

void RequireFloatNeighbor(float actual, float expected) {
    if (!(actual >= std::nextafter(expected, -INFINITY) && actual <= std::nextafter(expected, INFINITY))) {
        std::ostringstream message;
        message.precision(12);
        message << "float-neighbor actual=" << actual << " expected=" << expected;
        throw std::runtime_error(message.str());
    }
}

// Fresh scratch runtime data paths per test, mirroring
// FroggersSurfaceTests.cpp's own UseScratchRuntimeDataPaths -- only used by
// this file's SynthRig-based Reset All checks, below.
synth::RuntimeDataPaths UseScratchRuntimeDataPaths(const char* testName) {
    const std::filesystem::path dataRoot =
        std::filesystem::temp_directory_path() / "froggers-modulation-tests" / testName;
    std::filesystem::remove_all(dataRoot);
    synth::RuntimeDataPaths paths = synth::RuntimeDataPaths::FromDataRoot(dataRoot);
    std::filesystem::create_directories(paths.patchesRoot);
    return paths;
}

void ForEachTopLevelParameter(FroggersParameterModel& model, const std::function<void(synth::Parameter&)>& fn) {
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        const auto bankId = static_cast<FroggersBankId>(bankIx);
        for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
            fn(model.PageParameter(bankId, paramIx));
        }
        fn(model.Crispy(bankId));
    }
    fn(model.Crunchy());
}

// ============================================================================
// 15 sources registered, in order, BY IDENTITY
// ============================================================================

TEST_CASE(slate_registers_fifteen_sources_in_the_expected_order_by_name) {
    Fixture fx;
    const std::array<const char*, 15> expectedNames{
        "Random S&H 1", "Random S&H 2", "Random S&H 3", "Random S&H 4", "Random S&H 5", "Random S&H 6",
        "VCO1 Audio", "VCO2 Audio", "VCO3 Audio",
        "VCO1 EF", "VCO2 EF", "VCO3 EF",
        "Noise",
        "External Audio", "External Audio EF",
    };
    for (std::size_t i = 0; i < expectedNames.size(); ++i) {
        REQUIRE_TRUE(fx.slate.Metadata(i).name == expectedNames[i]);
    }
    // All 15 names distinct -- catches a copy-paste bug that silently
    // overwrote one slot's metadata with another's (SetModulationSource
    // bounds-checks only, so order is load-bearing).
    for (std::size_t i = 0; i < expectedNames.size(); ++i) {
        for (std::size_t j = i + 1; j < expectedNames.size(); ++j) {
            REQUIRE_TRUE(fx.slate.Metadata(i).name != fx.slate.Metadata(j).name);
        }
    }
}

// Audio identity: change only VCO1's drive and compare against a lockstep
// reference with unchanged drives. Natural phase advance is shared by both;
// only the requested pitch change may separate VCO1's audio source. Sibling
// audio sources must remain exactly equal to their same-time references.
TEST_CASE(vco_audio_and_ef_sources_are_wired_to_the_correct_identity_not_just_present) {
    Fixture fx, reference;
    FroggersModulationSlate::VcoDrive silent{0.5f, 0.5f, 0.0f};  // neutral drive, no PM
    FroggersModulationSlate::VcoDrive driven{0.9f, 0.5f, 0.0f};  // a different, higher pitch

    // Advance beyond the FIR startup transient before comparing changed
    // drives. SourceValue is cached; refresh both caches after every Step.
    for (int i = 0; i < synth_froggers::dsp::HalfbandDecimator2x::kTaps; ++i) {
        fx.slate.Step(silent, silent, silent, std::nullopt);
        reference.slate.Step(silent, silent, silent, std::nullopt);
        fx.model.Group().UpdateModValues();
        reference.model.Group().UpdateModValues();
    }
    const float base7 = fx.slate.SourceValue(kModSlotVco2Audio);
    const float base8 = fx.slate.SourceValue(kModSlotVco3Audio);

    bool vco1Moved = false;
    for (int i = 0; i < synth_froggers::dsp::HalfbandDecimator2x::kTaps; ++i) {
        fx.slate.Step(driven, silent, silent, std::nullopt);
        reference.slate.Step(silent, silent, silent, std::nullopt);
        fx.model.Group().UpdateModValues();
        reference.model.Group().UpdateModValues();
        if (std::fabs(fx.slate.SourceValue(kModSlotVco1Audio) -
                      reference.slate.SourceValue(kModSlotVco1Audio)) > 0.02f) {
            vco1Moved = true;
        }
        REQUIRE_TRUE(fx.slate.SourceValue(kModSlotVco2Audio) == reference.slate.SourceValue(kModSlotVco2Audio));
        REQUIRE_TRUE(fx.slate.SourceValue(kModSlotVco3Audio) == reference.slate.SourceValue(kModSlotVco3Audio));
    }
    REQUIRE_TRUE(vco1Moved);
    REQUIRE_TRUE(base7 >= 0.0f && base7 <= 1.0f);
    REQUIRE_TRUE(base8 >= 0.0f && base8 <= 1.0f);
}

// The VCO audio sources play each VCO in its own pitch range (froggers-vco-topology): at full knob
// travel, VCO1 at 1760 Hz, VCO2 at 880 Hz and VCO3 at 440 Hz, the same as the VCOs you hear. Counted
// as rising crossings of the source's 0.5 centre over one second of a sine.
TEST_CASE(vco_audio_sources_play_each_vco_in_its_own_range) {
    Fixture fx;
    const FroggersModulationSlate::VcoDrive top{1.0f, 0.0f, 0.0f};
    int crossings[3] = {0, 0, 0};
    float previous[3] = {0.5f, 0.5f, 0.5f};
    const std::size_t slots[3] = {kModSlotVco1Audio, kModSlotVco2Audio, kModSlotVco3Audio};
    for (int i = 0; i < 48000; ++i) {
        fx.slate.Step(top, top, top, std::nullopt);
        fx.model.Group().UpdateModValues();
        for (int v = 0; v < 3; ++v) {
            const float now = fx.slate.SourceValue(slots[v]);
            crossings[v] += previous[v] < 0.5f && now >= 0.5f;
            previous[v] = now;
        }
    }
    std::printf("  VCO audio sources at full travel: %d / %d / %d crossings per second\n",
                crossings[0], crossings[1], crossings[2]);
    // Within 1 %: the count picks up a few extra crossings from the decimator's ripple.
    REQUIRE_TRUE(std::abs(crossings[0] - 1760) <= 18);
    REQUIRE_TRUE(std::abs(crossings[1] - 880) <= 9);
    REQUIRE_TRUE(std::abs(crossings[2] - 440) <= 5);
}

// ============================================================================
// attenuverter rest-point registration: the four envelope-follower sources
// (S1.1's `restsAtZero` field, read by the Sheaf `kAttenuverter` law) rest at
// their own floor, 0.0f, not the other eleven sources' 0.5f neutral --
// registered here (RegisterSources()) rather than branched on a source index
// inside Sheaf, per spm-93.
// ============================================================================

TEST_CASE(envelope_follower_sources_are_registered_as_resting_at_zero) {
    Fixture fx;
    REQUIRE_TRUE(fx.slate.Metadata(kModSlotVco1Ef).restsAtZero);
    REQUIRE_TRUE(fx.slate.Metadata(kModSlotVco2Ef).restsAtZero);
    REQUIRE_TRUE(fx.slate.Metadata(kModSlotVco3Ef).restsAtZero);
    REQUIRE_TRUE(fx.slate.Metadata(kModSlotExternalAudioEf).restsAtZero);

    // Every other slot -- including kModSlotVco1Audio -- keeps S1.1's
    // default, restsAtZero == false.
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        if (modIx == kModSlotVco1Ef || modIx == kModSlotVco2Ef || modIx == kModSlotVco3Ef ||
            modIx == kModSlotExternalAudioEf) {
            continue;
        }
        REQUIRE_TRUE(!fx.slate.Metadata(modIx).restsAtZero);
    }
}

// A resting envelope-follower source (its own floor, 0.0f -- driven here via
// the External Audio EF slot held CONNECTED with an exactly-silent (0.0f
// bipolar) sample: the follower's own level starts at 0.0f and a 0.0f target
// never moves it, so it stays pinned at its own floor from sample one, while
// staying CONNECTED so its depth cell actually materializes -- a
// DISCONNECTED source's ModulationDepthParameter is always null, per
// external_audio_cells_present_and_inert_with_no_input above, so that route
// to "silence" cannot be used to assign a depth in the first place) must
// contribute nothing to the resolved value at FULL depth, for more than one
// commanded center -- proving the attenuverter law's `restPoint == 0.0`
// route, not merely a coincidence at one center value.
TEST_CASE(a_resting_envelope_follower_source_contributes_nothing_regardless_of_depth) {
    Fixture fx;
    for (int i = 0; i < 8; ++i) {
        fx.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/0.0f);
    }
    fx.model.Group().UpdateModValues();
    REQUIRE_TRUE(fx.slate.SourceValue(kModSlotExternalAudioEf) == 0.0f);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    synth::Parameter& target = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    drillIn.PressEncoder(0);
    synth::Parameter* depth = target.ModulationDepthParameter(kModSlotExternalAudioEf);
    REQUIRE_TRUE(depth != nullptr);
    for (const synth::SceneState& pole : detail::kScenePoles) {
        depth->SceneCenter(pole.leftScene) = 1.0f;  // full-positive: raw depth == +1.0
    }

    for (const float center : {0.25f, 0.75f}) {
        for (const synth::SceneState& pole : detail::kScenePoles) {
            target.HandleSetAbsolute(pole, center);
        }
        fx.manager.ComputeAllParameters();
        REQUIRE_NEAR(target.GetRaw(0), center, 1e-5f);
    }
}

// The same source (External Audio EF), now driven to its own maximum by a
// sustained full-scale (|1.0|) bipolar sample held for enough samples that
// the follower's exponential attack (~10ms time constant,
// SingleEnvelopeFollower::SetSampleRate) saturates its [0,1] level to 1.0f
// within float32 precision, must push the resolved value up by HALF the
// applied depth, not the whole depth -- Finding A's own defect read the
// full +1.0 here instead, with the halving absent.
TEST_CASE(a_fully_driven_envelope_follower_source_pushes_up_by_half_the_depth_not_the_whole_depth) {
    Fixture fx;
    for (int i = 0; i < 20000; ++i) {
        fx.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/1.0f);
    }
    fx.model.Group().UpdateModValues();
    // The float32 attack recurrence (level += (target - level) * coeff)
    // plateaus once the remaining increment falls below the accumulator's
    // own representable resolution near 1.0 -- measured empirically at
    // 0.999986 after 20000 samples, not the unreachable exact 1.0 a real
    // number would give; 2e-4 gives ample margin above that measured
    // plateau while still requiring genuine saturation, not a partial rise.
    REQUIRE_NEAR(fx.slate.SourceValue(kModSlotExternalAudioEf), 1.0f, 2e-4f);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    synth::Parameter& target = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    drillIn.PressEncoder(0);
    synth::Parameter* depth = target.ModulationDepthParameter(kModSlotExternalAudioEf);
    REQUIRE_TRUE(depth != nullptr);
    for (const synth::SceneState& pole : detail::kScenePoles) {
        depth->SceneCenter(pole.leftScene) = 1.0f;  // full-positive: raw depth == +1.0
    }

    constexpr float kCenter = 0.2f;  // away from the range's own 1.0 ceiling.
    for (const synth::SceneState& pole : detail::kScenePoles) {
        target.HandleSetAbsolute(pole, kCenter);
    }
    fx.manager.ComputeAllParameters();
    REQUIRE_NEAR(target.GetRaw(0), kCenter + 0.5f, 1e-4f);
}

// ============================================================================
// drill-in level cap and depth materialization
// ============================================================================

TEST_CASE(depth_cells_materialize_on_level_one_open_for_connected_sources) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);  // all 15 sources connected now

    synth::Parameter& target = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    REQUIRE_TRUE(target.ModulationDepthParameter(0) == nullptr);  // nothing materialized yet

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(0);  // open Reverb param 0's L1 view
    REQUIRE_TRUE(drillIn.Level() == 1);

    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        REQUIRE_TRUE(target.ModulationDepthParameter(modIx) != nullptr);
    }
}

// This test pins "fourth level refused," not "third": kMaxDrillLevel moved
// from 2 to 3, so the exact press sequence this test used to pin at level 2
// now legitimately succeeds and reaches level 3 (see
// drill_in_reaches_level_three_with_genuinely_open_views_then_back_unwinds_one_level_at_a_time).
// The cap-refusal behavior itself is unchanged -- only the depth it applies
// at moved by exactly the same one level the cap itself moved by -- so this
// keeps pinning "one press past the cap is refused" at the new boundary.
TEST_CASE(fourth_level_drill_in_is_refused) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(0);  // -> level 1
    REQUIRE_TRUE(drillIn.Level() == 1);
    drillIn.PressEncoder(static_cast<synth::PhysicalEncoderId>(kModSlotVco1Audio));  // -> level 2
    REQUIRE_TRUE(drillIn.Level() == 2);
    drillIn.PressEncoder(static_cast<synth::PhysicalEncoderId>(kModSlotVco2Audio));  // -> level 3
    REQUIRE_TRUE(drillIn.Level() == 3);

    synth::Parameter* levelThreeSelected = drillIn.BankRef().SelectedParameter();
    drillIn.PressEncoder(static_cast<synth::PhysicalEncoderId>(kModSlotVco3Audio));  // would-be level 4: refused
    REQUIRE_TRUE(drillIn.Level() == 3);
    REQUIRE_TRUE(drillIn.BankRef().SelectedParameter() == levelThreeSelected);  // selection unchanged
}

TEST_CASE(back_exits_to_parameter_grid_from_level_one) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));

    drillIn.PressEncoder(0);
    REQUIRE_TRUE(drillIn.Level() == 1);
    drillIn.Back();
    REQUIRE_TRUE(drillIn.Level() == 0);
    REQUIRE_TRUE(!drillIn.BankRef().ShowingModulation());
}

// From level 2, Back() must step to level 1 (the level-1 parameter's own
// modulation-source view), landing on the SAME parameter that was open
// before the level-2 press, not a full exit to the parameter grid. A second
// Back() from that level-1 state still goes all the way to level 0 (level
// 1's Back is unchanged).
TEST_CASE(back_from_level_two_returns_to_the_same_level_one_parameter_then_back_again_exits_to_grid) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));

    drillIn.PressEncoder(0);  // -> level 1, Reverb param 0
    REQUIRE_TRUE(drillIn.Level() == 1);
    synth::Parameter* const levelOneParam = drillIn.BankRef().SelectedParameter();
    REQUIRE_TRUE(levelOneParam != nullptr);

    drillIn.PressEncoder(static_cast<synth::PhysicalEncoderId>(kModSlotVco1Audio));  // -> level 2
    REQUIRE_TRUE(drillIn.Level() == 2);

    drillIn.Back();
    REQUIRE_TRUE(drillIn.Level() == 1);
    // Identity check, not just "some" level-1 parameter: the exact same
    // Parameter* that was selected before the level-2 press.
    REQUIRE_TRUE(drillIn.BankRef().SelectedParameter() == levelOneParam);

    drillIn.Back();
    REQUIRE_TRUE(drillIn.Level() == 0);
    REQUIRE_TRUE(!drillIn.BankRef().ShowingModulation());
}

// kMaxDrillLevel is 3. Bank::OpenModulationView returns early WITHOUT
// opening the view when parameter storage is short, so a naive Level()-only
// check would pass even on a silent no-op. This test therefore checks
// BankRef().ShowingModulation() at every step of the descent, not just the
// level counter, then walks Back() down one level at a time, and confirms
// one press past the cap is refused (see fourth_level_drill_in_is_refused
// above). The peak materialized-depth-parameter count is recorded as a
// reported observation only, never as a pass condition.
TEST_CASE(drill_in_reaches_level_three_with_genuinely_open_views_then_back_unwinds_one_level_at_a_time) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    REQUIRE_TRUE(drillIn.Level() == 0);

    drillIn.PressEncoder(0);  // -> level 1, Reverb param 0
    REQUIRE_TRUE(drillIn.Level() == 1);
    REQUIRE_TRUE(drillIn.BankRef().ShowingModulation());
    synth::Parameter* const levelOneParam = drillIn.BankRef().SelectedParameter();
    REQUIRE_TRUE(levelOneParam != nullptr);

    drillIn.PressEncoder(static_cast<synth::PhysicalEncoderId>(kModSlotVco1Audio));  // -> level 2
    REQUIRE_TRUE(drillIn.Level() == 2);
    REQUIRE_TRUE(drillIn.BankRef().ShowingModulation());
    synth::Parameter* const levelTwoParam = drillIn.BankRef().SelectedParameter();
    REQUIRE_TRUE(levelTwoParam != nullptr);

    drillIn.PressEncoder(static_cast<synth::PhysicalEncoderId>(kModSlotVco2Audio));  // -> level 3
    REQUIRE_TRUE(drillIn.Level() == 3);
    REQUIRE_TRUE(drillIn.BankRef().ShowingModulation());
    synth::Parameter* const levelThreeParam = drillIn.BankRef().SelectedParameter();
    REQUIRE_TRUE(levelThreeParam != nullptr);

    auto countMaterialized = [](synth::Parameter& parameter) {
        std::size_t count = 0;
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            if (parameter.ModulationDepthParameter(modIx) != nullptr) {
                ++count;
            }
        }
        return count;
    };
    const std::size_t peakMaterialized = countMaterialized(*levelOneParam) + countMaterialized(*levelTwoParam) +
                                          countMaterialized(*levelThreeParam);
    std::cout << "[OBSERVED] peak materialized depth parameters across a level-3 descent: " << peakMaterialized
              << "\n";

    // The cap is now 3: a press at level 3 that is not the Target/Back cell
    // must be refused exactly the way a press at the old level-2 cap used to
    // be refused.
    drillIn.PressEncoder(static_cast<synth::PhysicalEncoderId>(kModSlotVco3Audio));  // would-be level 4: refused
    REQUIRE_TRUE(drillIn.Level() == 3);
    REQUIRE_TRUE(drillIn.BankRef().SelectedParameter() == levelThreeParam);

    // Back() from here on is checked by Level() only (as specified), not by
    // SelectedParameter() identity: Deselect() (which Back() calls) ends
    // with CollectNeutralLocalParameters(), which reclaims any depth
    // parameter still at its neutral default -- true here, since this test
    // only navigates and never writes a value. levelTwoParam/levelThreeParam
    // can therefore be pruned by the very first Back() below and a
    // DIFFERENT depth parameter re-materialized at the same cell on replay;
    // Back()'s job is to restore the LEVEL, not to guarantee pointer
    // identity for a never-written depth parameter across that prune cycle.
    // (levelOneParam is exempt from this -- it is a fixed top-level page
    // parameter, never pruned -- see the sibling back_from_level_two_*
    // test's own identity check for that already-covered case.)
    drillIn.Back();
    REQUIRE_TRUE(drillIn.Level() == 2);

    drillIn.Back();
    REQUIRE_TRUE(drillIn.Level() == 1);

    drillIn.Back();
    REQUIRE_TRUE(drillIn.Level() == 0);
    REQUIRE_TRUE(!drillIn.BankRef().ShowingModulation());
}

// ============================================================================
// external audio: present but inert with no input
// ============================================================================

TEST_CASE(external_audio_cells_present_and_inert_with_no_input) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/false);
    REQUIRE_TRUE(!fx.slate.Metadata(kModSlotExternalAudio).connected);
    REQUIRE_TRUE(!fx.slate.Metadata(kModSlotExternalAudioEf).connected);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    synth::Parameter& target = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    drillIn.PressEncoder(0);  // open L1 view -- slate stays 15 cells regardless of cabling
    // The external-audio cells are still PUSHED (present) at their fixed
    // positions (13, 14) but with a null parameter (inert / disconnected
    // encoder rendering), per `Bank::OpenModulationView`,
    // External/Sheaf/projects/synth/src/ParameterModulation.cpp.
    REQUIRE_TRUE(target.ModulationDepthParameter(kModSlotExternalAudio) == nullptr);
    REQUIRE_TRUE(target.ModulationDepthParameter(kModSlotExternalAudioEf) == nullptr);
    // Every OTHER (connected) source still materializes normally -- the
    // slate never changes size or shifts positions because of cabling.
    for (std::size_t modIx = 0; modIx < kModSlotExternalAudio; ++modIx) {
        REQUIRE_TRUE(target.ModulationDepthParameter(modIx) != nullptr);
    }
    drillIn.Back();

    // Positive control: flip an input on and watch the SAME two kinds of
    // assertion -- the metadata bit, AND the surface-level depth cell a
    // real operator press would see -- go the other way in this same
    // fixture, same run, not just a flipped internal bool.
    fx.StepOnce(/*externalConnected=*/true);
    REQUIRE_TRUE(fx.slate.Metadata(kModSlotExternalAudio).connected);
    REQUIRE_TRUE(fx.slate.Metadata(kModSlotExternalAudioEf).connected);
    drillIn.PressEncoder(0);  // re-open the identical view now that both slots are connected
    REQUIRE_TRUE(target.ModulationDepthParameter(kModSlotExternalAudio) != nullptr);
    REQUIRE_TRUE(target.ModulationDepthParameter(kModSlotExternalAudioEf) != nullptr);
}

// The metadata flag and the depth cell's mere existence (both proven above)
// are not proof that modulation actually reaches a destination: a connected
// source with a materialized but unread depth would look identical on both
// counts. This proves the source's VALUE flows through, with exact numbers
// under the attenuverter law rather than a loose swing: pinning the
// destination's own commanded center to a known quantity (0.2, away from
// both the external-audio source's own value here, 0.9, and the range's own
// floor/ceiling), then attaching one full-depth route, must move the
// resolved value to exactly `center + depth * (source - 0.5)`
// (`TargetCenterScale` stays fixed at `1` under
// `kAttenuverter` -- `Parameter::ComputeAtDepth`,
// External/Sheaf/projects/synth/src/ParameterModulation.cpp -- for this
// route's own rest point, `0.5`, since External Audio is not one of the
// four `restsAtZero` sources). A full-negative depth inverts which way the
// source pushes and, at this center and source value, its own unclamped sum
// falls below the parameter's range floor -- doubling as coverage of the
// ruled "the sum is clamped to the parameter's own range" clause. The
// destination is pinned explicitly (`HandleSetAbsolute`) so both cases read
// against a known, non-neutral quantity rather than whatever an unexamined
// default happens to be. `GetRaw(0)` reads the resolved quantity through
// `currentCenter_`/`CurrentDepthSlots`, which
// `ParameterManager::ComputeAllParameters()`'s `SnapCurrentToTarget()` call
// keeps equal to the target ones
// (External/Sheaf/projects/synth/src/ParameterModulation.cpp) -- the same
// convergence AttachFullPositiveAudioRateModulation's own comment relies on
// for the depth parameter's `GetRaw()`.
TEST_CASE(connected_external_audio_modulation_reaches_a_destination_end_to_end) {
    Fixture fx;
    // 0.8f bipolar normalizes to (0.8 + 1) / 2 = 0.9 -- moves the
    // external-audio source's normalized value off its "no signal" 0.5.
    fx.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/0.8f);
    fx.model.Group().UpdateModValues();

    synth::Parameter& target = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    for (const synth::SceneState& pole : detail::kScenePoles) {
        target.HandleSetAbsolute(pole, 0.2f);
    }
    fx.manager.ComputeAllParameters();
    const float unmodulated = target.GetRaw(0);
    REQUIRE_NEAR(unmodulated, 0.2f, 1e-5f);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(0);
    synth::Parameter* depth = target.ModulationDepthParameter(kModSlotExternalAudio);
    REQUIRE_TRUE(depth != nullptr);

    // Full-positive depth (SceneCenter == 1.0 -> signed depth == +1.0, an
    // exact anchor of ModulationDepthTargetFromKnob's curve).
    for (const synth::SceneState& pole : detail::kScenePoles) {
        depth->SceneCenter(pole.leftScene) = 1.0f;
    }
    fx.manager.ComputeAllParameters();
    const float modulatedPositive = target.GetRaw(0);
    REQUIRE_NEAR(modulatedPositive, 0.6f, 1e-4f);  // 0.2 - 0.5*1.0 + 1.0*0.9 == 0.6

    // Full-negative depth (SceneCenter == 0.0 -> signed depth == -1.0).
    for (const synth::SceneState& pole : detail::kScenePoles) {
        depth->SceneCenter(pole.leftScene) = 0.0f;
    }
    fx.manager.ComputeAllParameters();
    const float modulatedNegative = target.GetRaw(0);
    // 0.2 - 0.5*(-1.0) + (-1.0)*0.9 == -0.2, clamped to the range floor.
    REQUIRE_NEAR(modulatedNegative, 0.0f, 1e-4f);
}

// Two distinct, simultaneously-active routes on the same parameter -- route
// A (External Audio, restsAtZero == false, instant and exactly controllable
// via the sample argument) and route B (its own EF, restsAtZero == true,
// smoothed). Both derive from the same `externalAudioSample`, but route A
// always reads the CURRENT sample while route B keeps rising toward it
// sample by sample -- so holding the sample constant gives two genuinely
// different route-B readings with route A's own source provably unmoved (it
// depends only on the current sample, which never changes within each half
// of this test).
TEST_CASE(attenuverter_two_sources_swing_independently_and_clamp) {
    // -- (a) swings add independently: route A's own contribution stays
    // fixed while route B's own (still-rising) source is read twice, and
    // each reading's resolved value matches the law exactly with NO cross
    // term -- proving a change to route B's source does not move route A's
    // own contribution. --
    Fixture fx;
    synth::Parameter& target = fx.model.PageParameter(FroggersBankId::Reverb, 1);
    constexpr float kIndependenceCenter = 0.5f;
    for (const synth::SceneState& pole : detail::kScenePoles) {
        target.HandleSetAbsolute(pole, kIndependenceCenter);
    }
    for (int i = 0; i < 50; ++i) {
        fx.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/0.6f);
    }
    fx.model.Group().UpdateModValues();
    const float sourceA = fx.slate.SourceValue(kModSlotExternalAudio);
    REQUIRE_NEAR(sourceA, 0.8f, 1e-6f);  // NormalizeBipolarToUnit(0.6) == 0.8, exact.
    const float sourceB1 = fx.slate.SourceValue(kModSlotExternalAudioEf);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(1);
    synth::Parameter* depthA = target.ModulationDepthParameter(kModSlotExternalAudio);
    synth::Parameter* depthB = target.ModulationDepthParameter(kModSlotExternalAudioEf);
    REQUIRE_TRUE(depthA != nullptr);
    REQUIRE_TRUE(depthB != nullptr);
    for (const synth::SceneState& pole : detail::kScenePoles) {
        depthA->SceneCenter(pole.leftScene) = 1.0f;  // raw depth == +1.0
        depthB->SceneCenter(pole.leftScene) = 1.0f;  // raw depth == +1.0
    }
    fx.manager.ComputeAllParameters();
    const float resolved1 = target.GetRaw(0);
    // restsAtZero == false: signal == 2*sourceA - 1 (contribution == sourceA - 0.5); fixed for the rest of this test.
    const float contributionA = 1.0f * (sourceA - 0.5f);
    // restsAtZero == true: signal == sourceB1 directly (no -0.5 shift).
    REQUIRE_NEAR(resolved1, kIndependenceCenter + contributionA + 1.0f * sourceB1 * 0.5f, 1e-4f);

    for (int i = 0; i < 50; ++i) {
        fx.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/0.6f);  // same sample: route A untouched.
    }
    fx.model.Group().UpdateModValues();
    fx.manager.ComputeAllParameters();
    const float sourceB2 = fx.slate.SourceValue(kModSlotExternalAudioEf);
    REQUIRE_TRUE(sourceB2 > sourceB1);  // positive control: route B's own source kept rising.
    REQUIRE_NEAR(fx.slate.SourceValue(kModSlotExternalAudio), sourceA, 1e-6f);  // route A's own source untouched.
    const float resolved2 = target.GetRaw(0);
    REQUIRE_NEAR(resolved2, kIndependenceCenter + contributionA + 1.0f * sourceB2 * 0.5f, 1e-4f);

    // -- (b) the combined sum clamps to the range boundary rather than
    // renormalizing: a FRESH fixture (so route B's own EF starts from its
    // own floor, 0.0, rather than carrying over (a)'s state) at a moderate
    // center with BOTH routes at full depth and route A pinned to its own
    // maximum. Route A's own contribution (0.5, its own maximum) plus this
    // center alone (1.0) does not yet reach the range's own ceiling; route
    // B, still mid-rise (checked below, not yet saturated), supplies the
    // rest, so the clamp is driven by the COMBINED routes, not by either
    // route alone already at its own ceiling. --
    Fixture fx2;
    synth::Parameter& target2 = fx2.model.PageParameter(FroggersBankId::Reverb, 1);
    constexpr float kClampingCenter = 0.5f;
    for (const synth::SceneState& pole : detail::kScenePoles) {
        target2.HandleSetAbsolute(pole, kClampingCenter);
    }
    for (int i = 0; i < 100; ++i) {
        fx2.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/1.0f);
    }
    fx2.model.Group().UpdateModValues();
    REQUIRE_NEAR(fx2.slate.SourceValue(kModSlotExternalAudio), 1.0f, 1e-6f);
    const float sourceB3 = fx2.slate.SourceValue(kModSlotExternalAudioEf);
    REQUIRE_TRUE(sourceB3 > 0.05f && sourceB3 < 0.5f);  // mid-rise, not saturated.

    FroggersModulationDrillIn drillIn2(fx2.model.BankAt(FroggersBankId::Reverb));
    drillIn2.PressEncoder(1);
    synth::Parameter* depthA2 = target2.ModulationDepthParameter(kModSlotExternalAudio);
    synth::Parameter* depthB2 = target2.ModulationDepthParameter(kModSlotExternalAudioEf);
    REQUIRE_TRUE(depthA2 != nullptr);
    REQUIRE_TRUE(depthB2 != nullptr);
    for (const synth::SceneState& pole : detail::kScenePoles) {
        depthA2->SceneCenter(pole.leftScene) = 1.0f;
        depthB2->SceneCenter(pole.leftScene) = 1.0f;
    }
    fx2.manager.ComputeAllParameters();
    const float resolvedClamped = target2.GetRaw(0);
    REQUIRE_NEAR(resolvedClamped, 1.0f, 1e-5f);
}

TEST_CASE(crispy_and_crunchy_are_registered_as_one_way_amount_targets) {
    Fixture fx;
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        const auto bankId = static_cast<FroggersBankId>(bankIx);
        REQUIRE_TRUE(fx.model.Crispy(bankId).TargetKind() == synth::ModulationTargetKind::kOneWayAmount);
        for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
            REQUIRE_TRUE(fx.model.PageParameter(bankId, paramIx).TargetKind() ==
                         synth::ModulationTargetKind::kBipolar);
        }
    }
    REQUIRE_TRUE(fx.model.Crunchy().TargetKind() == synth::ModulationTargetKind::kOneWayAmount);
}

TEST_CASE(crispy_depth_crossfades_toward_the_source_and_the_floor_disables_it) {
    Fixture fx;
    synth::Parameter& crispy = fx.model.Crispy(FroggersBankId::Reverb);
    for (const synth::SceneState& pole : detail::kScenePoles) {
        crispy.HandleSetAbsolute(pole, 0.1f);
    }
    fx.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/0.6f);
    fx.model.Group().UpdateModValues();
    REQUIRE_NEAR(fx.slate.SourceValue(kModSlotExternalAudio), 0.8f, 1e-6f);  // NormalizeBipolarToUnit(0.6) == 0.8.

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(kFroggersCrispySlot);
    synth::Parameter* depth = crispy.ModulationDepthParameter(kModSlotExternalAudio);
    REQUIRE_TRUE(depth != nullptr);
    for (const synth::SceneState& pole : detail::kScenePoles) {
        depth->SceneCenter(pole.leftScene) = 1.0f;  // one-way raw depth == 1.0 (full)
    }
    fx.manager.ComputeAllParameters();
    // Full depth (W == 1.0) crossfades the knob out entirely: the result is
    // the source's own stored value, 0.8, not 0.1 + 1.0*0.8 == 0.9 (the
    // add-only law) and not 0.4 (a real attenuverter target at this depth).
    REQUIRE_NEAR(crispy.GetRaw(0), 0.8f, 1e-4f);

    // The SAME depth cell, driven with HandleSetAbsolute(scene, 0.1f) -- an
    // attempt to set it into what was, before this change, the negative
    // half -- lands its own stored raw value at exactly 0.5 (S1.5's own
    // floor, not 0.1), and Crispy's own resolved value reads back
    // UNCHANGED at 0.1 (off, not a subtracted value), with the route still
    // assigned.
    for (const synth::SceneState& pole : detail::kScenePoles) {
        depth->HandleSetAbsolute(pole, 0.1f);
    }
    for (const synth::SceneState& pole : detail::kScenePoles) {
        REQUIRE_NEAR(depth->SceneCenter(pole.leftScene), 0.5f, 1e-4f);
    }
    fx.manager.ComputeAllParameters();
    REQUIRE_NEAR(crispy.GetRaw(0), 0.1f, 1e-4f);
    REQUIRE_TRUE(crispy.ModulationDepthParameter(kModSlotExternalAudio) == depth);
}

// The one clause most likely to read as a bug to a future maintainer who has
// not read design.md: a bipolar-metadata source's own stored value at ITS OWN
// rest (0.5, not 0.0) still reaches Crunchy's amount at full weight once
// depth crosses W == 1, where the same source contributes exactly nothing to
// a real (sound) parameter's attenuverter law at the same rest value (see
// connected_external_audio_modulation_reaches_a_destination_end_to_end above
// for the contrast).
TEST_CASE(crunchy_full_depth_crossfades_to_the_source_at_its_own_rest) {
    Fixture fx;
    synth::Parameter& crunchy = fx.model.Crunchy();
    for (const synth::SceneState& pole : detail::kScenePoles) {
        crunchy.HandleSetAbsolute(pole, 0.4f);
    }
    fx.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/0.0f);
    fx.model.Group().UpdateModValues();
    // NormalizeBipolarToUnit(0.0) == 0.5 -- External Audio's own rest value.
    REQUIRE_NEAR(fx.slate.SourceValue(kModSlotExternalAudio), 0.5f, 1e-6f);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(kFroggersCrunchySlot);
    synth::Parameter* depth = crunchy.ModulationDepthParameter(kModSlotExternalAudio);
    REQUIRE_TRUE(depth != nullptr);
    for (const synth::SceneState& pole : detail::kScenePoles) {
        depth->SceneCenter(pole.leftScene) = 1.0f;
    }
    fx.manager.ComputeAllParameters();
    // Full depth (W == 1.0) crossfades the knob out entirely: the result is
    // the source's own stored value, 0.5, NOT 0.4 + 1.0*0.5 == 0.9 (the
    // add-only law) and NOT 0.4 (a real attenuverter target at this rest
    // value).
    REQUIRE_NEAR(crunchy.GetRaw(0), 0.5f, 1e-4f);
}

TEST_CASE(saved_crispy_depth_positive_keeps_depth_negative_and_neutral_load_off) {
    auto loadAndResolve = [](float storedRaw) {
        Fixture fx;
        synth::Parameter& crispy = fx.model.Crispy(FroggersBankId::Reverb);
        fx.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/1.0f);
        fx.model.Group().UpdateModValues();
        REQUIRE_NEAR(fx.slate.SourceValue(kModSlotExternalAudio), 1.0f, 1e-6f);

        synth::JsonArena arena(4096);
        synth::JSON root = arena.Object();
        synth::JSON sceneCenters = arena.Array();
        sceneCenters.AppendNew(arena.Real(0.5));
        sceneCenters.AppendNew(arena.Real(0.5));
        root.SetNew("sceneCenters", sceneCenters);
        synth::JSON modDepths = arena.Object();
        synth::JSON depthJson = arena.Object();
        synth::JSON depthSceneCenters = arena.Array();
        depthSceneCenters.AppendNew(arena.Real(storedRaw));
        depthSceneCenters.AppendNew(arena.Real(storedRaw));
        depthJson.SetNew("sceneCenters", depthSceneCenters);
        const std::string key = std::to_string(static_cast<int>(kModSlotExternalAudio));
        modDepths.SetNew(key.c_str(), depthJson);
        root.SetNew("modDepths", modDepths);

        REQUIRE_TRUE(crispy.LoadValuesFromJSON(root));
        synth::Parameter* depth = crispy.ModulationDepthParameter(kModSlotExternalAudio);
        REQUIRE_TRUE(depth != nullptr);
        fx.manager.ComputeAllParameters();
        return std::pair<float, float>{depth->SceneCenter(0), crispy.GetRaw(0)};
    };

    // 0.75 (a patch saved with the depth knob turned right of centre): the
    // stored raw value is unchanged (the floor is a no-op at or above 0.5),
    // it keeps the same depth m a pre-change build showed as +m, and Crispy
    // (knob 0.5) crossfades toward the fully driven source (1.0) by that
    // depth: 0.5 * (1 - m) + m * 1.0.
    const auto [storedPositive, resolvedPositive] = loadAndResolve(0.75f);
    REQUIRE_NEAR(storedPositive, 0.75f, 1e-4f);
    const float expectedMagnitude = synth::ModulationDepthTargetFromKnob(0.75f);
    REQUIRE_NEAR(resolvedPositive, 0.5f * (1.0f - expectedMagnitude) + expectedMagnitude * 1.0f, 1e-4f);

    // 0.25 (a legacy negative encoding): the stored raw value lands at
    // exactly 0.5 (S1.5's floor, not 0.25), no migration, and resolves off.
    const auto [storedNegative, resolvedNegative] = loadAndResolve(0.25f);
    REQUIRE_NEAR(storedNegative, 0.5f, 1e-4f);
    REQUIRE_NEAR(resolvedNegative, 0.5f, 1e-4f);

    // 0.5 (neutral, also the default): unchanged, resolves off.
    const auto [storedNeutral, resolvedNeutral] = loadAndResolve(0.5f);
    REQUIRE_NEAR(storedNeutral, 0.5f, 1e-4f);
    REQUIRE_NEAR(resolvedNeutral, 0.5f, 1e-4f);
}

TEST_CASE(randomize_page_crispy_depth_never_lands_off_by_construction) {
    auto disconnectAllExceptExternalAudio = [](synth::ParameterGroup& group) {
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            if (modIx == kModSlotExternalAudio) {
                continue;
            }
            group.GetModulators().Metadata(modIx).connected = false;
        }
    };

    auto runWithDraw = [&](float draw) -> float {
        Fixture fx;
        fx.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/1.0f);
        disconnectAllExceptExternalAudio(fx.model.Group());
        fx.model.Group().UpdateModValues();
        REQUIRE_NEAR(fx.slate.SourceValue(kModSlotExternalAudio), 1.0f, 1e-6f);

        FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
        drillIn.PressEncoder(kFroggersCrispySlot);
        REQUIRE_TRUE(drillIn.Level() == 1);

        // Deterministic random source: exactly one coin flip says "keep
        // going" (count == 1, the only eligible source), the index draw is
        // moot (exactly one eligible source), and every value draw returns
        // the fixed `draw`.
        fx.manager.SetRandomSource([draw]() { return draw; }, []() { return 0.9f; },
                                   [](std::size_t) { return std::size_t{0}; });

        const FroggersRandomizeResult result = RandomizePage(fx.manager, drillIn);
        REQUIRE_TRUE(!result.partial);

        synth::Parameter& crispy = fx.model.Crispy(FroggersBankId::Reverb);
        synth::Parameter* depth = crispy.ModulationDepthParameter(kModSlotExternalAudio);
        REQUIRE_TRUE(depth != nullptr);
        fx.manager.ComputeAllParameters();
        return crispy.GetRaw(0);
    };

    // Worst-case draw (0.0): the named zero-probability floor -- still
    // attaches the route, but its resolved contribution is exactly 0.0.
    REQUIRE_NEAR(runWithDraw(0.0f), 0.0f, 1e-4f);

    // Midpoint draw (0.5): remapped raw 0.5 + 0.5*0.5 == 0.75, one-way depth
    // strictly positive (without the remap: raw 0.5, depth 0).
    REQUIRE_TRUE(runWithDraw(0.5f) > 1e-4f);
}

TEST_CASE(disconnected_external_audio_never_receives_randomized_depth) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/false);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);  // parameter-page global randomize

    ForEachTopLevelParameter(fx.model, [](synth::Parameter& parameter) {
        REQUIRE_TRUE(parameter.ModulationDepthParameter(kModSlotExternalAudio) == nullptr);
        REQUIRE_TRUE(parameter.ModulationDepthParameter(kModSlotExternalAudioEf) == nullptr);
    });
}

// ============================================================================
// external audio: driven from real input while connected
// ============================================================================

// Positive control: a known, nonzero, connected sample must move the
// published source value off 0.5 to an exactly stateable quantity --
// NormalizeBipolarToUnit(0.4f) == 0.5 + 0.5*0.4 == 0.7 exactly (0.4f and 0.7f
// are both exactly representable in float, so this is a bit-exact check, not
// a tolerance one).
TEST_CASE(connected_external_audio_source_moves_off_0_5_for_a_known_input) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/0.4f);
    fx.model.Group().UpdateModValues();
    const float value = fx.slate.SourceValue(kModSlotExternalAudio);
    REQUIRE_TRUE(value != 0.5f);
    REQUIRE_TRUE(value == 0.7f);
}

// The follower must actually follow (rise off its 0.0f floor for a sustained
// input) and must be genuinely smoothed, not a second, aliased read of the
// same raw sample the un-followed source above reads -- 200 samples at this
// fixture's 48kHz (SingleEnvelopeFollower::SetSampleRate's own ~10ms attack
// time constant) is under one full time constant, so the follower is still
// visibly mid-rise, nowhere near its 0.8f target -- a strong, non-tolerance-
// sensitive way to tell "smoothed" from "passthrough."
TEST_CASE(connected_external_audio_ef_source_rises_for_sustained_input_and_is_not_the_raw_sample) {
    Fixture fx;
    constexpr float kSustainedSample = 0.8f;
    float previousEf = 0.0f;
    float ef = 0.0f;
    bool everRose = false;
    for (int i = 0; i < 200; ++i) {
        fx.StepOnce(/*externalConnected=*/true, kSustainedSample);
        fx.model.Group().UpdateModValues();
        ef = fx.slate.SourceValue(kModSlotExternalAudioEf);
        if (ef > previousEf) {
            everRose = true;
        }
        previousEf = ef;
    }
    REQUIRE_TRUE(everRose);
    REQUIRE_TRUE(ef > 0.0f);
    REQUIRE_TRUE(std::fabs(ef - kSustainedSample) > 0.1f);  // smoothed, not the raw sample.
}

// Disconnected must read EXACTLY the inert pair regardless of what the input
// signal is doing -- a nonzero sample here proves the gate, not merely the
// absence of a signal. Reads the members directly (ExternalAudio*ForTest()):
// SourceValue()'s cache is not refreshed while disconnected (that accessor's
// own comment), so it cannot observe this restore.
TEST_CASE(disconnected_external_audio_sources_stay_exactly_inert_regardless_of_input) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/false, /*externalAudioSample=*/0.9f);
    REQUIRE_TRUE(fx.slate.ExternalAudioSourceForTest() == 0.5f);
    REQUIRE_TRUE(fx.slate.ExternalAudioEfSourceForTest() == 0.0f);
}

// Disconnecting after a live, clearly-nonneutral signal must snap the
// published pair back to inert on the very next Step() -- not merely leave
// them holding whatever the last connected sample produced.
TEST_CASE(external_audio_sources_snap_back_to_inert_on_disconnect_not_the_last_live_sample) {
    Fixture fx;
    for (int i = 0; i < 50; ++i) {
        fx.StepOnce(/*externalConnected=*/true, /*externalAudioSample=*/0.9f);
    }
    REQUIRE_TRUE(fx.slate.ExternalAudioSourceForTest() != 0.5f);
    REQUIRE_TRUE(fx.slate.ExternalAudioEfSourceForTest() > 0.0f);

    // Same nonzero sample, but now disconnected -- if the sample still
    // influenced the published pair, or the pair simply held its last live
    // value, this would fail.
    fx.StepOnce(/*externalConnected=*/false, /*externalAudioSample=*/0.9f);
    REQUIRE_TRUE(fx.slate.ExternalAudioSourceForTest() == 0.5f);
    REQUIRE_TRUE(fx.slate.ExternalAudioEfSourceForTest() == 0.0f);
}

// ============================================================================
// randomize semantics
// ============================================================================

TEST_CASE(randomize_all_on_parameter_page_never_creates_level_two_depths) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));

    RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);

    ForEachTopLevelParameter(fx.model, [](synth::Parameter& parameter) {
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            synth::Parameter* depth = parameter.ModulationDepthParameter(modIx);
            if (depth == nullptr) {
                continue;
            }
            for (std::size_t innerIx = 0; innerIx < FroggersParameterModel::kNumModulators; ++innerIx) {
                REQUIRE_TRUE(depth->ModulationDepthParameter(innerIx) == nullptr);
            }
        }
    });
}

TEST_CASE(randomize_all_with_the_densest_count_fills_every_reached_parameter_from_every_connected_source) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/false);  // 13 connected sources (15 total, 2 external-audio slots null)
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));

    // Highest face and highest within-face draw select every connected source.
    RandomEvents feed;
    feed.PageAll(3, 13, std::vector<std::size_t>(kRandomizedTargets, 13), 2);
    feed.PageAll(3, 13, std::vector<std::size_t>(kRandomizedTargets, 13), 2);
    feed.Bind(fx.manager);

    // The ceiling this test computes from the code's own counts, not a
    // hand-typed constant: every non-null Bank::VisibleParameter slot across
    // every bank RandomizeBankLevel1Depths reaches, times the connected
    // count in the group's modulator metadata (the same for every
    // parameter, since they share FroggersParameterModel's one group).
    std::size_t visibleSlotCount = 0;
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        synth::Bank& bank = fx.model.BankAt(static_cast<FroggersBankId>(bankIx));
        for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
            if (bank.VisibleParameter(static_cast<synth::PhysicalEncoderId>(paramIx)) != nullptr) {
                ++visibleSlotCount;
            }
        }
    }
    std::size_t connectedCount = 0;
    for (const synth::ModulatorMetadata& meta : fx.model.Group().GetModulators().Metadata()) {
        if (meta.connected) {
            ++connectedCount;
        }
    }
    const std::size_t expectedCeiling = visibleSlotCount * connectedCount;

    auto countMaterialized = [&]() {
        std::size_t count = 0;
        for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
            synth::Bank& bank = fx.model.BankAt(static_cast<FroggersBankId>(bankIx));
            for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
                synth::Parameter* param = bank.VisibleParameter(static_cast<synth::PhysicalEncoderId>(paramIx));
                if (param == nullptr) {
                    continue;
                }
                for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
                    if (param->ModulationDepthParameter(modIx) != nullptr) {
                        ++count;
                    }
                }
            }
        }
        return count;
    };

    const auto result1 = RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);
    const std::size_t after1 = countMaterialized();
    REQUIRE_TRUE(!result1.partial);
    REQUIRE_TRUE(after1 == expectedCeiling);

    const auto result2 = RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);
    const std::size_t after2 = countMaterialized();
    REQUIRE_TRUE(!result2.partial);
    // Every reached parameter is already at every connected source: a second
    // full-coverage press re-randomizes the same set's VALUES (through the
    // zero-then-redraw in RandomizeParameterModulationDepths), never grows it.
    REQUIRE_TRUE(after2 == after1);
    feed.Done();
}

TEST_CASE(randomize_all_on_level_one_grid_materializes_that_parameters_own_level_two_depths_and_no_others) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    synth::Parameter& focused = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    synth::Parameter& other = fx.model.PageParameter(FroggersBankId::Filter, 3);  // untouched control

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(0);  // -> level 1 on `focused`
    REQUIRE_TRUE(drillIn.Level() == 1);

    RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);  // level-1 case: 15 + up to 225

    bool anyLevelTwoOnFocused = false;
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        synth::Parameter* depth = focused.ModulationDepthParameter(modIx);
        if (depth == nullptr) {
            continue;
        }
        for (std::size_t innerIx = 0; innerIx < FroggersParameterModel::kNumModulators; ++innerIx) {
            if (depth->ModulationDepthParameter(innerIx) != nullptr) {
                anyLevelTwoOnFocused = true;
            }
        }
    }
    REQUIRE_TRUE(anyLevelTwoOnFocused);

    // `other` (a different top-level parameter never opened) must have
    // gained NOTHING as a side effect of this operation.
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        REQUIRE_TRUE(other.ModulationDepthParameter(modIx) == nullptr);
    }
}

// This test guards against a real regression: a level-1 Randomize All used
// to eject the operator back to level 0 (by round-tripping through
// PressEncoder/Back). The level must not move, and the deeper (level-2)
// randomization must still happen even though no view is ever opened to
// reach it.
TEST_CASE(randomize_all_on_level_one_grid_never_ejects_and_still_reaches_level_two) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    synth::Parameter& focused = fx.model.PageParameter(FroggersBankId::Reverb, 0);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(0);  // -> level 1 on `focused`
    REQUIRE_TRUE(drillIn.Level() == 1);

    // `LastRandomizePartial()` is not usable here: that accessor lives on
    // FroggersApp (FroggersAppCore.hpp), published from ProcessFrame() and
    // reachable only via a SynthRig/rig.Application() fixture (as
    // FroggersHeadlessTests.cpp uses) -- it does not exist on this file's
    // bare manager+model+slate Fixture. `result.partial` below is the exact
    // underlying signal LastRandomizePartial() publishes (that accessor's
    // own comment: true when "the MOST RECENT Randomize All/Page operation
    // left FroggersRandomizeResult.partial true"), and is this file's own
    // established idiom for the same check -- see
    // randomize_all_with_the_densest_count_fills_every_reached_parameter_from_every_connected_source
    // above.
    const auto result = RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);

    // 1) Still at level 1: a level-1 Randomize All must not navigate out.
    REQUIRE_TRUE(drillIn.Level() == 1);

    // 2) The deeper randomization still happened even though no view was
    // opened: `focused`'s own depth parameters carry at least one
    // non-neutral level-2 sub-depth.
    bool anyLevelTwoNonNeutral = false;
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        synth::Parameter* depth = focused.ModulationDepthParameter(modIx);
        if (depth == nullptr) {
            continue;
        }
        for (std::size_t innerIx = 0; innerIx < FroggersParameterModel::kNumModulators; ++innerIx) {
            synth::Parameter* subDepth = depth->ModulationDepthParameter(innerIx);
            if (subDepth != nullptr && detail::DepthIsModulating(*subDepth)) {
                anyLevelTwoNonNeutral = true;
            }
        }
    }
    REQUIRE_TRUE(anyLevelTwoNonNeutral);

    // 3) No silent allocation failure on a fresh patch.
    REQUIRE_TRUE(!result.partial);
}

TEST_CASE(crunchy_is_never_randomized_by_either_button_in_any_view) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    synth::Parameter& crunchy = fx.model.Crunchy();
    const float before = crunchy.SceneCenter(0);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);
    REQUIRE_TRUE(crunchy.SceneCenter(0) == before);
    REQUIRE_TRUE(crunchy.ModulationDepthParameter(0) == nullptr);  // never opened/randomized either

    RandomizePage(fx.manager, drillIn);
    REQUIRE_TRUE(crunchy.SceneCenter(0) == before);
}

// Randomize All moves about two of the six banks' Crispy and, drawn separately,
// about two of the four loops': two is the likeliest count, each step from it
// halves the odds, and none is ruled out. Randomize Page keeps randomizing one
// page's own Crispy.
TEST_CASE(randomize_all_moves_about_two_crispy_and_about_two_of_the_loops) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));

    auto crispyOf = [&](std::size_t bankIx) -> synth::Parameter& {
        return fx.model.Crispy(static_cast<FroggersBankId>(bankIx));
    };
    auto loopCrispyOf = [&](std::size_t column) -> synth::Parameter& {
        return fx.model.LoopParameter(dsp::LoopRow::Crispy, column);
    };

    constexpr int kTrials = 2000;
    const auto tally = [&](std::vector<int>& histogram, std::vector<int>& reached, const auto& knobOf,
                           const std::vector<float>& before) {
        std::size_t changed = 0;
        for (std::size_t ix = 0; ix < reached.size(); ++ix) {
            if (knobOf(ix).SceneCenter(0) != before[ix]) {
                ++changed;
                ++reached[ix];
            }
        }
        ++histogram[changed];
    };
    const auto settings = [](std::size_t count, const auto& knobOf) {
        std::vector<float> values;
        for (std::size_t ix = 0; ix < count; ++ix) values.push_back(knobOf(ix).SceneCenter(0));
        return values;
    };
    std::vector<int> banks(kFroggersPageCount + 1), banksReached(kFroggersPageCount);
    std::vector<int> loops(dsp::kLoopColumns + 1), loopsReached(dsp::kLoopColumns);
    std::vector<std::vector<int>> together(banks.size(), std::vector<int>(loops.size()));
    for (int trial = 0; trial < kTrials; ++trial) {
        const std::vector<float> banksBefore = settings(kFroggersPageCount, crispyOf);
        const std::vector<float> loopsBefore = settings(dsp::kLoopColumns, loopCrispyOf);
        const std::vector<int> banksWere = banks, loopsWere = loops;
        RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);
        tally(banks, banksReached, crispyOf, banksBefore);
        tally(loops, loopsReached, loopCrispyOf, loopsBefore);
        for (std::size_t b = 0; b < banks.size(); ++b)
            for (std::size_t l = 0; l < loops.size(); ++l)
                together[b][l] += banks[b] != banksWere[b] && loops[l] != loopsWere[l];
    }

    // 2^(-|count - 2|) over 0 to 6 and 0 to 4, within five standard errors.
    const auto requireLaw = [&](const char* name, const std::vector<int>& histogram, const std::vector<double>& weights) {
        double total = 0.0, mean = 0.0;
        for (const double weight : weights) total += weight;
        REQUIRE_TRUE(histogram.size() == weights.size());
        for (std::size_t count = 0; count < weights.size(); ++count) {
            const double p = weights[count] / total;
            const double seen = static_cast<double>(histogram[count]) / kTrials;
            std::cout << "  " << name << " " << count << ": " << 100.0 * seen << "% (law " << 100.0 * p << "%)\n";
            REQUIRE_TRUE(std::fabs(seen - p) < 5.0 * std::sqrt(p * (1.0 - p) / kTrials));
            mean += static_cast<double>(count) * seen;
        }
        std::cout << "  " << name << " mean " << mean << "\n";
    };
    requireLaw("banks", banks, {4, 8, 16, 8, 4, 2, 1});
    requireLaw("loops", loops, {1, 2, 4, 2, 1});
    for (const int reached : banksReached) REQUIRE_TRUE(reached > kTrials / 4);
    for (const int reached : loopsReached) REQUIRE_TRUE(reached > kTrials / 4);
    // Two draws, not one shared by both: two and two is no likelier than the
    // two chances multiplied.
    const double both = 16.0 / 43.0 * 0.4;
    REQUIRE_TRUE(std::fabs(static_cast<double>(together[2][2]) / kTrials - both) <
                 5.0 * std::sqrt(both * (1.0 - both) / kTrials));

    // Randomize Page on a parameter page still moves only that page's own
    // Crispy, and no other bank's.
    std::array<float, kFroggersPageCount> beforePage{};
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        beforePage[bankIx] = crispyOf(bankIx).SceneCenter(0);
    }
    constexpr std::size_t kReverbIx = static_cast<std::size_t>(FroggersBankId::Reverb);
    bool changedByPage = false;
    for (int attempt = 0; attempt < 4 && !changedByPage; ++attempt) {
        RandomizePage(fx.manager, drillIn);
        changedByPage = crispyOf(kReverbIx).SceneCenter(0) != beforePage[kReverbIx];
    }
    REQUIRE_TRUE(changedByPage);
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        if (bankIx == kReverbIx) {
            continue;
        }
        REQUIRE_TRUE(crispyOf(bankIx).SceneCenter(0) == beforePage[bankIx]);
    }
}

TEST_CASE(randomize_page_on_parameter_page_changes_no_depths) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));

    RandomizePage(fx.manager, drillIn);

    ForEachTopLevelParameter(fx.model, [](synth::Parameter& parameter) {
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            REQUIRE_TRUE(parameter.ModulationDepthParameter(modIx) == nullptr);
        }
    });
}

TEST_CASE(randomize_page_on_mod_detail_grid_changes_only_that_parameters_own_depths) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    synth::Parameter& focused = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    synth::Parameter& sibling = fx.model.PageParameter(FroggersBankId::Reverb, 2);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(0);  // -> level 1 on `focused`
    RandomizePage(fx.manager, drillIn);  // one RandomizeModulationDepths call on `focused`
    REQUIRE_TRUE(drillIn.Level() == 1);  // stays at the same level (target/back+modifier doesn't Deselect)

    bool focusedGotSomething = false;
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        if (focused.ModulationDepthParameter(modIx) != nullptr) {
            focusedGotSomething = true;
        }
    }
    REQUIRE_TRUE(focusedGotSomething);
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        REQUIRE_TRUE(sibling.ModulationDepthParameter(modIx) == nullptr);
    }
}

// ============================================================================
// randomize-depth count distribution
// ============================================================================
// Page retains the geometric count; All shares a fair density face.

// The drill-in knob's display value (`UIDisplayCenter`) is populated only
// by a smoothed one-shot nudge inside RandomizeVisibleValue itself, and is
// never ticked again for a parameter that is never in `topLevelParameters_`
// -- so a check that pins only the raw commanded value (`SceneCenter(0)`,
// which RandomizeVisibleValue writes directly and immediately) can stay
// green while the displayed knob is visually stuck at center. This test
// pins `UIDisplayCenter` to catch that. `count` is 0 on 50% of draws in
// RandomizeParameterModulationDepths's geometric draw from a floor of zero
// (RandomizePage never floors above zero, at any level), so no single trial
// can be required to move the display -- the assertion is over the 500-trial
// aggregate instead, matching the 50% of draws expected to produce at least
// one source.
//
// `fx.manager.ComputeAllParameters()` is called per trial to stand in for
// the real app's fix, which lives in `FroggersAppCore::ProcessFrame()` (the
// audio-thread drain) and is therefore NOT exercised by this file's
// bare-ParameterManager fixture at all -- without this call,
// `UIDisplayCenter` would stay stale by construction.
TEST_CASE(randomize_page_mod_detail_moves_the_display_on_the_expected_fraction_of_500_trials) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);  // 15 connected sources
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(0);  // -> level 1; eagerly materializes all 15 depth cells (Bank::OpenModulationView)
    synth::Parameter& focused = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    constexpr float kNeutral = detail::kNeutralModulationDepthCenter;  // single named constant
    constexpr float kTolerance = 1e-4f;

    constexpr int kTrials = 500;
    int trialsWithDisplayMoved = 0;
    for (int trial = 0; trial < kTrials; ++trial) {
        RandomizePage(fx.manager, drillIn);
        fx.manager.ComputeAllParameters();  // reseed -- see this test's header comment.

        bool anyDisplayMoved = false;
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            synth::Parameter* depth = focused.ModulationDepthParameter(modIx);
            if (depth != nullptr && std::fabs(depth->UIDisplayCenter(0) - kNeutral) > kTolerance) {
                anyDisplayMoved = true;
            }
        }
        if (anyDisplayMoved) {
            ++trialsWithDisplayMoved;
        }
    }
    // P(count>=1) is 50% under the geometric draw. At 500 trials the binomial
    // standard error at p=0.5 is ~2.2 points, so a [35%, 65%] band (roughly
    // 6.7 standard errors wide) leaves a wide, sample-size-appropriate margin
    // while still catching the DISPLAY (not just the commanded value)
    // failing to track a real draw.
    REQUIRE_TRUE(trialsWithDisplayMoved > kTrials * 0.35);
    REQUIRE_TRUE(trialsWithDisplayMoved < kTrials * 0.65);
}

TEST_CASE(randomize_depth_helper_draws_distinct_sources_even_from_an_adversarial_index_feed) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    // Shrink the eligible set to exactly 5 (modulators 0-4) so it is fully
    // enumerable -- disconnect everything else. ModulatorMetadata::connected
    // is a public field (Modulators::Metadata(modIx) returns a mutable ref).
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        fx.model.Group().GetModulators().Metadata(modIx).connected = (modIx < 5);
    }
    synth::Parameter& focused = fx.model.PageParameter(FroggersBankId::Reverb, 0);

    // Force count = 4: the geometric draw keeps going while the coin reads
    // >= 0.5, so four such reads and then one below stops it there. Feeds an
    // ADVERSARIAL NextRandomIndex that always returns
    // the LAST valid index of whatever range it's asked -- a "draw with
    // replacement, no exclusion" loop (Sheaf's own private
    // Bank::RandomizeModulationDepths) would pick a fixed relative position
    // on every one of its independent draws under a feed like this; a
    // correct partial Fisher-Yates cannot, because each pick's search window
    // shrinks and is offset by the picks already made, so it is forced to
    // exercise real swaps here rather than degenerating to a no-op permutation.
    int coinsDrawn = 0;
    fx.manager.SetRandomSource(
        []() { return 0.3f; },                                       // NextRandomValue (irrelevant to selection)
        [&coinsDrawn]() { return coinsDrawn++ < 4 ? 0.9f : 0.1f; },  // NextRandomCoin -> count=4
        [](std::size_t exclusiveMax) { return exclusiveMax - 1; });  // NextRandomIndex: always top-of-range

    detail::RandomizeParameterModulationDepths(fx.manager, focused, /*minimumSources=*/0);

    std::size_t touchedCount = 0;
    for (std::size_t modIx = 0; modIx < 5; ++modIx) {
        if (focused.ModulationDepthParameter(modIx) != nullptr) {
            ++touchedCount;
        }
    }
    // 4 DISTINCT sources materialized -- a double-draw would leave this < 4.
    REQUIRE_TRUE(touchedCount == 4);
}

TEST_CASE(geometric_depth_prefix_probabilities_signs_and_threshold_are_exact) {
    Fixture fx;
    for (auto kind : {synth::ModulationTargetKind::kBipolar, synth::ModulationTargetKind::kOneWayAmount}) {
        std::array<std::size_t, 9> bins{};
        for (std::size_t prefix = 0; prefix < 256; ++prefix) {
            std::size_t exponent = 0;
            while (exponent < 8 && (prefix & (std::size_t{1} << exponent))) ++exponent;
            ++bins[exponent];
            for (std::size_t sign : {0u, 1u}) {
                RandomEvents feed;
                feed.Depth(exponent, kind, sign);
                feed.Bind(fx.manager);
                const float actual = detail::DrawGeometricDepthRandomizeInput(fx.manager, kind);
                RequireFloatNeighbor(actual, ReferenceDepthInput(exponent, kind, sign));
                feed.Done();
            }
        }
        REQUIRE_TRUE((bins == std::array<std::size_t, 9>{128,64,32,16,8,4,2,1,1}));
        for (float boundary : {std::nextafter(0.5f, 0.0f), 0.5f}) {
            RandomEvents feed;
            feed.Coin(boundary);
            const std::size_t exponent = boundary < 0.5f ? 0 : 1;
            if (exponent) feed.Coin(0.1f);
            if (kind == synth::ModulationTargetKind::kBipolar) feed.Index(2, 0);
            feed.Bind(fx.manager);
            RequireFloatNeighbor(detail::DrawGeometricDepthRandomizeInput(fx.manager, kind),
                                 ReferenceDepthInput(exponent, kind, 0));
            feed.Done();
        }
        // A numerically neutral tail still consumes every continuation coin.
        RandomEvents tail;
        tail.Depth(1100, kind, 1);
        tail.Bind(fx.manager);
        REQUIRE_TRUE(detail::DrawGeometricDepthRandomizeInput(fx.manager, kind)
                     == (kind == synth::ModulationTargetKind::kBipolar ? 0.5f : 0.0f));
        tail.Done();
    }
}

TEST_CASE(geometric_all_writes_independent_route_scene_and_kind_coordinates) {
    for (bool oneWay : {false, true}) {
        for (std::size_t repeat = 0; repeat < 4; ++repeat) {
            Fixture fx;
            (void)repeat;
            fx.StepOnce(true);
            for (std::size_t i = 0; i < 15; ++i)
                fx.model.Group().GetModulators().Metadata(i).connected = i < 2;
            auto& parameter = oneWay ? fx.model.Crispy(FroggersBankId::Reverb)
                                     : fx.model.PageParameter(FroggersBankId::Reverb, 0);
            const auto kind = oneWay ? synth::ModulationTargetKind::kOneWayAmount
                                     : synth::ModulationTargetKind::kBipolar;
            RandomEvents feed;
            feed.Index(1, 0); // floor two fixes count independently of q
            for (std::size_t route = 0; route < 2; ++route) {
                feed.Index(2 - route, 0);
                for (std::size_t pole = 0; pole < 2; ++pole)
                    feed.Depth(route * 2 + pole, kind, (route + pole) % 2);
            }
            feed.Bind(fx.manager);
            REQUIRE_TRUE(!detail::RandomizeParameterModulationDepths(fx.manager, parameter, 2, true));
            feed.Done();
            for (std::size_t route = 0; route < 2; ++route) {
                auto* depth = parameter.ModulationDepthParameter(route);
                REQUIRE_TRUE(depth != nullptr);
                REQUIRE_TRUE(depth->TargetKind() == kind);
                for (std::size_t pole = 0; pole < 2; ++pole) {
                    const float input = ReferenceDepthInput(route * 2 + pole, kind, (route + pole) % 2);
                    const float center = oneWay ? 0.5f + 0.5f * input : input;
                    RequireFloatNeighbor(depth->SceneCenter(pole), center);
                    RequireFloatNeighbor(synth::ModulationDepthTargetFromKnob(depth->SceneCenter(pole)),
                                         synth::ModulationDepthTargetFromKnob(center));
                    std::cout << "[DEPTH] kind=" << oneWay << " G=" << route * 2 + pole
                              << " pole=" << pole << " deviation="
                              << std::fabs(synth::ModulationDepthTargetFromKnob(depth->SceneCenter(pole)))
                                 - std::ldexp(1.0f, -int(route * 2 + pole)) << "\n";
                }
            }
        }
    }
}

TEST_CASE(geometric_depth_numerical_boundaries_keep_center_and_effective_categories_separate) {
    for (auto kind : {synth::ModulationTargetKind::kBipolar, synth::ModulationTargetKind::kOneWayAmount}) {
        for (std::size_t sign : {0u, 1u}) {
            for (std::size_t exponent : {0u, 2u, 19u, 20u, 21u, 26u, 27u}) {
                Fixture fx;
                RandomEvents feed;
                feed.Depth(exponent, kind, sign);
                feed.Bind(fx.manager);
                const float input = detail::DrawGeometricDepthRandomizeInput(fx.manager, kind);
                feed.Done();
                RequireFloatNeighbor(input, ReferenceDepthInput(exponent, kind, sign));
                auto& parameter = kind == synth::ModulationTargetKind::kOneWayAmount
                    ? fx.model.Crispy(FroggersBankId::Reverb)
                    : fx.model.PageParameter(FroggersBankId::Reverb, 0);
                auto* depth = parameter.EnsureModulationDepth(0);
                REQUIRE_TRUE(depth != nullptr);
                const float writeCenter = kind == synth::ModulationTargetKind::kOneWayAmount
                    ? 0.5f + 0.5f * input : input;
                for (auto pole : detail::kScenePoles) depth->HandleSetAbsolute(pole, writeCenter);
                const float reference = ReferenceDepthInput(exponent, kind, sign);
                const float center = kind == synth::ModulationTargetKind::kOneWayAmount
                    ? 0.5f + 0.5f * reference : reference;
                RequireFloatNeighbor(depth->SceneCenter(0), center);
                const float effective = synth::ModulationDepthTargetFromKnob(depth->SceneCenter(0));
                RequireFloatNeighbor(effective, synth::ModulationDepthTargetFromKnob(center));
                if (exponent == 0) REQUIRE_TRUE(std::fabs(effective) == 1.0f);
                if (exponent == 2) REQUIRE_TRUE(std::fabs(effective) == 0.25f);
                if (exponent >= 19 && exponent <= 21) {
                    REQUIRE_TRUE((std::fabs(center - 0.5f) > 1e-6f) == (exponent <= 20));
                    REQUIRE_TRUE((std::fabs(effective) > 1e-6f) == (exponent == 19));
                }
                if (exponent == 26) REQUIRE_TRUE((center < 0.5f)
                    == (kind == synth::ModulationTargetKind::kBipolar && sign == 0));
                if (exponent == 27) REQUIRE_TRUE(center == 0.5f);
                std::cout << "[BOUNDARY] G=" << exponent << " kind=" << int(kind)
                          << " sign=" << sign << " center=" << center << " effective=" << effective
                          << " deviation=" << std::fabs(effective) - std::ldexp(1.0f, -int(exponent)) << "\n";
            }
        }
    }
}

// Diego's rerolls must land nominal commands without erasing child routes.
// Green: retained +/- child modulation changes live output, not base centers;
// an active unheld gesture projects the same nominal target; held edits remain
// identical to the established first-arm and already-armed mutator.
TEST_CASE(geometric_all_retains_children_and_separates_nominal_from_live_and_gesture_projection) {
    for (bool oneWay : {false, true}) {
        for (float childCenter : {0.25f, 0.75f}) {
            for (bool activeGesture : {false, true}) {
                Fixture fx;
                auto& parameter = oneWay ? fx.model.Crispy(FroggersBankId::Reverb)
                    : fx.model.PageParameter(FroggersBankId::Reverb, 0);
                auto* depth = parameter.EnsureModulationDepth(0);
                REQUIRE_TRUE(depth != nullptr);
                auto* child = depth->EnsureModulationDepth(1);
                REQUIRE_TRUE(child != nullptr);
                // One-way children accept only upper-half amount storage;
                // vary their source polarity instead of asking for a forbidden negative amount.
                const float childKnob = oneWay ? 0.75f : childCenter;
                const float sourceValue = oneWay && childCenter < 0.5f ? 0.1f : 0.9f;
                for (auto pole : detail::kScenePoles) child->HandleSetAbsolute(pole, childKnob);
                for (std::size_t source = 0; source < 15; ++source)
                    fx.model.Group().GetModulators().Metadata(source).connected = source < 2;
                fx.model.Group().GetModulators().Value(0, 1) = sourceValue;
                if (activeGesture) {
                    fx.manager.SetGestureValue(0, 0.5f);
                    for (std::size_t pole = 0; pole < 2; ++pole) {
                        depth->SetGestureActive(pole, 0, true);
                        depth->GestureValue(pole, 0) = 0.8f;
                    }
                }
                const auto kind = depth->TargetKind();
                RandomEvents feed;
                feed.Count(1, 2, 1); // independently select one source
                feed.Index(2, 0);
                feed.Depth(2, kind, 1);
                feed.Depth(1, kind, 1);
                feed.Bind(fx.manager);
                REQUIRE_TRUE(!detail::RandomizeParameterModulationDepths(fx.manager, parameter, 1, true));
                feed.Done();
                REQUIRE_TRUE(parameter.ModulationDepthParameter(0) == depth);
                REQUIRE_TRUE(depth->ModulationDepthParameter(1) == child);
                bool liveMoved = false;
                for (std::size_t pole = 0; pole < 2; ++pole) {
                    const float input = ReferenceDepthInput(pole == 0 ? 2 : 1, kind, 1);
                    const float center = oneWay ? 0.5f + 0.5f * input : input;
                    if (!activeGesture) RequireFloatNeighbor(depth->SceneCenter(pole), center);
                    RequireFloatNeighbor(child->SceneCenter(pole), childKnob);
                    parameter.Compute(detail::kScenePoles[pole]);
                    RequireFloatNeighbor(depth->TargetCenter(), center);
                    const float raw = depth->GetRaw(0);
                    liveMoved = liveMoved || std::fabs(raw - center) > 1e-5f;
                    const float effective = oneWay ? synth::OneWayModulationDepthTargetFromKnob(raw)
                                                   : synth::ModulationDepthTargetFromKnob(raw);
                    std::cout << "[NOMINAL-LIVE] oneWay=" << oneWay << " child=" << childCenter
                              << " source=" << sourceValue << " gestureWeight=" << (activeGesture ? 0.5f : 0.0f)
                              << " pole=" << pole << " center=" << depth->SceneCenter(pole)
                              << " nominal=" << depth->TargetCenter() << " raw=" << raw
                              << " effective=" << effective << "\n";
                }
                REQUIRE_TRUE(liveMoved);
            }
        }
    }
}

TEST_CASE(geometric_all_held_edits_match_first_arm_and_already_armed_legacy_mutator) {
    for (bool oneWay : {false, true}) {
        for (bool alreadyArmed : {false, true}) {
            Fixture actual;
            Fixture reference;
            auto& parameter = oneWay ? actual.model.Crispy(FroggersBankId::Reverb)
                : actual.model.PageParameter(FroggersBankId::Reverb, 0);
            auto& referenceParameter = oneWay ? reference.model.Crispy(FroggersBankId::Reverb)
                : reference.model.PageParameter(FroggersBankId::Reverb, 0);
            auto* depth = parameter.EnsureModulationDepth(0);
            auto* expected = referenceParameter.EnsureModulationDepth(0);
            REQUIRE_TRUE(depth != nullptr && expected != nullptr);
            for (Fixture* fx : {&actual, &reference}) {
                for (std::size_t source = 0; source < 15; ++source)
                    fx->model.Group().GetModulators().Metadata(source).connected = source == 0;
                fx->manager.SelectGesture(0);
                fx->manager.SetGestureValue(0, 0.5f);
            }
            if (alreadyArmed) {
                for (std::size_t pole = 0; pole < 2; ++pole) {
                    depth->SetGestureActive(pole, 0, true);
                    expected->SetGestureActive(pole, 0, true);
                    depth->GestureValue(pole, 0) = expected->GestureValue(pole, 0) = 0.7f;
                }
            }
            RandomEvents feed;
            feed.Index(1, 0);
            feed.Index(1, 0);
            feed.Depth(2, depth->TargetKind(), 0);
            feed.Depth(1, depth->TargetKind(), 1);
            feed.Bind(actual.manager);
            REQUIRE_TRUE(!detail::RandomizeParameterModulationDepths(actual.manager, parameter, 1, true));
            feed.Done();
            detail::ZeroExistingModulationDepths(referenceParameter);
            for (std::size_t pole = 0; pole < 2; ++pole) {
                const float input = ReferenceDepthInput(pole == 0 ? 2 : 1, expected->TargetKind(), pole);
                expected->RandomizeVisibleValue(detail::kScenePoles[pole], input);
                RequireFloatNeighbor(depth->SceneCenter(pole), expected->SceneCenter(pole));
                RequireFloatNeighbor(depth->GestureValue(pole, 0), expected->GestureValue(pole, 0));
                REQUIRE_TRUE(depth->GestureActive(pole, 0) == expected->GestureActive(pole, 0));
                if (!alreadyArmed) {
                    REQUIRE_TRUE(depth->GestureActive(pole, 0));
                    REQUIRE_TRUE(depth->SceneCenter(pole) == 0.5f);
                    REQUIRE_TRUE(depth->GestureValue(pole, 0) == 0.5f);
                }
                std::cout << "[HELD] oneWay=" << oneWay << " alreadyArmed=" << alreadyArmed
                          << " pole=" << pole << " center=" << depth->SceneCenter(pole)
                          << " gesture=" << depth->GestureValue(pole, 0) << "\n";
            }
        }
    }
}

TEST_CASE(geometric_all_drilled_one_way_descendants_inherit_positive_only_depth_law) {
    Fixture fx;
    for (std::size_t source = 0; source < 15; ++source)
        fx.model.Group().GetModulators().Metadata(source).connected = source == 0;
    FroggersModulationDrillIn view(fx.model.BankAt(FroggersBankId::Reverb));
    view.PressEncoder(kFroggersCrispySlot);
    auto* selected = view.BankRef().SelectedParameter();
    REQUIRE_TRUE(selected == &fx.model.Crispy(FroggersBankId::Reverb));
    RandomEvents feed;
    feed.Index(4, 3);
    for (int target = 0; target < 2; ++target) {
        if (target == 1) { feed.Index(2, 0); feed.Index(1, 0); }
        feed.Index(1, 0);
        feed.Index(1, 0);
        feed.Depth(2 + target, synth::ModulationTargetKind::kOneWayAmount, 0);
        feed.Depth(3 + target, synth::ModulationTargetKind::kOneWayAmount, 0);
    }
    feed.Bind(fx.manager);
    REQUIRE_TRUE(!RandomizeAll(fx.manager, view, fx.model, fx.slate).partial);
    feed.Done();
    for (int level = 0; level < 2; ++level) {
        selected = selected->ModulationDepthParameter(0);
        REQUIRE_TRUE(selected != nullptr);
        REQUIRE_TRUE(selected->TargetKind() == synth::ModulationTargetKind::kOneWayAmount);
        for (std::size_t pole = 0; pole < 2; ++pole)
            RequireFloatNeighbor(selected->SceneCenter(pole), 0.5f + 0.5f * ReferenceDepthInput(
                2 + level + pole, synth::ModulationTargetKind::kOneWayAmount, 0));
    }
}

// Diego must keep Page's old value law and top-level All's uniform values.
// Green: neither path consumes any geometric depth coin/sign events.
TEST_CASE(geometric_depth_sampling_excludes_page_depths_and_top_level_values) {
    Fixture page;
    Fixture reference;
    for (Fixture* fx : {&page, &reference})
        for (std::size_t source = 0; source < 15; ++source)
            fx->model.Group().GetModulators().Metadata(source).connected = source == 0;
    FroggersModulationDrillIn view(page.model.BankAt(FroggersBankId::Reverb));
    view.PressEncoder(0);
    RandomEvents feed;
    feed.Coin(0.9f); // Page count reaches its one-source cap
    feed.Index(1, 0);
    feed.Value(0.2f);
    feed.Value(0.8f);
    feed.Bind(page.manager);
    REQUIRE_TRUE(!RandomizePage(page.manager, view).partial);
    feed.Done();
    auto* expected = reference.model.PageParameter(FroggersBankId::Reverb, 0).EnsureModulationDepth(0);
    REQUIRE_TRUE(expected != nullptr);
    auto* actual = view.BankRef().SelectedParameter()->ModulationDepthParameter(0);
    REQUIRE_TRUE(actual != nullptr);
    expected->RandomizeVisibleValue(detail::kScenePole0, 0.2f);
    expected->RandomizeVisibleValue(detail::kScenePole1, 0.8f);
    for (std::size_t pole = 0; pole < 2; ++pole)
        RequireFloatNeighbor(actual->SceneCenter(pole), expected->SceneCenter(pole));

    Fixture top;
    for (std::size_t source = 0; source < 15; ++source)
        top.model.Group().GetModulators().Metadata(source).connected = false;
    FroggersModulationDrillIn topView(top.model.BankAt(FroggersBankId::Reverb));
    RandomEvents values;
    values.Index(4, 2);
    values.Count(0, kFroggersPageCount, 0); // no page's Crispy
    values.Count(0, dsp::kLoopColumns, 0); // no loop's Crispy
    for (std::size_t target = 0; target < 84 + kLoopKnobs - dsp::kLoopColumns; ++target) values.Value(0.37f);
    values.Index(kRandomizedTargets + 1, 0);
    // Face 2 with the lowest draw selects half the outcomes, rounded down.
    for (std::size_t i = 0; i < 2 * (kRandomizedTargets + 1) / 4; ++i) values.Index(kRandomizedTargets - i, 0);
    values.Index(std::size_t{1} << 32, 17);
    values.Bind(top.manager);
    REQUIRE_TRUE(!RandomizeAll(top.manager, topView, top.model, top.slate).partial);
    values.Done();
    for (std::size_t bank = 0; bank < 6; ++bank)
        for (std::size_t slot = 0; slot < 14; ++slot)
            for (std::size_t pole = 0; pole < 2; ++pole)
                RequireFloatNeighbor(top.model.PageParameter(static_cast<FroggersBankId>(bank), slot).SceneCenter(pole), 0.37f);
}

// Diego must see an incomplete draw instead of silently accepting missing routes.
// Green: a genuinely exhausted group reports partial and consumes no missing
// depth's amount/sign draw; the exact event feed still selects that route.
TEST_CASE(geometric_all_reports_real_allocation_failure_before_sampling_missing_depth) {
    Fixture fx(1);
    auto& occupied = fx.model.PageParameter(FroggersBankId::Filter, 0);
    for (std::size_t source = 0; source < 15 && fx.model.Group().CanAllocate(); ++source)
        REQUIRE_TRUE(occupied.EnsureModulationDepth(source) != nullptr);
    REQUIRE_TRUE(!fx.model.Group().CanAllocate());
    for (std::size_t source = 0; source < 15; ++source)
        fx.model.Group().GetModulators().Metadata(source).connected = source == 0;
    auto& target = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    RandomEvents feed;
    feed.Index(1, 0);
    feed.Index(1, 0);
    feed.Bind(fx.manager);
    const bool partial = detail::RandomizeParameterModulationDepths(fx.manager, target, 1, true);
    REQUIRE_TRUE(partial);
    REQUIRE_TRUE(target.ModulationDepthParameter(0) == nullptr);
    feed.Done();
}

// These checks serve Diego's shared-density control. Controlled non-neutral
// writes expose selected source counts without confusing held-gesture writes
// with ordinary scene-center writes.
std::size_t CountModulatingSources(const synth::Parameter& parameter) {
    std::size_t count = 0;
    for (std::size_t source = 0; source < FroggersParameterModel::kNumModulators; ++source) {
        const synth::Parameter* depth = parameter.ModulationDepthParameter(source);
        if (depth != nullptr && detail::DepthIsModulating(*depth)) {
            ++count;
        }
    }
    return count;
}

TEST_CASE(modal_source_count_has_exact_geometric_ticket_weights) {
    Fixture fx;
    for (std::size_t maximum = 1; maximum <= 15; ++maximum) {
        // Exhaust every entropy ticket, independently compute a histogram.
        std::size_t total = 0;
        for (std::size_t c = 1; c <= maximum; ++c)
            total += std::size_t(std::ldexp(1.0, int(maximum > 2 ? maximum - 2 : 0)
                - std::abs(int(c) - int(std::min(std::size_t{2}, maximum)))));
        // For N=2 the radius includes the left tail.
        if (maximum == 2) total = 3;
        std::array<std::size_t, 16> histogram{};
        fx.manager.SetRandomSource({}, {}, [&](std::size_t bound) { REQUIRE_TRUE(bound == total); return 0; });
        for (std::size_t ticket = 0; ticket < total; ++ticket) {
            fx.manager.SetRandomSource({}, {}, [&, ticket](std::size_t bound) {
                REQUIRE_TRUE(bound == total); return ticket;
            });
            auto c = detail::DrawModalCount(fx.manager, 1, maximum);
            REQUIRE_TRUE(c >= 1 && c <= maximum);
            ++histogram[c];
        }
        const std::size_t mode = std::min(std::size_t{2}, maximum);
        for (std::size_t c = 1; c <= maximum; ++c) {
            REQUIRE_TRUE(histogram[c] > 0);
            if (c != mode) REQUIRE_TRUE(histogram[mode] > histogram[c]);
            if (c > mode) REQUIRE_TRUE(histogram[c-1] == 2 * histogram[c]);
        }
        if (maximum >= 2) REQUIRE_TRUE(histogram[2] == 2 * histogram[1]);
    }
}

TEST_CASE(coverage_quartiles_have_uniform_marginals_for_every_target_population) {
    Fixture fx;
    for (std::size_t targets = 0; targets <= 84; ++targets) {
        std::array<std::size_t, 85> histogram{};
        for (std::size_t q = 0; q < 4; ++q) {
            for (std::size_t r = 0; r <= targets; ++r) {
                fx.manager.SetRandomSource({}, {}, [=](std::size_t range) {
                    REQUIRE_TRUE(range == targets + 1); return r;
                });
                auto count = detail::DrawQuartileCount(fx.manager, 0, targets, q);
                REQUIRE_TRUE(count <= targets);
                ++histogram[count];
            }
        }
        for (std::size_t count = 0; count <= targets; ++count) REQUIRE_TRUE(histogram[count] == 4);
    }
}

TEST_CASE(quartile_controls_target_coverage_not_sources_per_target) {
    Fixture fx;
    fx.StepOnce(true);
    FroggersModulationDrillIn view(fx.model.BankAt(FroggersBankId::Reverb));
    for (std::size_t face : {0u, 1u, 2u, 3u, 3u, 0u}) {
        const std::size_t selected = (face * (kRandomizedTargets + 1) + kRandomizedTargets) / 4;
        std::vector<std::size_t> counts(kRandomizedTargets, 0);
        for (std::size_t i = 0; i < selected; ++i) counts[i] = 2;
        RandomEvents feed;
        feed.PageAll(face, 15, counts);
        feed.Bind(fx.manager);
        REQUIRE_TRUE(!RandomizeAll(fx.manager, view, fx.model, fx.slate).partial);
        feed.Done();
        std::size_t observed = 0;
        for (std::size_t bank = 0; bank < 6; ++bank)
            for (std::size_t slot = 0; slot < 14; ++slot) {
                auto count = CountModulatingSources(fx.model.PageParameter(static_cast<FroggersBankId>(bank), slot));
                REQUIRE_TRUE(count == 0 || count == 2);
                observed += count != 0;
            }
        for (std::size_t slot = dsp::kLoopColumns; slot < kLoopKnobs; ++slot) {
            auto count = CountModulatingSources(fx.model.LoopParameterAtSlot(slot));
            REQUIRE_TRUE(count == 0 || count == 2);
            observed += count != 0;
        }
        REQUIRE_TRUE(observed == selected);
    }
}

TEST_CASE(randomize_all_coverage_respects_every_drill_level_and_cap) {
    for (std::size_t level = 1; level <= FroggersModulationDrillIn::kMaxDrillLevel; ++level) {
        Fixture fx;
        fx.StepOnce(true);
        FroggersModulationDrillIn view(fx.model.BankAt(FroggersBankId::Reverb));
        for (std::size_t entered = 0; entered < level; ++entered) view.PressEncoder(0);
        auto* selected = view.BankRef().SelectedParameter();
        for (std::size_t face : {0u, 3u, 1u, 2u}) {
            RandomEvents feed;
            feed.Index(4, face);
            feed.Target(15, 1, 0, 2);
            std::size_t covered = 0;
            if (level < FroggersModulationDrillIn::kMaxDrillLevel) {
                covered = (face * 3 + 2) / 4;
                feed.Index(3, 2);
                for (std::size_t i = 0; i < covered; ++i) {
                    feed.Index(2 - i, 0);
                    feed.Target(15, 1, 0, 2);
                }
            }
            feed.Bind(fx.manager);
            REQUIRE_TRUE(!RandomizeAll(fx.manager, view, fx.model, fx.slate).partial);
            feed.Done();
            REQUIRE_TRUE(view.Level() == level && view.BankRef().SelectedParameter() == selected);
            REQUIRE_TRUE(CountModulatingSources(*selected) == 2);
            std::size_t actual = 0;
            for (std::size_t source = 0; source < 15; ++source) {
                auto* depth = selected->ModulationDepthParameter(source);
                if (!depth) continue;
                auto count = CountModulatingSources(*depth);
                REQUIRE_TRUE(count == 0 || count == 2);
                actual += count != 0;
            }
            REQUIRE_TRUE(actual == covered);
        }
    }
}

TEST_CASE(randomize_page_retains_geometric_counts_without_a_quartile_draw) {
    // Missing observable: All's optional mode must not leak into Page.
    // Green: exact scripted geometric counts 0..15, and only source picks
    // use the index feed (a zero draw uses none).
    Fixture fx;
    fx.StepOnce(true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(0);
    synth::Parameter& selected = *drillIn.BankRef().SelectedParameter();
    for (std::size_t desired = 0; desired <= 15; ++desired) {
        std::size_t coins = 0;
        std::size_t picks = 0;
        fx.manager.SetRandomSource([] { return 0.3f; },
            [&] { return coins++ < desired ? 0.9f : 0.1f; },
            [&](std::size_t maximum) {
                REQUIRE_TRUE(maximum == 15 - picks++);
                return maximum - 1;
            });
        REQUIRE_TRUE(!RandomizePage(fx.manager, drillIn).partial);
        REQUIRE_TRUE(CountModulatingSources(selected) == desired);
        REQUIRE_TRUE(picks == desired);
    }
}

// Randomize All in a knob's modulation view also draws the level below it.
// Reset Page in that view clears that level again and leaves the knob's own
// value alone.
TEST_CASE(reset_page_in_a_view_clears_the_level_below_it) {
    Fixture fx;
    fx.StepOnce(true);
    synth::Parameter& knob = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    const auto secondLevel = [&] {
        std::vector<float> set;
        for (std::size_t ix = 0; ix < 15 * 15; ++ix) {
            const synth::Parameter* depth = knob.ModulationDepthParameter(ix / 15);
            const synth::Parameter* below = depth == nullptr ? nullptr : depth->ModulationDepthParameter(ix % 15);
            for (std::size_t scene = 0; below != nullptr && scene < 2; ++scene) {
                if (below->SceneCenter(scene) != detail::kNeutralModulationDepthCenter)
                    set.push_back(below->SceneCenter(scene));
            }
        }
        return set;
    };
    FroggersModulationDrillIn view(fx.model.BankAt(FroggersBankId::Reverb));
    view.PressEncoder(0);
    for (int press = 0; press < 50 && secondLevel().empty(); ++press) RandomizeAll(fx.manager, view, fx.model, fx.slate);
    REQUIRE_TRUE(!secondLevel().empty());

    for (const synth::SceneState& pole : detail::kScenePoles) knob.HandleSetAbsolute(pole, 0.37f);
    ResetPage(fx.manager, view, fx.model);
    REQUIRE_TRUE(CountModulatingSources(knob) == 0);
    REQUIRE_TRUE(secondLevel().empty());
    REQUIRE_TRUE(knob.SceneCenter(0) == 0.37f && knob.SceneCenter(1) == 0.37f);
}

// How many levels of `parameter`'s modulation are set, counted down through set
// depths only. `stale` counts depths set below one that is not.
std::size_t LevelsSet(const synth::Parameter& parameter, std::size_t& stale, bool reachable = true) {
    std::size_t levels = 0;
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        const synth::Parameter* depth = parameter.ModulationDepthParameter(modIx);
        if (depth == nullptr) continue;
        const bool set = detail::DepthIsModulating(*depth);
        stale += set && !reachable;
        const std::size_t below = LevelsSet(*depth, stale, reachable && set);
        if (set) levels = std::max(levels, 1 + below);
    }
    return levels;
}

// Every ticket: 7, 19 and 12 of 38, whose geometric mean is 2.
TEST_CASE(random_hold_level_tickets_have_a_geometric_mean_of_two) {
    Fixture fx;
    std::array<int, 4> histogram{};
    double logSum = 0.0;
    for (std::size_t ticket = 0; ticket < 38; ++ticket) {
        fx.manager.SetRandomSource({}, {}, [ticket](std::size_t bound) {
            REQUIRE_TRUE(bound == 38);
            return ticket;
        });
        const std::size_t levels = detail::DrawModulationLevels(fx.manager);
        REQUIRE_TRUE(levels >= 1 && levels <= 3);
        ++histogram[levels];
        logSum += std::log(static_cast<double>(levels));
    }
    REQUIRE_TRUE(histogram[1] == 7 && histogram[2] == 19 && histogram[3] == 12);
    REQUIRE_TRUE(std::fabs(std::exp(logSum / 38.0) - 2.0) < 0.001);
}

// Repeated presses on one knob: each sets the levels it drew and leaves nothing
// from the press before, and no other knob moves.
TEST_CASE(random_hold_press_sets_the_levels_drawn_and_leaves_nothing_stale) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    synth::Parameter& knob = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    synth::Parameter& other = fx.model.PageParameter(FroggersBankId::Reverb, 1);
    const float otherWas = other.SceneCenter(0);
    constexpr int kPresses = 3000;
    std::array<int, 4> histogram{};
    for (int press = 0; press < kPresses; ++press) {
        const float was = knob.SceneCenter(0);
        REQUIRE_TRUE(!RandomHoldPress(fx.manager, drillIn, 0, /*takesModulation=*/true).partial);
        REQUIRE_TRUE(knob.SceneCenter(0) != was && knob.SceneCenter(0) == knob.SceneCenter(1));
        std::size_t stale = 0;
        const std::size_t levels = LevelsSet(knob, stale);
        REQUIRE_TRUE(stale == 0);
        REQUIRE_TRUE(levels >= 1 && levels <= 3);
        ++histogram[levels];
        fx.manager.CollectNeutralLocalParameters();
    }
    REQUIRE_TRUE(drillIn.Level() == 0);
    REQUIRE_TRUE(other.SceneCenter(0) == otherWas && CountModulatingSources(other) == 0);
    const std::array<double, 4> tickets{0, 7, 19, 12};
    for (std::size_t levels = 1; levels <= 3; ++levels) {
        const double p = tickets[levels] / 38.0;
        const double seen = static_cast<double>(histogram[levels]) / kPresses;
        std::cout << "  " << levels << " levels: " << 100.0 * seen << "% (law " << 100.0 * p << "%)\n";
        REQUIRE_TRUE(std::fabs(seen - p) < 5.0 * std::sqrt(p * (1.0 - p) / kPresses));
    }

    // A Loop knob takes no modulation.
    FroggersModulationDrillIn loops(fx.model.LoopBank());
    synth::Parameter& loopKnob = fx.model.LoopParameterAtSlot(0);
    const float loopWas = loopKnob.SceneCenter(0);
    RandomHoldPress(fx.manager, loops, 0, /*takesModulation=*/false);
    REQUIRE_TRUE(loopKnob.SceneCenter(0) != loopWas);
    std::size_t stale = 0;
    REQUIRE_TRUE(LevelsSet(loopKnob, stale) == 0 && stale == 0);
}

// A depth pressed in its view is redrawn with only the levels left under it, and
// the view and the knobs above it stay as they were.
TEST_CASE(random_hold_press_on_a_depth_fills_only_the_levels_under_it) {
    for (std::size_t level = 1; level <= FroggersModulationDrillIn::kMaxDrillLevel; ++level) {
        Fixture fx;
        fx.StepOnce(/*externalConnected=*/true);
        FroggersModulationDrillIn view(fx.model.BankAt(FroggersBankId::Reverb));
        for (std::size_t opened = 0; opened < level; ++opened) view.PressEncoder(0);
        REQUIRE_TRUE(view.Level() == level);
        synth::Parameter& depth = *view.BankRef().VisibleParameter(0);
        synth::Parameter& above = *view.BankRef().SelectedParameter();
        const float aboveWas = above.SceneCenter(0);
        std::array<bool, 4> seen{};
        for (int press = 0; press < 200; ++press) {
            RandomHoldPress(fx.manager, view, 0, /*takesModulation=*/true);
            REQUIRE_TRUE(detail::DepthIsModulating(depth));
            std::size_t stale = 0;
            const std::size_t below = LevelsSet(depth, stale);
            REQUIRE_TRUE(stale == 0);
            REQUIRE_TRUE(level + below <= 3);
            seen[below] = true;
        }
        for (std::size_t below = 0; below <= 3 - level; ++below) REQUIRE_TRUE(seen[below]);
        REQUIRE_TRUE(view.Level() == level && view.BankRef().SelectedParameter() == &above);
        REQUIRE_TRUE(above.SceneCenter(0) == aboveWas);
    }
}

// With Random Hold on, rebuilding an open view (an input connecting does this)
// and going back a level still only move between views.
TEST_CASE(views_reopen_and_go_back_while_random_hold_is_on) {
    Fixture fx;
    fx.StepOnce();
    FroggersModulationDrillIn view(fx.model.BankAt(FroggersBankId::Reverb));
    synth::Parameter& knob = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    const float was = knob.SceneCenter(0);
    view.PressEncoder(0);
    view.PressEncoder(0);
    fx.manager.SetRandomHeld(true);
    fx.slate.SetExternalAudioConnected(true);
    view.Refresh();
    REQUIRE_TRUE(view.Level() == 2 && view.BankRef().ShowingModulation());
    REQUIRE_TRUE(fx.manager.RandomHeld());
    for (const std::size_t level : {std::size_t{1}, std::size_t{0}}) {
        REQUIRE_TRUE(view.GoesBack(kFroggersSlotsPerBank - 1));
        view.PressEncoder(kFroggersSlotsPerBank - 1);
        REQUIRE_TRUE(view.Level() == level);
    }
    REQUIRE_TRUE(!view.BankRef().ShowingModulation() && fx.manager.RandomHeld());
    REQUIRE_TRUE(knob.SceneCenter(0) == was);
    std::size_t stale = 0;
    REQUIRE_TRUE(LevelsSet(knob, stale) == 0 && stale == 0);
}

TEST_CASE(randomize_all_does_not_override_a_held_gestures_scene_centers) {
    // Missing observable: selected routes may write a held gesture instead
    // of scene centers. The first write arms the gesture at its current
    // value and returns; the density die must preserve that framework path.
    Fixture fx;
    fx.StepOnce(true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    synth::Parameter& parameter = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    fx.manager.SelectGesture(0);
    RandomEvents feed;
    feed.PageAll(3, 15, std::vector<std::size_t>(kRandomizedTargets, 15));
    feed.Bind(fx.manager);
    REQUIRE_TRUE(!RandomizeAll(fx.manager, drillIn, fx.model, fx.slate).partial);
    feed.Done();
    std::size_t heldRoutes = 0;
    for (std::size_t source = 0; source < 15; ++source) {
        const synth::Parameter* depth = parameter.ModulationDepthParameter(source);
        REQUIRE_TRUE(depth != nullptr);
        REQUIRE_NEAR(depth->SceneCenter(0), detail::kNeutralModulationDepthCenter, 1e-6f);
        REQUIRE_NEAR(depth->SceneCenter(1), detail::kNeutralModulationDepthCenter, 1e-6f);
        REQUIRE_TRUE(depth->GestureActive(0, 0));
        REQUIRE_TRUE(depth->GestureActive(1, 0));
        REQUIRE_NEAR(depth->GestureValue(0, 0), detail::kNeutralModulationDepthCenter, 1e-6f);
        REQUIRE_NEAR(depth->GestureValue(1, 0), detail::kNeutralModulationDepthCenter, 1e-6f);
        ++heldRoutes;
    }
    REQUIRE_TRUE(heldRoutes == 15);
    REQUIRE_TRUE((fx.manager.SelectedGestureMask() & synth::GestureMask{1}) != 0);
}

// ============================================================================
// non-additivity and scene-pair semantics
// ============================================================================

// This test pins non-additivity directly (not just "never a no-op") -- two
// successive Randomize All presses must NOT exhibit the old bug's signature,
// where the nonzero-source count for a given parameter could only ever grow
// (nothing ever zeroed a previously-randomized source). Checked at BOTH
// scene poles ("non-additive in both scenes").
TEST_CASE(randomize_all_is_non_additive_two_successive_presses_can_decrease_the_count) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    synth::Parameter& focused = fx.model.PageParameter(FroggersBankId::Reverb, 0);

    auto countNonNeutral = [&](std::size_t sceneIx) {
        int count = 0;
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            synth::Parameter* depth = focused.ModulationDepthParameter(modIx);
            if (depth != nullptr && detail::DepthIsModulatingInScene(*depth, sceneIx)) {
                ++count;
            }
        }
        return count;
    };

    // Under the old additive bug, `count2 < count1` could never happen -- a
    // previously-drawn source is never zeroed, so the set (and therefore the
    // count) can only grow or stay the same across repeated presses. Under
    // the fix, each press draws an independent fresh set, so a strictly
    // smaller count on the second press must eventually be observed across
    // enough trial pairs if the fix is real.
    bool sawDecreaseScene0 = false;
    bool sawDecreaseScene1 = false;
    constexpr int kTrialPairs = 200;
    for (int trial = 0; trial < kTrialPairs; ++trial) {
        RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);
        const int count1Scene0 = countNonNeutral(0);
        const int count1Scene1 = countNonNeutral(1);

        RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);
        const int count2Scene0 = countNonNeutral(0);
        const int count2Scene1 = countNonNeutral(1);

        if (count2Scene0 < count1Scene0) {
            sawDecreaseScene0 = true;
        }
        if (count2Scene1 < count1Scene1) {
            sawDecreaseScene1 = true;
        }
        if (sawDecreaseScene0 && sawDecreaseScene1) {
            break;
        }
    }
    REQUIRE_TRUE(sawDecreaseScene0);
    REQUIRE_TRUE(sawDecreaseScene1);
}

// For each parameter Randomize All touches, the SET of nonzero-depth sources
// must be IDENTICAL in both scene poles (so the badge, which is true if ANY
// scene is nonzero, never disagrees with what a specific scene actually
// holds), while the VALUES differ per pole (so blending between scenes is
// audible).
TEST_CASE(randomize_all_scene_pair_has_identical_source_membership_but_different_values) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));

    RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);

    bool checkedAtLeastOneParameter = false;
    bool foundAValueDifference = false;
    ForEachTopLevelParameter(fx.model, [&](synth::Parameter& parameter) {
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            synth::Parameter* depth = parameter.ModulationDepthParameter(modIx);
            if (depth == nullptr) {
                continue;
            }
            checkedAtLeastOneParameter = true;
            const bool nonzeroScene0 = detail::DepthIsModulatingInScene(*depth, 0);
            const bool nonzeroScene1 = detail::DepthIsModulatingInScene(*depth, 1);
            // Identical source membership: a materialized depth that was
            // actually drawn this operation must be nonzero in BOTH poles,
            // never just one -- otherwise randomizing only scene 0 lights
            // the badge in both scenes while scene 1 reads zero.
            REQUIRE_TRUE(nonzeroScene0 == nonzeroScene1);
            if (nonzeroScene0 && depth->SceneCenter(0) != depth->SceneCenter(1)) {
                foundAValueDifference = true;
            }
        }
    });
    REQUIRE_TRUE(checkedAtLeastOneParameter);
    // Different values per pole -- otherwise scene-blending this parameter
    // would be silently inaudible despite the badge being lit.
    REQUIRE_TRUE(foundAValueDifference);
}

// ============================================================================
// default patch
// ============================================================================

// NOTE on GetRaw() vs SceneCenter(): a Parameter's GetRaw()/currentCenter_ is
// a per-SAMPLE-processed, smoothed value (Parameter::ProcessLitePhase1's
// `currentCenter_ += alpha*(targetCenter_-currentCenter_)`) that only
// updates via ParameterGroup::ProcessSamplePhase1 -- and that group-level
// call iterates ONLY topLevelParameters_ (ParameterModulation.cpp), never
// recursing into modulation-depth parameters. HandleSetAbsolute/
// HandleIncDec (both used by ApplyFroggersDefaultPatch) write directly into
// `sceneCenters_`, which SceneCenter(sceneIx) (public) reads back exactly,
// with no smoothing and no dependency on ProcessSample ever having run.
// These tests check the actual COMMANDED value via SceneCenter(0) (scene
// 0 == both leftScene and rightScene at the model's default blend=0), which
// is the precise, unambiguous assertion this file wants -- not a slewed
// display value that would need an arbitrary "settled enough" convergence
// budget to test reliably.
TEST_CASE(default_patch_shape_defaults_are_exact) {
    Fixture fx;
    ApplyFroggersDefaultPatch(fx.model);
    REQUIRE_NEAR(fx.model.PageParameter(FroggersBankId::Audio, 3).SceneCenter(0), 0.0f, 1e-6f);  // VCO1 Shape = min
    REQUIRE_NEAR(fx.model.PageParameter(FroggersBankId::Audio, 4).SceneCenter(0), 0.5f, 1e-6f);  // VCO2 Shape = 0.5
    REQUIRE_NEAR(fx.model.PageParameter(FroggersBankId::Audio, 5).SceneCenter(0), 1.0f, 1e-6f);  // VCO3 Shape = max
}

TEST_CASE(default_patch_gain_is_20_percent) {
    Fixture fx;
    ApplyFroggersDefaultPatch(fx.model);
    REQUIRE_NEAR(fx.model.PageParameter(FroggersBankId::Drive, 1).SceneCenter(0), 0.2f, 1e-6f);
}

// Follows ApplyDriveBankOverlay's own literal to Gain's slot -- Wet/Dry
// (slot 0) is a DIFFERENT control since the rename, and the overlay must
// not spill onto it: a default patch that left Wet/Dry at any nonzero value
// would ship the Drive page 20% wet instead of bypassed. Read the
// REGISTERED default straight off FroggersBankLayouts() rather than
// hardcoding 0.0f here, so this stays correct if that default is ever
// deliberately changed.
TEST_CASE(default_patch_wet_dry_reads_its_own_registered_default) {
    Fixture fx;
    ApplyFroggersDefaultPatch(fx.model);
    const float registeredDefault =
        FroggersBankLayouts()[static_cast<std::size_t>(FroggersBankId::Drive)].params[0].defaultValue;
    REQUIRE_NEAR(fx.model.PageParameter(FroggersBankId::Drive, 0).SceneCenter(0), registeredDefault, 1e-6f);
}

TEST_CASE(default_patch_cross_vco_pitch_depths_have_correct_sign_and_source) {
    Fixture fx;
    ApplyFroggersDefaultPatch(fx.model);

    synth::Parameter& vco1Pitch = fx.model.PageParameter(FroggersBankId::Audio, 0);
    synth::Parameter& vco2Pitch = fx.model.PageParameter(FroggersBankId::Audio, 1);
    synth::Parameter& vco3Pitch = fx.model.PageParameter(FroggersBankId::Audio, 2);

    constexpr float kNeutral = detail::kNeutralModulationDepthCenter;

    // VCO1 pitch <- +1 detent from VCO2 audio (7) and VCO3 audio (8).
    REQUIRE_TRUE(vco1Pitch.ModulationDepthParameter(kModSlotVco2Audio)->SceneCenter(0) > kNeutral);
    REQUIRE_TRUE(vco1Pitch.ModulationDepthParameter(kModSlotVco3Audio)->SceneCenter(0) > kNeutral);
    REQUIRE_TRUE(vco1Pitch.ModulationDepthParameter(kModSlotVco1Audio) == nullptr);  // no self-modulation

    // VCO2 pitch <- -1 detent from VCO1 audio (6) and VCO3 audio (8).
    REQUIRE_TRUE(vco2Pitch.ModulationDepthParameter(kModSlotVco1Audio)->SceneCenter(0) < kNeutral);
    REQUIRE_TRUE(vco2Pitch.ModulationDepthParameter(kModSlotVco3Audio)->SceneCenter(0) < kNeutral);
    REQUIRE_TRUE(vco2Pitch.ModulationDepthParameter(kModSlotVco2Audio) == nullptr);

    // VCO3 pitch <- +1 detent from VCO1 audio (6) and VCO2 audio (7).
    REQUIRE_TRUE(vco3Pitch.ModulationDepthParameter(kModSlotVco1Audio)->SceneCenter(0) > kNeutral);
    REQUIRE_TRUE(vco3Pitch.ModulationDepthParameter(kModSlotVco2Audio)->SceneCenter(0) > kNeutral);
    REQUIRE_TRUE(vco3Pitch.ModulationDepthParameter(kModSlotVco3Audio) == nullptr);

    // Exactly one detent's magnitude (1/100, this port's placeholder
    // quantum -- see ApplyFroggersDefaultPatch's comment) away from neutral,
    // not some other arbitrary offset.
    constexpr float kDetent = 1.0f / 100.0f;
    REQUIRE_NEAR(vco1Pitch.ModulationDepthParameter(kModSlotVco2Audio)->SceneCenter(0), kNeutral + kDetent, 1e-5f);
    REQUIRE_NEAR(vco2Pitch.ModulationDepthParameter(kModSlotVco1Audio)->SceneCenter(0), kNeutral - kDetent, 1e-5f);
}

// Scene 2 (SceneCenter(1)) must be the MIRROR of scene 1 (SceneCenter(0))
// for each of the three VCO shapes -- asserted as the computed relationship
// `scene2 == 1.0 - scene1`, not as three more hardcoded literals, so this
// test actually pins the mirror property rather than merely re-stating two
// independent lists of numbers.
TEST_CASE(default_patch_scene2_vco_shapes_are_the_mirror_of_scene1) {
    Fixture fx;
    ApplyFroggersDefaultPatch(fx.model);

    for (std::size_t vcoIx = 0; vcoIx < 3; ++vcoIx) {
        synth::Parameter& shapeParam = fx.model.PageParameter(FroggersBankId::Audio, 3 + vcoIx);
        const float scene1 = shapeParam.SceneCenter(0);
        const float scene2 = shapeParam.SceneCenter(1);
        REQUIRE_NEAR(scene2, 1.0f - scene1, 1e-6f);
    }
    // Scene 1 itself is unchanged from the pre-C1 defaults (pinned again
    // here, alongside the mirror check, so a future edit cannot satisfy the
    // mirror relationship by drifting scene 1 instead of deriving scene 2).
    REQUIRE_NEAR(fx.model.PageParameter(FroggersBankId::Audio, 3).SceneCenter(0), 0.0f, 1e-6f);
    REQUIRE_NEAR(fx.model.PageParameter(FroggersBankId::Audio, 4).SceneCenter(0), 0.5f, 1e-6f);
    REQUIRE_NEAR(fx.model.PageParameter(FroggersBankId::Audio, 5).SceneCenter(0), 1.0f, 1e-6f);
}

// The light cross-VCO pitch-modulation depths must be PRESENT and EQUAL in
// both scene poles -- same source set (already covered by the sign/source
// test above via SceneCenter(0)), same magnitude in scene 2 as in scene 1.
TEST_CASE(default_patch_cross_vco_pitch_depths_equal_in_both_scene_poles) {
    Fixture fx;
    ApplyFroggersDefaultPatch(fx.model);

    synth::Parameter& vco1Pitch = fx.model.PageParameter(FroggersBankId::Audio, 0);
    synth::Parameter& vco2Pitch = fx.model.PageParameter(FroggersBankId::Audio, 1);
    synth::Parameter& vco3Pitch = fx.model.PageParameter(FroggersBankId::Audio, 2);

    const std::array<std::pair<synth::Parameter*, std::size_t>, 6> depths{{
        {&vco1Pitch, kModSlotVco2Audio},
        {&vco1Pitch, kModSlotVco3Audio},
        {&vco2Pitch, kModSlotVco1Audio},
        {&vco2Pitch, kModSlotVco3Audio},
        {&vco3Pitch, kModSlotVco1Audio},
        {&vco3Pitch, kModSlotVco2Audio},
    }};
    for (const auto& [param, modIx] : depths) {
        synth::Parameter* depth = param->ModulationDepthParameter(modIx);
        REQUIRE_TRUE(depth != nullptr);  // present in both poles (materialized once, applies to both)
        REQUIRE_NEAR(depth->SceneCenter(0), depth->SceneCenter(1), 1e-6f);  // equal in both poles
    }
}

TEST_CASE(default_patch_touches_no_parameter_outside_the_enumerated_set) {
    // Baseline: an unmodified model (no default patch applied).
    Fixture baselineFx;
    // Patched: the same construction, WITH the default patch applied.
    Fixture patchedFx;
    ApplyFroggersDefaultPatch(patchedFx.model);

    // Every top-level parameter's OWN scene-center value must match the
    // baseline exactly, except the three enumerated Shape controls and the
    // one enumerated Gain control.
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        const auto bankId = static_cast<FroggersBankId>(bankIx);
        for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
            const bool isEnumeratedShape = bankId == FroggersBankId::Audio && paramIx >= 3 && paramIx <= 5;
            const bool isEnumeratedDrive = bankId == FroggersBankId::Drive && paramIx == 1;
            const float baseline = baselineFx.model.PageParameter(bankId, paramIx).SceneCenter(0);
            const float patched = patchedFx.model.PageParameter(bankId, paramIx).SceneCenter(0);
            if (isEnumeratedShape || isEnumeratedDrive) {
                continue;  // checked exactly by the two tests above
            }
            REQUIRE_NEAR(patched, baseline, 1e-9f);
        }
        REQUIRE_NEAR(patchedFx.model.Crispy(bankId).SceneCenter(0), baselineFx.model.Crispy(bankId).SceneCenter(0), 1e-9f);
    }
    REQUIRE_NEAR(patchedFx.model.Crunchy().SceneCenter(0), baselineFx.model.Crunchy().SceneCenter(0), 1e-9f);

    // No depth parameter exists anywhere EXCEPT the six enumerated
    // (VCO-pitch, VCO-audio-source) pairs.
    ForEachTopLevelParameter(patchedFx.model, [&](synth::Parameter& parameter) {
        const bool isVco1Pitch = &parameter == &patchedFx.model.PageParameter(FroggersBankId::Audio, 0);
        const bool isVco2Pitch = &parameter == &patchedFx.model.PageParameter(FroggersBankId::Audio, 1);
        const bool isVco3Pitch = &parameter == &patchedFx.model.PageParameter(FroggersBankId::Audio, 2);
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            const bool isEnumeratedDepth =
                (isVco1Pitch && (modIx == kModSlotVco2Audio || modIx == kModSlotVco3Audio)) ||
                (isVco2Pitch && (modIx == kModSlotVco1Audio || modIx == kModSlotVco3Audio)) ||
                (isVco3Pitch && (modIx == kModSlotVco1Audio || modIx == kModSlotVco2Audio));
            if (isEnumeratedDepth) {
                continue;
            }
            REQUIRE_TRUE(parameter.ModulationDepthParameter(modIx) == nullptr);
        }
    });
}

// ============================================================================
// ResetPage/ResetAll (model layer)
// ============================================================================

// Snapshot of one top-level parameter's own value (both scene poles) plus,
// for every modulator slot, whether a depth is materialized there and if so
// its own value (both poles) -- shared by the "only the intended set
// changed" tests below, so the before/after comparison logic is written
// exactly once.
struct ParamSnapshot {
    float v0 = 0.0f;
    float v1 = 0.0f;
    std::array<std::optional<std::pair<float, float>>, FroggersParameterModel::kNumModulators> depths{};
};

ParamSnapshot SnapshotParameter(synth::Parameter& parameter) {
    ParamSnapshot snap;
    snap.v0 = parameter.SceneCenter(0);
    snap.v1 = parameter.SceneCenter(1);
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        synth::Parameter* depth = parameter.ModulationDepthParameter(modIx);
        if (depth != nullptr) {
            snap.depths[modIx] = std::make_pair(depth->SceneCenter(0), depth->SceneCenter(1));
        }
    }
    return snap;
}

std::vector<std::pair<synth::Parameter*, ParamSnapshot>> SnapshotAllTopLevelParameters(FroggersParameterModel& model) {
    std::vector<std::pair<synth::Parameter*, ParamSnapshot>> snapshots;
    ForEachTopLevelParameter(model, [&](synth::Parameter& parameter) {
        snapshots.push_back({&parameter, SnapshotParameter(parameter)});
    });
    return snapshots;
}

void RequireParameterUnchanged(synth::Parameter& parameter, const ParamSnapshot& before) {
    REQUIRE_NEAR(parameter.SceneCenter(0), before.v0, 1e-9f);
    REQUIRE_NEAR(parameter.SceneCenter(1), before.v1, 1e-9f);
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        synth::Parameter* depth = parameter.ModulationDepthParameter(modIx);
        if (!before.depths[modIx].has_value()) {
            REQUIRE_TRUE(depth == nullptr);
            continue;
        }
        REQUIRE_TRUE(depth != nullptr);
        REQUIRE_NEAR(depth->SceneCenter(0), before.depths[modIx]->first, 1e-9f);
        REQUIRE_NEAR(depth->SceneCenter(1), before.depths[modIx]->second, 1e-9f);
    }
}

bool IsOnBankPage(synth::Parameter* candidate, FroggersParameterModel& model, FroggersBankId bankId) {
    if (candidate == &model.Crispy(bankId)) {
        return true;
    }
    for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
        if (candidate == &model.PageParameter(bankId, paramIx)) {
            return true;
        }
    }
    return false;
}

// ----------------------------------------------------------------------------
// Fresh-instance oracle: Reset's own correctness standard is "matches a
// freshly constructed model with the default patch applied" -- not a
// hand-written literal, since a bank's own default is 0.0f for most
// parameters but not all (FroggersBankLayouts()'s own defaultValue field,
// plus the Audio/Drive overlays). An unmaterialized depth reads as neutral,
// the same as a materialized-and-neutral one (an absent depth modulates
// nothing either way), so the comparison below treats the two as equal
// rather than requiring identical materialization -- Reset never
// de-materializes a depth it once touched, so a Reset instance and a truly
// fresh one can disagree on WHETHER a depth Parameter exists while still
// agreeing on what it means.
// ----------------------------------------------------------------------------

std::pair<float, float> EffectiveDepthValue(const ParamSnapshot& snap, std::size_t modIx) {
    if (!snap.depths[modIx].has_value()) {
        return {detail::kNeutralModulationDepthCenter, detail::kNeutralModulationDepthCenter};
    }
    return *snap.depths[modIx];
}

bool ParameterDiffersFromDefaultPatch(synth::Parameter& parameter, synth::Parameter& reference, float tolerance) {
    const ParamSnapshot actual = SnapshotParameter(parameter);
    const ParamSnapshot expected = SnapshotParameter(reference);
    if (std::fabs(actual.v0 - expected.v0) > tolerance || std::fabs(actual.v1 - expected.v1) > tolerance) {
        return true;
    }
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        const auto [actualD0, actualD1] = EffectiveDepthValue(actual, modIx);
        const auto [expectedD0, expectedD1] = EffectiveDepthValue(expected, modIx);
        if (std::fabs(actualD0 - expectedD0) > tolerance || std::fabs(actualD1 - expectedD1) > tolerance) {
            return true;
        }
    }
    return false;
}

void RequireParameterMatchesDefaultPatch(synth::Parameter& parameter, synth::Parameter& reference) {
    constexpr float kTol = 1e-6f;
    const ParamSnapshot actual = SnapshotParameter(parameter);
    const ParamSnapshot expected = SnapshotParameter(reference);
    REQUIRE_NEAR(actual.v0, expected.v0, kTol);
    REQUIRE_NEAR(actual.v1, expected.v1, kTol);
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        const auto [actualD0, actualD1] = EffectiveDepthValue(actual, modIx);
        const auto [expectedD0, expectedD1] = EffectiveDepthValue(expected, modIx);
        REQUIRE_NEAR(actualD0, expectedD0, kTol);
        REQUIRE_NEAR(actualD1, expectedD1, kTol);
    }
}

void RequireModelMatchesFreshDefaultPatch(FroggersParameterModel& actualModel, FroggersParameterModel& referenceModel) {
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        const auto bankId = static_cast<FroggersBankId>(bankIx);
        for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
            RequireParameterMatchesDefaultPatch(actualModel.PageParameter(bankId, paramIx),
                                                 referenceModel.PageParameter(bankId, paramIx));
        }
        RequireParameterMatchesDefaultPatch(actualModel.Crispy(bankId), referenceModel.Crispy(bankId));
    }
    RequireParameterMatchesDefaultPatch(actualModel.Crunchy(), referenceModel.Crunchy());
}

// ----------------------------------------------------------------------------
// "ResetPage clears only the current bank" / "ResetAll clears every bank"
// ----------------------------------------------------------------------------

TEST_CASE(reset_page_clears_only_current_bank_values_and_depths) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));

    // Give every bank non-neutral page-parameter values, non-neutral Crispy
    // values, and materialized, non-neutral depths, so ResetPage has
    // something real to clear on Reverb and something real to prove
    // untouched everywhere else.
    RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        FroggersModulationDrillIn pageDrill(fx.model.BankAt(static_cast<FroggersBankId>(bankIx)));
        RandomizePage(fx.manager, pageDrill);
    }

    Fixture reference;
    ApplyFroggersDefaultPatch(reference.model);

    const auto before = SnapshotAllTopLevelParameters(fx.model);

    // Positive control: confirm the setup above actually moved Reverb's own
    // page away from the default patch -- a materialized non-neutral depth,
    // and at least one value -- before trusting "matches the default patch
    // after" as meaningful.
    bool reverbHadNonNeutralDepthBefore = false;
    bool reverbValueMovedBefore = false;
    for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
        synth::Parameter& p = fx.model.PageParameter(FroggersBankId::Reverb, paramIx);
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            synth::Parameter* depth = p.ModulationDepthParameter(modIx);
            if (depth != nullptr && detail::DepthIsModulating(*depth)) {
                reverbHadNonNeutralDepthBefore = true;
            }
        }
        if (ParameterDiffersFromDefaultPatch(p, reference.model.PageParameter(FroggersBankId::Reverb, paramIx), 0.05f)) {
            reverbValueMovedBefore = true;
        }
    }
    REQUIRE_TRUE(reverbHadNonNeutralDepthBefore);
    REQUIRE_TRUE(reverbValueMovedBefore);

    ResetPage(fx.manager, drillIn, fx.model);  // drillIn is still Level()==0, on Reverb

    bool anyReverbDepthCheckedAfter = false;
    for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
        synth::Parameter& p = fx.model.PageParameter(FroggersBankId::Reverb, paramIx);
        RequireParameterMatchesDefaultPatch(p, reference.model.PageParameter(FroggersBankId::Reverb, paramIx));
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            if (p.ModulationDepthParameter(modIx) != nullptr) {
                anyReverbDepthCheckedAfter = true;
            }
        }
    }
    RequireParameterMatchesDefaultPatch(fx.model.Crispy(FroggersBankId::Reverb),
                                         reference.model.Crispy(FroggersBankId::Reverb));
    REQUIRE_TRUE(anyReverbDepthCheckedAfter);

    // Every OTHER top-level parameter (five other banks' page params +
    // Crispy, and Crunchy) is completely untouched -- own value AND every
    // materialized depth, both poles.
    for (const auto& [paramPtr, snap] : before) {
        if (IsOnBankPage(paramPtr, fx.model, FroggersBankId::Reverb)) {
            continue;  // checked above.
        }
        RequireParameterUnchanged(*paramPtr, snap);
    }
}

TEST_CASE(reset_page_on_audio_restores_shapes_and_pitch_detents_while_other_banks_stay_untouched) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Audio));

    RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        FroggersModulationDrillIn pageDrill(fx.model.BankAt(static_cast<FroggersBankId>(bankIx)));
        RandomizePage(fx.manager, pageDrill);
    }

    Fixture reference;
    ApplyFroggersDefaultPatch(reference.model);

    // Positive control: the randomize above genuinely moved Audio's own
    // page (shapes and/or pitch detents included) away from the default
    // patch.
    bool audioMovedBefore = false;
    for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
        if (ParameterDiffersFromDefaultPatch(fx.model.PageParameter(FroggersBankId::Audio, paramIx),
                                              reference.model.PageParameter(FroggersBankId::Audio, paramIx), 0.05f)) {
            audioMovedBefore = true;
        }
    }
    REQUIRE_TRUE(audioMovedBefore);

    const auto before = SnapshotAllTopLevelParameters(fx.model);

    ResetPage(fx.manager, drillIn, fx.model);  // drillIn is still Level()==0, on Audio

    // Audio's own slice -- values (shapes included) and depths (the six
    // cross-VCO pitch detents included) -- matches the default patch
    // exactly, not a flat zero/neutral clear.
    for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
        RequireParameterMatchesDefaultPatch(fx.model.PageParameter(FroggersBankId::Audio, paramIx),
                                             reference.model.PageParameter(FroggersBankId::Audio, paramIx));
    }
    RequireParameterMatchesDefaultPatch(fx.model.Crispy(FroggersBankId::Audio),
                                         reference.model.Crispy(FroggersBankId::Audio));

    // Every other bank (and Crunchy) is completely untouched from its
    // pre-reset (still-randomized) state.
    for (const auto& [paramPtr, snap] : before) {
        if (IsOnBankPage(paramPtr, fx.model, FroggersBankId::Audio)) {
            continue;  // checked above.
        }
        RequireParameterUnchanged(*paramPtr, snap);
    }
}

TEST_CASE(reset_all_matches_a_freshly_constructed_default_patch_instance_field_for_field) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));

    RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);  // values+depths on all 6 banks' page params
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        FroggersModulationDrillIn pageDrill(fx.model.BankAt(static_cast<FroggersBankId>(bankIx)));
        RandomizePage(fx.manager, pageDrill);  // Crispy on every bank -- Randomize All itself excludes it
    }
    // RandomizeAll/RandomizePage never touch Crunchy -- perturb it by hand
    // so Reset All's own "Crunchy is global too" behaviour has something
    // real to prove.
    constexpr float kPerturbedCrunchy = 0.73f;
    fx.model.Crunchy().SceneCenter(0) = kPerturbedCrunchy;
    fx.model.Crunchy().SceneCenter(1) = kPerturbedCrunchy;

    Fixture reference;
    ApplyFroggersDefaultPatch(reference.model);

    // Positive control: confirm the setup above genuinely moved every
    // bank's own page, every bank's Crispy, and Crunchy away from the
    // default patch -- a reset that "matches" a patch that never moved
    // would be void, not passing. A random draw can coincidentally land a
    // bank's own Crispy within tolerance of its default value, so retry that
    // bank's own RandomizePage a bounded number of times (P(20 straight
    // coincidences) is astronomically small) rather than accepting an
    // occasional spurious failure here.
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        const auto bankId = static_cast<FroggersBankId>(bankIx);
        FroggersModulationDrillIn pageDrill(fx.model.BankAt(bankId));
        bool bankMoved = false;
        bool crispyMoved = false;
        for (int attempt = 0; attempt < 20 && !(bankMoved && crispyMoved); ++attempt) {
            for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
                if (ParameterDiffersFromDefaultPatch(fx.model.PageParameter(bankId, paramIx),
                                                      reference.model.PageParameter(bankId, paramIx), 0.05f)) {
                    bankMoved = true;
                }
            }
            crispyMoved =
                ParameterDiffersFromDefaultPatch(fx.model.Crispy(bankId), reference.model.Crispy(bankId), 0.05f);
            if (!(bankMoved && crispyMoved)) {
                RandomizePage(fx.manager, pageDrill);  // Crispy on this bank -- Randomize All itself excludes it
            }
        }
        REQUIRE_TRUE(bankMoved);
        REQUIRE_TRUE(crispyMoved);
    }
    REQUIRE_TRUE(ParameterDiffersFromDefaultPatch(fx.model.Crunchy(), reference.model.Crunchy(), 0.05f));

    ResetAll(fx.manager, drillIn, fx.model);  // Level()==0

    // The whole instrument -- every bank's page, every bank's Crispy, and
    // the shared Crunchy, both scene poles, every materialized depth --
    // matches a freshly constructed, freshly patched instance field for
    // field.
    RequireModelMatchesFreshDefaultPatch(fx.model, reference.model);
}

TEST_CASE(reset_page_never_touches_crunchy) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    synth::Parameter& crunchy = fx.model.Crunchy();
    // Deliberately non-zero, non-neutral, non-default: Crunchy's own
    // ParameterConfig default is already 0.0f, so checking against that
    // default alone would not distinguish "never touched" from "touched and
    // reset to 0.0" -- this perturbation makes the check real.
    constexpr float kPerturbed = 0.73f;
    crunchy.SceneCenter(0) = kPerturbed;
    crunchy.SceneCenter(1) = kPerturbed;

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    ResetPage(fx.manager, drillIn, fx.model);
    REQUIRE_TRUE(crunchy.SceneCenter(0) == kPerturbed);
    REQUIRE_TRUE(crunchy.SceneCenter(1) == kPerturbed);
}

TEST_CASE(reset_all_resets_crunchy_to_its_default) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    synth::Parameter& crunchy = fx.model.Crunchy();
    // Comfortably away from Crunchy's own default (0.0f, its
    // ParameterConfig's own struct default -- see FroggersParameters.hpp's
    // Crunchy registration) so "reads its default after" is a real check,
    // not a 0.0-before/0.0-after tautology.
    constexpr float kPerturbed = 0.73f;
    crunchy.SceneCenter(0) = kPerturbed;
    crunchy.SceneCenter(1) = kPerturbed;
    // Crunchy's own modulation depths are part of "Crunchy reverts to its
    // default" too, not just its value.
    synth::Parameter* crunchyDepth = crunchy.EnsureModulationDepth(kModSlotRandomSh1);
    REQUIRE_TRUE(crunchyDepth != nullptr);
    crunchyDepth->SceneCenter(0) = 0.9f;
    crunchyDepth->SceneCenter(1) = 0.9f;

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    ResetAll(fx.manager, drillIn, fx.model);  // Level()==0, global

    constexpr float kTol = 1e-6f;
    REQUIRE_NEAR(crunchy.SceneCenter(0), 0.0f, kTol);
    REQUIRE_NEAR(crunchy.SceneCenter(1), 0.0f, kTol);
    REQUIRE_NEAR(crunchyDepth->SceneCenter(0), detail::kNeutralModulationDepthCenter, kTol);
    REQUIRE_NEAR(crunchyDepth->SceneCenter(1), detail::kNeutralModulationDepthCenter, kTol);
}

// ----------------------------------------------------------------------------
// The trap: a depth's "off" is NEUTRAL (0.5), never 0.0.
// ----------------------------------------------------------------------------

TEST_CASE(reset_depths_read_neutral_not_zero_the_trap_is_not_reintroduced) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    drillIn.PressEncoder(0);  // -> level 1: materializes all 15 depth cells on Reverb param 0
    REQUIRE_TRUE(drillIn.Level() == 1);
    synth::Parameter& focused = fx.model.PageParameter(FroggersBankId::Reverb, 0);

    // RandomizePage draws 0 sources on 50% of calls (see
    // FroggersModulation.hpp's count table), so a single draw is not
    // guaranteed to leave a non-neutral depth to reset -- retry a bounded
    // number of times (P(20 straight no-ops) is astronomically small) until
    // one lands, rather than accepting an occasional spurious failure here.
    bool anyNonNeutralBefore = false;
    for (int attempt = 0; attempt < 20 && !anyNonNeutralBefore; ++attempt) {
        RandomizePage(fx.manager, drillIn);  // give the depths real, non-neutral values first
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            synth::Parameter* depth = focused.ModulationDepthParameter(modIx);
            if (depth != nullptr && detail::DepthIsModulating(*depth)) {
                anyNonNeutralBefore = true;
            }
        }
    }
    // Positive control: confirm at least one depth is genuinely non-neutral
    // before reset.
    REQUIRE_TRUE(anyNonNeutralBefore);

    ResetPage(fx.manager, drillIn, fx.model);  // Level()==1: resets focused's own depths

    constexpr float kNeutral = detail::kNeutralModulationDepthCenter;  // 0.5f
    constexpr float kTol = 1e-6f;
    bool anyDepthChecked = false;
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        synth::Parameter* depth = focused.ModulationDepthParameter(modIx);
        if (depth == nullptr) {
            continue;
        }
        anyDepthChecked = true;
        // The trap, pinned directly: NEUTRAL (0.5), not zero. This tight a
        // tolerance against 0.5 would catch a reset that wrote literal 0.0
        // (full negative depth, the opposite of off) -- 0.5 and 0.0 differ
        // by 0.5, five orders of magnitude past kTol.
        REQUIRE_NEAR(depth->SceneCenter(0), kNeutral, kTol);
        REQUIRE_NEAR(depth->SceneCenter(1), kNeutral, kTol);
        REQUIRE_TRUE(depth->SceneCenter(0) != 0.0f);
        REQUIRE_TRUE(depth->SceneCenter(1) != 0.0f);
    }
    REQUIRE_TRUE(anyDepthChecked);
}

// ----------------------------------------------------------------------------
// Reset mirrors Randomize's own scope at the same drill level.
// ----------------------------------------------------------------------------

TEST_CASE(reset_page_drilled_in_acts_on_only_the_selected_parameters_own_depths) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    synth::Parameter& focused = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    synth::Parameter& sibling = fx.model.PageParameter(FroggersBankId::Reverb, 2);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));

    // Give `focused` real, materialized, non-neutral depths.
    drillIn.PressEncoder(0);  // -> level 1 on `focused`
    RandomizePage(fx.manager, drillIn);
    drillIn.Back();
    REQUIRE_TRUE(drillIn.Level() == 0);

    // Give `sibling` its OWN real, materialized, non-neutral depths, via the
    // SAME drillIn (never two concurrent drill-ins on one Bank -- Bank's
    // selection state is shared, app-side level tracking is not).
    drillIn.PressEncoder(2);  // -> level 1 on `sibling`
    RandomizePage(fx.manager, drillIn);
    drillIn.Back();
    REQUIRE_TRUE(drillIn.Level() == 0);

    // Re-open `focused` (its own non-neutral depths from above survive --
    // Deselect()'s CollectNeutralLocalParameters() only reclaims depths
    // still at their neutral default, not ones actually written).
    drillIn.PressEncoder(0);  // -> level 1 on `focused` again
    REQUIRE_TRUE(drillIn.Level() == 1);
    REQUIRE_TRUE(drillIn.BankRef().SelectedParameter() == &focused);

    // Perturb `focused`'s own value to something distinctive and non-default
    // so "Reset leaves it alone at this drill level" is a real check, not a
    // 0.0-before/0.0-after tautology.
    constexpr float kPerturbedValue = 0.37f;
    focused.SceneCenter(0) = kPerturbedValue;
    focused.SceneCenter(1) = kPerturbedValue;

    const auto siblingBefore = SnapshotParameter(sibling);

    ResetPage(fx.manager, drillIn, fx.model);  // drillIn still at Level()==1 on `focused`

    // `focused`'s own depths -- RandomizeParameterModulationDepths's exact
    // target set at this drill level -- are all neutral now.
    constexpr float kNeutral = detail::kNeutralModulationDepthCenter;
    constexpr float kTol = 1e-6f;
    bool anyFocusedDepthChecked = false;
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        synth::Parameter* depth = focused.ModulationDepthParameter(modIx);
        if (depth == nullptr) {
            continue;
        }
        anyFocusedDepthChecked = true;
        REQUIRE_NEAR(depth->SceneCenter(0), kNeutral, kTol);
        REQUIRE_NEAR(depth->SceneCenter(1), kNeutral, kTol);
    }
    REQUIRE_TRUE(anyFocusedDepthChecked);

    // `focused`'s OWN value is untouched -- Randomize never writes to it at
    // this level either (only to its depth children), so Reset matching
    // Randomize's scope must leave it alone too.
    REQUIRE_NEAR(focused.SceneCenter(0), kPerturbedValue, kTol);
    REQUIRE_NEAR(focused.SceneCenter(1), kPerturbedValue, kTol);

    // `sibling` -- a different top-level parameter's own depths, never the
    // selected one -- is completely untouched.
    RequireParameterUnchanged(sibling, siblingBefore);
}

// ----------------------------------------------------------------------------
// Drilled-in reset on the Audio bank's pitch parameters: the default patch
// itself gives two of the fifteen depth cells a non-neutral value, so
// resetting them must land back on that detent, not neutral -- the same
// "0.0 is not off" class of trap as above, one level up (a whole depth
// carrying the wrong default, not just the wrong zero).
// ----------------------------------------------------------------------------

TEST_CASE(reset_page_drilled_into_audio_pitch_restores_its_default_patch_detent_not_neutral) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Audio));
    drillIn.PressEncoder(0);  // -> level 1: materializes all 15 depth cells on VCO1 pitch
    REQUIRE_TRUE(drillIn.Level() == 1);
    synth::Parameter& vco1Pitch = fx.model.PageParameter(FroggersBankId::Audio, 0);

    Fixture reference;
    ApplyFroggersDefaultPatch(reference.model);
    synth::Parameter& referenceVco1Pitch = reference.model.PageParameter(FroggersBankId::Audio, 0);

    // The two depths the default patch itself sets a detent on. Perturb
    // both away from that detent so "restores it" is a real check.
    synth::Parameter* detentFromVco2 = vco1Pitch.ModulationDepthParameter(kModSlotVco2Audio);
    synth::Parameter* detentFromVco3 = vco1Pitch.ModulationDepthParameter(kModSlotVco3Audio);
    REQUIRE_TRUE(detentFromVco2 != nullptr);
    REQUIRE_TRUE(detentFromVco3 != nullptr);
    constexpr float kPerturbed = 0.9f;
    detentFromVco2->SceneCenter(0) = kPerturbed;
    detentFromVco2->SceneCenter(1) = kPerturbed;
    detentFromVco3->SceneCenter(0) = kPerturbed;
    detentFromVco3->SceneCenter(1) = kPerturbed;

    // Positive control: the perturbation above genuinely moved both depths
    // away from their default-patch detent value.
    synth::Parameter* referenceDetentFromVco2 = referenceVco1Pitch.ModulationDepthParameter(kModSlotVco2Audio);
    synth::Parameter* referenceDetentFromVco3 = referenceVco1Pitch.ModulationDepthParameter(kModSlotVco3Audio);
    REQUIRE_TRUE(referenceDetentFromVco2 != nullptr);
    REQUIRE_TRUE(referenceDetentFromVco3 != nullptr);
    REQUIRE_TRUE(std::fabs(detentFromVco2->SceneCenter(0) - referenceDetentFromVco2->SceneCenter(0)) > 0.05f);
    REQUIRE_TRUE(std::fabs(detentFromVco3->SceneCenter(0) - referenceDetentFromVco3->SceneCenter(0)) > 0.05f);

    ResetPage(fx.manager, drillIn, fx.model);  // Level()==1: resets vco1Pitch's own depths

    // Every one of VCO1 pitch's depths -- the two detents included -- now
    // matches the default patch exactly, not a flat neutral clear.
    RequireParameterMatchesDefaultPatch(vco1Pitch, referenceVco1Pitch);

    // The trap, pinned directly: the two detents are nowhere near neutral.
    constexpr float kNeutral = detail::kNeutralModulationDepthCenter;
    REQUIRE_TRUE(std::fabs(detentFromVco2->SceneCenter(0) - kNeutral) > 0.005f);
    REQUIRE_TRUE(std::fabs(detentFromVco3->SceneCenter(0) - kNeutral) > 0.005f);
}

TEST_CASE(reset_all_drilled_into_audio_pitch_restores_its_default_patch_detent_not_neutral) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Audio));
    drillIn.PressEncoder(1);  // -> level 1: materializes all 15 depth cells on VCO2 pitch
    REQUIRE_TRUE(drillIn.Level() == 1);
    synth::Parameter& vco2Pitch = fx.model.PageParameter(FroggersBankId::Audio, 1);

    Fixture reference;
    ApplyFroggersDefaultPatch(reference.model);
    synth::Parameter& referenceVco2Pitch = reference.model.PageParameter(FroggersBankId::Audio, 1);

    synth::Parameter* detentFromVco1 = vco2Pitch.ModulationDepthParameter(kModSlotVco1Audio);
    REQUIRE_TRUE(detentFromVco1 != nullptr);
    constexpr float kPerturbed = 0.05f;
    detentFromVco1->SceneCenter(0) = kPerturbed;
    detentFromVco1->SceneCenter(1) = kPerturbed;

    // Positive control.
    synth::Parameter* referenceDetentFromVco1 = referenceVco2Pitch.ModulationDepthParameter(kModSlotVco1Audio);
    REQUIRE_TRUE(referenceDetentFromVco1 != nullptr);
    REQUIRE_TRUE(std::fabs(detentFromVco1->SceneCenter(0) - referenceDetentFromVco1->SceneCenter(0)) > 0.05f);

    ResetAll(fx.manager, drillIn, fx.model);  // Level()==1

    RequireParameterMatchesDefaultPatch(vco2Pitch, referenceVco2Pitch);
}

// ============================================================================
// A held gesture button does not change what Reset does.
// ============================================================================

TEST_CASE(reset_with_a_gesture_button_held_matches_a_fresh_launch) {
    Fixture fx;
    fx.StepOnce(/*externalConnected=*/true);
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));

    // Dirty the whole instrument first, same setup
    // reset_all_matches_a_freshly_constructed_default_patch_instance_field_for_field
    // above uses, so the post-reset match below is a real check, not a
    // both-sides-untouched tautology.
    RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        FroggersModulationDrillIn pageDrill(fx.model.BankAt(static_cast<FroggersBankId>(bankIx)));
        RandomizePage(fx.manager, pageDrill);
    }
    constexpr float kPerturbedCrunchy = 0.73f;
    fx.model.Crunchy().SceneCenter(0) = kPerturbedCrunchy;
    fx.model.Crunchy().SceneCenter(1) = kPerturbedCrunchy;
    // Positive control: Crunchy is genuinely away from its own default
    // (0.0f) before Reset All runs below.
    REQUIRE_TRUE(std::fabs(fx.model.Crunchy().SceneCenter(0)) > 0.05f);

    // Join a knob to gesture 0, exactly as the operator would while holding
    // Hold Gesture Select and turning a knob.
    constexpr std::size_t kHeldGesture = 0;
    synth::Parameter& knob = fx.model.PageParameter(FroggersBankId::Audio, 0);
    knob.SetGestureActive(0, kHeldGesture, true);
    knob.SetGestureActive(1, kHeldGesture, true);
    REQUIRE_TRUE(knob.GestureActive(0, kHeldGesture));

    // Hold gesture 0 selected through the reset -- a held Hold Gesture
    // Select button leaves the gesture selected exactly this way.
    fx.manager.SelectGesture(kHeldGesture);
    const synth::GestureMask kHeldMask = synth::GestureMask{1} << kHeldGesture;
    REQUIRE_TRUE((fx.manager.SelectedGestureMask() & kHeldMask) != 0);

    ResetAll(fx.manager, drillIn, fx.model);  // Level()==0, global, gesture 0 held throughout

    // No knob -- any page parameter, any Crispy, or Crunchy -- is in any
    // gesture afterward.
    ForEachTopLevelParameter(fx.model, [&](synth::Parameter& param) {
        REQUIRE_TRUE(!param.GestureActive(0, kHeldGesture));
        REQUIRE_TRUE(!param.GestureActive(1, kHeldGesture));
    });

    // Gesture 0 is still selected afterward: Reset All never reads the
    // selected gestures, and the deselect/reselect bracket around its own
    // work restores the selection before returning.
    REQUIRE_TRUE((fx.manager.SelectedGestureMask() & kHeldMask) != 0);

    // The six cross-VCO detents (LCH-03) match their launch values exactly.
    Fixture reference;
    ApplyFroggersDefaultPatch(reference.model);
    for (const detail::AudioPitchDetentSpec& spec : detail::kAudioPitchDetents) {
        synth::Parameter& actualTarget = fx.model.PageParameter(FroggersBankId::Audio, spec.targetParamIx);
        synth::Parameter& referenceTarget = reference.model.PageParameter(FroggersBankId::Audio, spec.targetParamIx);
        synth::Parameter* actualDetent = actualTarget.ModulationDepthParameter(spec.modIx);
        synth::Parameter* referenceDetent = referenceTarget.ModulationDepthParameter(spec.modIx);
        REQUIRE_TRUE(actualDetent != nullptr);
        REQUIRE_TRUE(referenceDetent != nullptr);
        constexpr float kTol = 1e-6f;
        REQUIRE_NEAR(actualDetent->SceneCenter(0), referenceDetent->SceneCenter(0), kTol);
        REQUIRE_NEAR(actualDetent->SceneCenter(1), referenceDetent->SceneCenter(1), kTol);
    }

    // The whole patch matches a fresh launch's own ParameterValuesToJSON
    // output, byte for byte.
    synth::JsonArena actualArena(synth::JsonArena::kDefaultCapacity);
    synth::JsonArena referenceArena(synth::JsonArena::kDefaultCapacity);
    const synth::JSON actualJson = fx.manager.ParameterValuesToJSON(actualArena);
    const synth::JSON referenceJson = reference.manager.ParameterValuesToJSON(referenceArena);
    char* actualDumped = actualJson.Dumps(0);
    char* referenceDumped = referenceJson.Dumps(0);
    REQUIRE_TRUE(actualDumped != nullptr);
    REQUIRE_TRUE(referenceDumped != nullptr);
    const std::string actualText(actualDumped);
    const std::string referenceText(referenceDumped);
    free(actualDumped);
    free(referenceDumped);
    REQUIRE_TRUE(actualText == referenceText);
}

// ============================================================================
// Reset All after a real, drilled-in operator session matches a fresh
// launch -- driven end to end through the app's own press route.
// ============================================================================

TEST_CASE(reset_all_after_drilled_randomize_equals_a_fresh_launch_including_which_depths_exist) {
    synth_rig::SynthRig<synth_froggers::FroggersApp> rig(
        /*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("reset_all_after_drilled_randomize"));
    rig.RunBlocks(4);

    synth::ui::Surface& surface = rig.Application().PortableSurface();
    synth::ParameterManager& manager = rig.Engine().Manager();

    // Randomize All on the parameter page (Level()==0 -- the top-level grid
    // the app opens on).
    surface.DispatchAction(synth::ui::Action::Named(FroggersActions::kRandomizeAll));
    rig.RunBlocks(8);

    // Open a knob's modulation view (-> Level()==1), and Randomize All
    // there -- this also auto-descends one level into whichever of that
    // knob's own depths came up modulating (RandomizeAll's own recursive
    // descent, FroggersModulation.hpp), materializing some Level()==2
    // depths too.
    constexpr std::size_t kPageParamPosition = 0;  // Audio bank, VCO1 pitch
    surface.DispatchAction(
        synth::ui::Action::WithValue(FroggersActions::kEncoderPress, std::to_string(kPageParamPosition)));
    rig.RunBlocks(4);
    surface.DispatchAction(synth::ui::Action::Named(FroggersActions::kRandomizeAll));
    rig.RunBlocks(8);

    // Turn a known depth (VCO1 Audio, always connected -- no external cable
    // needed) to a large value, so it is genuinely materialized and
    // modulating regardless of what the random draw above touched, then
    // open ITS modulation view (-> Level()==2) and Randomize All again
    // there -- descending one further level still (-> some Level()==3
    // depths), the deepest the drill-in cap allows.
    constexpr std::size_t kDepthPosition = kModSlotVco1Audio;
    surface.DispatchAction(synth::ui::Action::WithValue(FroggersActions::kEncoderDrag,
                                                          FormatFroggersEncoderDrag(kDepthPosition, 5.0f)));
    rig.RunBlocks(4);
    surface.DispatchAction(
        synth::ui::Action::WithValue(FroggersActions::kEncoderPress, std::to_string(kDepthPosition)));
    rig.RunBlocks(4);
    surface.DispatchAction(synth::ui::Action::Named(FroggersActions::kRandomizeAll));
    rig.RunBlocks(8);

    // Turn a depth, at the current (deepest reached) drilled-in level.
    surface.DispatchAction(
        synth::ui::Action::WithValue(FroggersActions::kEncoderDrag, FormatFroggersEncoderDrag(0, 3.0f)));
    rig.RunBlocks(4);

    // Return to the parameter page: Target/Back cell (physical position 15)
    // pops exactly one level per press (FroggersModulationDrillIn::Back, via
    // PressEncoder) -- press it enough times to reach Level()==0 regardless
    // of exactly how deep the descents above landed.
    for (int i = 0; i < 4; ++i) {
        surface.DispatchAction(
            synth::ui::Action::WithValue(FroggersActions::kEncoderPress, std::to_string(kFroggersCrunchySlot)));
        rig.RunBlocks(4);
    }

    // Turn a Crispy and the shared Crunchy -- both live cells at Level()==0.
    surface.DispatchAction(synth::ui::Action::WithValue(FroggersActions::kEncoderDrag,
                                                          FormatFroggersEncoderDrag(kFroggersCrispySlot, 5.0f)));
    rig.RunBlocks(4);
    surface.DispatchAction(synth::ui::Action::WithValue(FroggersActions::kEncoderDrag,
                                                          FormatFroggersEncoderDrag(kFroggersCrunchySlot, 5.0f)));
    rig.RunBlocks(4);

    surface.DispatchAction(synth::ui::Action::Named(FroggersActions::kResetAll));
    rig.RunBlocks(8);

    // A freshly launched rig, run to the same settled block count, is the
    // reference: its own ParameterValuesToJSON output and live local
    // parameter count are what a launch actually shows.
    synth_rig::SynthRig<synth_froggers::FroggersApp> referenceRig(
        /*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("reset_all_after_drilled_randomize_reference"));
    referenceRig.RunBlocks(4);
    synth::ParameterManager& referenceManager = referenceRig.Engine().Manager();

    synth::JsonArena actualArena(synth::JsonArena::kDefaultCapacity);
    synth::JsonArena referenceArena(synth::JsonArena::kDefaultCapacity);
    const synth::JSON actualJson = manager.ParameterValuesToJSON(actualArena);
    const synth::JSON referenceJson = referenceManager.ParameterValuesToJSON(referenceArena);
    char* actualDumped = actualJson.Dumps(0);
    char* referenceDumped = referenceJson.Dumps(0);
    REQUIRE_TRUE(actualDumped != nullptr);
    REQUIRE_TRUE(referenceDumped != nullptr);
    const std::string actualText(actualDumped);
    const std::string referenceText(referenceDumped);
    free(actualDumped);
    free(referenceDumped);
    REQUIRE_TRUE(actualText == referenceText);

    REQUIRE_TRUE(rig.Application().Parameters().Group().LiveLocalParameterCount() ==
                 referenceRig.Application().Parameters().Group().LiveLocalParameterCount());
}

// ============================================================================
// Commands on the bus: FIFO order within one message tick
// ============================================================================
// Dispatches every press through PortableSurface().DispatchAction(), the
// real production path from an action to a pushed synth::MessageIn::
// AppCommand: every command Engine::DrainMessageBus pops within one tick
// applies in the order it was pushed, and two presses of the same kind in
// one tick both land, neither overwriting the other.

TEST_CASE(app_commands_apply_every_press_in_bus_order_within_one_tick) {
    synth_rig::SynthRig<synth_froggers::FroggersApp> rig(
        /*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("app_commands_bus_order"));
    rig.RunBlocks(4);

    synth::ui::Surface& surface = rig.Application().PortableSurface();
    synth_froggers::FroggersAppCore& app = rig.Application();
    auto press = [&](const char* actionName) { surface.DispatchAction(synth::ui::Action::Named(actionName)); };
    auto pressEncoder = [&](std::size_t encoderId) {
        surface.DispatchAction(synth::ui::Action::WithValue(FroggersActions::kEncoderPress, std::to_string(encoderId)));
    };

    // MOD-09: two Back presses in one tick pop two levels, not one.
    pressEncoder(0);  // -> level 1
    rig.RunBlocks(4);
    pressEncoder(kModSlotVco1Audio);  // -> level 2
    rig.RunBlocks(4);
    REQUIRE_TRUE(app.ActiveDrillIn().Level() == 2);
    // Target/Back cell, physical position 15 at every drill level alike
    // (FroggersModulationDrillIn::PressEncoder's own comment) -- pressed
    // twice, same tick.
    pressEncoder(kFroggersCrunchySlot);
    pressEncoder(kFroggersCrunchySlot);
    rig.RunBlocks(4);
    REQUIRE_TRUE(app.ActiveDrillIn().Level() == 0);

    // SUR-03: two Page Next presses in one tick each resolve their own
    // target from the audio thread's own current page, advancing two pages.
    // Dispatched through the surface's action handler, the real path a
    // press travels: HandleAction() maps the action to the app command and
    // pushes it, never resolving the target itself.
    const std::size_t startPage = app.ActivePageIndex();
    press(FroggersActions::kPageNext);
    press(FroggersActions::kPageNext);
    rig.RunBlocks(4);
    REQUIRE_TRUE(app.ActivePageIndex() == FroggersBankAtDisplayPosition((FroggersDisplayPosition(startPage) + 2) % kFroggersPageCount));

    // RND-01/RST-01: a Randomize All and a Reset All dispatched in the same
    // tick apply in the order they were pushed, not grouped by kind. Run at
    // drill level 0 (the previous section already left it there), so a
    // Reset landing last is checked against the WHOLE launch state --
    // every bank's page parameters and modulation depths, not just one
    // drilled parameter's -- the same fresh-launch comparison
    // reset_all_after_drilled_randomize_equals_a_fresh_launch_including_which_depths_exist
    // above uses.
    REQUIRE_TRUE(app.ActiveDrillIn().Level() == 0);
    synth::ParameterManager& manager = rig.Engine().Manager();
    synth_rig::SynthRig<synth_froggers::FroggersApp> referenceRig(
        /*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("app_commands_bus_order_reference"));
    referenceRig.RunBlocks(4);
    synth::ParameterManager& referenceManager = referenceRig.Engine().Manager();
    auto matchesFreshLaunch = [&]() {
        synth::JsonArena actualArena(synth::JsonArena::kDefaultCapacity);
        synth::JsonArena referenceArena(synth::JsonArena::kDefaultCapacity);
        const synth::JSON actualJson = manager.ParameterValuesToJSON(actualArena);
        const synth::JSON referenceJson = referenceManager.ParameterValuesToJSON(referenceArena);
        char* actualDumped = actualJson.Dumps(0);
        char* referenceDumped = referenceJson.Dumps(0);
        REQUIRE_TRUE(actualDumped != nullptr);
        REQUIRE_TRUE(referenceDumped != nullptr);
        const std::string actualText(actualDumped);
        const std::string referenceText(referenceDumped);
        free(actualDumped);
        free(referenceDumped);
        return actualText == referenceText &&
               app.Parameters().Group().LiveLocalParameterCount() ==
                   referenceRig.Application().Parameters().Group().LiveLocalParameterCount();
    };

    press(FroggersActions::kResetAll);
    press(FroggersActions::kRandomizeAll);
    rig.RunBlocks(8);
    REQUIRE_TRUE(!matchesFreshLaunch());  // Randomize, pushed second, is what lands.

    press(FroggersActions::kRandomizeAll);
    press(FroggersActions::kResetAll);
    rig.RunBlocks(8);
    REQUIRE_TRUE(matchesFreshLaunch());  // Reset, pushed second, is what lands.
}

// ============================================================================
// randomize lands the drawn value even under live modulation
// ============================================================================
// Sheaf's own `Parameter::RandomizeVisibleValue`
// (External/Sheaf/projects/synth/src/ParameterModulation.cpp) computes
// `delta = target - TargetValue(0)` -- a delta against the
// MODULATION-RESOLVED value -- so under live audio-rate modulation each
// press's delta is measured against a modulated snapshot; repeated presses
// ratchet the commanded value into the [0,1] clamp. Measured on the running
// instrument: the commanded value landed at EXACTLY 1.0000 in 20/20
// independent trials after 5 presses each. The fix (FroggersModulation.hpp's
// `PressBankWithRandomValue`) no longer routes the VALUE write through that
// function at all: it draws its own uniform value and commits it directly
// via `HandleSetAbsolute` (`sceneCenters_`, no dependency on
// resolved/modulated state), to both scene poles. Filed upstream as ask
// #16; Sheaf is pinned and untouched, so this app-side fix does not wait
// on it.
//
// Verified (not asserted here): temporarily restoring the OLD
// press-with-RandomHeld body in `PressBankWithRandomValue` and rebuilding
// this exact binary reproduces the ratchet against the harness below and
// fails the assertions that follow; restoring the fix and rebuilding turns
// it green again.

// Attaches a FULL-POSITIVE (SceneCenter == 1.0 -> ModulationDepthTargetFromKnob
// == +1.0 bipolar) modulation route from VCO1 Audio to `parameter`, so
// `TargetValue(0)` moves with the live, audio-rate-oscillating source
// signal around `parameter`'s own commanded value. This bank runs the
// attenuverter blend (`Parameter::ComputeAtDepth`,
// External/Sheaf/projects/synth/src/ParameterModulation.cpp), so at depth
// == +1.0 `TargetValue(0)` is the commanded center plus (2 * source - 1) *
// 0.5, clamped to [0, 1]: the source swings it by up to half the range
// either way. VCO1's
// pitch is pinned near the top of its kPitchMinHz-kPitchMaxHz exponential
// map (dsp/Vco.hpp's `PitchToPhaseIncrement`): at 48 kHz and pitch==1.0 that
// is kPitchMaxHz/48000 ~= 0.0367 cycles/sample; repeated `Step()`
// calls traverse the source's waveform -- the same live-modulation shape
// a whole running instrument would show, built here from public API instead.
// `fx.manager.ComputeAllParameters()` is the
// immediate (non-smoothed) resync -- see that method's own comment -- so
// the depth's commanded value is fully converged into `GetRaw()` before the
// caller reads anything.
void AttachFullPositiveAudioRateModulation(Fixture& fx, synth::Parameter& parameter) {
    synth::Parameter* depth = parameter.EnsureModulationDepth(kModSlotVco1Audio);
    REQUIRE_TRUE(depth != nullptr);
    for (const synth::SceneState& pole : detail::kScenePoles) {
        depth->SceneCenter(pole.leftScene) = 1.0f;  // max normalized -> +1 bipolar (full positive)
    }
    fx.manager.ComputeAllParameters();
}

TEST_CASE(randomize_lands_the_drawn_value_under_full_positive_audio_rate_modulation_across_50_presses) {
    Fixture fx;
    synth::Bank& bank = fx.model.BankAt(FroggersBankId::Reverb);
    synth::Parameter& parameter = fx.model.PageParameter(FroggersBankId::Reverb, 0);
    AttachFullPositiveAudioRateModulation(fx, parameter);

    // pitch=1.0 (near kPitchMaxHz -- see the helper's own comment):
    // audio-rate, fast enough to sweep the source's full excursion between
    // presses.
    const FroggersModulationSlate::VcoDrive fastVco{1.0f, 0.5f, 0.0f};

    constexpr int kPresses = 50;
    std::array<float, kPresses> commanded{};
    int atClamp = 0;
    double sum = 0.0;
    for (int i = 0; i < kPresses; ++i) {
        fx.slate.Step(fastVco, fastVco, fastVco, std::nullopt);
        fx.model.Group().UpdateModValues();  // refresh the live-modulation snapshot before the press
        detail::PressBankWithRandomValue(fx.manager, bank, 0);  // encoder 0 -> `parameter`
        const float value = parameter.SceneCenter(0);
        commanded[static_cast<std::size_t>(i)] = value;
        sum += static_cast<double>(value);
        if (std::fabs(value - 1.0f) < 1e-6f) {
            ++atClamp;
        }
    }

    const double mean = sum / kPresses;
    // A draw lands the drawn value, so the resulting sequence is an i.i.d.
    // sample of NextRandomValue()'s uniform draw, not a biased walk toward
    // the clamp.
    REQUIRE_TRUE(mean >= 0.35 && mean <= 0.65);
    REQUIRE_TRUE(atClamp < static_cast<int>(kPresses * 0.05));  // <5% at the exact 1.0 clamp

    // No monotone drift: a ratchet toward the clamp pushes the second half's
    // mean well above the first half's; an unbiased uniform draw keeps the
    // two close regardless of press order.
    double firstHalfSum = 0.0;
    double secondHalfSum = 0.0;
    for (int i = 0; i < kPresses / 2; ++i) {
        firstHalfSum += static_cast<double>(commanded[static_cast<std::size_t>(i)]);
    }
    for (int i = kPresses / 2; i < kPresses; ++i) {
        secondHalfSum += static_cast<double>(commanded[static_cast<std::size_t>(i)]);
    }
    const double firstHalfMean = firstHalfSum / (kPresses / 2);
    const double secondHalfMean = secondHalfSum / (kPresses / 2);
    REQUIRE_TRUE(std::fabs(secondHalfMean - firstHalfMean) < 0.3);

    // [OBSERVED] -- this file's own convention for recording the sampled
    // shape alongside its pass condition.
    std::cout << "[OBSERVED] randomize-under-modulation commanded-value distribution over " << kPresses
              << " presses: mean=" << mean << " atClampFraction=" << (100.0 * atClamp / kPresses) << "%"
              << " firstHalfMean=" << firstHalfMean << " secondHalfMean=" << secondHalfMean << "\n";
}

// ============================================================================
// Lane 6's visualizer draws its own trace, not a full-node background
// ============================================================================

// source6Visualizer_ is constructed with drawBackground=false
// (FroggersModulation.hpp's own constructor, the trailing argument to
// GangedRandomLfoVisualizer<1>). GangedRandomLfoVisualizer::
// AppendBackgroundAndAxis (External/Sheaf/projects/synth/include/synth/GangedRandomLfoVisualizer.hpp) is the only
// thing that Fill's the whole node in Color::Rgb(12, 14, 16) plus an axis
// line, and it only runs when drawBackground is true -- lanes 1-5's own
// RandomShLaneVisualizer (FroggersRandomShVisualizer.hpp) never had a
// background to begin with, so this brings lane 6 in line with the other
// five. The rest of what BuildGangedRandomLfoCommands draws per voice --
// the trace polyline and the playhead dot -- is unconditional on
// drawBackground, in `BuildGangedRandomLfoCommands`
// (External/Sheaf/projects/synth/include/synth/GangedRandomLfoVisualizer.hpp), so lane 6 must
// still draw those.
//
// Reaches source6Visualizer_/the five lane visualizers through
// ModulatorMetadata::visualizer (ParameterModulation.hpp), the same public
// pointer FroggersUiSurface reads off a slot's published cell -- this test
// never touches the private slate members directly.
TEST_CASE(lane_six_visualizer_omits_the_full_node_background_but_still_draws_its_trace) {
    Fixture fx;
    // The bare fixture never calls PrepareBlockClock() (that is
    // FroggersAppCore::ProcessBlock's job), so source #6's round shape
    // stays at its defensive fallback (waiting mu=3.0s, moving mu=1.5s,
    // FroggersModulation.hpp's `PrepareBlockClock`) -- tens of thousands of samples at
    // the 48kHz this fixture prepares at. A handful of Step() calls leaves
    // the round well short of completing: both a nonzero past trace and a
    // still-open future remain, the state a running instrument is in
    // almost all the time. PublishUiState() is a separate call from
    // Step() (FroggersModulation.hpp's own comment: "called once per
    // block ... AFTER the per-sample loop") -- without it, source #6's
    // UiState was never published, ReadSnapshot() fails, and the
    // visualizer draws nothing at all.
    for (int i = 0; i < 8; ++i) {
        fx.StepOnce();
    }
    fx.slate.PublishUiState();

    constexpr synth::ui::Bounds kNodeBounds{0.0f, 0.0f, 120.0f, 60.0f};
    const auto DrawLane = [&fx, kNodeBounds](std::size_t modIx) {
        const synth::ModulatorMetadata& meta = fx.slate.Metadata(modIx);
        REQUIRE_TRUE(meta.visualizer != nullptr);
        meta.visualizer->SetBounds(kNodeBounds);
        return meta.visualizer->Draw();
    };

    const std::vector<synth::ui::DrawCommand> lane6Commands = DrawLane(kModSlotRandomSh6);

    // (a) No full-node background fill -- checked by the exact colour and
    // extent AppendBackgroundAndAxis's Fill uses
    // (also in `AppendBackgroundAndAxis`,
    // External/Sheaf/projects/synth/include/synth/GangedRandomLfoVisualizer.hpp), not by command count.
    bool sawFullNodeBackgroundFill = false;
    for (const synth::ui::DrawCommand& command : lane6Commands) {
        if (command.kind == synth::ui::DrawCommand::Kind::Fill &&
            command.color == synth::Color::Rgb(12, 14, 16) && command.bounds.width == kNodeBounds.width &&
            command.bounds.height == kNodeBounds.height) {
            sawFullNodeBackgroundFill = true;
        }
    }
    REQUIRE_TRUE(!sawFullNodeBackgroundFill);

    // (b) Lane 6 still draws its own trace and playhead.
    bool lane6SawPolyline = false;
    bool lane6SawPlayhead = false;
    for (const synth::ui::DrawCommand& command : lane6Commands) {
        if (command.kind == synth::ui::DrawCommand::Kind::Polyline) {
            lane6SawPolyline = true;
        }
        if (command.kind == synth::ui::DrawCommand::Kind::FillEllipse) {
            lane6SawPlayhead = true;
        }
    }
    REQUIRE_TRUE(lane6SawPolyline);
    REQUIRE_TRUE(lane6SawPlayhead);

    // (c) Lanes 1-5 are unaffected -- only lane 6's constructor argument
    // differs; each of the other five still draws exactly its own
    // trace/playhead pair.
    for (std::size_t lane = kModSlotRandomSh1; lane <= kModSlotRandomSh5; ++lane) {
        const std::vector<synth::ui::DrawCommand> laneCommands = DrawLane(lane);
        bool laneSawPolyline = false;
        bool laneSawPlayhead = false;
        for (const synth::ui::DrawCommand& command : laneCommands) {
            if (command.kind == synth::ui::DrawCommand::Kind::Polyline) {
                laneSawPolyline = true;
            }
            if (command.kind == synth::ui::DrawCommand::Kind::FillEllipse) {
                laneSawPlayhead = true;
            }
        }
        REQUIRE_TRUE(laneSawPolyline);
        REQUIRE_TRUE(laneSawPlayhead);
    }
}

}  // namespace

// -----------------------------------------------------------------------
// Randomize All redraws the five stepped sources' bags; Randomize Page
// and a drilled-in Randomize All leave them alone. Every launch seeds the
// bags differently and the same salt reproduces them.
// -----------------------------------------------------------------------
namespace {

std::vector<float> ReadBags(FroggersModulationSlate& slate) {
    slate.PublishUiState();
    std::vector<float> bags;
    for (std::size_t lane = 0; lane < kFroggersNumRandomShLanes; ++lane) {
        for (const auto& slot : slate.RandomShLaneUiState(lane).slots) {
            bags.push_back(slot.load());
        }
    }
    return bags;
}

}  // namespace

TEST_CASE(randomize_all_redraws_the_bags_and_page_and_drilled_in_randomize_do_not) {
    Fixture fx;
    const std::vector<float> before = ReadBags(fx.slate);

    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Reverb));
    RandomizePage(fx.manager, drillIn);
    REQUIRE_TRUE(ReadBags(fx.slate) == before);  // control: a page randomize never reaches the bags

    drillIn.PressEncoder(0);  // -> level 1
    RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);
    REQUIRE_TRUE(ReadBags(fx.slate) == before);  // control: drilled in, only the parameter's depths are drawn

    FroggersModulationDrillIn levelZero(fx.model.BankAt(FroggersBankId::Reverb));
    RandomizeAll(fx.manager, levelZero, fx.model, fx.slate);
    REQUIRE_TRUE(ReadBags(fx.slate) != before);
}

TEST_CASE(launches_seed_the_bags_differently_and_the_same_salt_reproduces_them) {
    FroggersModulationSlate launchA;
    FroggersModulationSlate launchB;
    REQUIRE_TRUE(ReadBags(launchA) != ReadBags(launchB));

    FroggersModulationSlate saltedA{0x5A17u};
    FroggersModulationSlate saltedB{0x5A17u};
    REQUIRE_TRUE(ReadBags(saltedA) == ReadBags(saltedB));  // control
}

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
    std::cout << (Registry().size() - static_cast<std::size_t>(failed)) << "/" << Registry().size()
               << " tests passed\n";
    return failed == 0 ? 0 : 1;
}
