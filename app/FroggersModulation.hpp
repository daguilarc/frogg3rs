#pragma once

// synth_froggers::{FroggersModulationSlate, FroggersModulationDrillIn,
// RandomizeAll, RandomizePage, ApplyFroggersDefaultPatch} -- registers and
// steps the 15 modulation sources, in a fixed load-bearing order (below), and
// owns drill-in/randomize/reset for the modulation-depth grid. The VCO/EF DSP
// stepped below, which produces the six audio-rate/envelope-follower source
// values (slots 6-11), also feeds FroggersAppCore's RouteAudioSample(),
// which sums it to the real stereo output bus. app/dsp/*.hpp's DSP port is
// reused as-is; nothing here re-derives a Froggers formula.
//
// ============================================================================
// Registration, in a load-bearing order
// ============================================================================
// `StandardModulators` is NOT used: `kRandomCount = 4` is a
// hard `static constexpr` (External/Sheaf/projects/synth/include/synth/StandardModulators.hpp) with four
// hardcoded visualizers (`StandardModulators::StandardModulators`'s
// randomVisualizer0_..3_ fields, same file), so it cannot yield six S&H sources,
// and with slots 0-5 already taken by the six Random S&H sources there is
// nowhere left to put its four randoms anyway. All 15 sources are registered
// directly via `Modulators::SetModulationSource`
// (External/Sheaf/projects/synth/src/ParameterModulation.cpp, reached here through
// `ParameterGroup::SetModulationSource`, the same public wrapper). Standalone
// Sheaf pieces reused: `NoiseModulatorProcessor` (External/Sheaf/projects/synth/include/synth/DspNoise.hpp),
// `NoiseWaveformVisualizer`, `GangedRandomLfoVisualizer`.
//
// Slot order -- SetModulationSource bounds-checks only
// and has no reservation registry, so registration order is load-bearing;
// each slot below is registered by its own explicit call (never a loop that
// could silently reorder), and a test asserts all 15 by identity:
//   0-5   Random S&H 1-6 (5 from the ported RandomShLane, #6 a Sheaf
//         GangedRandomLfoProcessor<1>)
//   6-8   VCO 1/2/3 audio out
//   9-11  VCO 1/2/3 envelope follower
//   12    Noise
//   13-14 external audio rate, external audio envelope follower
//
// ============================================================================
// Clock/rate wiring
// ============================================================================
// The five RandomShLane sources' `Increment()` (advance to a new held value)
// is driven by MasterClock ticks: `FroggersApp::ProcessBlock` computes
// the transport quarter-note position ONCE per sample via its own
// `TransportQuarterNotesAt()` helper (the same clock-read helper the ASR gate
// uses, reused here rather than re-derived) and passes
// that same `std::optional<double>` into `Step()`, which runs each of the
// five sources' own `synth::Phasor2Tick` (multiplier 3/2/1 for sources
// 1-3; sources 4 and 5 pre-scale `time` by 1/2 and 1/4 with multiplier 1
// -- the rate table below)
// and calls `Increment()` on a tick. Source #6 is NOT tick-driven:
// `PrepareBlockClock()`, called once per block from
// `FroggersApp::ProcessBlock` BEFORE the per-sample loop, recomputes its
// `GangedRandomLfoInput` from `block.clockPlan->QuarterNotesPerSample()` so
// one full move-cycle spans 16 quarter notes (four bars), clamping to
// a safe fallback (120 BPM-equivalent) when no clock plan is available so
// `GangedRandomLfoProcessor::Process`'s `ValidateRandomTimingConfig` never
// throws (`External/Sheaf/projects/synth/include/synth/DspRandomLfo.hpp`).
//
// ============================================================================
// Source-value convention: normalized [0,1], matching Sheaf's own modulator
// sources
// ============================================================================
// Verified, not invented: `GangedRandomLfoProcessor`'s targets are drawn via
// `DefaultRandomDrawSource::Uniform01()` (External/Sheaf/projects/synth/include/synth/DspRandomLfo.hpp,
// std::uniform_real_distribution<float>{0.0f,1.0f}) and
// `NoiseModulatorProcessor::Process()` writes `random_.UniformOpen01()`
// (External/Sheaf/projects/synth/include/synth/DspNoise.hpp) -- both already [0,1].
// External/Sheaf/projects/synth/apps/braid-4/Braid4Core.hpp
// renormalizes its own bipolar audio/LFO sources into [0,1] before
// registering them (`NormalizeMatrixOutput`, `0.5 + 0.5*clamp(x,-1,1)`)
// rather than passing raw bipolar signal through. This
// port follows the same convention: `RandomShLane::Process()` and
// `VcoEnvelopeFollowers`/`SingleEnvelopeFollower` are already [0,1], and the
// two genuinely bipolar signals here (VCO audio, external audio)
// are renormalized with the identical `0.5 + 0.5*clamp(x,-1,1)` formula
// below (`NormalizeBipolarToUnit`).
//
// ============================================================================
// Drill-in level cap
// ============================================================================
// Sheaf's `Bank` has no level concept at all: one `Parameter* selected_`
// (External/Sheaf/projects/synth/include/synth/ParameterModulation.hpp) plus one bool computed from it
// (`ShowingModulation()`, same file); `Bank::HandlePress` opens a
// modulation view for ANY non-selected pressed cell regardless of how deep
// the current view already is (`OpenModulationView`, External/Sheaf/projects/synth/src/ParameterModulation.cpp), so it will
// happily descend to a third, fourth, ... level. `FroggersModulationDrillIn`
// below is the app-side level counter (0 = parameter grid, 1 = level-1
// mod-detail grid, 2 = level-2 depth grid) that refuses to forward a press
// that would open a third level, and otherwise defers entirely to Bank's
// native behavior for PRESSES (including `Deselect()`'s own
// full-exit-from-any-level semantics, unchanged and un-changeable -- it is
// Sheaf's, not this app's). `FroggersModulationDrillIn::Back()` does not
// simply forward that raw `Deselect()` call for every level -- from level 2
// it synthesizes a one-level pop app-side (`Deselect()` then re-press the
// remembered level-1 encoder id), landing back on the level-1 view instead
// of a full exit. See `Back()`'s own comment for the exact mechanism.
//
// ============================================================================
// Randomize: single-cell press dispatch reaches Sheaf's private mutator;
// bulk depth randomization does not
// ============================================================================
// `Bank::RandomizeModulationDepths` and the `Modifier::Random`/`RandomMod`
// dispatch inside `Bank::HandlePress` and `Bank::RandomizeModulationDepths`
// (External/Sheaf/projects/synth/src/ParameterModulation.cpp) are PRIVATE to `Bank` -- there is no public API to invoke them
// on an arbitrary parameter directly. The sanctioned public path (also how
// `ParameterManager::SelectBankForSlot`/`NavigateBankForSlot` themselves
// trigger a bank-wide randomize, same file) is: hold the desired modifier
// (`ParameterManager::SetRandomHeld`/`SetRandomModHeld`, both public), then
// dispatch a press at the target cell; `Bank::HandlePress`'s modifier branch
// (also in External/Sheaf/projects/synth/src/ParameterModulation.cpp) applies `Modifier::Random`/`RandomMod` to that ONE cell's
// parameter and returns before touching `selected_`/level state at all. For
// that single-cell dispatch shape, the app "chooses the target set" (which
// cells get pressed, and in what view) while Sheaf performs every mutation.
//
// Randomize All/Page's bulk depth randomization below does not go through
// this mechanism: `RandomizeParameterModulationDepths` draws its own count
// (a shared density quartile for All, geometric for Page) and calls the PUBLIC
// `Parameter::EnsureModulationDepth` directly, then uses `HandleSetAbsolute`
// for All without a selected gesture or `RandomizeVisibleValue` for held
// gestures and Page -- no press or `Bank::HandlePress` dispatch. The app
// chooses the draws; the framework performs the writes.
//
// `Bank::ApplyModifierToTopLevel` (public) is deliberately NOT used for the
// parameter-page cases below: it applies to every cell in `topLevel_`
// unconditionally, including the shared Crunchy at slot 15, which this app
// excludes from randomize. Cell-by-cell press dispatch (via
// `FroggersModulationDrillIn::PressEncoder`, which never presses slot 15)
// is what makes the exclusion possible without touching Bank's private
// surface.
//
// The paragraph above does not hold for the VALUE path.
// `Parameter::RandomizeVisibleValue` (called by `Bank::ApplyModifierToParameter`
// under a held `Modifier::Random` press, External/Sheaf/projects/synth/src/ParameterModulation.cpp)
// computes its delta against `TargetValue(0)`, the MODULATION-RESOLVED value --
// so under live audio-rate modulation each press ratchets the commanded value
// into the [0,1] clamp (measured 20/20 at exactly 1.0000 after 5
// presses). `PressBankWithRandomValue` below does not press through
// `Bank::HandlePress`/`Modifier::Random` at all for the value write: it draws
// its own uniform value and commits it directly via `HandleSetAbsolute`
// (see that function's own comment). All depth randomization without a
// selected gesture also uses `HandleSetAbsolute`, so nominal commands do
// not depend on retained child modulation. Clearing a depth's base centers
// does not clear its children. Held-gesture and Page depth edits retain
// `RandomizeVisibleValue` and its existing gesture behavior.

#include "FroggersParameters.hpp"
#include "FroggersRandomShVisualizer.hpp"
#include "dsp/EnvelopeFollowers.hpp"
#include "dsp/RandomShLane.hpp"
#include "dsp/Vco.hpp"

#include "synth/Color.hpp"
#include "synth/DspNoise.hpp"
#include "synth/DspPhasor2Tick.hpp"
#include "synth/DspRandomLfo.hpp"
#include "synth/GangedRandomLfoVisualizer.hpp"
#include "synth/NoiseWaveformVisualizer.hpp"
#include "synth/ParameterModulation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace synth_froggers {

// The slate's fixed source order, named for readability at call sites.
enum FroggersModulatorSlot : std::size_t {
    kModSlotRandomSh1 = 0,
    kModSlotRandomSh2 = 1,
    kModSlotRandomSh3 = 2,
    kModSlotRandomSh4 = 3,
    kModSlotRandomSh5 = 4,
    kModSlotRandomSh6 = 5,
    kModSlotVco1Audio = 6,
    kModSlotVco2Audio = 7,
    kModSlotVco3Audio = 8,
    kModSlotVco1Ef = 9,
    kModSlotVco2Ef = 10,
    kModSlotVco3Ef = 11,
    kModSlotNoise = 12,
    kModSlotExternalAudio = 13,
    kModSlotExternalAudioEf = 14,
};

inline constexpr std::size_t kFroggersNumRandomShLanes = 5;  // sources 1-5; #6 is the GangedRandomLfo

// 0.5 + 0.5*clamp(x,-1,1): the same renormalization apps/braid-4 uses for its
// own bipolar audio/LFO modulation sources (`NormalizeMatrixOutput`,
// External/Sheaf/projects/synth/apps/braid-4/Braid4Core.hpp), so a
// genuinely-bipolar signal (VCO audio, external audio) matches this
// framework's established [0,1] modulator-source convention (see this file's
// header comment).
inline float NormalizeBipolarToUnit(float bipolar)
{
    const float clamped = std::min(std::max(bipolar, -1.0f), 1.0f);
    return 0.5f + 0.5f * clamped;
}

// Bank::HandlePress's single-argument overload derives its own physical
// layout from `Bank::CompactPhysicalLayout()`, which returns only the
// encoder ids this bank has actually registered a parameter at
// (topLevel_.size(), also in External/Sheaf/projects/synth/src/ParameterModulation.cpp) -- 11 for every
// Froggers bank (9 page params + Crispy + Crunchy; this bank's slots 9-13
// are deliberately left empty). `Bank::OpenModulationView` requires
// `physicalLayout.size() >= numModulators + 1` = 16
// (also in External/Sheaf/projects/synth/src/ParameterModulation.cpp), so the single-arg overload throws
// ("modulation view has more modulators than slot depth positions") the
// first time any parameter here is pressed. The two-arg overload takes an
// EXPLICIT layout instead; `BankSlot::PhysicalEncoders()` (public) already
// holds the full 0-15 layout (`FroggersParameterModel::Init` adds all 16
// physical encoders to the shared slot before any bank registers a single
// parameter), so every press dispatch below uses that instead of the
// single-arg convenience overload.
inline std::span<const synth::PhysicalEncoderId> FullPhysicalLayout(synth::Bank& bank) {
    return bank.AssociatedSlot()->PhysicalEncoders();
}

// Owns the DSP behind this slate's 15 modulation sources and their
// registration. Constructed once, never moved (its `source6Visualizer_`
// member holds a reference into `gangedRandomLfo6_`'s own UiState, so this
// object's address must stay stable for its whole lifetime -- exactly the
// same convention `FroggersParameterModel`/`FroggersApp` already follow as
// plain, non-relocated members).
class FroggersModulationSlate {
public:
    // Every launch seeds the random sources differently: one
    // std::random_device draw, taken once here, is mixed into each lane's
    // fixed seed by LaneSeed() and seeds source 6's own draw source. The noise
    // source draws its own seed from std::random_device in its constructor
    // (NoiseSeed() below), also once per launch and independently of that
    // salt. A test that wants a reproducible slate passes the salt itself, and
    // SetLaunchSaltForTests() derives the noise seed from it.
    FroggersModulationSlate() : FroggersModulationSlate(TestLaunchSalt().value_or(std::random_device{}())) {}

    // Test seam for a slate this test does not construct itself, such as the
    // one inside a FroggersApp: while set, the default constructor uses this
    // salt instead of drawing one, and the noise source is seeded from it too
    // (NoiseSeed()). Unset, every launch draws its own, as above.
    static void SetLaunchSaltForTests(std::optional<std::uint32_t> salt) { TestLaunchSalt() = salt; }

    explicit FroggersModulationSlate(std::uint32_t launchSalt)
        : randomShLanes_{
              dsp::lanes::MakeSource1(LaneSeed(0, launchSalt)),
              dsp::lanes::MakeSource2(LaneSeed(1, launchSalt)),
              dsp::lanes::MakeSource3(LaneSeed(2, launchSalt)),
              dsp::lanes::MakeSource4(LaneSeed(3, launchSalt)),
              dsp::lanes::MakeSource5(LaneSeed(4, launchSalt)),
          },
          gangedRandomLfo6_(launchSalt),
          noiseProcessor_(/*voiceCount=*/1, NoiseSeed()),
          noiseVisualizer_(synth::Color::White),
          source6Visualizer_(gangedRandomLfo6_.UiState(), /*drawBackground=*/false),
          // The five X-style sources' own Visualizer, one per lane, each
          // bound to this instance's own
          // randomShLaneUiStates_[i] (populated each block by
          // PublishUiState()) -- same "constructed once, never moved"
          // convention as source6Visualizer_ above (Visualizer deletes
          // copy/move, so these cannot live in a std::array of value types;
          // see this class's own header comment on address stability).
          randomShLaneVisualizer1_(randomShLaneUiStates_[0], LaneColor(0)),
          randomShLaneVisualizer2_(randomShLaneUiStates_[1], LaneColor(1)),
          randomShLaneVisualizer3_(randomShLaneUiStates_[2], LaneColor(2)),
          randomShLaneVisualizer4_(randomShLaneUiStates_[3], LaneColor(3)),
          randomShLaneVisualizer5_(randomShLaneUiStates_[4], LaneColor(4)) {
        // Source 6's first round waits at and glides from a value drawn
        // from its own seeded stream, not from the bottom of its range.
        gangedRandomLfo6_.DrawRestingValues();
    }

    FroggersModulationSlate(const FroggersModulationSlate&) = delete;
    FroggersModulationSlate& operator=(const FroggersModulationSlate&) = delete;

    // Registers all 15 sources, in the fixed slot order above, one explicit
    // call per slot.
    // Provisioned depth-parameter storage: worst case is every top-level
    // parameter carrying a depth for every modulation source --
    // FroggersParameterModel::kMaxParameters (96) *
    // FroggersParameterModel::kNumModulators (15) = 1440. Expressed as that
    // product (rather than a bare literal) so it cannot drift out of sync
    // with either ceiling again.
    static constexpr std::size_t kDepthParameterStorageCapacity =
        FroggersParameterModel::kMaxParameters * FroggersParameterModel::kNumModulators;

    // `extraDepthCapacity` defaults to the full provisioning need
    // (kDepthParameterStorageCapacity); tests pass a small override to
    // deterministically exercise the CanAllocate()-exhaustion / partial-
    // randomize detection without needing to actually drive 900+
    // real allocations.
    void Init(synth::ParameterGroup& group, std::size_t extraDepthCapacity = kDepthParameterStorageCapacity) {
        group_ = &group;
        RegisterSources();

        // This materialization ceiling (kDepthParameterStorageCapacity,
        // 96 x 15, the storage provided at launch, which the message thread
        // adds to as it runs low) exceeds the kMaxParameters=96 initial
        // batch (deliberately sized for only the 91 top-level parameters --
        // modulation-depth parameters are NOT sized for at that point, since
        // they ride ParameterGroup's own storage-batch request mechanism
        // instead). Provisions the extra capacity directly here (rather than
        // relying on the async ParameterStorageBatchNeeded /
        // ParameterMessageOutBus / Engine::MessageThreadTick path, which
        // exists for hosts that pump a message thread -- this app's tests
        // construct a bare ParameterManager with no such pump running).
        group_->AddParameterStorageBatch(synth::MakeParameterStorageBatch(
            group_->Config(), group_->GestureCount(), extraDepthCapacity));

        // The same ceiling, as the low watermark: the most depths one press
        // can create is also the floor a patch or a press must never be
        // asked to fit under, so the launch batch and the watermark cannot
        // drift apart. Sheaf's own low-water request (RequestParameterStorageBatchIfLow)
        // and the patch-apply provisioning it shares (Engine.hpp) both read
        // this back through ParameterGroup::StorageLowWatermark().
        group_->SetStorageLowWatermark(kDepthParameterStorageCapacity);
    }

    // Sample-rate-dependent setup (VCO pitch mapping needs the real rate at
    // Process()-call time, not here; EF coefficients and the GangedRandomLfo
    // lookup table are the two pieces that must be prepared once up front).
    // This method's only production caller
    // is FroggersAppCore::PrepareToPlay() (`modulation_.Prepare(sampleRate)`,
    // its very first statement), which validates the host's sample rate
    // ONCE before any downstream use, including this call. So `sampleRate`
    // here is always already positive: a redundant `48000.0` fallback here
    // would be a THIRD fallback value, disagreeing with both the six
    // 44100.0 sites and Limiter's 1.0f, so this function carries none.
    void Prepare(double sampleRate, bool engineOversampled = false) {
        engineOversampled_ = engineOversampled;
        sampleRate_ = sampleRate;
        vcoEnvelopeFollowers_.SetSampleRate(static_cast<float>(sampleRate_));
        externalAudioEf_.SetSampleRate(static_cast<float>(sampleRate_));
        gangedRandomLfo6_.Prepare(sampleRate_);
    }

    struct VcoDrive {
        float pitch01 = 0.5f;
        float shape01 = 0.5f;
        float phaseMod01 = 0.0f;
    };

    // Recomputes source #6's tempo-following
    // GangedRandomLfoInput. Called ONCE PER BLOCK from FroggersApp::ProcessBlock, BEFORE
    // the per-sample loop that calls Step() -- `quarterNotesPerSample` is
    // `block.clockPlan->QuarterNotesPerSample()` when a clock plan exists,
    // nullopt otherwise (a plan-independent rate, so this does not need the
    // per-sample transport-position optional Step() takes).
    void PrepareBlockClock(std::optional<double> quarterNotesPerSample) {
        // Fallback: MasterClock::kDefaultTempoBpm (120 BPM)'s quarter-note
        // duration, so the config below stays valid (Process() below throws
        // on invalid input, External/Sheaf/projects/synth/include/synth/DspRandomLfo.hpp) even with no clock plan
        // at all (transport never started, or a rejected/zero-frame
        // callback) -- input to `GangedRandomLfoInput` must stay finite and
        // positive before it reaches the audio thread.
        constexpr double kFallbackQuarterNoteSeconds = 0.5;
        double quarterNoteSeconds = kFallbackQuarterNoteSeconds;
        if (quarterNotesPerSample.has_value() && std::isfinite(*quarterNotesPerSample) &&
            *quarterNotesPerSample > 0.0 && sampleRate_ > 0.0) {
            quarterNoteSeconds = 1.0 / (*quarterNotesPerSample * sampleRate_);
        }

        // One move spans 16 quarter notes (four bars).
        // Split between the "waiting" (holding still) and "moving"
        // (transitioning) phases at the SAME 2:1 ratio (and the same
        // sigma-to-mu fraction) the original fixed placeholder used
        // (waiting mu=3.0/sigma=0.5, moving mu=1.5/sigma=0.3) -- an
        // implementer choice for how the 16-QN total round splits, flagged
        // for by-ear tuning like this file's other constants,
        // not derived from any cited source.
        constexpr double kQuarterNotesPerMove = 16.0;
        const double totalRoundSeconds = kQuarterNotesPerMove * quarterNoteSeconds;
        const double waitingMuSeconds = totalRoundSeconds * (2.0 / 3.0);
        const double movingMuSeconds = totalRoundSeconds * (1.0 / 3.0);

        currentGangedLfoInput_ = synth::GangedRandomLfoInput{
            .waiting = {.muSeconds = waitingMuSeconds,
                        .sigmaSeconds = waitingMuSeconds * (0.5 / 3.0),
                        .internalSigmaHz = 0.1},
            .moving = {.muSeconds = movingMuSeconds,
                       .sigmaSeconds = movingMuSeconds * (0.3 / 1.5),
                       .internalSigmaHz = 0.15},
            .targetInternalSigma = 0.15f,
        };
    }

    // Called once per sample, BEFORE FroggersParameterModel::ProcessSample
    // (whose group_->UpdateModValues() call reads these sources' current
    // values through the pointers registered below) -- see FroggersApp's
    // ProcessBlock for the call order.
    //
    // `vco1`/`vco2`/`vco3` are each VCO's OWN Audio-bank pitch/shape/PM
    // knobs (post-fuego cached values from the PREVIOUS sample, since this
    // Step() runs before the current sample's fuego/modulation resolve --
    // see the class-level comment on the one-sample latency this implies
    // for any parameter a VCO-audio source itself modulates, e.g. the Audio
    // bank's cross-VCO pitch detents, kAudioPitchDetents further down this
    // file). Zero cross-VCO terms: each
    // Vco::Process call only ever reads its OWN three knobs.
    // `externalAudioSample` is this same sample's already-resolved, single-
    // channel input signal (bipolar, un-normalized) -- FroggersAppCore::
    // ProcessBlock reads it from the audio block's own input view and passes
    // it straight through with no cross-sample buffering here. Defaulted to
    // 0.0f so every caller that has no external-audio path to wire up (this
    // file's own tests, mostly) does not need to pass one -- the default
    // reproduces the exact silence this pair always saw before either was
    // ever driven.
    void Step(const VcoDrive& vco1, const VcoDrive& vco2, const VcoDrive& vco3,
              std::optional<double> transportQuarterNotes, float externalAudioSample = 0.0f) {
        // Tick each of the five X-style lanes at
        // its own rate against the SAME already-computed transport
        // quarter-note position FroggersApp::ProcessBlock's own
        // TransportQuarterNotesAt() helper produced for the ASR gate --
        // reusing that one value here, rather than re-deriving the
        // null-check/guard/Try-call sequence a second time. `Phasor2Tick::Input` rejects
        // `multiplier <= 0` (External/Sheaf/projects/synth/include/synth/DspPhasor2Tick.hpp), so rate
        // MULTIPLICATIONS use `multiplier` (source 1 = 3, source 2 = 2,
        // source 3 = 1) and the two rate DIVISIONS (source 4 once per two
        // quarter notes, source 5 once per four) pre-scale `time` with
        // multiplier = 1.
        StepClockDrivenLanes(transportQuarterNotes);
        for (std::size_t i = 0; i < kFroggersNumRandomShLanes; ++i) {
            randomShLaneOutputs_[i] = randomShLanes_[i].Process();
        }

        // Random S&H 6 (Y-style, GangedRandomLfoProcessor<1>
        // mechanism resolution). `currentGangedLfoInput_` is recomputed once
        // per block by PrepareBlockClock() so this source is
        // tempo-proportional rather than tick-driven -- NOT
        // phase-locked to the quarter-note grid.
        gangedRandomLfo6_.Process(currentGangedLfoInput_);
        // The glide's output goes through the lanes' distribution shape at
        // kSource6Spread: Sheaf draws the targets uniformly and its input
        // carries no spread, so shaping the output bends the whole path
        // toward the centre slightly rather than only its endpoints (an
        // approximation, stated), and the source-6 visualizer draws the
        // unshaped path.
        randomSh6Output_ = dsp::ShapeSpread(gangedRandomLfo6_.Output(0), kSource6Spread);

        // Preview VCOs use the same fixed PM rate as the audio VCOs.
        const float sr = static_cast<float>(sampleRate_);
        const auto stepVco = [this, sr](dsp::Vco& oscillator, const VcoDrive& drive) {
            return engineOversampled_
                ? oscillator.ProcessEngineSample(drive.pitch01, drive.shape01, drive.phaseMod01, 0.0f, sr)
                : oscillator.Process(drive.pitch01, drive.shape01, drive.phaseMod01, 0.0f, sr);
        };
        const float vco1Raw = stepVco(vco1_, vco1);
        const float vco2Raw = stepVco(vco2_, vco2);
        const float vco3Raw = stepVco(vco3_, vco3);
        vco1AudioSource_ = NormalizeBipolarToUnit(vco1Raw);
        vco2AudioSource_ = NormalizeBipolarToUnit(vco2Raw);
        vco3AudioSource_ = NormalizeBipolarToUnit(vco3Raw);

        // VCO envelope followers (slots 9-11); already [0,1]. They follow each VCO as it is heard,
        // after its amplitude envelope (SetVcoFollowerInput), not the free-running copies above.
        float efOut[dsp::VcoEnvelopeFollowers::kNumTaps];
        vcoEnvelopeFollowers_.Process(vcoFollowerInput_[0], vcoFollowerInput_[1], vcoFollowerInput_[2], efOut);
        vco1EfSource_ = efOut[0];
        vco2EfSource_ = efOut[1];
        vco3EfSource_ = efOut[2];

        // Noise (slot 12); already [0,1] (DspNoise.hpp).
        noiseProcessor_.Process();

        // External audio (slots 13-14). `.connected` is never written here:
        // SetExternalAudioConnected() (below) is the only writer, called
        // once at startup and once per routing transition by
        // FroggersAppCore -- never per sample, and never from this method.
        // While connected, `externalAudioSample` (this sample's already-
        // resolved, single-channel, bipolar input) drives both cells for
        // real: renormalized through the same NormalizeBipolarToUnit used
        // for VCO audio, and fed into externalAudioEf_ the same way
        // vcoEnvelopeFollowers_ is fed raw VCO output above. While
        // disconnected, both cells are pinned to the exact pair every
        // caller of this class already treats as their fixed inert value --
        // 0.5f == NormalizeBipolarToUnit(0.0f), 0.0f == a resting envelope
        // follower's own floor -- restored on every disconnected sample
        // rather than left holding whatever the last connected sample
        // produced, so a route that just went inert reads inert immediately,
        // not on some future edge. Either way the pair stays defined and
        // finite for Modulators::UpdateModValues() to dereference regardless
        // of connectedness.
        if (ExternalAudioConnected()) {
            externalAudioSource_ = NormalizeBipolarToUnit(externalAudioSample);
            externalAudioEfSource_ = externalAudioEf_.Process(externalAudioSample);
        } else {
            externalAudioSource_ = 0.5f;
            externalAudioEfSource_ = 0.0f;
        }
    }

    // The cell stays pushed with a null parameter whenever this is false
    // (Sheaf's own OpenModulationView/EnsureModulationDepthParameter
    // behavior, `Bank::OpenModulationView`/`Bank::EnsureModulationDepthParameter`,
    // External/Sheaf/projects/synth/src/ParameterModulation.cpp), so the slate
    // never changes size or order regardless of cabling. Called once at
    // startup and once per routing transition (FroggersAppCore.hpp's
    // Init()/ProcessFrame()) -- never per sample; a test wanting
    // connected=true calls it directly instead of routing through Step().
    void SetExternalAudioConnected(bool connected) {
        group_->GetModulators().Metadata(kModSlotExternalAudio).connected = connected;
        group_->GetModulators().Metadata(kModSlotExternalAudioEf).connected = connected;
    }

    bool ExternalAudioConnected() const {
        return group_->GetModulators().Metadata(kModSlotExternalAudio).connected;
    }

    // Publishes this block's visualizer-facing state -- the five
    // X-style lanes' UiState (their state matches the
    // bag) and source #6's GangedRandomLfo UiState (its own PublishUiState,
    // the same call apps/braid-4 and apps/miniapp make once per block for
    // their own StandardModulators instances). Called once per block from
    // FroggersApp::ProcessBlock, AFTER the per-sample loop (mirroring
    // Braid4Core::ProcessBlock's own end-of-block
    // scopeWriter_.Publish()/PopulateUIState()/PublishUiState() sequence).
    void PublishUiState() {
        for (std::size_t i = 0; i < kFroggersNumRandomShLanes; ++i) {
            randomShLanes_[i].PopulateUiState(randomShLaneUiStates_[i]);
        }
        gangedRandomLfo6_.PublishUiState();
    }

    // Test/inspection accessors (also usable by UI wiring).
    synth::ParameterGroup& Group() { return *group_; }
    float SourceValue(std::size_t modIx) const { return group_->GetModulators().Value(0, modIx); }
    const synth::ModulatorMetadata& Metadata(std::size_t modIx) const {
        return group_->GetModulators().Metadata(modIx);
    }
    // Reads externalAudioSource_/externalAudioEfSource_ directly, bypassing
    // Modulators::Value()'s own cache (SourceValue(), above) -- that cache
    // is only refreshed for CONNECTED sources (Modulators::UpdateModValues(),
    // ParameterModulation.cpp: `if (!metadata_[modIx].connected) continue;`),
    // so it is not a reliable way to observe these two members' own
    // disconnected-state restore in Step(): nothing downstream ever reads
    // the stale cache either, since a disconnected source's
    // ModulationDepthParameter() is always nullptr (RegisterSources()'s own
    // comment) -- but a test asserting the restore itself needs the members'
    // real current value, not last connected snapshot.
    float ExternalAudioSourceForTest() const { return externalAudioSource_; }
    float ExternalAudioEfSourceForTest() const { return externalAudioEfSource_; }

    // Each VCO's signal after its amplitude envelope, as the audio path last produced it. The VCO
    // envelope followers read it on the next Step().
    void SetVcoFollowerInput(float v1, float v2, float v3) { vcoFollowerInput_ = {v1, v2, v3}; }
    // Reflects randomShLanes_[laneIx]'s current index/bag as of the
    // last PublishUiState() call -- lets a test observe lane advance without
    // reaching into this class's private DSP state.
    const dsp::RandomShLane::UiState& RandomShLaneUiState(std::size_t laneIx) const {
        return randomShLaneUiStates_.at(laneIx);
    }
    // Exposes PrepareBlockClock()'s own recomputed
    // config directly, so a test can check that source #6 is
    // tempo-proportional rather than counted in ticks, via the
    // muSeconds/tempo relationship
    // by formula rather than statistically waiting for real LFO rounds to
    // complete (which involves random normal draws and would be slow/flaky).
    const synth::GangedRandomLfoInput& CurrentGangedLfoInputForTest() const { return currentGangedLfoInput_; }
    // The five lanes' and source 6's current outputs, as registered with the
    // modulator group, so a test can measure them per sample.
    float RandomShLaneOutputForTest(std::size_t laneIx) const { return randomShLaneOutputs_[laneIx]; }
    float RandomSh6OutputForTest() const { return randomSh6Output_; }

    // Redraws every lane's bag from a new salt: the same mixing the
    // constructor uses, so a salt names one set of five bags whether it
    // arrives at launch or from Randomize All. The lanes keep their read
    // index and slew state, so the change glides in rather than clicking.
    void ReseedRandomShLanes(std::uint32_t salt) {
        for (std::size_t i = 0; i < kFroggersNumRandomShLanes; ++i) {
            randomShLanes_[i].Reseed(LaneSeed(i, salt));
        }
    }
    std::uint32_t RandomShLaneTickCountForTest(std::size_t laneIx) const { return randomShLanes_[laneIx].TickCount(); }

private:
    // One shared per-sample tick call, so a test suite can
    // exercise this without wiring up a real MasterClock/AudioBlock (a bare
    // std::optional<double> is exactly what FroggersApp::ProcessBlock's own
    // TransportQuarterNotesAt() helper already returns).
    void StepClockDrivenLanes(std::optional<double> transportQuarterNotes) {
        auto tickLane = [&](synth::Phasor2Tick& ticker, dsp::RandomShLane& lane, double time, int multiplier) {
            if (!transportQuarterNotes.has_value()) {
                return;  // transport not running / no clock plan: no tick, gate-closed-equivalent.
            }
            const synth::Phasor2Tick::Input input{time, multiplier};
            if (ticker.Process(input)) {
                lane.Increment();
            }
        };

        const double quarterNotes = transportQuarterNotes.value_or(0.0);
        // The rate table: #1 eighth triplet (x3), #2 eighth (x2), #3
        // quarter note (x1), #4 once per two quarter notes, #5 once per four
        // (the DIVISIONS pre-scale `time` rather than using `multiplier`,
        // per Phasor2Tick's own `multiplier <= 0` rejection,
        // External/Sheaf/projects/synth/include/synth/DspPhasor2Tick.hpp). The period is the one axis of each
        // source's character set here; the rest are in RandomShLane.hpp's
        // factories, and the ordering is the same one: source 1 the
        // fastest, source 5 the slowest.
        tickLane(tick1_, randomShLanes_[0], quarterNotes, 3);
        tickLane(tick2_, randomShLanes_[1], quarterNotes, 2);
        tickLane(tick3_, randomShLanes_[2], quarterNotes, 1);
        tickLane(tick4_, randomShLanes_[3], quarterNotes / 2.0, 1);
        tickLane(tick5_, randomShLanes_[4], quarterNotes / 4.0, 1);
    }

    // Per-lane visualizer colors, shared between RegisterSources()
    // (ModulatorMetadata::sourceColor) and the constructor's visualizer
    // initializer list -- kept as one formula so the two never drift apart.
    static synth::Color LaneColor(std::size_t i) {
        return synth::Color::FromHsvDegrees(180.0f + static_cast<float>(i) * 30.0f, 0.65f, 0.95f);
    }

    void RegisterSources() {
        // Source colors: no shared "modulation source palette" file
        // exists for this 15-source set, so these are an implementer
        // default: one hue family
        // per source category, spaced for visual distinction, not verified
        // against a specific
        // palette table.
        // Each X-style lane's OWN Visualizer,
        // constructed once alongside this instance (see the constructor's
        // own comment).
        std::array<synth::ui::Visualizer*, kFroggersNumRandomShLanes> randomShLaneVisualizers{
            &randomShLaneVisualizer1_, &randomShLaneVisualizer2_, &randomShLaneVisualizer3_,
            &randomShLaneVisualizer4_, &randomShLaneVisualizer5_,
        };
        for (std::size_t i = 0; i < kFroggersNumRandomShLanes; ++i) {
            const std::array<float*, 1> src{&randomShLaneOutputs_[i]};
            group_->SetModulationSource(i, src,
                {kRandomShNames[i], kRandomShShortNames[i], LaneColor(i), randomShLaneVisualizers[i],
                 /*connected=*/true});
        }
        {
            // Mirrors Sheaf's own StandardModulators::Init, which
            // calls SetVoiceColor on every GangedRandomLfoProcessor it owns
            // before registering it (`StandardModulators::Init`,
            // External/Sheaf/projects/synth/include/synth/StandardModulators.hpp).
            // gangedRandomLfo6_ is this app's own standalone instance (not
            // one of StandardModulators' processors -- source #6 is resolved
            // outside that shared machinery), so nothing else
            // ever calls this -- without it, its one voice's UiState color
            // (what GangedRandomLfoVisualizer actually draws,
            // GangedRandomLfoVisualizer.hpp's `voice.color`) stays at
            // GangedRandomLfoAtomicColor's own default, Color::Grey
            // (`GangedRandomLfoAtomicColor`,
            // External/Sheaf/projects/synth/include/synth/DspRandomLfo.hpp), even though the ModulatorMetadata
            // below already carries the correct LaneColor(5).
            gangedRandomLfo6_.SetVoiceColor(0, LaneColor(5));
            const std::array<float*, 1> src{&randomSh6Output_};
            group_->SetModulationSource(kModSlotRandomSh6, src,
                {"Random S&H 6", "RndSH6", LaneColor(5), &source6Visualizer_, /*connected=*/true});
        }

        {
            const std::array<float*, 1> src{&vco1AudioSource_};
            group_->SetModulationSource(kModSlotVco1Audio, src,
                {"VCO1 Audio", "V1Aud", synth::Color::Red, nullptr, true});
        }
        {
            const std::array<float*, 1> src{&vco2AudioSource_};
            group_->SetModulationSource(kModSlotVco2Audio, src,
                {"VCO2 Audio", "V2Aud", synth::Color::Orange, nullptr, true});
        }
        {
            const std::array<float*, 1> src{&vco3AudioSource_};
            group_->SetModulationSource(kModSlotVco3Audio, src,
                {"VCO3 Audio", "V3Aud", synth::Color::Yellow, nullptr, true});
        }

        {
            const std::array<float*, 1> src{&vco1EfSource_};
            group_->SetModulationSource(kModSlotVco1Ef, src,
                {"VCO1 EF", "V1EF", synth::Color::Red.AdjustBrightness(0.55f), nullptr, true, true});
        }
        {
            const std::array<float*, 1> src{&vco2EfSource_};
            group_->SetModulationSource(kModSlotVco2Ef, src,
                {"VCO2 EF", "V2EF", synth::Color::Orange.AdjustBrightness(0.55f), nullptr, true, true});
        }
        {
            const std::array<float*, 1> src{&vco3EfSource_};
            group_->SetModulationSource(kModSlotVco3Ef, src,
                {"VCO3 EF", "V3EF", synth::Color::Yellow.AdjustBrightness(0.55f), nullptr, true, true});
        }

        // Reuses NoiseModulatorProcessor's own SourcePointers() span
        // directly -- it is already sized to its voiceCount (1), matching
        // this mono group's numVoices, so no manual pointer wiring is needed.
        group_->SetModulationSource(kModSlotNoise, noiseProcessor_.SourcePointers(),
            {"Noise", "Noise", synth::Color::White, &noiseVisualizer_, true});

        // External audio pair registered `connected = false` initially --
        // an unconditional starting point, immediately overwritten once
        // FroggersAppCore::Init() reads the host's actual routed-input state
        // (see that method's own comment) and on every later transition
        // (ProcessFrame()). Never true from this call alone.
        {
            const std::array<float*, 1> src{&externalAudioSource_};
            group_->SetModulationSource(kModSlotExternalAudio, src,
                {"External Audio", "ExtAud", synth::Color::Green, nullptr, false});
        }
        {
            const std::array<float*, 1> src{&externalAudioEfSource_};
            group_->SetModulationSource(kModSlotExternalAudioEf, src,
                {"External Audio EF", "ExtEF", synth::Color::Green.AdjustBrightness(0.55f), nullptr, false, true});
        }
    }

    static constexpr std::array<const char*, kFroggersNumRandomShLanes> kRandomShNames{
        "Random S&H 1", "Random S&H 2", "Random S&H 3", "Random S&H 4", "Random S&H 5",
    };
    static constexpr std::array<const char*, kFroggersNumRandomShLanes> kRandomShShortNames{
        "RndSH1", "RndSH2", "RndSH3", "RndSH4", "RndSH5",
    };
    // Source 6 hugs the centre: the lanes' distribution shape applied to
    // the glide's output (see Step()).
    static constexpr float kSource6Spread = 0.25f;
    // Distinct per-lane seeds: each RGen is per-instance, so
    // distinct seeds are what actually gives five independent streams. A
    // salt (the launch draw, or Randomize All's) is mixed into each by
    // LaneSeed(), the one place a salt becomes five seeds.
    static constexpr std::array<uint32_t, kFroggersNumRandomShLanes> kRandomShSeeds{
        0x1a2b3c4du, 0x2b3c4d5eu, 0x3c4d5e6fu, 0x4d5e6f70u, 0x5e6f7081u,
    };
    static constexpr std::uint32_t LaneSeed(std::size_t laneIx, std::uint32_t salt) {
        return kRandomShSeeds[laneIx] ^ salt;
    }
    // The salt SetLaunchSaltForTests() installed, read by the default
    // constructor and by NoiseSeed().
    static std::optional<std::uint32_t>& TestLaunchSalt() {
        static std::optional<std::uint32_t> salt;
        return salt;
    }
    // The noise source seeds itself from std::random_device independently of the
    // launch salt, so a test that installed a salt would still hear a different
    // noise stream per app. While TestLaunchSalt() is set, the noise source is
    // seeded from it; unset, it keeps its own entropy seed, as before.
    static std::uint64_t NoiseSeed() {
        if (const std::optional<std::uint32_t>& salt = TestLaunchSalt()) {
            return (std::uint64_t{*salt} << 32) ^ 0x9E3779B97F4A7C15ULL;
        }
        return synth::NoiseInitializationSeed();
    }

    synth::ParameterGroup* group_ = nullptr;
    double sampleRate_ = 48000.0;
    bool engineOversampled_ = false;

    // The same three pitch ranges as the VCOs you hear (dsp::Vco::kPitchMaxHz).
    dsp::Vco vco1_ = dsp::Vco::ForVoice(0);
    dsp::Vco vco2_ = dsp::Vco::ForVoice(1);
    dsp::Vco vco3_ = dsp::Vco::ForVoice(2);
    dsp::VcoEnvelopeFollowers vcoEnvelopeFollowers_;
    // Follows the external-audio input while connected (Step(), above);
    // SetSampleRate() in Prepare() below gives it the same sample-rate-
    // correct attack/release coefficients vcoEnvelopeFollowers_ gets (the
    // struct's own raw defaults are only valid near ~2kHz, not this app's
    // 48kHz).
    dsp::SingleEnvelopeFollower externalAudioEf_;

    std::array<dsp::RandomShLane, kFroggersNumRandomShLanes> randomShLanes_;
    // One Phasor2Tick per X-style lane (the rate table above);
    // NOT one per bank/parameter -- each lane owns exactly its own ticker,
    // matching the "each source carries a fixed character" framing.
    synth::Phasor2Tick tick1_;
    synth::Phasor2Tick tick2_;
    synth::Phasor2Tick tick3_;
    synth::Phasor2Tick tick4_;
    synth::Phasor2Tick tick5_;
    // Visualizer-facing published state for the five lanes above
    // (declared before the Visualizer members below, which each hold a
    // pointer into one element -- see this class's own "constructed once,
    // never moved" address-stability convention).
    std::array<dsp::RandomShLane::UiState, kFroggersNumRandomShLanes> randomShLaneUiStates_;

    synth::GangedRandomLfoProcessor<1> gangedRandomLfo6_;
    // Source #6's tempo-following input, recomputed once per block
    // by PrepareBlockClock(). Default-initialized to a plausible fixed
    // shape, so a Step() call before the first
    // PrepareBlockClock() (should not happen in practice -- FroggersApp
    // calls PrepareBlockClock() before its per-sample loop every block --
    // but is a defensive, always-valid starting point, not a live musical
    // rate choice) still never throws.
    synth::GangedRandomLfoInput currentGangedLfoInput_{
        .waiting = {.muSeconds = 3.0, .sigmaSeconds = 0.5, .internalSigmaHz = 0.1},
        .moving = {.muSeconds = 1.5, .sigmaSeconds = 0.3, .internalSigmaHz = 0.15},
        .targetInternalSigma = 0.15f,
    };
    synth::NoiseModulatorProcessor noiseProcessor_;
    synth::ui::NoiseWaveformVisualizer noiseVisualizer_;
    synth::ui::GangedRandomLfoVisualizer<1> source6Visualizer_;
    // The five X-style lanes' own Visualizer --
    // individually-named members, not a std::array, because
    // synth::ui::Visualizer deletes copy/move (see the constructor's own
    // comment).
    RandomShLaneVisualizer randomShLaneVisualizer1_;
    RandomShLaneVisualizer randomShLaneVisualizer2_;
    RandomShLaneVisualizer randomShLaneVisualizer3_;
    RandomShLaneVisualizer randomShLaneVisualizer4_;
    RandomShLaneVisualizer randomShLaneVisualizer5_;

    float randomShLaneOutputs_[kFroggersNumRandomShLanes]{0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
    float randomSh6Output_ = 0.5f;
    float vco1AudioSource_ = 0.5f;
    float vco2AudioSource_ = 0.5f;
    float vco3AudioSource_ = 0.5f;
    std::array<float, 3> vcoFollowerInput_{};
    float vco1EfSource_ = 0.0f;
    float vco2EfSource_ = 0.0f;
    float vco3EfSource_ = 0.0f;
    // NSDMI defaults double as the disconnected-state values Step() (above)
    // restores every sample while ExternalAudioConnected() is false, and as
    // the starting values before Prepare()/the first Step() call ever runs.
    float externalAudioSource_ = 0.5f;
    float externalAudioEfSource_ = 0.0f;
};

// ============================================================================
// Drill-in level cap
// ============================================================================
class FroggersModulationDrillIn {
public:
    // The ONE definition site of the drill-in maximum. PUBLIC because
    // `RandomizeAll` below reads it to decide whether a deeper level exists to
    // descend into -- it must not re-declare the number, and it is
    // the same fact this class already enforces in `PressEncoder`.
    static constexpr std::size_t kMaxDrillLevel = 3;

    explicit FroggersModulationDrillIn(synth::Bank& bank) : bank_(&bank) {}

    std::size_t Level() const { return level_; }
    synth::Bank& BankRef() { return *bank_; }

    // Is `encoderId` the open view's Target/Back cell?
    bool GoesBack(synth::PhysicalEncoderId encoderId) const {
        return bank_->SelectedParameter() != nullptr &&
               bank_->VisibleParameter(encoderId) == bank_->SelectedParameter();
    }

    // The app-side level counter. Levels below the cap are Sheaf's
    // native behavior (no app code); the ONLY thing added is refusing to
    // dispatch a press that would open one level deeper than the cap.
    //
    // A press here always means "open" or "go back", also when Back() and
    // Refresh() replay it, so Random Hold is off while Sheaf handles it: with
    // it on, Sheaf would randomize the pressed cell and leave the view shut.
    // The operator's own presses under Random Hold go to RandomHoldPress.
    void PressEncoder(synth::PhysicalEncoderId encoderId) {
        if (level_ >= kMaxDrillLevel) {
            // Level cap: only forward a press on the Target/Back cell
            // (the current selection's own cell) -- anything else would
            // call OpenModulationView for THIS level's depth cell's own
            // depths, i.e. one level past the cap, so it is refused: no
            // dispatch at all.
            if (!GoesBack(encoderId)) {
                return;
            }
        }
        synth::Parameter* const selectedBefore = bank_->SelectedParameter();
        // Guards against the drilldown Back button going all the way back
        // instead of one level: capture, BEFORE dispatching the press, whether `encoderId` is the
        // Target/Back cell -- i.e. whether the pressed cell's own visible
        // parameter is the parameter already selected. This MUST be read
        // now, not after HandlePress() returns: a Target/Back press calls
        // Deselect() (below), which resets `visible_` to `topLevel_`, so
        // VisibleParameter(encoderId) would no longer reflect the
        // pre-press view afterward.
        //
        // This is the exact, and ONLY, distinguishing signal, verified by
        // reading Sheaf's complete Bank::HandlePress body
        // (also in External/Sheaf/projects/synth/src/ParameterModulation.cpp):
        // its one and only branch that sets `selected_` to nullptr is
        // `if (ShowingModulation() && cell->parameter == selected_) {
        // Deselect(); return; }` -- OpenModulationView
        // never nulls it, it either assigns a real parameter
        // or returns early on a storage shortfall leaving `selected_`
        // unchanged. `ShowingModulation()` is `selected_ != nullptr`,
        // i.e. `selectedBefore != nullptr` here, and
        // `cell->parameter` for the pressed encoderId is exactly what
        // `bank_->VisibleParameter(encoderId)` reads (same
        // FindVisibleCell lookup). So, given `selectedBefore != nullptr`,
        // HandlePress leaves `selectedAfter == nullptr` if and only if
        // `wasTargetBackPress` below is true -- an exact predicate, not a
        // heuristic. This also matches OpenModulationView's own
        // construction of the Target/Back cell (the selected
        // parameter's own cell is always physicalLayout.back()) at every
        // drill level alike, since FullPhysicalLayout(*bank_) is the same
        // fixed 16-wide span on every call (this file's own comment above).
        const bool wasTargetBackPress = GoesBack(encoderId);
        if (synth::Parameter* const pressed = bank_->VisibleParameter(encoderId)) {
            synth::ParameterManager& manager = pressed->Group().Manager();
            const bool randomHeld = manager.RandomHeld();
            manager.SetRandomHeld(false);
            bank_->HandlePress(encoderId, FullPhysicalLayout(*bank_));
            manager.SetRandomHeld(randomHeld);
        }
        synth::Parameter* const selectedAfter = bank_->SelectedParameter();
        if (selectedAfter == nullptr) {
            if (wasTargetBackPress) {
                // The operator's actual Back gesture (every on-screen press,
                // Target/Back cell included, dispatches through here, never
                // through Back() directly -- see this class's own header
                // comment). Pop exactly ONE level by calling the existing
                // Back() mechanism -- reused as-is, not duplicated --
                // rather than the full `level_ = 0` reset below.
                // Back() reads the CURRENT `level_` to compute its target
                // depth, so this must run before `level_` is touched here;
                // it leaves `level_` at that one-shallower depth itself.
                Back();
            } else {
                // Genuine full clear: `selectedBefore` was already nullptr
                // (level 0, e.g. an empty-cell press), so `wasTargetBackPress`
                // is false and this is a same-value no-op. No path reaches this branch with
                // `wasTargetBackPress` false and `selectedBefore` non-null:
                // that would require HandlePress to null out `selected_`
                // some OTHER way, and the trace above establishes there is
                // no other way.
                level_ = 0;
            }
        } else if (selectedAfter != selectedBefore) {
            // One remembered encoder id per level (not just one for level 1):
            // remember the encoder id that opened THIS descent, so Back() can
            // re-open the same path one level at a time (Sheaf's Bank has no
            // one-level pop of its own -- Deselect() is always a full exit --
            // so the app synthesizes one by Deselect()-then-replaying the
            // remembered presses; see Back() below). `levelEncoders_[i]` is
            // therefore the encoder id that opens level i+1, which is why
            // this is recorded at index `level_` BEFORE the increment below.
            levelEncoders_[level_] = encoderId;
            level_ += 1;
        }
        // else: selection identity unchanged -- the press hit an empty cell,
        // and the level stays where it was.
    }

    // Back pops exactly ONE level, from any depth -- Sheaf's Bank::Deselect()
    // is a full, unconditional exit (no Sheaf change, no one-level pop
    // added there), so the one-level pop is synthesized app-side: Deselect()
    // all the way out, then replay the remembered presses (`levelEncoders_`,
    // set by PressEncoder above) that walk back down to exactly one level
    // short of where Back() was called, at any depth. `target` is captured BEFORE `level_` is reset
    // to 0 below, and uses the `(level_ == 0) ? 0 : level_ - 1` form because
    // `level_ - 1` on an unsigned zero would wrap instead of staying at 0.
    void Back() {
        const std::size_t target = (level_ == 0) ? 0 : level_ - 1;
        bank_->Deselect();
        level_ = 0;
        for (std::size_t i = 0; i < target; ++i) {
            PressEncoder(levelEncoders_[i]);
        }
    }

    // Rebuilds the open drill-down at its current level by replaying the same
    // presses Back() replays. Sheaf decides which depth cells a modulation
    // view shows when the view opens (Bank::OpenModulationView), so a source
    // whose `connected` changed while the view was open -- External Audio,
    // when an input is chosen or dropped -- appears or disappears only after
    // this.
    void Refresh() {
        const std::size_t target = level_;
        if (target == 0) {
            return;
        }
        bank_->Deselect();
        level_ = 0;
        for (std::size_t i = 0; i < target; ++i) {
            PressEncoder(levelEncoders_[i]);
        }
    }

private:
    synth::Bank* bank_;
    std::size_t level_ = 0;
    // One remembered encoder id per
    // level of the current drill-in path -- `levelEncoders_[i]` is the
    // encoder id that opens level i+1. See PressEncoder's own comment for
    // when each entry is recorded, and Back() for how they are replayed.
    std::array<synth::PhysicalEncoderId, kMaxDrillLevel> levelEncoders_{};
};

// ============================================================================
// Randomize
// ============================================================================
// Depth randomize does not dispatch a held Modifier::RandomMod press into
// Bank::HandlePress, which calls the PRIVATE Bank::RandomizeModulationDepths
// (External/Sheaf/projects/synth/src/ParameterModulation.cpp). That function's own loop --
//     while (manager_->NextRandomCoin() < 0.5f) { ... one depth touched ... }
// -- is a geometric distribution over the count of depths touched
// STARTING AT ZERO: P(k) = 0.5^(k+1) for k = 0, 1, 2, ..., mean 1.0. A single
// press typically changed only ~1 depth, and was a complete no-op exactly
// 50% of the time. That constant is Sheaf's, private, and out of scope to
// change upstream (same function).
//
// `detail::RandomizeParameterModulationDepths` below (used by all four call
// sites: RandomizeDepthTargets, RandomizePage's drill-in branch, and
// both RandomizeAll drill-in branches) replaces this with an APP-SIDE count/
// source selection -- an independent mode-two law for All and the sparse
// zero-floor geometric law for Page -- while Sheaf
// still performs every actual write through its public APIs: EnsureModulationDepth
// allocates the chosen depth, then HandleSetAbsolute edits unheld All nominal
// commands, while RandomizeVisibleValue handles selected gestures and Page.
// The app chooses the draws and Sheaf performs the writes; see that function's
// own header comment. Drilled-in All selects at least one connected source when
// one exists; selected routes still follow held-gesture semantics. A zero
// floor permits no-source draws. Source picks are always distinct.
// Parameter-page All reaches 84 page parameters across six banks.
struct FroggersRandomizeResult {
    // EnsureModulationDepthParameter's CanAllocate() failure must
    // surface as a detectable partial randomize, not fail silently. True
    // when `ParameterGroup::CanAllocate()` (public) was observed false
    // immediately before a press that could have needed to materialize a
    // new depth parameter during this operation.
    bool partial = false;
};

namespace detail {

// The only reliable externally-observable signal that
// Bank::EnsureModulationDepthParameter's private CanAllocate() early return
// (also in External/Sheaf/projects/synth/src/ParameterModulation.cpp) is ABOUT to fire for the next press:
// `ParameterGroup::CanAllocate()` (public) is already false. Checking a
// per-parameter "does every connected modulator have a materialized depth"
// count instead would be wrong: both count laws can leave eligible sources
// unselected, and a zero-floor draw can legitimately select no sources.
// Allocation failure, rather than an unfilled source set, is partial.
inline bool CapacityExhausted(const synth::ParameterGroup& group) {
    return !group.CanAllocate();
}

// Randomize All/Page is
// "agnostic to scene-slider position" -- every depth write below targets one
// of these two FIXED scene poles directly, never the live (possibly
// mid-blend) `manager.Scene()`. leftScene==rightScene on each, so
// `ApplySceneDistribution`'s own `&left==&right` special case
// (also in External/Sheaf/projects/synth/src/ParameterModulation.cpp) applies the write to exactly that one
// scene index regardless of blend -- the same pattern
// `ApplyFroggersDefaultPatch`'s own `kScene` constant already relies on for
// pole 0 (this file, further down). Matches `FroggersParameterModel::
// kNumScenes == 2` and the app's fixed `SetSceneEndpoints(0, 1)`
// (FroggersParameters.hpp; scene index 0 = "Scene 1", 1 = "Scene 2").
inline constexpr synth::SceneState kScenePole0{0, 0, 0.0f};
inline constexpr synth::SceneState kScenePole1{1, 1, 0.0f};

// The single definition site for "how many scene poles exist." Both
// ZeroExistingModulationDepths and RandomizeParameterModulationDepths below
// iterate this array, rather than hardcoding kScenePole0/kScenePole1 as two
// separate consecutive statements each, so a future change to
// `FroggersParameterModel::kNumScenes` trips the static_assert right below
// (a build break) instead of silently leaving both call sites still
// handling exactly two poles. Size is deduced from the initializer list
// (currently 2, matching kScenePole0/kScenePole1 above) and cross-checked
// against kNumScenes, the actual authority (FroggersParameters.hpp).
inline constexpr std::array kScenePoles{kScenePole0, kScenePole1};
static_assert(kScenePoles.size() == FroggersParameterModel::kNumScenes,
              "kScenePoles must enumerate exactly kNumScenes scene poles");

// The bipolar-neutral commanded value, named once. Sheaf's own
// `kNeutralModulationDepthCenter` (External/Sheaf/projects/synth/src/ParameterModulation.cpp) is
// file-private and not reachable from here, so this is a legitimate
// separate definition -- but it must exist exactly once on this side, not
// as a bare `0.5f` repeated at every call site: depths are
// `RangeKind::Bipolar`, so 0.5, not 0.0, is neutral. Referenced by
// ZeroExistingModulationDepths below and by FroggersModulationTests.cpp.
inline constexpr float kNeutralModulationDepthCenter = 0.5f;
// Matches Sheaf's own `kModulationNeutralTolerance`
// (External/Sheaf/projects/synth/src/ParameterModulation.cpp), which is
// the tolerance `Parameter::HasNonZeroState()` -- and therefore the badge
// criterion `ModulatorsAffectingMask()` -- uses to decide neutrality. Pinned
// to the same value deliberately: `DepthIsModulating` below has to call neutral
// what the UI calls neutral, and that constant is file-local to Sheaf's
// .cpp so it cannot be referenced directly. If Sheaf's value ever moves, this
// one moves with it.
inline constexpr float kModulationNeutralEpsilon = 0.000001f;

// Non-additive randomize, scene-pair semantics: zeroes
// `parameter`'s EXISTING (already-materialized) modulation depths at BOTH
// scene poles, immediately before RandomizeParameterModulationDepths below
// draws a fresh set. Only touches depths that are already materialized --
// `ModulationDepthParameter` (unlike `EnsureModulationDepth`) never
// allocates, so an unmaterialized source (never touched, or already at
// storage capacity) is left alone rather than burning a slot on a write that
// would be a no-op anyway (an unmaterialized depth has no Parameter to carry
// a nonzero commanded value in the first place). `kNeutralModulationDepthCenter`
// is the bipolar neutral commanded value (see its own comment above).
// A raw `SceneCenter` write (not `RandomizeVisibleValue`/`HandleSetAbsolute`)
// is deliberate: it is the exact commanded-value write that
// `sceneCenters_` needs, with no dependency on the depth's own
// (currently stale) `targetCenter_`, and the single `ComputeAllParameters()`
// call the randomize operation makes at the end resyncs
// `currentCenter_`/`targetCenter_`/the UI display for every parameter this
// touches -- including these zeroed ones -- in one pass, so nothing here
// needs to re-converge anything itself.
// Is this depth parameter ACTUALLY modulating anything -- i.e. does it carry a
// non-neutral commanded value in either scene pole?
//
// Needed because "a depth parameter EXISTS" and "a source is modulating this
// parameter" are different facts, and drilling in conflates them: opening a
// modulation view eagerly materializes one depth per CONNECTED source (13 of
// 15 on the measured patch), regardless of whether randomize selected any of
// them. RandomizeAll below must descend only into the ones that are really
// modulating, for two reasons:
//
//  1. Semantics: a neutral depth modulates nothing, so sub-modulating IT is
//     meaningless work on a value that has no audible effect.
//  2. It is directly visible. Sheaf's badge criterion is
//     `Parameter::ModulatorsAffectingMask()`
//     (External/Sheaf/projects/synth/src/ParameterModulation.cpp), which sets a bit when the depth
//     is non-null AND `HasNonZeroState()`. `HasNonZeroState()` (same file) returns
//     true if the depth's OWN `currentDepths_`/`targetDepths_` are non-zero --
//     so a depth counts as "affecting" merely because it has SUB-modulation,
//     even when its own value is dead neutral. Writing sub-depths to every
//     materialized depth therefore lit up all 13 as badges when only ~3
//     sources were modulating (measured: badge 13, non-neutral 1).
//     The badge was reporting CONNECTEDNESS, not modulation.
//
// `HasNonZeroState()` itself is private in Sheaf and unreachable from here, so
// this reads the commanded values the app itself writes -- the same
// `kNeutralModulationDepthCenter` / `kScenePoles` idiom
// ZeroExistingModulationDepths below uses, so the two agree by construction.
// Per-scene form: is this depth non-neutral in ONE specific scene? Separate
// from the any-scene form below because two distinct properties are asserted
// across this codebase's tests and they must not be conflated:
//   - "is this source modulating at all" (any pole) -- what RandomizeAll's
//     descent gates on. The badge asks the same of the settings in force, so it
//     also shows a depth only a raised gesture sets, which Randomize leaves to
//     that gesture;
//   - "is this source modulating in scene N" (this one) -- used to compare the
//     two poles against each other, to assert the badge/depth symmetry
//     property ("randomizing only scene 0 lights the badge in both scenes
//     while scene 1 reads zero"). Expressing THAT with the any-pole form would
//     make its own assertion trivially true and silently gut the test.
// Both share this one neutral-value/epsilon comparison, so the threshold that
// decides "neutral" has exactly one definition site.
// While a gesture records, a depth in it is read where the recording has put
// it: its own setting is not what Randomize is writing.
inline bool DepthIsModulatingInScene(const synth::Parameter& depth, std::size_t sceneIx) {
    float center = depth.SceneCenter(sceneIx);
    const synth::GestureMask recording = depth.Group().Manager().RecordingGestures();
    for (std::size_t gestureIx = 0; recording != 0 && gestureIx < depth.Group().GestureCount(); ++gestureIx) {
        if ((recording & (synth::GestureMask{1} << gestureIx)) != 0 && depth.GestureActive(sceneIx, gestureIx)) {
            center = depth.GestureValue(sceneIx, gestureIx);
            break;
        }
    }
    return std::fabs(center - kNeutralModulationDepthCenter) > kModulationNeutralEpsilon;
}

inline bool DepthIsModulating(const synth::Parameter& depth) {
    for (const synth::SceneState& pole : kScenePoles) {
        if (DepthIsModulatingInScene(depth, pole.leftScene)) {
            return true;
        }
    }
    return false;
}

// Does the patch, or a gesture that is not recording, set this depth?
inline bool DepthIsSetOutsideRecording(const synth::Parameter& depth) {
    const synth::GestureMask recording = depth.Group().Manager().RecordingGestures();
    for (const synth::SceneState& pole : kScenePoles) {
        if (std::fabs(depth.SceneCenter(pole.leftScene) - kNeutralModulationDepthCenter) >
            kModulationNeutralEpsilon) {
            return true;
        }
        for (std::size_t gestureIx = 0; gestureIx < depth.Group().GestureCount(); ++gestureIx) {
            if ((recording & (synth::GestureMask{1} << gestureIx)) == 0 &&
                depth.GestureActive(pole.leftScene, gestureIx) &&
                std::fabs(depth.GestureValue(pole.leftScene, gestureIx) - kNeutralModulationDepthCenter) >
                    kModulationNeutralEpsilon) {
                return true;
            }
        }
    }
    return false;
}

// The setting goes back to neutral with the membership: a patch stores a
// gesture on a depth for either one, and either one keeps the depth's storage.
inline void LeaveRecording(synth::Parameter& depth, std::size_t sceneIx) {
    const synth::GestureMask recording = depth.Group().Manager().RecordingGestures();
    for (std::size_t gestureIx = 0; gestureIx < depth.Group().GestureCount(); ++gestureIx) {
        if ((recording & (synth::GestureMask{1} << gestureIx)) != 0) {
            depth.GestureValue(sceneIx, gestureIx) = kNeutralModulationDepthCenter;
            depth.SetGestureActive(sceneIx, gestureIx, false);
        }
    }
}

// `clearGestures` is Reset's own addition to Randomize's plain zero: Sheaf's
// own reset of a parameter (`Parameter::RevertAllToDefault`, which
// ResetBankToDefaultPatch/ResetGlobalCrunchyToDefaultPatch below call) clears
// gesture membership along with the value, and Reset's modulation-view
// branches (ResetPage/ResetAll further down) need the same for the depths
// they clear directly here, since those depths are written through
// `SceneCenter` rather than through a Sheaf reset call of their own.
// RandomizeParameterModulationDepths and RandomizeAll's own neutral-depth
// clear leave it at its default: Sheaf's randomize leaves gesture membership
// alone.
//
// While a gesture records, Randomize's zero goes into the recording, and the
// depth's own setting is still there afterwards. A depth that the patch or
// another gesture sets joins at neutral, so that the recording silences it. Any
// other depth leaves the recording: it is silent without it, and staying would
// pile up every depth that earlier presses drew. Reset is never recorded.
inline void ZeroExistingModulationDepths(synth::Parameter& parameter, bool clearGestures = false) {
    const bool intoRecording = !clearGestures && parameter.Group().Manager().RecordingGestures() != 0;
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        synth::Parameter* depth = parameter.ModulationDepthParameter(modIx);
        if (depth == nullptr) {
            continue;
        }
        if (intoRecording) {
            const bool setElsewhere = DepthIsSetOutsideRecording(*depth);
            for (const synth::SceneState& pole : kScenePoles) {
                if (setElsewhere) {
                    depth->HandleSetAbsolute(pole, kNeutralModulationDepthCenter);
                } else {
                    LeaveRecording(*depth, pole.leftScene);
                }
            }
            continue;
        }
        for (const synth::SceneState& pole : kScenePoles) {
            depth->SceneCenter(pole.leftScene) = kNeutralModulationDepthCenter;
            if (clearGestures) {
                for (std::size_t gestureIx = 0; gestureIx < parameter.Group().GestureCount(); ++gestureIx) {
                    depth->SetGestureActive(pole.leftScene, gestureIx, false);
                }
            }
        }
    }
}

// Takes every level below `parameter`'s own depths out of the recording. Those
// levels keep the settings the patch and other gestures give them.
inline void LeaveRecordingBelowDepths(synth::Parameter& parameter) {
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        synth::Parameter* depth = parameter.ModulationDepthParameter(modIx);
        if (depth == nullptr) continue;
        for (std::size_t subIx = 0; subIx < FroggersParameterModel::kNumModulators; ++subIx) {
            if (synth::Parameter* sub = depth->ModulationDepthParameter(subIx)) {
                for (const synth::SceneState& pole : kScenePoles) LeaveRecording(*sub, pole.leftScene);
            }
        }
        LeaveRecordingBelowDepths(*depth);
    }
}

// What Randomize All clears before it draws. Depths a level down stay in the
// patch, so that a reroll keeps them. What an earlier press of this recording
// drew there goes: it belongs to the draw this press replaces.
inline void ClearForRandomizeAll(synth::Parameter& parameter) {
    ZeroExistingModulationDepths(parameter);
    LeaveRecordingBelowDepths(parameter);
}

// Page's source count uses this geometric draw.
inline std::size_t DrawGeometricCount(synth::ParameterManager& manager, std::size_t minimum,
                                       std::size_t maximum) {
    std::size_t count = minimum;
    while (count < maximum && manager.NextRandomCoin() >= 0.5f) {
        ++count;
    }
    return count;
}

// One quantile interval of the allowed finite source-count distribution.
// The caller supplies a nonempty eligible range and the press's face 0..3.
inline constexpr std::size_t kDensityQuartileCount = 4;
inline std::size_t DrawQuartileCount(synth::ParameterManager& manager, std::size_t minimum,
                                     std::size_t maximum, std::size_t quartile) {
    const std::size_t range = maximum - minimum + 1;
    return minimum + (quartile * range + manager.NextRandomIndex(range)) / kDensityQuartileCount;
}

// Conditional on a parameter receiving modulation, count weights are
// 2^(-abs(count-2)), restricted to connected sources. Integer tickets keep
// the two-sided geometric law exact and require one independent RNG draw.
inline std::size_t ModalCountWeight(std::size_t minimum, std::size_t maximum, std::size_t count) {
    const std::size_t mode = std::clamp(std::size_t{2}, minimum, maximum);
    const std::size_t radius = std::max(mode - minimum, maximum - mode);
    const std::size_t distance = count < mode ? mode - count : count - mode;
    return std::size_t{1} << (radius - distance);
}

inline std::size_t DrawModalCount(synth::ParameterManager& manager,
                                        std::size_t minimum, std::size_t maximum) {
    assert(minimum <= maximum && maximum <= FroggersParameterModel::kNumModulators);
    std::size_t total = 0;
    for (std::size_t count = minimum; count <= maximum; ++count)
        total += ModalCountWeight(minimum, maximum, count);
    std::size_t ticket = manager.NextRandomIndex(total);
    for (std::size_t count = minimum; count < maximum; ++count) {
        const std::size_t weight = ModalCountWeight(minimum, maximum, count);
        if (ticket < weight) return count;
        ticket -= weight;
    }
    return maximum;
}

// Convert a geometric effective magnitude to the existing mutator's input.
inline float DrawGeometricDepthRandomizeInput(synth::ParameterManager& manager,
                                               synth::ModulationTargetKind kind) {
    double magnitude = 1.0;
    while (manager.NextRandomCoin() >= 0.5f) {
        magnitude *= 0.5;
    }
    const double sign = kind == synth::ModulationTargetKind::kBipolar
        ? (manager.NextRandomIndex(2) == 0 ? -1.0 : 1.0) : 1.0;
    const double base = static_cast<double>(synth::kModulationDepthTargetBase);
    const double amount = std::log1p((base - 1.0) * magnitude) / std::log(base);
    return static_cast<float>(kind == synth::ModulationTargetKind::kBipolar
        ? (1.0 + sign * amount) / 2.0 : amount);
}

// The partial-Fisher-Yates step RandomizeParameterModulationDepths' own
// source draw performs, and the Crispy-bank draw further down this file
// reuses unchanged: swaps a random not-yet-picked element of `pool` into
// slot `i` and returns it, so calling this for i = 0, 1, ..., count-1 draws
// `count` DISTINCT elements without replacement.
inline std::size_t SwapInRandomPick(synth::ParameterManager& manager, std::span<std::size_t> pool, std::size_t i) {
    const std::size_t remaining = pool.size() - i;
    const std::size_t pick = i + manager.NextRandomIndex(remaining);
    std::swap(pool[i], pool[pick]);
    return pool[i];
}

// Draws a new value for one depth, in each scene.
inline void RandomizeDepthValue(synth::ParameterManager& manager, synth::Parameter& depth, bool randomizeAll) {
    for (const synth::SceneState& pole : kScenePoles) {
        const float input = randomizeAll
            ? DrawGeometricDepthRandomizeInput(manager, depth.TargetKind())
            : manager.NextRandomValue();
        // Why a recording gesture gets the drawn value in the same press:
        //
        // A gesture stores one destination per parameter in each scene:
        // where it ends up, not how it moved there. The first relative
        // change to a parameter outside the gesture (HandleIncDec, which
        // RandomizeVisibleValue uses) only adds it, at the setting it
        // already has, and that change itself is discarded. Turning a
        // knob by hand sends many changes, so losing the first is barely
        // noticeable. Randomize changes each parameter exactly once, so
        // the discarded change would be the whole result, and the gesture
        // would save where everything already was. HandleSetAbsolute adds
        // the depth and writes its value together. The knobs themselves
        // already go that way (PressBankWithRandomValue).
        //
        // Hold Gesture Select selects a gesture without recording it, and
        // keeps the rule that the first press only adds the depth.
        if ((randomizeAll && manager.SelectedGestureMask() == 0) || manager.RecordingGestures() != 0) {
            const float center = depth.TargetKind() == synth::ModulationTargetKind::kOneWayAmount
                ? 0.5f + 0.5f * input : input;
            depth.HandleSetAbsolute(pole, center);
        } else {
            depth.RandomizeVisibleValue(pole, input);
        }
    }
}

// The draw itself, onto depths the caller has already cleared.
inline bool DrawModulationDepths(synth::ParameterManager& manager, synth::Parameter& parameter,
                                 std::size_t minimumSources, bool randomizeAll) {
    synth::ParameterGroup& group = parameter.Group();
    bool partial = CapacityExhausted(group);

    // Built once per call (not cached across calls: `connected` changes at
    // runtime, e.g. external-audio cabling) and reserved to the modulator
    // count -- O(15), trivial even at Randomize All's 84 calls.
    const std::span<const synth::ModulatorMetadata> metadata = group.GetModulators().Metadata();
    std::vector<std::size_t> eligible;
    eligible.reserve(metadata.size());
    for (std::size_t modIx = 0; modIx < metadata.size(); ++modIx) {
        if (metadata[modIx].connected) {
            eligible.push_back(modIx);
        }
    }
    if (eligible.empty()) {
        return partial;
    }

    // Coverage is chosen by the caller. Source counts are independent of its
    // quartile; Page/direct callers retain their sparse geometric draw.
    const std::size_t minimum = std::min(minimumSources, eligible.size());
    const std::size_t count = randomizeAll
        ? DrawModalCount(manager, minimum, eligible.size())
        : DrawGeometricCount(manager, minimum, eligible.size());

    // Partial Fisher-Yates over `eligible`: draws `count` DISTINCT source
    // indices (see RandomizeParameterModulationDepths' header comment on why
    // "distinct" matters here, unlike Sheaf's own loop).
    for (std::size_t i = 0; i < count; ++i) {
        synth::Parameter* depth = parameter.EnsureModulationDepth(SwapInRandomPick(manager, eligible, i));
        if (depth == nullptr) {
            partial = true;
            break;  // storage exhausted mid-call -- partial, not a silent short-count.
        }
        // The SAME chosen source (`eligible[i]`)
        // gets an INDEPENDENT random value in EACH scene pole -- identical
        // source membership (so the badge, true if ANY scene is nonzero,
        // agrees with what every scene actually holds), different values per
        // pole (so blending sweeps between two distinct modulation states).
        // Deliberately NOT `manager.Scene()` (the live, possibly mid-blend
        // scene) -- see kScenePole0/kScenePole1's own comment. Iterates
        // kScenePoles rather than naming each pole in its own statement --
        // see that array's own comment.
        RandomizeDepthValue(manager, *depth, randomizeAll);
    }
    return partial;
}

// The shared clear-then-draw helper of RandomizeDepthTargets, RandomizePage's
// drill-in branch and RandomizeAll's. Random Hold clears more than this does,
// so it calls the draw above on its own.
// Chooses a COUNT of `parameter`'s connected modulation sources using the
// independent mode-two law for All or the sparse geometric law for Page, draws
// that many DISTINCT sources
// (partial Fisher-Yates -- Sheaf's
// own private Bank::RandomizeModulationDepths loop can independently redraw
// the same source twice, which this does not reproduce), and
// for each chosen source calls `Parameter::EnsureModulationDepth`, then
// edits both poles through the framework. All without a selected gesture
// uses `HandleSetAbsolute` to land nominal base amounts independently of
// live submodulation; Page and selected-gesture edits retain
// `RandomizeVisibleValue`. Sheaf performs every write; count, source set
// and All nominal depth inputs are chosen here. Does NOT dispatch through Bank::HandlePress at
// all -- no press, no modifier-hold, no selection/level state touched -- so
// callers do not need `parameter` to be the bank's currently selected/open
// one.
//
// Returns true (a "partial" randomize, matching CapacityExhausted's meaning
// everywhere else in this file) when storage was already exhausted before
// this call, OR when `EnsureModulationDepth` returns null mid-loop (storage
// ran out while this call was materializing depths) -- the same "stop and
// report partial" convention `ApplyAudioPitchDetent`
// already uses for the identical null-return case.
inline bool RandomizeParameterModulationDepths(synth::ParameterManager& manager, synth::Parameter& parameter,
                                                std::size_t minimumSources,
                                                bool randomizeAll = false) {
    // Non-additive (Option A): zero this parameter's own existing
    // depths, BOTH scene poles, before drawing the fresh set below, so each
    // randomize draws fresh depths rather than accumulating on top of the
    // previous draw.
    // Scope note: this function is what RandomizePage's and RandomizeAll's
    // modulation-view branches route the selected parameter through, so "zero in
    // scope, then draw" naturally becomes "zero ALL depths this operation
    // touches" for Randomize All (RandomizeDepthTargets clears its full
    // coverage scope itself, then draws) and "zero only that page's
    // parameter's depths" for Randomize Page (RandomizePage's level-1/2
    // branch calls this exactly once, on the one selected parameter) -- no
    // separate wide "zero everything up front" pass is needed, since one
    // parameter's depths never affect another's.
    // Randomize Page clears only the depths on screen.
    if (randomizeAll) {
        ClearForRandomizeAll(parameter);
    } else {
        ZeroExistingModulationDepths(parameter);
    }
    return DrawModulationDepths(manager, parameter, minimumSources, randomizeAll);
}

// Randomizes the VALUE of the knob at `encoderId` on `bank`'s own page. A view
// open on that page is neither read nor changed, and the bank need not be the
// one the slot shows.
//
// Dispatching a press under a held `Modifier::Random`, which
// routes into Sheaf's `Parameter::RandomizeVisibleValue`
// (External/Sheaf/projects/synth/src/ParameterModulation.cpp), does not work here: that function deltas against
// `TargetValue(0)`, the MODULATION-RESOLVED value, so under live audio-rate
// modulation repeated presses ratchet the commanded value into the [0,1]
// clamp instead of landing the drawn value (measured 20/20 at
// exactly 1.0000 after 5 presses on a modulated Freeze). Sheaf is pinned and
// untouched, so the fix is here: draw ONE
// uniform value and commit it directly as the COMMANDED value via
// `HandleSetAbsolute` (`sceneCenters_`, no dependency on resolved/modulated
// state) to BOTH scene poles -- the "Randomize
// All/Page is agnostic to scene-slider position" convention (`kScenePoles`'s
// own comment above), the same idiom `RandomizeParameterModulationDepths`
// and `ApplyBankDefaultPatch` already use elsewhere in this file. One
// draw, not one per pole (unlike the depth path): "a draw lands the drawn
// value" is the whole fix, and a single shared draw is what makes that
// literally true regardless of scene-slider position.
// `manager.NextRandomValue()` is the same RNG source Sheaf's own
// `RandomizeVisibleValue` call site draws from (`Bank::ApplyModifierToParameter`,
// External/Sheaf/projects/synth/src/ParameterModulation.cpp), so seeded/reproducible randomize is
// unaffected.
//
// `ParameterManager::SetRandomHeld` is not touched here: this write does not go
// through a press, so Random Hold being on or off makes no difference to it.
inline void PressBankWithRandomValue(synth::ParameterManager& manager, synth::Bank& bank,
                                     synth::PhysicalEncoderId encoderId) {
    const float drawn = manager.NextRandomValue();
    for (const synth::SceneState& pole : kScenePoles) {
        bank.HandleSetAbsoluteOnTopLevel(encoderId, pole, drawn);
    }
}

// Which of N Crispy knobs one Randomize All moves: two is the likeliest count,
// and each count further from it is half as likely, the same law a parameter's
// source count follows. Drawn once for the six banks' Crispy (2.2 on average)
// and once more for the four loops' (2.0). Nothing caps the count, so all six
// banks move together on about one press in 43.
template <std::size_t N>
inline std::array<bool, N> DrawCrispyPicks(synth::ParameterManager& manager) {
    std::array<std::size_t, N> pool{};
    for (std::size_t ix = 0; ix < N; ++ix) pool[ix] = ix;
    std::array<bool, N> picked{};
    const std::size_t count = DrawModalCount(manager, 0, N);
    for (std::size_t i = 0; i < count; ++i) picked[SwapInRandomPick(manager, pool, i)] = true;
    return picked;
}

// Randomizes one bank's 14 page-parameter values, and its Crispy (encoder 14)
// when `includeCrispy` says so -- NEVER Crunchy (encoder 15). Presses `bank`
// directly (see PressBankWithRandomValue); no level state is touched or
// required.
// `includeCrispy` exists because the two callers pick which banks' Crispy
// moves differently:
//
//   Randomize Page -> always TRUE.  One page's local Crispy is that page's
//                      own business.
//   Randomize All  -> TRUE for the banks DrawCrispyPicks drew for this press.
inline void RandomizeBankValues(synth::ParameterManager& manager, synth::Bank& bank,
                                bool includeCrispy) {
    for (synth::PhysicalEncoderId e = 0; e < kFroggersParamsPerBank; ++e) {
        PressBankWithRandomValue(manager, bank, e);
    }
    if (includeCrispy) {
        PressBankWithRandomValue(manager, bank, kFroggersCrispySlot);
    }
}

// Density applies to the number of target parameters receiving routes.
// Select distinct targets, then independently draw a mode-two source count and
// geometric magnitudes for each. The caller has cleared every target.
inline bool DrawDepthTargets(synth::ParameterManager& manager, std::vector<synth::Parameter*> targets,
                             std::size_t quartile) {
    bool partial = false;
    if (targets.empty()) return partial;
    const std::size_t count = DrawQuartileCount(manager, 0, targets.size(), quartile);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t pick = i + manager.NextRandomIndex(targets.size() - i);
        std::swap(targets[i], targets[pick]);
        const bool targetPartial = DrawModulationDepths(manager, *targets[i], /*minimumSources=*/1, /*randomizeAll=*/true);
        partial = partial || targetPartial;
    }
    return partial;
}

inline bool RandomizeDepthTargets(synth::ParameterManager& manager, std::vector<synth::Parameter*> targets,
                                  std::size_t quartile) {
    for (auto* target : targets) ClearForRandomizeAll(*target);
    return DrawDepthTargets(manager, std::move(targets), quartile);
}

// The parameters of one page that a randomize may give modulation: a page's 14,
// or on the LooP page (no `page`) Speed, Crispy and Pull of every loop. The Loop
// row takes none.
inline void AppendModulationTargets(std::vector<synth::Parameter*>& targets, FroggersParameterModel& model,
                                    std::optional<FroggersBankId> page) {
    if (page) {
        for (std::size_t slot = 0; slot < kFroggersParamsPerBank; ++slot)
            targets.push_back(&model.PageParameter(*page, slot));
        return;
    }
    for (std::size_t slot = dsp::kLoopColumns; slot < kFroggersSlotsPerBank; ++slot)
        targets.push_back(&model.LoopParameterAtSlot(slot));
}

// ----------------------------------------------------------------------------
// The default patch: ONE bank-addressable definition, consumed by both a
// fresh launch (ApplyFroggersDefaultPatch, further down this file) and Reset
// (ResetPage/ResetAll below). A parameter's default is its own registered
// ParameterConfig default (FroggersBankLayouts()'s defaultValue field --
// the same source FroggersParameterModel::Init() reads when first
// constructing it) unless one of the two per-bank overlays below replaces
// it; everything not named here is 0.0f, that field's own struct default.
// ----------------------------------------------------------------------------

// The six cross-VCO pitch-modulation detents the Audio bank's default patch
// gives its three pitch parameters (slots 0-2), sourced from the VCO
// audio-rate slate entries (indices 6-8):
//   VCO1 pitch (slot 0) <- +1 detent from VCO2 audio (7), VCO3 audio (8)
//   VCO2 pitch (slot 1) <- -1 detent from VCO1 audio (6), VCO3 audio (8)
//   VCO3 pitch (slot 2) <- +1 detent from VCO1 audio (6), VCO2 audio (7)
// One shared table rather than six separate call-site literals, so
// RestoreAudioPitchDetentsFor below can find "does this specific depth carry
// an override" without a second copy of the same six facts.
struct AudioPitchDetentSpec {
    std::size_t targetParamIx;
    std::size_t modIx;
    float sign;
};
inline constexpr std::array<AudioPitchDetentSpec, 6> kAudioPitchDetents{{
    {0, kModSlotVco2Audio, +1.0f}, {0, kModSlotVco3Audio, +1.0f},
    {1, kModSlotVco1Audio, -1.0f}, {1, kModSlotVco3Audio, -1.0f},
    {2, kModSlotVco1Audio, +1.0f}, {2, kModSlotVco2Audio, +1.0f},
}};

// One relative-encoder detent's worth of modulation depth. The surface's
// real encoder resolution is not established elsewhere in this codebase, so
// this is an explicit placeholder quantum (1/100, a common relative-encoder
// resolution) rather than a value derived from a cited source -- revisit if
// a real encoder resolution is established later.
inline constexpr float kPlaceholderEncoderDetent = 1.0f / 100.0f;

// Applies exactly one cross-VCO pitch detent: neutralizes the depth first
// (so this lands the same result whether the depth is being materialized
// for the first time -- a fresh launch -- or already carries a different
// value -- Reset), then applies the signed detent as a relative increment
// from that known base, via the same HandleIncDec call this file's
// randomize helpers use elsewhere. Storage exhaustion (EnsureModulationDepth
// returning null) leaves the depth unmaterialized rather than forcing a
// write, the same convention this file uses everywhere else CanAllocate()
// can fail.
inline void ApplyAudioPitchDetent(FroggersParameterModel& model, const AudioPitchDetentSpec& spec) {
    synth::Parameter& target = model.PageParameter(FroggersBankId::Audio, spec.targetParamIx);
    synth::Parameter* depth = target.EnsureModulationDepth(spec.modIx);
    if (depth == nullptr) {
        return;
    }
    for (const synth::SceneState& pole : kScenePoles) {
        depth->SceneCenter(pole.leftScene) = kNeutralModulationDepthCenter;
        depth->HandleIncDec(pole, spec.sign * kPlaceholderEncoderDetent);
    }
}

// If `parameter` is one of the Audio bank's three pitch parameters, applies
// whichever of kAudioPitchDetents targets it. A no-op for every other
// parameter -- the loop below simply never matches -- which is what lets
// Reset's drilled-in branch call this unconditionally on whatever parameter
// is currently selected, at any level, with no separate identity gate.
inline void RestoreAudioPitchDetentsFor(FroggersParameterModel& model, synth::Parameter& parameter) {
    for (const AudioPitchDetentSpec& spec : kAudioPitchDetents) {
        if (&model.PageParameter(FroggersBankId::Audio, spec.targetParamIx) == &parameter) {
            ApplyAudioPitchDetent(model, spec);
        }
    }
}

// Scene 1 (pole 0) keeps sine/saw/square = 0.0/0.5/1.0 -- Audio bank slots
// 3-5, confirmed against EvalWaveMorph's sine->saw (0-0.5) / saw->square
// (0.5-1.0) crossfade (app/dsp/Vco.hpp's EvalWaveMorph; Shape follows
// 08b5fd3:src/core/VcoWaveEval.hpp:7-23, with Sheaf mipmapped saw/square). Scene 2 (pole 1) gets the MIRROR of that
// same value, `1.0 - shape` -- written as an expression of the scene-1
// value, not as three more hardcoded literals, so the mirror relationship is
// what the reader sees. VCO2's 0.5 (saw) is its own mirror and is therefore
// unchanged in scene 2 too, without needing a special case. The six pitch
// detents ride alongside, identical in both scene poles (same sources, same
// signs, same magnitude).
inline void ApplyAudioBankOverlay(FroggersParameterModel& model) {
    constexpr std::array<float, 3> kScene1VcoShapes{0.0f, 0.5f, 1.0f};
    for (std::size_t vcoIx = 0; vcoIx < kScene1VcoShapes.size(); ++vcoIx) {
        const float scene1Shape = kScene1VcoShapes[vcoIx];
        synth::Parameter& shapeParam = model.PageParameter(FroggersBankId::Audio, AudioSlot(vcoIx, VcoSlotRole::Shape));
        shapeParam.HandleSetAbsolute(kScenePole0, scene1Shape);
        shapeParam.HandleSetAbsolute(kScenePole1, 1.0f - scene1Shape);
    }
    for (const AudioPitchDetentSpec& spec : kAudioPitchDetents) {
        ApplyAudioPitchDetent(model, spec);
    }
}

// Gain (Drive bank, slot 1) = 20% of its range, identical in both scene
// poles -- only the Audio bank's shapes differ between poles. Wet/Dry (slot
// 0) is left at its own registered default (0.0f, fully dry) by the loop
// above this overlay runs after -- the instrument ships bypassed on the
// Drive page, driven at a nonzero Gain.
inline void ApplyDriveBankOverlay(FroggersParameterModel& model) {
    for (const synth::SceneState& pole : kScenePoles) {
        model.PageParameter(FroggersBankId::Drive, 1).HandleSetAbsolute(pole, 0.2f);
    }
}

// Applies bank `bankId`'s own slice of the default patch: every one of its
// kFroggersParamsPerBank page parameters and its Crispy, both scene poles,
// set to that parameter's own registered default -- then the bank's own
// overlay on top where one exists (Audio, Drive).
inline void ApplyBankDefaultPatch(FroggersParameterModel& model, FroggersBankId bankId) {
    const FroggersBankLayout& layout = FroggersBankLayouts()[static_cast<std::size_t>(bankId)];
    for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
        synth::Parameter& param = model.PageParameter(bankId, paramIx);
        for (const synth::SceneState& pole : kScenePoles) {
            param.HandleSetAbsolute(pole, layout.params[paramIx].defaultValue);
        }
    }
    for (const synth::SceneState& pole : kScenePoles) {
        model.Crispy(bankId).HandleSetAbsolute(pole, 0.0f);
    }
    if (bankId == FroggersBankId::Audio) {
        ApplyAudioBankOverlay(model);
    } else if (bankId == FroggersBankId::Drive) {
        ApplyDriveBankOverlay(model);
    }
}

// Crunchy is a single Parameter registered before the per-bank loop and
// shared into every bank's slot 15 (FroggersParameters.hpp's `FroggersParameterModel::Init`,
// reached here through FroggersParameterModel::Crunchy()) -- it belongs to
// no one bank, so it is not part of ApplyBankDefaultPatch above; this is its
// own default-patch slice, the "plus the globals" a bank-addressable default
// patch still needs.
inline void ApplyCrunchyDefaultPatch(FroggersParameterModel& model) {
    for (const synth::SceneState& pole : kScenePoles) {
        model.Crunchy().HandleSetAbsolute(pole, 0.0f);
    }
}

// Reset counterpart to ApplyBankDefaultPatch: reverts this bank's page
// parameters and Crispy to their launch state, THEN applies
// ApplyBankDefaultPatch on top -- so any depth ApplyBankDefaultPatch's own
// overlay materializes (the Audio bank's cross-VCO detents) is the last
// write and survives, while every other depth lands on neutral exactly as
// ApplyBankDefaultPatch already leaves a freshly constructed instance.
// `Parameter::RevertAllToDefault` is Sheaf's whole reset of one parameter:
// every depth at every level, in every scene, back to its default, with
// gesture membership and gesture-held values cleared along with it -- so
// this, unlike ZeroExistingModulationDepths, also reaches the level-2 and
// deeper depths underneath each depth this bank carries and takes every one
// of them out of every gesture.
inline void ResetBankToDefaultPatch(FroggersParameterModel& model, FroggersBankId bankId) {
    for (std::size_t paramIx = 0; paramIx < kFroggersParamsPerBank; ++paramIx) {
        model.PageParameter(bankId, paramIx).RevertAllToDefault();
    }
    model.Crispy(bankId).RevertAllToDefault();
    ApplyBankDefaultPatch(model, bankId);
}

// Reset counterpart to ApplyCrunchyDefaultPatch, mirroring
// ResetBankToDefaultPatch's own revert-then-apply shape for the one global
// the default patch also needs.
inline void ResetGlobalCrunchyToDefaultPatch(FroggersParameterModel& model) {
    model.Crunchy().RevertAllToDefault();
    ApplyCrunchyDefaultPatch(model);
}

using RecordedLoops = std::array<bool, dsp::kLoopColumns>;

// The LooP page's 16 knobs to their row defaults. Loop audio is not part of
// a patch, so nothing here touches a recording.
inline void ApplyLoopDefaultPatch(FroggersParameterModel& model) {
    for (std::size_t slot = 0; slot < kFroggersSlotsPerBank; ++slot) {
        for (const synth::SceneState& pole : kScenePoles) {
            model.LoopParameterAtSlot(slot).HandleSetAbsolute(pole, dsp::kLoopRowDefaults[slot / dsp::kLoopColumns]);
        }
    }
}

// `recorded` marks the loops that hold a recording. Reset stops those by moving
// their Speed into the stop band, where a hand would stop them: turning it out
// starts the loop again. An empty loop's Speed goes to its default, so that the
// next take plays.
inline void ResetLoopToDefaultPatch(FroggersParameterModel& model, const RecordedLoops& recorded) {
    for (std::size_t slot = 0; slot < kFroggersSlotsPerBank; ++slot) model.LoopParameterAtSlot(slot).RevertAllToDefault();
    ApplyLoopDefaultPatch(model);
    for (std::size_t column = 0; column < dsp::kLoopColumns; ++column) {
        if (!recorded[column]) continue;
        for (const synth::SceneState& pole : kScenePoles) {
            model.LoopParameter(dsp::LoopRow::Speed, column).HandleSetAbsolute(pole, dsp::kSpeedStopped);
        }
    }
}

// ResetPage/ResetAll below both write the default patch (through
// `HandleSetAbsolute`, which adds each knob it touches to any selected
// gesture) and, on the Audio bank, cross-VCO pitch detents (through
// `ApplyAudioPitchDetent`'s `HandleIncDec`, whose first write to a
// materialized depth only adds it to a selected gesture and returns without
// applying the detent, leaving it neutral instead of the six-detent launch
// state). Neither caller wants a held gesture button to change what Reset
// does, so both bracket their own work with these: deselect every gesture
// `mask` marks before doing the reset, reselect the same ones after. Both
// `ParameterManager::DeselectGesture`/`SelectGesture` are plain mask writes
// (`Gestures::Select`), so nothing else observes the gap in between.
inline void DeselectGesturesInMask(synth::ParameterManager& manager, synth::GestureMask mask) {
    for (std::size_t gestureIx = 0; gestureIx < FroggersParameterModel::kNumGestures; ++gestureIx) {
        if ((mask & (synth::GestureMask{1} << gestureIx)) != 0) {
            manager.DeselectGesture(gestureIx);
        }
    }
}
inline void ReselectGesturesInMask(synth::ParameterManager& manager, synth::GestureMask mask) {
    for (std::size_t gestureIx = 0; gestureIx < FroggersParameterModel::kNumGestures; ++gestureIx) {
        if ((mask & (synth::GestureMask{1} << gestureIx)) != 0) {
            manager.SelectGesture(gestureIx);
        }
    }
}

}  // namespace detail

// One page's knob values, with no depths. `bank` need not be the page shown, and
// a view open on it is left alone, which RandomHoldPage relies on.
inline void RandomizePageKnobs(synth::ParameterManager& manager, synth::Bank& bank, const synth::Bank* loopBank) {
    if (&bank == loopBank) {
        // The LooP page: all 16 knobs.
        for (synth::PhysicalEncoderId e = 0; e < kFroggersSlotsPerBank; ++e)
            detail::PressBankWithRandomValue(manager, bank, e);
        return;
    }
    // This page's own Crispy IS included -- see the flag's comment on
    // RandomizeBankValues for why Randomize All differs.
    detail::RandomizeBankValues(manager, bank, /*includeCrispy=*/true);
}

// Randomize Page -- "randomize exactly what is displayed."
//   - parameter page (drillIn.Level()==0): this bank's 14 values + Crispy,
//     excluding Crunchy; no depths.
//   - level-1 grid (Level()==1): one RandomizeParameterModulationDepths call
//     on the selected parameter (the L1 parameter's own 15 depths).
//   - level-2 grid (Level()==2): one RandomizeParameterModulationDepths call
//     on the selected (depth) parameter's own 15 depths.
inline FroggersRandomizeResult RandomizePage(synth::ParameterManager& manager, FroggersModulationDrillIn& drillIn,
                                             const synth::Bank* loopBank = nullptr) {
    if (drillIn.Level() == 0) {
        RandomizePageKnobs(manager, drillIn.BankRef(), loopBank);
        return {};
    }
    // Level 1 or 2: one RandomizeParameterModulationDepths call (the
    // count/source-selection helper above) on whichever parameter is currently
    // selected -- not a Target/Back-cell press; the helper is
    // called on the selected parameter directly. Floor 0: Randomize Page's
    // contract is to randomize exactly what is displayed, and a floor is not
    // part of that.
    synth::Parameter& selected = *drillIn.BankRef().SelectedParameter();
    const bool partial = detail::RandomizeParameterModulationDepths(manager, selected, /*minimumSources=*/0);
    return {partial};
}

// ============================================================================
// Random Hold
// ============================================================================
// Sheaf keeps the state (ParameterManager::RandomHeld). What a press does while
// it is on is decided here and not by Sheaf's own Modifier::Random press, which
// changes the value alone and piles it up at the ends of the range (see
// PressBankWithRandomValue).
namespace detail {

// How many of 38 equal tickets give a knob 1, 2 or 3 levels of modulation. Two
// is the likeliest, and the geometric mean is 2.0007. Equal chances of 1 and 3
// would put it at 1.86.
inline constexpr std::array<std::size_t, FroggersModulationDrillIn::kMaxDrillLevel> kLevelTickets{7, 19, 12};

inline std::size_t DrawModulationLevels(synth::ParameterManager& manager) {
    std::size_t ticket =
        manager.NextRandomIndex(std::accumulate(kLevelTickets.begin(), kLevelTickets.end(), std::size_t{0}));
    std::size_t levels = 1;
    for (; ticket >= kLevelTickets[levels - 1]; ++levels) ticket -= kLevelTickets[levels - 1];
    return levels;
}

// Clears every level below `parameter`. A depth left set under a silent one
// would sound again as soon as a later draw picked its parent.
inline void ZeroEveryLevelBelow(synth::Parameter& parameter) {
    ZeroExistingModulationDepths(parameter);
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        if (synth::Parameter* depth = parameter.ModulationDepthParameter(modIx)) ZeroEveryLevelBelow(*depth);
    }
}

// Gives `parameter`, already cleared at every level, modulation `levels` deep. Of the depths drawn on one level,
// between one and all get the next level, each number as likely as the others.
// Returns true when storage ran out.
inline bool FillModulationLevels(synth::ParameterManager& manager, synth::Parameter& parameter,
                                 std::size_t levels) {
    bool partial = DrawModulationDepths(manager, parameter, /*minimumSources=*/1, /*randomizeAll=*/true);
    if (levels <= 1) return partial;
    std::vector<synth::Parameter*> drawn;
    for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
        synth::Parameter* depth = parameter.ModulationDepthParameter(modIx);
        if (depth != nullptr && DepthIsModulating(*depth)) drawn.push_back(depth);
    }
    if (drawn.empty()) return partial;
    const std::size_t count = 1 + manager.NextRandomIndex(drawn.size());
    for (std::size_t i = 0; i < count; ++i) {
        std::swap(drawn[i], drawn[i + manager.NextRandomIndex(drawn.size() - i)]);
        partial = FillModulationLevels(manager, *drawn[i], levels - 1) || partial;
    }
    return partial;
}

}  // namespace detail

// A press on `encoderId` while Random Hold is on: a new value for that cell and
// new modulation in place of every level below it. The levels drawn count from
// the knob, so a depth pressed in its own view fills only the ones that are
// left under it, and one on the last level gets only a value.
inline FroggersRandomizeResult RandomHoldPress(synth::ParameterManager& manager, FroggersModulationDrillIn& drillIn,
                                               synth::PhysicalEncoderId encoderId, bool takesModulation) {
    synth::Parameter* const pressed = drillIn.BankRef().VisibleParameter(encoderId);
    if (pressed == nullptr) return {};
    detail::ZeroEveryLevelBelow(*pressed);
    const std::size_t level = drillIn.Level();
    if (level == 0) {
        detail::PressBankWithRandomValue(manager, drillIn.BankRef(), encoderId);
    } else {
        detail::RandomizeDepthValue(manager, *pressed, /*randomizeAll=*/true);
    }
    if (!takesModulation) return {};
    const std::size_t levels = detail::DrawModulationLevels(manager);
    return {levels > level && detail::FillModulationLevels(manager, *pressed, levels - level)};
}

// The button of `page` (the LooP page's when there is none) while Random Hold is
// on: Randomize Page's values, and Randomize All's draw of which knobs get a first
// level of modulation, over this page alone. As with a pressed knob, no
// modulation from before is left at any level, and while a gesture records the
// clear goes into it. The page's Crispy and Crunchy keep their modulation, as
// they do under Randomize All. A view open on the page stays open.
inline FroggersRandomizeResult RandomHoldPage(synth::ParameterManager& manager, FroggersParameterModel& model,
                                              std::optional<FroggersBankId> page) {
    RandomizePageKnobs(manager, page ? model.BankAt(*page) : model.LoopBank(), &model.LoopBank());
    std::vector<synth::Parameter*> targets;
    detail::AppendModulationTargets(targets, model, page);
    for (synth::Parameter* target : targets) detail::ZeroEveryLevelBelow(*target);
    const std::size_t quartile = manager.NextRandomIndex(detail::kDensityQuartileCount);
    return {detail::DrawDepthTargets(manager, std::move(targets), quartile)};
}

// Randomize All -- context-sensitive by view, "wider and deeper."
//   - parameter page (Level()==0): every top-level parameter ACROSS ALL SIX
//     BANKS -- value + level-1 depths, Crunchy excluded. Also randomizes the
//     Crispy VALUE of about two of the six banks (DrawCrispyPicks).
//     Never descends to level 2. Each bank is pressed directly via its own
//     `Bank&` (PressBankWithRandomValue), independent of which bank the
//     BankSlot currently displays, so the active/displayed bank is left
//     completely undisturbed by this global operation.
//   - ANY drilled-in grid (Level() >= 1): the ONE selected parameter's own
//     depths, PLUS one more RandomizeParameterModulationDepths call on each of
//     those depths that is ACTUALLY MODULATING (detail::DepthIsModulating) --
//     i.e. randomizing at level N also randomizes level N+1, at every N, gated
//     only by kMaxDrillLevel: "level 1 randomize all
//     should affect level 2 randomization, level 2 randomize all should affect
//     level 3." There is no per-level branch here: a per-level branch that
//     descended at level 1 only and let levels 2/3 fall through to
//     RandomizePage would be a hardcoded special case of exactly the kind
//     this class's Back() avoids.
//
//     Two things this deliberately does NOT do. It never opens a view --
//     RandomizeParameterModulationDepths takes `Parameter&` and reads no view
//     state -- so the level counter never moves, avoiding a bug where
//     Randomize All would eject the player out of the drilled-in view back to
//     level 0. And it
//     skips neutral depths rather than descending into every materialized one:
//     a neutral depth modulates nothing, and sub-modulating it made the
//     drilled parameter report 13 badges against 1 live source, because
//     Sheaf's badge criterion counts a depth that merely HAS sub-modulation.
//     See detail::DepthIsModulating's own comment.
inline FroggersRandomizeResult RandomizeAll(synth::ParameterManager& manager, FroggersModulationDrillIn& drillIn,
                                            FroggersParameterModel& model, FroggersModulationSlate& slate) {
    const std::size_t densityQuartile = manager.NextRandomIndex(detail::kDensityQuartileCount);
    if (drillIn.Level() == 0) {
        bool partial = false;
        // Chosen before traversing page parameters, and independent of the
        // density face.
        const auto crispyDrawn = detail::DrawCrispyPicks<kFroggersPageCount>(manager);
        const auto loopCrispyDrawn = detail::DrawCrispyPicks<dsp::kLoopColumns>(manager);

        // Randomize all ordinary values, then select modulation coverage
        // across the complete population, excluding Crispy/Crunchy depths.
        std::vector<synth::Parameter*> targets;
        targets.reserve(kFroggersPageCount * kFroggersParamsPerBank);
        for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
            const auto bankId = static_cast<FroggersBankId>(bankIx);
            synth::Bank& bank = model.BankAt(bankId);
            // Randomize All: this bank's Crispy VALUE is randomized only if
            // this press drew it above; Crunchy stays excluded regardless.
            detail::RandomizeBankValues(manager, bank, /*includeCrispy=*/crispyDrawn[bankIx]);
            detail::AppendModulationTargets(targets, model, bankId);
        }
        // LooP's Loop, Speed and Pull on every loop, recorded or empty (R17,
        // R18), the Crispy of the loops drawn above, and the first level of
        // modulation on Speed, Crispy and Pull; the Loop row takes none.
        constexpr std::size_t kCrispyRow = static_cast<std::size_t>(dsp::LoopRow::Crispy);
        for (std::size_t slot = 0; slot < kFroggersSlotsPerBank; ++slot) {
            if (slot / dsp::kLoopColumns != kCrispyRow || loopCrispyDrawn[slot % dsp::kLoopColumns])
                detail::PressBankWithRandomValue(manager, model.LoopBank(), static_cast<synth::PhysicalEncoderId>(slot));
        }
        detail::AppendModulationTargets(targets, model, std::nullopt);
        partial = detail::RandomizeDepthTargets(manager, std::move(targets), densityQuartile);
        // The gesture that re-rolls the whole patch also re-rolls the five
        // stepped sources' held values, so a locked phrase is a new phrase
        // afterwards. The salt comes from the manager's own generator, so a
        // fixture's injected index source governs it like every other draw.
        // Drilled-in levels below randomize one parameter's depths and
        // leave the bags alone.
        slate.ReseedRandomShLanes(static_cast<std::uint32_t>(manager.NextRandomIndex(std::size_t{1} << 32)));
        return {partial};
    }

    // ONE rule for every drilled-in level: "level 1
    // randomize all should affect level 2 randomization, level 2 randomize all
    // should affect level 3." There is no per-level branching: at ANY
    // drilled-in level, randomize the selected parameter's own depths, then
    // descend exactly one level, guarded by kMaxDrillLevel. Raising the cap
    // again needs no edit here. A `Level() == 1`-only branch with
    // levels 2 and 3 falling through to RandomizePage would make the descent a
    // hardcoded level-1 special case -- the same shape Back() avoids for its
    // own per-level replay.
    //
    // Level 0 already returned above, so this is every drilled-in level. No
    // guard condition and no enclosing block: a redundant `Level() >= 1` test
    // would only add an unreachable tail the compiler still demands a return
    // for.
    //
    // This deliberately does NOT Back() out to level 0 to look up the selected
    // parameter's
    // encoder id, PressEncoder back in, then PressEncoder/Back once per depth
    // parameter to reach the next level -- that round trip's only permanent
    // effect would be driving the level counter to 0, ejecting the player out
    // of the drilled-in view. None
    // of it is needed: RandomizeParameterModulationDepths takes `Parameter&`
    // directly, reads eligibility from `group.GetModulators().Metadata()`, and
    // calls EnsureModulationDepth itself -- nothing in it reads view state. So
    // this only ever calls that helper, never the view, and the level never
    // moves. (Bank::Deselect(), which such a round trip would call via Back(),
    // always prunes
    // the transient eager materialization back to whatever was actually
    // written, so avoiding the round trip leaves the steady-state count
    // unchanged; what it avoids is the wasted allocate-then-prune churn.)
    synth::Parameter& selectedParam = *drillIn.BankRef().SelectedParameter();
    // Drilled-in All retains a one-source floor; held gestures still govern writes.
    bool partial = detail::RandomizeParameterModulationDepths(manager, selectedParam, /*minimumSources=*/1, true);
    // Descend one level -- but ONLY if a deeper level exists to descend into.
    // Read from the drill-in's own single definition site rather than
    // re-testing a literal.
    if (drillIn.Level() < FroggersModulationDrillIn::kMaxDrillLevel) {
        std::vector<synth::Parameter*> targets;
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            auto* depth = selectedParam.ModulationDepthParameter(modIx);
            if (depth == nullptr) continue;
            // Remove stale descendants before deciding which parent depths
            // actually modulate; badges also count descendant-only routes.
            detail::ZeroExistingModulationDepths(*depth);
            if (detail::DepthIsModulating(*depth)) targets.push_back(depth);
        }
        const bool deeperPartial = detail::RandomizeDepthTargets(manager, std::move(targets), densityQuartile);
        partial = partial || deeperPartial;
    }
    return {partial};

}

namespace detail {

// Both Reset buttons in a modulation view: the selected parameter's own depths
// return to their default-patch value (neutral, except the depths
// RestoreAudioPitchDetentsFor restores) and the depths one level below each of
// them to neutral, all of them taken out of every gesture. No default-patch
// override reaches the level below. Unlike RandomizeAll's descent, this does
// not skip a depth that modulates nothing: that gate is there to avoid
// meaningless random draws, and a deterministic clear has none.
inline void ResetSelectedDepths(FroggersModulationDrillIn& drillIn, FroggersParameterModel& model) {
    synth::Parameter& selectedParam = *drillIn.BankRef().SelectedParameter();
    ZeroExistingModulationDepths(selectedParam, /*clearGestures=*/true);
    RestoreAudioPitchDetentsFor(model, selectedParam);
    if (drillIn.Level() < FroggersModulationDrillIn::kMaxDrillLevel) {
        for (std::size_t modIx = 0; modIx < FroggersParameterModel::kNumModulators; ++modIx) {
            synth::Parameter* depthParam = selectedParam.ModulationDepthParameter(modIx);
            if (depthParam == nullptr) {
                continue;  // not connected, or never materialized.
            }
            ZeroExistingModulationDepths(*depthParam, /*clearGestures=*/true);
        }
    }
}

}  // namespace detail

// ============================================================================
// Reset Page/Reset All: siblings of RandomizePage/RandomizeAll above,
// mirroring their own drillIn.Level() branching and enumeration -- except
// that at Level()==0 both revert to the default patch (see above) rather
// than to Randomize's own drawn values, and Reset All additionally reaches
// the global Crunchy, which Randomize All never touches. Reset is fully
// deterministic (no manager.NextRandom*() calls), so unlike Randomize there
// is no partial/capacity-exhaustion outcome to report; both return void.
// ============================================================================

// Reset Page.
//   - parameter page (drillIn.Level()==0): this bank's own slice of the
//     default patch -- its kFroggersParamsPerBank values, its Crispy, and
//     (on the Audio bank) its shape/pitch-detent overlay -- via
//     ResetBankToDefaultPatch. Crunchy belongs to no one bank, so Reset Page
//     leaves it untouched.
//   - ANY drilled-in grid (Level() >= 1): the selected parameter's own depths
//     and the level below each of them, which is the level Randomize All in
//     this view also draws -- see detail::ResetSelectedDepths. The selected
//     parameter's own value is left alone, as Randomize leaves it.
//   - A held gesture button does not change any of the above: see
//     DeselectGesturesInMask's own comment.
inline void ResetPage(synth::ParameterManager& manager, FroggersModulationDrillIn& drillIn,
                       FroggersParameterModel& model,
                       const detail::RecordedLoops& recordedLoops = {}) {
    const synth::GestureMask selectedGestures = manager.SelectedGestureMask();
    detail::DeselectGesturesInMask(manager, selectedGestures);
    if (drillIn.Level() == 0) {
        if (&model.LoopBank() == &drillIn.BankRef()) detail::ResetLoopToDefaultPatch(model, recordedLoops);
        for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
            if (&model.BankAt(bankIx) == &drillIn.BankRef()) {
                detail::ResetBankToDefaultPatch(model, static_cast<FroggersBankId>(bankIx));
                break;
            }
        }
    } else {
        detail::ResetSelectedDepths(drillIn, model);
    }
    detail::ReselectGesturesInMask(manager, selectedGestures);
}

// On a parameter page, Reset All returns every page -- every parameter,
// every depth at every level, every bank's Crispy, and the shared Crunchy --
// to the launch state, and takes every knob those pages carry out of every
// gesture. In a modulation view, it resets the selected parameter's own
// depths, zeroes the depths one level below each of those, and takes every
// depth it touches out of every gesture too. A held gesture button changes
// none of this: see DeselectGesturesInMask's own comment.
//   - parameter page (Level()==0): every bank's own slice of the default
//     patch (ResetBankToDefaultPatch, the same helper Reset Page uses for
//     its one bank), PLUS the single shared global Crunchy
//     (ResetGlobalCrunchyToDefaultPatch). Neither the per-bank Crispy
//     carve-out nor the never-touch-Crunchy rule Randomize All applies to
//     itself carries over to Reset: Reset All reverts the WHOLE patch, and
//     Crunchy is part of it. Each bank is reached directly via
//     `model.BankAt(bankId)` (RandomizeAll's own idiom), independent of
//     which bank the BankSlot currently displays. ResetBankToDefaultPatch and
//     ResetGlobalCrunchyToDefaultPatch revert through `Parameter::
//     RevertAllToDefault`, which reaches every depth at every level below
//     each parameter it touches and clears that depth's gesture membership
//     along with its value.
//   - ANY drilled-in grid (Level() >= 1): the same as Reset Page there, see
//     detail::ResetSelectedDepths.
inline void ResetAll(synth::ParameterManager& manager, FroggersModulationDrillIn& drillIn,
                      FroggersParameterModel& model,
                      const detail::RecordedLoops& recordedLoops = {}) {
    const synth::GestureMask selectedGestures = manager.SelectedGestureMask();
    detail::DeselectGesturesInMask(manager, selectedGestures);
    if (drillIn.Level() == 0) {
        for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
            detail::ResetBankToDefaultPatch(model, static_cast<FroggersBankId>(bankIx));
        }
        detail::ResetGlobalCrunchyToDefaultPatch(model);
        detail::ResetLoopToDefaultPatch(model, recordedLoops);
        detail::ReselectGesturesInMask(manager, selectedGestures);
        return;
    }

    detail::ResetSelectedDepths(drillIn, model);
    detail::ReselectGesturesInMask(manager, selectedGestures);
}

// ============================================================================
// The default patch, applied once on a fresh launch.
// ============================================================================
// Requires slate indices 6-8 (VCO audio sources) to already be registered
// (the Audio bank's own overlay materializes real modulation depths sourced
// from them), hence this must run AFTER FroggersModulationSlate::Init. Every
// bank's own slice (detail::ApplyBankDefaultPatch, defined above alongside
// Reset -- the same function both consume) plus the one global, Crunchy.
inline void ApplyFroggersDefaultPatch(FroggersParameterModel& model) {
    for (std::size_t bankIx = 0; bankIx < kFroggersPageCount; ++bankIx) {
        detail::ApplyBankDefaultPatch(model, static_cast<FroggersBankId>(bankIx));
    }
    detail::ApplyCrunchyDefaultPatch(model);
    detail::ApplyLoopDefaultPatch(model);
}

}  // namespace synth_froggers
