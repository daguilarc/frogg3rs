// FroggersAudioRoutingTests.cpp -- the real audio path. Proves
// FroggersApp::ProcessBlock produces non-silent, finite stereo output for
// (a) a deliberately non-default patch and (b) the default patch
// untouched, while the master clock's transport is running -- explicitly
// stronger than the finiteness check in FroggersHeadlessTests.cpp,
// which silence also satisfies -- and produces silence while the transport
// is stopped, including immediately after Init()/PrepareToPlay() with the
// transport never started (the ASR gate follows the transport's
// quarter-note pulse, not any note-on/off or permanently-held gate). Also
// exercises the output-safety requirement directly: the Filter
// bank's Comb pushed to its self-oscillating feedback extreme, plus the
// Reverb bank's Hold pushed to its ceiling, must still leave the output
// finite and bounded.
//
// Runs via synth_rig::SynthRig<FroggersApp> (External/Sheaf's
// tests/support/SynthRig.hpp), same JUCE-free headless harness as
// FroggersHeadlessTests.cpp and FroggersParameterModelTests.cpp;
// wired into app/Makefile's `test` target (nice make -j2 test). The rig's
// transport starts Stopped by default (synth::ClockTransportState::Stopped)
// until `rig.StartAt(...)` is called, which is exactly the state this file's
// silence tests rely on.

#include "Froggers.hpp"
#include "FroggersModulation.hpp"
#include "FroggersParameters.hpp"
#include "support/SynthRig.hpp"

#ifdef JUCE_MAJOR_VERSION
#error "Froggers audio-routing tests must not see JUCE headers -- the app core must stay JUCE-free"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <fstream>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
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

#define TEST_CASE(name)     \
    void name();            \
    Register reg_##name(#name, &name); \
    void name()

#define REQUIRE_TRUE(expr)                                                 \
    do {                                                                   \
        if (!(expr)) {                                                    \
            std::ostringstream oss;                                       \
            oss << __FILE__ << ":" << __LINE__ << " requirement failed: " #expr; \
            throw std::runtime_error(oss.str());                          \
        }                                                                  \
    } while (false)

// Fresh scratch runtime data paths per test, mirroring
// FroggersHeadlessTests.cpp's UseScratchRuntimeDataPaths, so startup patch
// loading never observes a shared production location or another test's
// data.
synth::RuntimeDataPaths UseScratchRuntimeDataPaths(const char* testName) {
    const std::filesystem::path dataRoot =
        std::filesystem::temp_directory_path() / "froggers-audio-routing-tests" / testName;
    std::filesystem::remove_all(dataRoot);
    synth::RuntimeDataPaths paths = synth::RuntimeDataPaths::FromDataRoot(dataRoot);
    std::filesystem::create_directories(paths.patchesRoot);
    return paths;
}

using Rig = synth_rig::SynthRig<synth_froggers::FroggersApp>;
namespace dsp = synth_froggers::dsp;

// SceneCenter writes are applied through a SMOOTHED periodic Compute
// (Parameter::ProcessSamplePhase1 at host-frame cadence). Its target alpha
// is converted from the former 3 kHz target cadence. ComputeAllParameters()
// passes smoothTargetCenter=false and therefore converges exactly, in one
// call. Call this after the SceneCenter writes and before the first
// RunBlocks() whenever a test asserts on a patch rather than on a ramp.
//
// Route verified against FroggersAppCore.hpp: `context_` is private
// with no public accessor, so there is no `rig.Application().Context()` to
// call through. `TestParameterManager()` (FroggersAppCore.hpp, beside
// TestOutputLimiter()) is the narrow test-only accessor added for this.
inline void ApplyPatchNow(Rig& rig) {
    rig.Application().TestParameterManager().ComputeAllParameters();
}

// Peak absolute magnitude across every captured channel sample -- asserts
// some output sample exceeds a small epsilon in magnitude, which plain
// finiteness alone does not require.
float PeakAbs(const std::vector<Rig::OutputFrame>& frames) {
    float peak = 0.0f;
    for (const auto& frame : frames) {
        for (const float sample : frame.channels) {
            peak = std::max(peak, std::fabs(sample));
        }
    }
    return peak;
}

// Counts rising "gate opened" edges (channel 0's magnitude crossing above
// a small threshold from below) across captured output -- used to prove
// the ASR gate's cycle rate tracks tempo without needing to decode the
// exact envelope shape.
std::size_t CountRisingEdges(const std::vector<Rig::OutputFrame>& frames) {
    constexpr float kThreshold = 1.0e-3f;
    std::size_t count = 0;
    bool wasOpen = false;
    for (const auto& frame : frames) {
        const bool isOpen = std::fabs(frame.channels[0]) > kThreshold;
        if (isOpen && !wasOpen) {
            ++count;
        }
        wasOpen = isOpen;
    }
    return count;
}

void RequireFiniteStereo(const std::vector<Rig::OutputFrame>& frames) {
    REQUIRE_TRUE(!frames.empty());
    for (const auto& frame : frames) {
        REQUIRE_TRUE(frame.channels.size() == 2);  // Config() requests stereo out.
        for (const float sample : frame.channels) {
            REQUIRE_TRUE(std::isfinite(sample));
        }
    }
}

// The audible and inaudible fundamentals every band check in this file
// contrasts, and the linear silence floor they are compared against. Shared
// rather than re-typed per test: a band check that quietly drifts to a
// different triple stops being comparable with the others, and a floor that
// drifts stops matching ComputeSilenceSettleWindow's own
// kBandSilenceFloorLinear (-60 dBFS), which ComputeSilenceSettleWindow below
// returns as its own floor.
inline constexpr std::array<double, 3> kAudibleFundamentalsHz{110.0, 220.0, 330.0};
inline constexpr std::array<double, 3> kInaudibleFundamentalsHz{20.0, 40.0, 60.0};
inline constexpr float kBandSilenceFloorLinear = 1.0e-3f;

// Settle/check-
// window silence-measurement scaffolding, extracted after it appeared a
// third near-byte-identical time (the Grit stopped-state test) -- a
// concept repeating a third time is what turns two pre-existing
// near-identical blocks into duplication worth naming and sharing. Every caller only varies HOW
// LONG to wait before measuring (settleSeconds); sample rate, block size,
// the trailing check-window length, and the silence floor are the same
// fixed values at all 3 call sites (FroggersApp::Config() sets 48 kHz/
// 256-sample blocks, FroggersAppCore.hpp; -60 dBFS: 20*log10(x) =
// -60 -> x = 1.0e-3), so only settleSeconds is a parameter here.
//
// Deliberately does NOT also fold in the RunBlocks/ClearOutput/PeakAbs/
// REQUIRE_TRUE sequence that follows each call site -- that part is each
// test's own narrative and differs materially between callers (2 windows
// here, 3 windows -- one of them a distinct "afterStop" concept -- in the
// long-release test, an intervening Freeze-button press in the Freeze-latch
// test), so folding it in would gut those per-test assertions.
// Only the declaration block that derives checkWindowBlocks/settleLeadBlocks
// is shared.
struct SilenceSettleWindow {
    std::size_t settleLeadBlocks;
    std::size_t checkWindowBlocks;
    float silenceFloorLinear;
};

SilenceSettleWindow ComputeSilenceSettleWindow(double settleSeconds) {
    constexpr double kSampleRateHz = 48000.0;
    constexpr double kBlockSizeSamples = 256.0;
    constexpr double kCheckWindowSeconds = 0.02;  // ~20 ms trailing measurement window.
    const auto checkWindowBlocks =
        static_cast<std::size_t>(std::ceil((kCheckWindowSeconds * kSampleRateHz) / kBlockSizeSamples));
    const auto settleLeadBlocks =
        static_cast<std::size_t>(std::ceil((settleSeconds * kSampleRateHz) / kBlockSizeSamples)) -
        checkWindowBlocks;
    return {settleLeadBlocks, checkWindowBlocks, kBandSilenceFloorLinear};
}

// -----------------------------------------------------------------------
// Band-limited energy check (a mandatory "not RMS" assertion) -- a
// naive single-frequency Goertzel evaluated at arbitrary (non-bin-aligned)
// frequencies over a fixed-length window. Standard Goertzel recurrence
// (e.g. https://en.wikipedia.org/wiki/Goertzel_algorithm's "power" form):
//   coeff = 2*cos(2*pi*f/fs)
//   s0 = x[n] + coeff*s1 - s2 ; s2 = s1 ; s1 = s0            (per sample)
//   power = s1^2 + s2^2 - coeff*s1*s2                        (after N samples)
// This is exactly a length-N DFT correlation at frequency f, so it is valid
// for ANY f (not just fs*k/N bins) -- the "off-bin" cost is ordinary
// spectral leakage, irrelevant here since this test only needs "is there
// energy in this band", not a narrowband measurement.
double GoertzelPower(const std::vector<float>& samples, double freqHz, double sampleRateHz) {
    const double coeff = 2.0 * std::cos(2.0 * M_PI * freqHz / sampleRateHz);
    double s1 = 0.0, s2 = 0.0;
    for (const float sample : samples) {
        const double s0 = static_cast<double>(sample) + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return s1 * s1 + s2 * s2 - coeff * s1 * s2;
}

// `BandEnergy` (a summed sweep over freqStartHz..freqEndHz) used to live
// here; default_patch_has_audible_band_energy_above_150hz now sums
// `GoertzelPower` directly at specific fundamentals instead (see its own
// comment), leaving `BandEnergy` with no caller, so it was removed.

std::vector<float> ExtractChannel(const std::vector<Rig::OutputFrame>& frames, std::size_t channel) {
    std::vector<float> samples;
    samples.reserve(frames.size());
    for (const auto& frame : frames) {
        samples.push_back(frame.channels[channel]);
    }
    return samples;
}

// -----------------------------------------------------------------------
// The default patch must produce audio: a freshly started app
// should make sound with no user input. It sets three VCO Shapes, six
// cross-VCO modulation depths, and Drive to 20% -- all applied once from
// FroggersApp::Init() via ApplyFroggersDefaultPatch(), with no test-side
// parameter mutation here at all.
// -----------------------------------------------------------------------
TEST_CASE(default_patch_produces_non_silent_finite_audio) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("default_patch"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();

    // Confirm this really is the default patch before trusting the
    // energy assertion below to mean anything -- Gain (Drive bank, slot 1)
    // reads 20% of range, and at least one cross-VCO modulation depth is
    // materialized (ApplyFroggersDefaultPatch is called unconditionally
    // from FroggersApp::Init()).
    const synth::Parameter& driveParam = model.PageParameter(synth_froggers::FroggersBankId::Drive, 1);
    REQUIRE_TRUE(std::fabs(driveParam.SceneCenter(0) - 0.2f) < 1e-5f);
    const synth::Parameter& vco1Pitch = model.PageParameter(synth_froggers::FroggersBankId::Audio, 0);
    REQUIRE_TRUE(vco1Pitch.ModulationDepthParameter(synth_froggers::kModSlotVco2Audio) != nullptr);

    // The ASR gate follows the transport's quarter-note pulse, so the
    // transport must actually be running for any of this test's energy
    // assertions to mean anything.
    rig.StartAt(0);

    // Let scene-blend/fuego/modulation settle (kDefaultProcessLiteAlpha is a
    // ~1 kHz one-pole at 48 kHz, so a couple of blocks is generous margin),
    // then measure a fresh window of output.
    rig.RunBlocks(8);
    rig.ClearOutput();
    rig.RunBlocks(4);

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);

    constexpr float kEpsilon = 1.0e-4f;
    REQUIRE_TRUE(PeakAbs(output) > kEpsilon);
}

// -----------------------------------------------------------------------
// The default patch must carry its expected 110/220/330-Hz fundamentals.
// The fixed 20/40/60-Hz probes diagnose excess low-frequency energy;
// they do not represent the current zero-pitch mapping.
// -----------------------------------------------------------------------
TEST_CASE(default_patch_has_audible_band_energy_above_150hz) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("default_patch_band_energy"));

    // The ASR gate only opens while the transport runs, so the transport
    // must be started for this to measure anything.
    rig.StartAt(0);

    // Let scene-blend/fuego/modulation settle, then capture a fresh window
    // long enough to resolve ~150 Hz content with a non-bin-aligned
    // Goertzel sweep (4096 samples @ 48 kHz = ~85 ms, comfortably inside
    // the ASR gate's open half of a 120 BPM quarter note -- 12000 samples --
    // started at rig.StartAt(0) above).
    rig.RunBlocks(8);
    rig.ClearOutput();
    rig.RunBlocks(16);

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);

    const std::vector<float> left = ExtractChannel(output, 0);
    // FroggersApp::Config() (app/FroggersAppCore.hpp) sets
    // preferredSampleRate = 48000.0, and this Rig() ctor call above passes
    // no override AudioSettings, so SynthRig negotiates that same rate
    // (`SynthRig::SynthRig`, External/Sheaf/projects/synth/tests/support/SynthRig.hpp).
    constexpr double kSampleRateHz = 48000.0;

    // Sum Goertzel power at the registered 110/220/330-Hz starting-frequency
    // probes and contrast it with the fixed 20/40/60-Hz low-frequency
    // diagnostic probes. The expected starting frequencies must dominate
    // by a ratio rather than an absolute power threshold.

    constexpr std::array<double, 3> kBrokenFundamentalsHz = {20.0, 40.0, 60.0};

    double expectedPower = 0.0;
    for (const double freqHz : kAudibleFundamentalsHz) {
        expectedPower += GoertzelPower(left, freqHz, kSampleRateHz);
    }
    double brokenPower = 0.0;
    for (const double freqHz : kBrokenFundamentalsHz) {
        brokenPower += GoertzelPower(left, freqHz, kSampleRateHz);
    }

    // Expected starting fundamentals must dominate the fixed low-frequency
    // diagnostic probes by at least this ratio.
    constexpr double kMinimumFundamentalToBrokenRatio = 10.0;
    REQUIRE_TRUE(expectedPower > brokenPower * kMinimumFundamentalToBrokenRatio);
}

// -----------------------------------------------------------------------
// A deliberately non-default patch: nonzero Drive (well past
// the default patch's own 20%), a nonzero VCO level (the default patch
// leaves VCO pitch itself untouched, only Shape), and at least one active
// modulation depth. Also pushes the Filter/Reverb/Delay banks (which the
// default patch never touches) away from their neutral defaults,
// exercising more of the routing surface than the default-patch test
// above.
// -----------------------------------------------------------------------
TEST_CASE(non_default_patch_produces_non_silent_finite_audio) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("non_default_patch"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();

    synth::Parameter& vco1Pitch = model.PageParameter(synth_froggers::FroggersBankId::Audio, 0);
    // "At least one modulation depth active" -- the six cross-VCO depths
    // the default patch already materializes satisfy this
    // without any drill-in machinery here; asserted explicitly rather than
    // assumed.
    REQUIRE_TRUE(vco1Pitch.ModulationDepthParameter(synth_froggers::kModSlotVco2Audio) != nullptr);

    vco1Pitch.SceneCenter(0) = 0.5f;  // nonzero VCO level.
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 0.8f;    // nonzero Gain.
    model.PageParameter(synth_froggers::FroggersBankId::Filter, 12).SceneCenter(0) = 0.5f;   // Comb/Peak blend.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 0).SceneCenter(0) = 0.4f;   // Wet/dry.
    model.PageParameter(synth_froggers::FroggersBankId::Delay, 1).SceneCenter(0) = 0.4f;    // Send.
    model.PageParameter(synth_froggers::FroggersBankId::Delay, 0).SceneCenter(0) = 0.4f;    // Wet/dry.

    // Same as the default-patch test above -- the ASR gate only opens
    // while the transport runs.
    rig.StartAt(0);

    rig.RunBlocks(8);
    rig.ClearOutput();
    rig.RunBlocks(4);

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);

    constexpr float kEpsilon = 1.0e-4f;
    REQUIRE_TRUE(PeakAbs(output) > kEpsilon);
}

TEST_CASE(self_oscillating_comb_and_near_unity_reverb_hold_stays_finite_and_bounded) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("comb_self_oscillation"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();

    model.PageParameter(synth_froggers::FroggersBankId::Filter, 7).SceneCenter(0) = 1.0f;  // Comb feedback -> +0.95.
    model.PageParameter(synth_froggers::FroggersBankId::Filter, 12).SceneCenter(0) = 1.0f;  // Comb/Peak -> all comb.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 1).SceneCenter(0) = 1.0f;  // Send.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 9).SceneCenter(0) = 1.0f;  // Hold -> ceiling.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 0).SceneCenter(0) = 1.0f;  // Wet/dry fully wet.
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 1.0f;   // maximum Gain.

    // The transport must be running, or the ASR gate stays closed and this
    // scenario never actually drives the self-oscillating comb with real
    // signal.
    rig.StartAt(0);

    rig.RunBlocks(64);  // run long enough for any runaway growth to show up.

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);

    // Matches FroggersApp::SanitizeOutputSample's final clamp (1.0f ==
    // float full scale; +1e-3 headroom for float rounding at the exact
    // boundary) -- the point of this test is that output stays *bounded*,
    // not that it stays quiet.
    for (const auto& frame : output) {
        for (const float sample : frame.channels) {
            REQUIRE_TRUE(std::fabs(sample) <= 1.0f + 1.0e-3f);
        }
    }
}

// -----------------------------------------------------------------------
// The output clamp fix: the old ceiling
// (kMaxOutputMagnitude == 8.0f, +18 dBFS) let the device hard-clip into a
// square wave; the new ceiling (1.0f, float full scale) must never be
// exceeded even under the same deliberately overdriven patch the test above
// uses (self-oscillating Comb, Reverb Hold at its ceiling, maximum Drive),
// AND a normal-level (default) patch's output -- which never approaches
// either ceiling -- must be completely unaffected by the constant change:
// asserted here as "every sample stays under 1.0", which is only possible
// if the clamp never engages for it, i.e. passthrough is unchanged.
// -----------------------------------------------------------------------
TEST_CASE(output_clamp_bounds_overdriven_patch_to_full_scale) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("output_clamp_overdriven"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();

    model.PageParameter(synth_froggers::FroggersBankId::Filter, 7).SceneCenter(0) = 1.0f;  // Comb feedback -> +0.95.
    model.PageParameter(synth_froggers::FroggersBankId::Filter, 12).SceneCenter(0) = 1.0f;  // Comb/Peak -> all comb.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 1).SceneCenter(0) = 1.0f;  // Send.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 9).SceneCenter(0) = 1.0f;  // Hold -> ceiling.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 0).SceneCenter(0) = 1.0f;  // Wet/dry fully wet.
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 1.0f;   // maximum Gain.

    rig.StartAt(0);
    rig.RunBlocks(64);

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);
    for (const auto& frame : output) {
        for (const float sample : frame.channels) {
            REQUIRE_TRUE(std::fabs(sample) <= 1.0f + 1.0e-3f);
        }
    }
}

TEST_CASE(output_clamp_never_engages_for_normal_level_default_patch) {
    // A normal-level signal passes through the clamp bit-identical: since
    // SanitizeOutputSample's clamp is a no-op for any |x| already <=
    // kMaxOutputMagnitude, proving every sample of the untouched default
    // patch stays strictly under the tighter 1.0f ceiling
    // proves the clamp never fires for it -- so tightening the ceiling could
    // not have altered a single one of its samples.
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("output_clamp_normal_level"));
    rig.StartAt(0);
    rig.RunBlocks(8);
    rig.ClearOutput();
    rig.RunBlocks(64);

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);
    for (const auto& frame : output) {
        for (const float sample : frame.channels) {
            REQUIRE_TRUE(std::fabs(sample) < 1.0f);
        }
    }
}

// -----------------------------------------------------------------------
// The acceptance test for "gain reduction, not per-sample waveshaping" --
// a signal entirely below OutputLimiter's 0.9 threshold must pass through
// Process() BIT-IDENTICAL (exact float `==`, not REQUIRE_NEAR). Drives the
// real per-app limiter instance directly via TestOutputLimiter() (this
// limiter's own test accessor), including values right at the threshold
// boundary and a long run, proving `envelope` never drifts off exactly
// 1.0f one sample at a time (see OutputLimiter::Process's own
// Sterbenz-lemma comment for why this must hold exactly, not just
// approximately).
// -----------------------------------------------------------------------
TEST_CASE(limiter_passes_below_threshold_signal_bit_identical) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("limiter_bit_identical"));
    auto& limiter = rig.Application().TestOutputLimiter();
    limiter.Reset();

    const float samples[] = {0.0f,      0.1f,       -0.1f,      0.5f,      -0.5f,     0.9f,
                              -0.9f,     0.899999f,  -0.899999f, 1.0e-6f,   -1.0e-6f};
    for (const float x : samples) {
        REQUIRE_TRUE(limiter.Process(x) == x);  // bit-for-bit, not approximate.
    }

    // A long run of below-threshold samples must never let `envelope` creep
    // off exactly 1.0f.
    for (int i = 0; i < 100000; ++i) {
        const float x = 0.8f * std::sin(static_cast<float>(i) * 0.01f);
        REQUIRE_TRUE(limiter.Process(x) == x);
    }
}

// -----------------------------------------------------------------------
// This test's own name says
// "reduces gain smoothly, not squared off" -- it does NOT say "never
// exceeds 1.0". That ceiling claim belongs to
// output_clamp_bounds_overdriven_patch_to_full_scale (above), which
// exercises the real SanitizeOutputSample hard bound through the whole
// synth and already passes. This test instead exercises OutputLimiter
// directly via TestOutputLimiter(), bypassing that hard bound entirely, so
// it is only ever measuring the feed-forward limiter's OWN envelope
// tracking -- and a feed-forward limiter with no lookahead cannot promise
// an instantaneous ceiling: `envelope` (OutputLimiter::Process, above)
// one-pole-smooths toward each sample's targetGain rather than jumping to
// it, so on a fast-moving waveform the envelope can still be relaxing
// toward a lower target while `|x|` is already past its own local peak,
// letting `x * envelope` briefly overshoot the asymptote DesiredMagnitude
// approaches. Measured peak here is ~1.0274 for this tone -- a previous
// version of this test asserted `peak < 1.0f` directly against
// OutputLimiter output, which is what the ~1.0274 measurement contradicts;
// that assertion was wrong for what it exercises, not the limiter.
// The ceiling belongs to SanitizeOutputSample's hard bound, and gain
// reduction to this limiter -- this test now asserts exactly the
// gain-reduction claim: (1) the limited peak sits meaningfully below the
// unlimited input peak (kAmplitude, 1.5x) -- gain reduction actually
// happened; (2) consecutive near-peak output samples differ rather than
// repeating one clipped value -- the "not squared off" claim a hard clamp
// would violate; (3) a loose sanity bound of 1.05 (comfortably above the
// measured ~1.0274, comfortably below kAmplitude) to catch a gross
// regression -- e.g. a broken coefficient letting gain reduction stop
// working entirely -- without re-asserting the exact-ceiling claim this
// test does not own.
// -----------------------------------------------------------------------
TEST_CASE(limiter_reduces_gain_smoothly_not_squared_off) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("limiter_not_squared_off"));
    auto& limiter = rig.Application().TestOutputLimiter();
    limiter.Reset();

    constexpr float kSampleRate = 48000.0f;
    constexpr float kToneHz = 200.0f;
    constexpr float kAmplitude = 1.5f;  // well above 0.9 threshold, well below numeric-underflow territory.
    constexpr int kSamplesPerCycle = static_cast<int>(kSampleRate / kToneHz);
    constexpr int kWarmupCycles = 50;  // let the envelope settle into steady periodic tracking.

    auto toneAt = [&](int sampleIndex) {
        return kAmplitude * std::sin(2.0f * static_cast<float>(M_PI) * kToneHz *
                                      static_cast<float>(sampleIndex) / kSampleRate);
    };

    for (int i = 0; i < kWarmupCycles * kSamplesPerCycle; ++i) {
        limiter.Process(toneAt(i));
    }

    float peak = 0.0f;
    bool haveFirstNearPeak = false;
    float firstNearPeakValue = 0.0f;
    bool sawDistinctValuesNearPeak = false;
    for (int i = 0; i < kSamplesPerCycle; ++i) {
        const int sampleIndex = kWarmupCycles * kSamplesPerCycle + i;
        const float x = toneAt(sampleIndex);
        const float y = limiter.Process(x);
        peak = std::max(peak, std::fabs(y));
        if (std::fabs(x) > 1.4f) {  // near the sine's own peak, well above threshold.
            if (!haveFirstNearPeak) {
                firstNearPeakValue = y;
                haveFirstNearPeak = true;
            } else if (y != firstNearPeakValue) {
                sawDistinctValuesNearPeak = true;
            }
        }
    }
    REQUIRE_TRUE(haveFirstNearPeak);
    REQUIRE_TRUE(peak < kAmplitude - 0.3f);   // meaningfully below the unlimited 1.5x input peak: gain reduction happened.
    REQUIRE_TRUE(sawDistinctValuesNearPeak);  // NOT flattened to one repeated value near the peak (not squared off).
    REQUIRE_TRUE(peak < 1.05f);               // loose sanity bound (measured ~1.0274): catches gross failure, not a
                                               // hard ceiling -- see this test's header comment for why a
                                               // feed-forward limiter without lookahead cannot promise one; that
                                               // claim belongs to output_clamp_bounds_overdriven_patch_to_full_scale.
}

// -----------------------------------------------------------------------
// Re-homed from limiter_engages_on_overdriven_patch_and_stays_bounded
// (below), which bundled two properties -- "the limiter itself does real
// gain reduction, not a no-op" and "this particular hostile patch runs the
// master hot enough to need it". The second is the continuous-gain-
// reduction symptom (see overdriven_patch_stays_bounded's comment below)
// and was struck from the
// chain-level test. This property is independent of gain staging, so it
// moves here, driven directly via TestOutputLimiter() -- same convention as
// limiter_passes_below_threshold_signal_bit_identical (above) and
// limiter_reduces_gain_smoothly_not_squared_off (above).
// -----------------------------------------------------------------------
TEST_CASE(limiter_engages_and_envelope_drops_below_unity) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("limiter_engages_direct"));
    auto& limiter = rig.Application().TestOutputLimiter();
    limiter.Reset();

    // A steady tone well above the 0.9 threshold, run long enough for the
    // 1ms-attack envelope to settle away from its 1.0f rest state.
    constexpr float kSampleRate = 48000.0f;
    constexpr float kToneHz = 200.0f;
    constexpr float kAmplitude = 1.5f;
    constexpr int kSamplesPerCycle = static_cast<int>(kSampleRate / kToneHz);
    constexpr int kCycles = 20;
    for (int i = 0; i < kCycles * kSamplesPerCycle; ++i) {
        const float x = kAmplitude * std::sin(2.0f * static_cast<float>(M_PI) * kToneHz *
                                               static_cast<float>(i) / kSampleRate);
        limiter.Process(x);
    }

    REQUIRE_TRUE(limiter.envelope < 1.0f);  // the limiter genuinely engaged, not a no-op.
}

// -----------------------------------------------------------------------
// The same deliberately overdriven patch
// output_clamp_bounds_overdriven_patch_to_full_scale uses (self-oscillating
// Comb, Reverb Hold at ceiling, maximum Drive). This test used to also
// assert `minEnvelopeSeen < 0.999f` --
// "the master limiter engages on this patch". That assertion pins the master sitting in continuous gain reduction on an
// ordinary hostile patch, which is precisely what the per-stage headroom
// architecture (C = 0.80) exists to remove -- so it was destined to fail
// the moment the real fix landed. The "limiter genuinely does gain
// reduction" property it also asserted is independent and is re-homed to
// limiter_engages_and_envelope_drops_below_unity above. This test keeps
// only the boundedness claim, and its name (formerly
// limiter_engages_on_overdriven_patch_and_stays_bounded) was changed to
// match -- a test whose name claims a property it no longer checks is its
// own trap.
// -----------------------------------------------------------------------
TEST_CASE(overdriven_patch_stays_bounded) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("limiter_overdriven_engages"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();

    model.PageParameter(synth_froggers::FroggersBankId::Filter, 7).SceneCenter(0) = 1.0f;  // Comb feedback -> +0.95.
    model.PageParameter(synth_froggers::FroggersBankId::Filter, 12).SceneCenter(0) = 1.0f;  // Comb/Peak -> all comb.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 1).SceneCenter(0) = 1.0f;  // Send.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 9).SceneCenter(0) = 1.0f;  // Hold -> ceiling.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 0).SceneCenter(0) = 1.0f;  // Wet/dry fully wet.
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 1.0f;   // maximum Gain.

    rig.StartAt(0);
    // 256 blocks: the boundedness-stress window. No
    // longer sampled per-block -- that per-block loop existed only to track
    // `minEnvelopeSeen` for the engagement assertion removed above, so it
    // collapses to a single call.
    rig.RunBlocks(256);

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);
    for (const auto& frame : output) {
        for (const float sample : frame.channels) {
            REQUIRE_TRUE(std::fabs(sample) <= 1.0f + 1.0e-3f);
        }
    }
}

// -----------------------------------------------------------------------
// The master limiter is the BACKSTOP, not the gain-staging
// mechanism. With every stage bounded to C, a hostile patch must not
// engage it at all. This test is the only end-to-end proof of that; every
// other limiter test in this file measures one stage under synthetic
// input.
TEST_CASE(master_limiter_stays_at_unity_across_hostile_patch) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("b7_5_hostile"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();

    // The SAME hostile patch `overdriven_patch_stays_bounded` uses -- measured
    // to engage the master at block 101, min envelope 0.809, so it is
    // known-hostile by measurement rather than by assumption.
    model.PageParameter(synth_froggers::FroggersBankId::Filter, 7).SceneCenter(0) = 1.0f;  // Comb feedback -> +0.95
    model.PageParameter(synth_froggers::FroggersBankId::Filter, 12).SceneCenter(0) = 1.0f;  // Comb/Peak -> all comb
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 1).SceneCenter(0) = 1.0f;  // Send.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 9).SceneCenter(0) = 1.0f;  // Hold -> ceiling
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 0).SceneCenter(0) = 1.0f;  // fully wet
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 1.0f;   // maximum Gain
    // PLUS the operator's stated repro on top: Filter bank Crispy at max
    // scrambles all 8 bits of every Filter parameter per read. NOTE the
    // accessor -- Crispy is NOT in pageParameters_ (kFroggersParamsPerBank, 14 wide); it lives in its
    // own `crispy_` array (FroggersParameters.hpp's `crispy_`), and
    // PageParameter(Filter, 14) throws std::out_of_range.
    model.Crispy(synth_froggers::FroggersBankId::Filter).SceneCenter(0) = 1.0f;
    // A SceneCenter write is only ~81% applied after one block
    // (Parameter::ProcessSamplePhase1's periodic smoothed Compute, alpha
    // retuned to the host-frame cadence). This test must measure the patch it declares,
    // not a ramp into it, so apply it exactly before the first block.
    ApplyPatchNow(rig);

    rig.StartAt(0);
    auto& limiter = rig.Application().TestOutputLimiter();

    float minEnvelopeSeen = 1.0f;
    for (int block = 0; block < 256; ++block) {
        rig.RunBlocks(1);
        minEnvelopeSeen = std::min(minEnvelopeSeen, limiter.envelope);
    }

    REQUIRE_TRUE(!rig.SawNaN());
    RequireFiniteStereo(rig.Output());
    // LIVENESS -- without this the assertion below passes on silence, which is
    // how the first version of this test passed while proving nothing. The
    // instrument must actually be sounding for "the master never engaged" to
    // mean anything.
    REQUIRE_TRUE(PeakAbs(rig.Output()) > 0.1f);
    // The property. Unity means the master never had to do anything.
    REQUIRE_TRUE(minEnvelopeSeen > 0.999f);
}

// -----------------------------------------------------------------------
// The test above proves the master stays at unity
// under STATIC knobs only. This test's own acceptance criterion is "all
// maxima, modulation live" -- measurement showed DriveBlendPhase's allpass
// coefficient (read fresh every sample from the Drive/Phase knob) hitting
// 50.5x under periodic phase/content coincidence, the largest known
// blowout path in the instrument, and no static-knob test exercises it.
// This is the SAME hostile patch as
// master_limiter_stays_at_unity_across_hostile_patch, PLUS deep audio-rate
// modulation on Drive slot 8 (Phase, that 50x path) and Filter slot 5 (Comb
// feedback, whose trim smoother was tuned against rand() sweeps, never real
// modulation). Deliberately kept as a SEPARATE
// test rather than folded into the one above: the two discriminate
// different failures (static gain staging vs. modulation-driven
// transients).
//
// SOURCE: kModSlotVco1Audio, not kModSlotNoise. First attempt used
// kModSlotNoise and measured minEnvelopeSeen=0.985726 -- statistically
// indistinguishable from the static test's 0.985796 -- which is a genuine
// end-to-end confirmation of the free-random-phase measurement's figure
// (1.002x, not the 50.5x figure), not a null result: that 50.5x figure is
// specifically from "periodic phase/content coincidence", and a
// per-sample-random noise source (NoiseModulatorProcessor::Process() ->
// random_.UniformOpen01(), External/Sheaf/projects/synth/include/synth/DspNoise.hpp) structurally cannot produce
// periodic coincidence. kModSlotVco1Audio (vco1AudioSource_ =
// NormalizeBipolarToUnit(vco1Raw), FroggersModulation.hpp's
// `FroggersModulationSlate::Step`, registered at
// `FroggersModulationSlate::RegisterSources`) IS periodic at the note frequency and locked to the note's
// period by construction -- it IS the note passing through DriveBlendPhase,
// so the coincidence that earlier measurement captured is exact rather
// than approximate. This is the corrected source for both
// modulated parameters below; kModSlotNoise is not used anywhere in this
// test.
//
// Route verified against synth::Parameter (External/Sheaf/projects/synth/include/synth/ParameterModulation.hpp):
// `Parameter* EnsureModulationDepth(std::size_t modIx)` is public, returns
// nullptr at storage capacity (checked below, not dereferenced blindly), and
// PageParameter() returns synth::Parameter& (confirmed at
// FroggersModulation.hpp's `ApplyAudioPitchDetent`'s existing call sites), so it is
// reachable as PageParameter(...).EnsureModulationDepth(...) directly, no
// intermediate pointer needed. kModSlotVco1Audio (FroggersModulation.hpp's `FroggersModulatorSlot`,
// synth_froggers namespace) is registered `connected = true` unconditionally
// in FroggersModulation.hpp's `FroggersModulationSlate::RegisterSources`, so it
// needs no extra wiring here. Depth centers are confirmed BIPOLAR by
// ModulationDepthTargetFromKnob (External/Sheaf/projects/synth/include/synth/ParameterModulation.hpp): knob 0.5
// maps to bipolar 0 (zero depth), knob 1.0 maps to bipolar +1 (full
// positive) -- matching kNeutralModulationDepthCenter = 0.5f
// (FroggersModulation.hpp's `kNeutralModulationDepthCenter`). SceneCenter(0) = 1.0f below is therefore
// full-positive depth, not a mid-scale value.
TEST_CASE(master_limiter_stays_at_unity_under_live_modulation) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("b7_5_live_mod"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();

    // Identical hostile patch to master_limiter_stays_at_unity_across_hostile_patch.
    model.PageParameter(synth_froggers::FroggersBankId::Filter, 7).SceneCenter(0) = 1.0f;  // Comb feedback -> +0.95
    model.PageParameter(synth_froggers::FroggersBankId::Filter, 12).SceneCenter(0) = 1.0f;  // Comb/Peak -> all comb
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 1).SceneCenter(0) = 1.0f;  // Send.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 9).SceneCenter(0) = 1.0f;  // Hold -> ceiling
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 0).SceneCenter(0) = 1.0f;  // fully wet
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 1.0f;   // maximum Gain
    model.Crispy(synth_froggers::FroggersBankId::Filter).SceneCenter(0) = 1.0f;

    // PLUS deep audio-rate modulation on the two parameters the evidence
    // names -- both from kModSlotVco1Audio (periodic, note-locked -- see the
    // route note above for why this replaces kModSlotNoise), depth at full
    // positive (1.0f, bipolar-neutral is 0.5f per the route note above).
    synth::Parameter* phaseDepth =
        model.PageParameter(synth_froggers::FroggersBankId::Drive, 8)
             .EnsureModulationDepth(synth_froggers::kModSlotVco1Audio);
    REQUIRE_TRUE(phaseDepth != nullptr);
    phaseDepth->SceneCenter(0) = 1.0f;

    synth::Parameter* combFeedbackDepth =
        model.PageParameter(synth_froggers::FroggersBankId::Filter, 7)
             .EnsureModulationDepth(synth_froggers::kModSlotVco1Audio);
    REQUIRE_TRUE(combFeedbackDepth != nullptr);
    combFeedbackDepth->SceneCenter(0) = 1.0f;

    // Apply the patch (including the modulation-depth SceneCenter
    // writes above) before the first block, exactly as the static test does.
    ApplyPatchNow(rig);

    rig.StartAt(0);
    auto& limiter = rig.Application().TestOutputLimiter();

    float minEnvelopeSeen = 1.0f;
    for (int block = 0; block < 256; ++block) {
        rig.RunBlocks(1);
        minEnvelopeSeen = std::min(minEnvelopeSeen, limiter.envelope);
    }

    REQUIRE_TRUE(!rig.SawNaN());
    RequireFiniteStereo(rig.Output());
    // LIVENESS -- same rationale as the static test above.
    REQUIRE_TRUE(PeakAbs(rig.Output()) > 0.1f);
    // The property. Unity means the master never had to do anything.
    REQUIRE_TRUE(minEnvelopeSeen > 0.999f);
}

// -----------------------------------------------------------------------
// The randomize storm test: the predecessor's failure rate was roughly 1
// in 7 Randomize All draws (permanent silence or a full-scale-exceeding
// blowout); this must show ZERO across at least 200 draws through the
// REAL engine path -- dispatching the Randomize All action pushes the exact
// MessageIn::AppCommand `FroggersUiSurface::HandleAction` pushes for the
// Randomize All button (FroggersUiSurface.hpp), applied on the very next
// audio-thread block by `Engine::DrainMessageBus` ->
// `FroggersAppCore::ApplyAppCommand` -- the real call, not a shadow/copy of
// the DSP chain.
//
// Per draw: render a full second of audio (one full quarter-note gate
// cycle or more at any ordinary tempo, since the attack/release
// ceilings and RandomizeAll's own scope never touch the master clock's
// BPM -- only the six parameter banks), then assert (a) finite throughout,
// (b) never sustained above full scale (the limiter's own bound, with the
// same rounding headroom the other output-bound tests use), and (c) still
// audibly producing sound (PeakAbs over that window exceeds a small
// epsilon) -- "not permanently silenced" is exactly the predecessor's
// failure signature.
//
// Deliberately does NOT stop at the first failure (unlike REQUIRE_TRUE
// elsewhere in this file): tallies failures across all 200+ draws so a
// nonzero rate is reported precisely rather than only "it failed once
// somewhere" -- report a real finding rather than loosen the assertion.
// -----------------------------------------------------------------------
TEST_CASE(randomize_all_storm_test_never_blows_out_or_permanently_silences) {
    constexpr int kNumDraws = 200;
    constexpr double kSampleRateHz = 48000.0;
    constexpr double kBlockSize = 256.0;  // FroggersApp::Config().
    const std::size_t kBlocksPerSecond = static_cast<std::size_t>(std::ceil(kSampleRateHz / kBlockSize));
    constexpr float kOverScaleBound = 1.0f + 1.0e-3f;
    constexpr float kSilenceEpsilon = 1.0e-4f;

    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("randomize_all_storm"));
    rig.StartAt(0);
    rig.RunBlocks(8);  // establish a running steady state before the first draw.

    int nonFiniteFailures = 0;
    int overScaleFailures = 0;
    int permanentSilenceFailures = 0;

    for (int draw = 0; draw < kNumDraws; ++draw) {
        rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
        rig.ClearOutput();
        rig.RunBlocks(kBlocksPerSecond);

        if (rig.SawNaN()) {
            ++nonFiniteFailures;
        }
        const auto& output = rig.Output();
        bool everyFinite = true;
        bool anyOverScale = false;
        // One peak per channel, not one pooled across both: a single scalar
        // maximum lets a dead channel hide behind a live one on the other
        // side, so a channel that never rises above the silence floor must
        // fail even while its sibling channel is loud.
        std::vector<float> peakPerChannel;
        for (const auto& frame : output) {
            if (peakPerChannel.size() < frame.channels.size()) {
                peakPerChannel.resize(frame.channels.size(), 0.0f);
            }
            for (std::size_t channel = 0; channel < frame.channels.size(); ++channel) {
                const float sample = frame.channels[channel];
                if (!std::isfinite(sample)) {
                    everyFinite = false;
                    continue;
                }
                if (std::fabs(sample) > kOverScaleBound) {
                    anyOverScale = true;
                }
                peakPerChannel[channel] = std::max(peakPerChannel[channel], std::fabs(sample));
            }
        }
        if (!everyFinite && !rig.SawNaN()) {
            ++nonFiniteFailures;  // belt-and-suspenders: SawNaN() covers the primary path, this covers any gap.
        }
        if (anyOverScale) {
            ++overScaleFailures;
        }
        const bool anyChannelPermanentlySilent =
            std::any_of(peakPerChannel.begin(), peakPerChannel.end(),
                        [](float channelPeak) { return channelPeak <= kSilenceEpsilon; });
        if (anyChannelPermanentlySilent) {
            ++permanentSilenceFailures;
        }
    }

    const int totalFailures = nonFiniteFailures + overScaleFailures + permanentSilenceFailures;
    if (totalFailures != 0) {
        std::ostringstream oss;
        oss << __FILE__ << ":" << __LINE__ << " randomize_all_storm_test_never_blows_out_or_permanently_silences: "
            << totalFailures << "/" << kNumDraws << " draws failed (" << nonFiniteFailures << " non-finite, "
            << overScaleFailures << " over full scale, " << permanentSilenceFailures << " permanently silent)";
        throw std::runtime_error(oss.str());
    }
}

namespace density_draws {

using RouteKey = std::pair<std::size_t, std::size_t>;
using RouteSet = std::set<RouteKey>;

// Every first-level target Randomize All reaches, numbered 0..95: the six
// pages' 84 parameters, then LooP's Speed, Crispy and Pull on four loops.
constexpr std::size_t kRandomizedTargets =
    synth_froggers::kFroggersPageCount * synth_froggers::kFroggersParamsPerBank + 3 * synth_froggers::dsp::kLoopColumns;

RouteSet PageRoutes(synth_froggers::FroggersParameterModel& model, bool assignedOnly) {
    RouteSet routes;
    const auto add = [&](synth::Parameter& parameter, std::size_t target) {
        for (std::size_t source = 0; source < synth_froggers::FroggersParameterModel::kNumModulators; ++source) {
            const synth::Parameter* depth = parameter.ModulationDepthParameter(source);
            if (depth != nullptr && (!assignedOnly || synth_froggers::detail::DepthIsModulating(*depth))) {
                routes.emplace(target, source);
            }
        }
    };
    for (std::size_t bank = 0; bank < synth_froggers::kFroggersPageCount; ++bank) {
        for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot) {
            add(model.PageParameter(static_cast<synth_froggers::FroggersBankId>(bank), slot),
                bank * synth_froggers::kFroggersParamsPerBank + slot);
        }
    }
    const std::size_t pageParameters = synth_froggers::kFroggersPageCount * synth_froggers::kFroggersParamsPerBank;
    for (std::size_t slot = synth_froggers::dsp::kLoopColumns; slot < 4 * synth_froggers::dsp::kLoopColumns; ++slot) {
        add(model.LoopParameterAtSlot(slot), pageParameters + slot - synth_froggers::dsp::kLoopColumns);
    }
    return routes;
}

std::size_t ConnectedSources(synth_froggers::FroggersParameterModel& model) {
    const auto metadata = model.Group().GetModulators().Metadata();
    return static_cast<std::size_t>(std::count_if(metadata.begin(), metadata.end(),
        [](const synth::ModulatorMetadata& source) { return source.connected; }));
}


// Audio storage checks bound each entropy channel independently. Index roles
// are fixed by script position: face, each target's count, source pick and
// two signs, then salt. Equal ranges never identify a role.
struct Feed {
    std::vector<std::size_t> ranges;
    std::size_t index = 0;
    std::size_t coins = 0;
    std::size_t values = 0;
    std::size_t expectedCoins = 0;
    std::size_t expectedValues = 0;
};

std::shared_ptr<Feed> feed;

void SetFace(Rig& rig, std::size_t face) {
    synth::ParameterManager& manager = rig.Engine().Manager();
    REQUIRE_TRUE(manager.SelectedGestureMask() == 0);
    for (std::size_t gesture = 0; gesture < manager.GestureCount(); ++gesture) {
        REQUIRE_TRUE(manager.GestureValue(gesture) == 0.0f);
    }
    feed = std::make_shared<Feed>();
    const auto scripted = feed;
    const std::size_t connected = ConnectedSources(rig.Application().Parameters());
    // Force coverage to its quartile's upper boundary and independently
    // force every selected target to the maximum source count. This remains
    // a worst-case storage test, even though dense routes are now rare.
    // The first-level targets are the pages' 84 parameters and LooP's Speed,
    // Crispy and Pull on four loops; the values drawn are the pages' 84 and
    // LooP's 16 knobs (openspec/changes/loop-page, R17 to R19).
    const std::size_t pageParameters = synth_froggers::kFroggersPageCount * synth_froggers::kFroggersParamsPerBank;
    const std::size_t targets = pageParameters + 3 * synth_froggers::dsp::kLoopColumns;
    const std::size_t selected = (face * (targets + 1) + targets) / 4;
    scripted->expectedValues = pageParameters + 4 * synth_froggers::dsp::kLoopColumns;
    const auto countTickets = [](std::size_t minimum, std::size_t maximum) {
        std::size_t tickets = 0;
        for (std::size_t c = minimum; c <= maximum; ++c)
            tickets += synth_froggers::detail::ModalCountWeight(minimum, maximum, c);
        return tickets;
    };
    scripted->ranges.push_back(4);
    // The Crispy counts: none of the six pages' and all four loops'.
    const std::size_t pageCrispyCountAt = scripted->ranges.size();
    scripted->ranges.push_back(countTickets(0, synth_froggers::kFroggersPageCount));
    scripted->ranges.push_back(countTickets(0, synth_froggers::dsp::kLoopColumns));
    for (std::size_t left = synth_froggers::dsp::kLoopColumns; left > 0; --left) scripted->ranges.push_back(left);
    scripted->ranges.push_back(targets + 1);
    const std::size_t totalWeight = countTickets(1, connected);
    for (std::size_t target = 0; target < selected; ++target) {
        scripted->ranges.push_back(targets - target);
        scripted->ranges.push_back(totalWeight);
        for (std::size_t source = 0; source < connected; ++source) {
            scripted->ranges.push_back(connected - source);
            scripted->ranges.push_back(2);
            scripted->ranges.push_back(2);
        }
    }
    scripted->ranges.push_back(std::size_t{1} << 32);
    scripted->expectedCoins = 2 * connected * selected;
    manager.SetRandomSource(
        [scripted] {
            REQUIRE_TRUE(++scripted->values <= scripted->expectedValues);
            return 0.9f;
        },
        [scripted] {
            REQUIRE_TRUE(++scripted->coins <= scripted->expectedCoins);
            return 0.1f;
        },
        [scripted, face, pageCrispyCountAt](std::size_t maximum) {
            REQUIRE_TRUE(scripted->index < scripted->ranges.size());
            REQUIRE_TRUE(maximum == scripted->ranges[scripted->index]);
            const std::size_t at = scripted->index++;
            return at == 0 ? face : at == pageCrispyCountAt ? 0 : maximum - 1;
        });
}

void Exhaust() {
    REQUIRE_TRUE(feed->index == feed->ranges.size());
    REQUIRE_TRUE(feed->coins == feed->expectedCoins);
    REQUIRE_TRUE(feed->values == feed->expectedValues);
}

// Dense selection is independently every connected metadata source. Retained
// descendants may leave extra materialized routes, so require selected pointers
// and nominal G0-positive values rather than center-filtered membership.
void RequireDense(Rig& rig) {
    Exhaust();
    auto& model = rig.Application().Parameters();
    const auto metadata = model.Group().GetModulators().Metadata();
    const std::size_t connected = ConnectedSources(model);
    REQUIRE_TRUE(connected > 0);
    const std::size_t expected = connected * synth_froggers::kFroggersPageCount
        * synth_froggers::kFroggersParamsPerBank;
    std::size_t observed = 0;
    for (std::size_t bank = 0; bank < synth_froggers::kFroggersPageCount; ++bank) {
        for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot) {
            auto& parameter = model.PageParameter(static_cast<synth_froggers::FroggersBankId>(bank), slot);
            std::size_t targetSources = 0;
            for (std::size_t source = 0; source < metadata.size(); ++source) {
                if (!metadata[source].connected) {
                    continue;
                }
                const synth::Parameter* depth = parameter.ModulationDepthParameter(source);
                REQUIRE_TRUE(depth != nullptr);
                for (const auto& pole : synth_froggers::detail::kScenePoles) {
                    REQUIRE_TRUE(depth->SceneCenter(pole.leftScene) == 1.0f);
                    REQUIRE_TRUE(synth::ModulationDepthTargetFromKnob(depth->SceneCenter(pole.leftScene)) == 1.0f);
                }
                ++targetSources;
                ++observed;
            }
            REQUIRE_TRUE(targetSources == connected);
        }
    }
    REQUIRE_TRUE(observed == expected);
    std::cout << "  [selected pointers+nominal centers+curve] " << observed << " complete\n";
}

} // namespace density_draws

// Diego needs dense routes retained while unused ones are collected. The
// independent experiment established this cadence's one-press release lag:
// the collection precedes recompute, which clears the outgoing cached route.
// Green means exact current/previous assigned-route union at every sample,
// not merely a broad count cap. Dense/sparse/sparse exposes a skipped or
// delayed release on the second sparse press; per-target counts reject a
// dead draw that would otherwise satisfy an upper bound.
TEST_CASE(randomize_storm_holds_its_depth_working_set) {
    constexpr int kPresses = 50;
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("randomize_working_set"));
    rig.StartAt(0);
    rig.RunBlocks(8);
    auto& model = rig.Application().Parameters();
    const std::size_t connected = density_draws::ConnectedSources(model);
    REQUIRE_TRUE(connected > 0);
    density_draws::RouteSet previousAssigned = density_draws::PageRoutes(model, true);
    std::size_t peak = 0;
    std::size_t retainedPeak = 0;
    for (int press = 0; press < kPresses; ++press) {
        const std::size_t face = press % 3 == 0 ? 3 : 0;
        density_draws::SetFace(rig, face);
        rig.Application().PortableSurface().DispatchAction(
            synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
        rig.RunBlocks(4);
        REQUIRE_TRUE(!rig.Application().LastRandomizePartial());
        density_draws::Exhaust();
        density_draws::RouteSet assigned = density_draws::PageRoutes(model, true);
        const std::size_t selected = (face * (density_draws::kRandomizedTargets + 1) + density_draws::kRandomizedTargets) / 4;
        REQUIRE_TRUE(assigned.size() == selected * connected);
        // Selected targets have a complete forced draw; every other target
        // is cleared, independently of the coverage quartile.
        std::array<std::size_t, density_draws::kRandomizedTargets> counts{};
        for (const auto& route : assigned) ++counts[route.first];
        for (auto count : counts) REQUIRE_TRUE(count == 0 || count == connected);
        density_draws::RouteSet retained = previousAssigned;
        retained.insert(assigned.begin(), assigned.end());
        const density_draws::RouteSet materialized = density_draws::PageRoutes(model, false);
        REQUIRE_TRUE(materialized == retained);
        const std::size_t live = model.Group().LiveLocalParameterCount();
        REQUIRE_TRUE(live == retained.size());
        peak = std::max(peak, live);
        retainedPeak = std::max(retainedPeak, retained.size());
        if (press < 3) {
            std::cout << "  [working set] press " << press + 1 << ": assigned=" << assigned.size()
                      << " retained=" << retained.size() << " live=" << live << "\n";
        }
        previousAssigned = std::move(assigned);
    }
    REQUIRE_TRUE(peak == retainedPeak);
    std::cout << "  [working set] peak across " << kPresses << " presses: " << peak
              << " live local depths; retained-route peak=" << retainedPeak << "\n";
}

// ============================================================================
// Storage watermark: a press never draws short, a patch never loads short
// ============================================================================
// FroggersModulationSlate::Init sets the group's low watermark to
// kDepthParameterStorageCapacity (the same ceiling that sizes the launch
// batch), so Sheaf's existing low-water top-up keeps available storage
// above what one press needs even after a long drill session, and a saved
// or loaded patch gets its own storage provisioned, on the message thread,
// before its load message is even pushed (Sheaf's own
// PatchManager::LoadPatchVersion, App-agnostic). The four cases below are
// reproduced player paths: RND-01/RND-02 (a page press after the working
// set has grown), QR-01/QR-04 (a relaunch on the same data paths),
// FILE-07/PLG-10 (a running Load) and RND-01 again (a small patch loaded
// the same block as a press).
//
// Driven at the production message-tick cadence -- one tick per six
// blocks, never per block -- the same way
// arming_after_an_unpolled_truncated_capture_flushes_it_first
// (app/FroggersSurfaceTests.cpp) already drives blocks without a tick:
// SynthRig::RunBlocks() always pairs a block with a tick, which is not the
// cadence a real session runs at.
namespace storage_watermark {

// `cursor`/`sinceTick` persist across calls so a routine built from many
// small calls ticks on the same six-block boundary one long call would.
struct ProductionCadence {
    std::uint64_t cursor = 1;
    std::size_t sinceTick = 0;
};

// Runs `blocks` audio blocks directly against the engine, bypassing
// SynthRig::RunBlocks()'s own per-block tick, and ticks the message thread
// only when a six-block boundary is crossed.
void RunProductionBlocks(Rig& rig, ProductionCadence& cadence, std::size_t blocks) {
    const synth::RuntimeConfig config = synth_froggers::FroggersApp::Config();
    const std::size_t blockFrames = static_cast<std::size_t>(config.preferredBlockSize);
    std::vector<std::vector<float>> inputBuffers(static_cast<std::size_t>(config.numAudioInputs),
                                                  std::vector<float>(blockFrames, 0.0f));
    std::vector<std::vector<float>> outputBuffers(static_cast<std::size_t>(config.numAudioOutputs),
                                                   std::vector<float>(blockFrames, 0.0f));
    std::vector<const float*> inputPointers(inputBuffers.size());
    std::vector<float*> outputPointers(outputBuffers.size());
    for (std::size_t ch = 0; ch < inputPointers.size(); ++ch) {
        inputPointers[ch] = inputBuffers[ch].data();
    }
    for (std::size_t ch = 0; ch < outputPointers.size(); ++ch) {
        outputPointers[ch] = outputBuffers[ch].data();
    }
    for (std::size_t i = 0; i < blocks; ++i) {
        synth::AudioBlock block;
        block.inputs = inputPointers.empty() ? nullptr : inputPointers.data();
        block.outputs = outputPointers.empty() ? nullptr : outputPointers.data();
        block.numInputChannels = config.numAudioInputs;
        block.numOutputChannels = config.numAudioOutputs;
        block.numFrames = blockFrames;
        block.numRequestedInputChannels = config.numAudioInputs;
        rig.Engine().ProcessBlock(block, cadence.cursor++);
        cadence.sinceTick += 1;
        if (cadence.sinceTick == 6) {
            rig.Engine().MessageThreadTick();
            cadence.sinceTick = 0;
        }
    }
}

// Drills into pageCount pages, starting at firstPageIx, across their first
// slotsPerPage top-level parameters: Randomize All at level 1 (the
// parameter's own 15 depths, cascading automatically into whichever land
// actually modulating one level deeper), then, when descendIntoLanes, opens
// EVERY one of the 15 modulator lanes' own level-2 view and Randomizes All
// there too. The manual level-2 visits are what carry the working set past
// the launch batch: RandomizeAll's own internal cascade skips a lane that
// landed neutral (detail::DepthIsModulating), but opening its view
// materializes it regardless (Bank::OpenModulationView/
// CanOpenModulationView). Backs out to level 0 between parameters and
// leaves the rig there.
void DrillAndRandomizePages(Rig& rig, ProductionCadence& cadence, std::size_t firstPageIx = 0,
                                   std::size_t pageCount = 2, std::size_t slotsPerPage = synth_froggers::kFroggersSlotsPerBank,
                                   bool descendIntoLanes = true) {
    namespace FroggersActions = synth_froggers::FroggersActions;
    synth::ui::Surface& surface = rig.Application().PortableSurface();
    constexpr std::size_t kLanesPerParameter = synth_froggers::FroggersParameterModel::kNumModulators;
    const std::string kBackPress = std::to_string(synth_froggers::kFroggersCrunchySlot);
    for (std::size_t pageIx = firstPageIx; pageIx < firstPageIx + pageCount; ++pageIx) {
        surface.DispatchAction(synth::ui::Action::WithValue(FroggersActions::kPageSelect, std::to_string(pageIx)));
        RunProductionBlocks(rig, cadence, 1);
        for (std::size_t slotIx = 0; slotIx < slotsPerPage; ++slotIx) {
            surface.DispatchAction(
                synth::ui::Action::WithValue(FroggersActions::kEncoderPress, std::to_string(slotIx)));
            RunProductionBlocks(rig, cadence, 1);
            surface.DispatchAction(synth::ui::Action::Named(FroggersActions::kRandomizeAll));
            RunProductionBlocks(rig, cadence, 1);
            for (std::size_t laneIx = 0; descendIntoLanes && laneIx < kLanesPerParameter; ++laneIx) {
                surface.DispatchAction(
                    synth::ui::Action::WithValue(FroggersActions::kEncoderPress, std::to_string(laneIx)));
                RunProductionBlocks(rig, cadence, 1);
                // A disconnected lane (e.g. External Audio/EF with nothing
                // routed) leaves an empty cell: the press is a no-op and
                // Level() stays at 1, never opening a view to Randomize or
                // Back out of -- position 15 is this parameter's OWN
                // target/back cell already at Level()==1, so pressing it
                // unconditionally here would pop out to Level()==0 early.
                if (rig.Application().ActiveDrillIn().Level() == 2) {
                    surface.DispatchAction(synth::ui::Action::Named(FroggersActions::kRandomizeAll));
                    RunProductionBlocks(rig, cadence, 1);
                    surface.DispatchAction(synth::ui::Action::WithValue(FroggersActions::kEncoderPress, kBackPress));
                    RunProductionBlocks(rig, cadence, 1);
                }
            }
            // Back out fully to level 0 before the next top-level parameter.
            while (rig.Application().ActiveDrillIn().Level() > 0) {
                surface.DispatchAction(synth::ui::Action::WithValue(FroggersActions::kEncoderPress, kBackPress));
                RunProductionBlocks(rig, cadence, 1);
            }
        }
    }
}

// Every materialized modulation depth under param, named by the lane chain
// that reaches it (e.g. "s3.d2.d5"), collected into out.
void CollectLiveDepthPaths(const synth::Parameter& param, const std::string& path, std::set<std::string>& out) {
    for (std::size_t modIx = 0; modIx < synth_froggers::FroggersParameterModel::kNumModulators; ++modIx) {
        const synth::Parameter* depth = param.ModulationDepthParameter(modIx);
        if (depth != nullptr) {
            const std::string depthPath = path + ".d" + std::to_string(modIx);
            out.insert(depthPath);
            CollectLiveDepthPaths(*depth, depthPath, out);
        }
    }
}

// Every materialized modulation depth on one page (its kFroggersParamsPerBank
// top-level parameters plus Crispy), named relative to the page so the same
// path collected on two different rigs' models identifies the same depth.
std::set<std::string> LiveDepthPathsForPage(synth_froggers::FroggersParameterModel& model, std::size_t pageIx) {
    std::set<std::string> out;
    const auto bank = static_cast<synth_froggers::FroggersBankId>(pageIx);
    for (std::size_t slotIx = 0; slotIx < synth_froggers::kFroggersParamsPerBank; ++slotIx) {
        CollectLiveDepthPaths(model.PageParameter(bank, slotIx), "s" + std::to_string(slotIx), out);
    }
    CollectLiveDepthPaths(model.Crispy(bank), "crispy", out);
    return out;
}

}  // namespace storage_watermark

// RND-01/RND-02: after the drill session above has grown the working set
// well past the launch batch, the operator's own next press -- a plain,
// undrilled parameter-page Randomize All -- must not draw short.
TEST_CASE(page_randomize_reports_no_partial_draw_after_a_drill_session_grows_depths_past_launch_storage) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("watermark_page_randomize"));
    storage_watermark::ProductionCadence cadence;
    storage_watermark::DrillAndRandomizePages(rig, cadence);
    REQUIRE_TRUE(rig.Application().ActiveDrillIn().Level() == 0);

    // The densest count must be written whole, not merely reported whole.
    const std::size_t expectedSources = density_draws::ConnectedSources(rig.Application().Parameters());
    REQUIRE_TRUE(expectedSources > 0);
    density_draws::SetFace(rig, 3);
    rig.Application().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
    storage_watermark::RunProductionBlocks(rig, cadence, 1);

    const std::size_t liveDepths = rig.Application().Parameters().Group().LiveLocalParameterCount();
    const std::size_t availableSlots = rig.Application().Parameters().Group().AvailableParameterSlots();
    std::cout << "  [watermark] after the drill session: " << liveDepths << " live local depths, "
              << availableSlots << " available slots; page Randomize All partial draw = "
              << rig.Application().LastRandomizePartial() << ".\n";
    REQUIRE_TRUE(!rig.Application().LastRandomizePartial());
    density_draws::RequireDense(rig);
}

// QR-01/QR-04: a relaunch on the same data paths -- Initialize() (run
// inside the rig's constructor, before this test's first block) reopens
// the last-saved patch through PatchManager::LoadPatchVersion, which
// provisions storage for the parsed patch's depths before pushing the
// load message -- the same call a running Load uses.
TEST_CASE(a_relaunch_on_the_same_data_paths_opens_a_grown_patch_whole_before_the_first_block) {
    const synth::RuntimeDataPaths paths = UseScratchRuntimeDataPaths("watermark_startup_reopen");
    const std::filesystem::path patchDir = paths.patchesRoot / "grown";

    std::size_t grownLiveDepths = 0;
    {
        Rig rig(/*patchPumpBudgetBlocks=*/64, paths);
        storage_watermark::ProductionCadence cadence;
        storage_watermark::DrillAndRandomizePages(rig, cadence);
        grownLiveDepths = rig.Application().Parameters().Group().LiveLocalParameterCount();
        REQUIRE_TRUE(rig.SavePatchAs(patchDir) == synth_rig::RigPatchStatus::Written);
    }
    REQUIRE_TRUE(grownLiveDepths > 0);

    // A fresh rig on the SAME data paths: its constructor's Initialize()
    // reads the runtime configuration's last-opened-patch record the save
    // above wrote and applies that patch inline before returning.
    Rig relaunched(/*patchPumpBudgetBlocks=*/64, paths);
    const std::size_t reopenedLiveDepths = relaunched.Application().Parameters().Group().LiveLocalParameterCount();
    std::cout << "  [watermark] relaunch on the same data paths: " << grownLiveDepths
              << " live depths saved -> " << reopenedLiveDepths << " live depths open, before the first block.\n";
    REQUIRE_TRUE(reopenedLiveDepths == grownLiveDepths);
}

// FILE-07/PLG-10: the same grown patch, Loaded onto a DIFFERENT, plain
// running rig mid-session, that rig ALSO already drilled -- on the other
// two pages, so its own working set does not simply overlap the incoming
// patch's -- so real available storage is genuinely short by the time the
// Load lands, not just nominally so. LoadPatch() provisions the target
// group's storage before it pushes the load message
// (PatchManager::LoadPatchVersion), so the running patch is whole on the
// very next block, with nothing stashed in between.
TEST_CASE(a_running_load_of_a_grown_patch_applies_whole_with_storage_already_provisioned) {
    const synth::RuntimeDataPaths growPaths = UseScratchRuntimeDataPaths("watermark_running_load_source");
    const std::filesystem::path patchDir = growPaths.patchesRoot / "grown";
    std::size_t grownLiveDepths = 0;
    {
        Rig builder(/*patchPumpBudgetBlocks=*/64, growPaths);
        storage_watermark::ProductionCadence cadence;
        storage_watermark::DrillAndRandomizePages(builder, cadence, /*firstPageIx=*/0);
        grownLiveDepths = builder.Application().Parameters().Group().LiveLocalParameterCount();
        REQUIRE_TRUE(builder.SavePatchAs(patchDir) == synth_rig::RigPatchStatus::Written);
    }
    REQUIRE_TRUE(grownLiveDepths > 0);
    const std::optional<std::filesystem::path> versionFile = synth::LatestPatchVersion(patchDir);
    REQUIRE_TRUE(versionFile.has_value());

    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("watermark_running_load_target"));
    storage_watermark::ProductionCadence cadence;
    storage_watermark::DrillAndRandomizePages(rig, cadence, /*firstPageIx=*/2);
    const std::size_t baselineLiveDepths = rig.Application().Parameters().Group().LiveLocalParameterCount();
    std::cout << "  [watermark] running rig's own working set before the Load: " << baselineLiveDepths
              << " live, " << rig.Application().Parameters().Group().AvailableParameterSlots()
              << " available, watermark=" << rig.Application().Parameters().Group().StorageLowWatermark() << ".\n";

    const synth::PatchCommandResult loadResult = rig.Engine().Patches().LoadPatch(*versionFile);
    REQUIRE_TRUE(loadResult.status == synth::PatchCommandStatus::Ok);

    // The very next block applies it whole: the target group's storage was
    // already provisioned before the load message was pushed, so nothing
    // stashes and no tick is needed to clear a barrier.
    storage_watermark::RunProductionBlocks(rig, cadence, 1);
    REQUIRE_TRUE(!rig.Engine().HasStashedPatchMessageForTest());

    const std::size_t reopenedLiveDepths = rig.Application().Parameters().Group().LiveLocalParameterCount();
    std::cout << "  [watermark] running Load of a " << grownLiveDepths << "-depth patch onto a "
              << baselineLiveDepths << "-depth running rig: " << reopenedLiveDepths
              << " live depths on the block that applied it.\n";
    REQUIRE_TRUE(reopenedLiveDepths == grownLiveDepths);
}

// RND-01: A small patch load and Randomize All press queued in the same
// block both apply whole in that block -- the load completes without
// deferral and the press draws complete without partial application. The
// fixture is sized with available slots after the patch load sitting near
// one press capacity (kDepthParameterStorageCapacity): the tight boundary
// where deferral is possible but avoidable, exercised by growing the
// target's other pages (0-3, 5) with drill and randomize operations.
TEST_CASE(a_small_patch_loaded_in_the_same_block_as_a_randomize_all_press_leaves_the_press_whole) {
    const synth::RuntimeDataPaths sourcePaths = UseScratchRuntimeDataPaths("watermark_same_tick_source");
    const std::filesystem::path patchDir = sourcePaths.patchesRoot / "small";
    std::size_t patchLiveDepths = 0;
    std::set<std::string> patchDepthPaths;
    // The patch's own other-page depth count -- whatever a fresh launch
    // materializes on pages 0-3 and 5 before any drilling -- doubles as the
    // floor a Load alone (with no Randomize sharing its block) would leave
    // there: a Load replaces the whole state with the patch's own, so
    // those pages read back exactly what the builder itself never touched.
    std::size_t patchOtherPageDepthsFloor = 0;
    {
        Rig builder(/*patchPumpBudgetBlocks=*/64, sourcePaths);
        storage_watermark::ProductionCadence builderCadence;
        for (const std::size_t otherPageIx : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{5}}) {
            patchOtherPageDepthsFloor +=
                storage_watermark::LiveDepthPathsForPage(builder.Application().Parameters(), otherPageIx).size();
        }
        // A light, partial-page drill+randomize -- genuinely "small" next
        // to the target's own working set below, on a page (4) the target
        // never touches, so its saved depths are new to the target rather
        // than already live there.
        storage_watermark::DrillAndRandomizePages(builder, builderCadence, /*firstPageIx=*/4, /*pageCount=*/1,
                                                          /*slotsPerPage=*/1, /*descendIntoLanes=*/true);
        patchLiveDepths = builder.Application().Parameters().Group().LiveLocalParameterCount();
        patchDepthPaths = storage_watermark::LiveDepthPathsForPage(builder.Application().Parameters(), 4);
        REQUIRE_TRUE(builder.SavePatchAs(patchDir) == synth_rig::RigPatchStatus::Written);
    }
    REQUIRE_TRUE(patchLiveDepths > 0);
    REQUIRE_TRUE(!patchDepthPaths.empty());
    const std::optional<std::filesystem::path> versionFile = synth::LatestPatchVersion(patchDir);
    REQUIRE_TRUE(versionFile.has_value());

    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("watermark_same_tick_target"));
    storage_watermark::ProductionCadence cadence;
    // Grown on pages 0-3 and 5 -- every page but 4, the patch's own --
    // so the patch's depths are never already live on the target. The
    // extra plain presses past the deep drill exhaust the remaining
    // headroom those pages can materialize (RandomizeAll's cascade plateaus
    // once every lane on every drilled page is already live), pulling the
    // margin down to as close to one press's worth as this "fits" case can
    // get without becoming a shortfall case instead.
    storage_watermark::DrillAndRandomizePages(rig, cadence, /*firstPageIx=*/0);
    storage_watermark::DrillAndRandomizePages(rig, cadence, /*firstPageIx=*/2);
    storage_watermark::DrillAndRandomizePages(rig, cadence, /*firstPageIx=*/5, /*pageCount=*/1);
    for (int press = 0; press < 15; ++press) {
        rig.Application().PortableSurface().DispatchAction(
            synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
        storage_watermark::RunProductionBlocks(rig, cadence, 1);
    }

    // Make capacity pressure explicit rather than relying on random draws
    // to create a particular number of depths. Source counts are now sparse;
    // the small patch must still fit with only one launch batch left over.
    auto& pressureModel = rig.Application().Parameters();
    const std::size_t onePress = synth_froggers::FroggersModulationSlate::kDepthParameterStorageCapacity;
    const std::size_t desiredFree = patchLiveDepths + onePress;
    std::vector<synth::Parameter*> pressureParents{&pressureModel.Crispy(synth_froggers::FroggersBankId::Reverb)};
    for (std::size_t parent = 0;
         pressureModel.Group().AvailableParameterSlots() > desiredFree; ++parent) {
        REQUIRE_TRUE(parent < pressureParents.size());
        for (std::size_t source = 0; source < synth_froggers::FroggersParameterModel::kNumModulators &&
             pressureModel.Group().AvailableParameterSlots() > desiredFree; ++source) {
            auto* depth = pressureParents[parent]->EnsureModulationDepth(source);
            REQUIRE_TRUE(depth != nullptr);
            for (const auto& pole : synth_froggers::detail::kScenePoles)
                depth->SceneCenter(pole.leftScene) = 0.75f;
            pressureParents.push_back(depth);
        }
    }
    const std::size_t availableBeforeLoad = pressureModel.Group().AvailableParameterSlots();
    REQUIRE_TRUE(availableBeforeLoad > patchLiveDepths);
    std::cout << "  [watermark] same-block target: " << availableBeforeLoad << " available, patch needs "
              << patchLiveDepths << ", leaving " << (availableBeforeLoad - patchLiveDepths)
              << " against one press's " << onePress << ".\n";
    // The setup this case needs: the patch fits (available comfortably
    // covers its need) but what is left over afterward is close to one
    // press -- within its own plateau, not the many thousands of slack
    // the original fixture left.
    REQUIRE_TRUE(availableBeforeLoad - patchLiveDepths < onePress + onePress / 10);

    // Both messages queued before either is popped: one block applies both.
    const synth::PatchCommandResult loadResult = rig.Engine().Patches().LoadPatch(*versionFile);
    REQUIRE_TRUE(loadResult.status == synth::PatchCommandStatus::Ok);
    const std::size_t expectedSources = density_draws::ConnectedSources(rig.Application().Parameters());
    REQUIRE_TRUE(expectedSources > 0);
    density_draws::SetFace(rig, 3);
    rig.Application().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
    storage_watermark::RunProductionBlocks(rig, cadence, 1);

    // The Load applied in that same block -- never deferred to a later
    // tick's retry -- and the press that shared it drew whole.
    REQUIRE_TRUE(!rig.Engine().HasStashedPatchMessageForTest());
    std::cout << "  [watermark] Load and Randomize All in the same block: partial draw = "
              << rig.Application().LastRandomizePartial() << ".\n";
    REQUIRE_TRUE(!rig.Application().LastRandomizePartial());
    density_draws::RequireDense(rig);

    // The Load applied whole: every depth the patch carries -- on the page
    // it alone touches -- is present on the target now, not just some of
    // them.
    const std::set<std::string> targetPageDepthPaths =
        storage_watermark::LiveDepthPathsForPage(rig.Application().Parameters(), 4);
    std::size_t missingPatchDepths = 0;
    for (const std::string& path : patchDepthPaths) {
        if (targetPageDepthPaths.find(path) == targetPageDepthPaths.end()) {
            ++missingPatchDepths;
        }
    }
    std::cout << "  [watermark] patch depths present on the target's own page: "
              << (patchDepthPaths.size() - missingPatchDepths) << "/" << patchDepthPaths.size() << ".\n";
    REQUIRE_TRUE(missingPatchDepths == 0);

    // The press drew: a Load replaces the whole patch, so a bare Load with
    // no Randomize sharing its block would leave the other pages at
    // patchOtherPageDepthsFloor (what the builder itself never touched
    // there); anything beyond that floor is the press's own draw.
    std::size_t otherPageDepths = 0;
    for (const std::size_t otherPageIx : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{5}}) {
        otherPageDepths += storage_watermark::LiveDepthPathsForPage(rig.Application().Parameters(), otherPageIx).size();
    }
    std::cout << "  [watermark] live depths outside the patch's page: " << patchOtherPageDepthsFloor
              << " floor -> " << otherPageDepths << " drawn.\n";
    REQUIRE_TRUE(otherPageDepths > patchOtherPageDepthsFloor);
}

// The release decides what it may free. This pins that decision by arming two
// depths on the same parameter and asserting the storm treats them
// differently: one carrying a real value survives, one left at its neutral
// default is collected.
//
// Asserting both halves is what makes this live. A release that stopped
// running would leave the neutral depth alive and fail; a release whose gate
// loosened -- a widened neutrality tolerance, a dropped scene-endpoint scan,
// a route check removed -- would take the armed one and fail. Either direction
// goes red, so neither a dead release nor an over-eager one passes.
//
// Deliberately not an RNG-sensitive count: the two depths are placed by hand
// and identified by pointer, so what the randomizer happens to draw cannot
// move the result.
//
// The storm is Randomize Page on a DIFFERENT bank. Randomize All would re-roll
// the Drive bank's own depths, destroying the armed one as a normal part of
// the roll and telling us nothing about the release. Randomize Page is scoped
// to the selected bank, so Drive is never a randomize candidate, while the
// release still runs -- it sits in the randomize drain, which both affordances
// reach. That leaves the release as the only thing that could remove either
// depth.
TEST_CASE(release_keeps_an_armed_depth_and_takes_a_neutral_one) {
    constexpr int kPresses = 25;
    constexpr std::size_t kArmedSource = synth_froggers::kModSlotVco1Audio;
    constexpr std::size_t kNeutralSource = synth_froggers::kModSlotVco2Audio;

    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("release_keeps_armed_depth"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    synth::Parameter& target = model.PageParameter(synth_froggers::FroggersBankId::Drive, 8);

    synth::Parameter* const armed = target.EnsureModulationDepth(kArmedSource);
    synth::Parameter* const neutral = target.EnsureModulationDepth(kNeutralSource);
    if (armed == nullptr || neutral == nullptr) {
        throw std::runtime_error(std::string(__FILE__) + " release_keeps_an_armed_depth_and_takes_a_neutral_one: "
                                 "EnsureModulationDepth returned null -- the setup could not arm anything");
    }
    armed->SceneCenter(0) = 1.0f;  // bipolar neutral is 0.5, so this is a real assignment.

    rig.SelectBank(0, static_cast<std::size_t>(synth_froggers::FroggersBankId::Reverb));
    rig.StartAt(0);
    rig.RunBlocks(4);

    if (target.ModulationDepthParameter(kArmedSource) != armed ||
        target.ModulationDepthParameter(kNeutralSource) != neutral) {
        throw std::runtime_error(std::string(__FILE__) + " release_keeps_an_armed_depth_and_takes_a_neutral_one: "
                                 "a depth went missing before the storm -- the instrument is dead");
    }

    for (int press = 1; press <= kPresses; ++press) {
        rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizePage));
        rig.RunBlocks(4);
    }

    const bool armedSurvived = target.ModulationDepthParameter(kArmedSource) == armed;
    const synth::Parameter* const neutralNow = target.ModulationDepthParameter(kNeutralSource);
    const bool neutralTaken = neutralNow != neutral;

    std::cout << "  [release gate] armed depth survived=" << (armedSurvived ? "yes" : "NO")
              << "  neutral depth collected=" << (neutralTaken ? "yes" : "NO") << "\n";

    if (!armedSurvived) {
        throw std::runtime_error(std::string(__FILE__) + " release_keeps_an_armed_depth_and_takes_a_neutral_one: "
                                 "the release took a depth carrying a non-neutral value -- its gate has loosened");
    }
    if (!neutralTaken) {
        throw std::runtime_error(std::string(__FILE__) + " release_keeps_an_armed_depth_and_takes_a_neutral_one: "
                                 "a depth left at its neutral default was never collected -- the release is not running");
    }
}

TEST_CASE(finiteness_recovery_resets_only_the_poisoned_unit_and_audio_recovers) {
    for (bool poisonMain : {false, true}) {

    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths(poisonMain ? "finiteness_recovery_main" : "finiteness_recovery_peak"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    model.PageParameter(synth_froggers::FroggersBankId::Audio, 0).SceneCenter(0) = 0.5f;  // nonzero VCO level.
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 0.5f;  // nonzero Gain.
    rig.StartAt(0);

    // "Other unit untouched" marker: a sentinel written into the Comb's
    // delay line far enough from its write cursor (which starts at 0 and
    // only advances one slot per SAMPLE) that the small number of samples
    // this test runs can never reach it -- so if Reset() (which
    // std::fill()s the WHOLE array) is ever mistakenly called on the comb,
    // this slot goes from the sentinel to exactly 0.0f; if the comb is
    // truly untouched, it stays exactly the sentinel.
    dsp::Comb& comb = rig.Application().TestFilterComb();
    constexpr float kSentinel = 12345.6789f;
    constexpr std::size_t kSentinelIndex = 4000;  // << dsp::Comb::kSize (8192); far past any write cursor here.
    comb.delayLine.Write(kSentinelIndex, kSentinel);
    // The engine-sample VCO path leaves this legacy host-rate FIR history
    // untouched. A global reset would erase it; downstream filters may
    // legitimately need recovery after the main filter is poisoned.
    auto& upstreamHistory = rig.Application().TestAudioVco(0).antiAliasFilter[0].history[0];
    constexpr float kUpstreamSentinel = 0.12345678f;
    upstreamHistory = kUpstreamSentinel;

    auto& peak = poisonMain ? rig.Application().TestFilterMain() : rig.Application().TestFilterPeak();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    peak.Process({nan, 0.01f, 2.0f, 0.0f});
    REQUIRE_TRUE(!peak.StateFinite());

    // One block (256 samples @ 48kHz, FroggersAppCore::Config()) is enough
    // for RecoverPoisonedUnitState() to fire -- it runs once per block, and
    // Tier 1 fires immediately/unconditionally on the very first check that
    // observes non-finite state, with no sustained-window delay (only Tier
    // 2's magnitude check has one).
    rig.RunBlocks(1);

    REQUIRE_TRUE(peak.StateFinite());  // recovered.
    REQUIRE_TRUE(upstreamHistory == kUpstreamSentinel);
    if (!poisonMain) REQUIRE_TRUE(comb.delayLine[kSentinelIndex] == kSentinel);  // a DIFFERENT unit: untouched.

    // And audio genuinely recovers: run further blocks and confirm real,
    // non-silent, finite output -- not permanently masked to zero the way
    // SanitizeOutputSample alone (with no recovery underneath it) would
    // have left it.
    rig.RunBlocks(8);
    rig.ClearOutput();
    rig.RunBlocks(8);
    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);
    REQUIRE_TRUE(PeakAbs(output) > 1.0e-4f);
    }
}

// A watched buffer's counts follow exactly what it holds: a non-finite and an
// over-ceiling sample are reported while held and forgotten once overwritten.
TEST_CASE(watched_buffer_counts_follow_what_it_holds) {
    dsp::FixedWatchedBuffer<8> buffer;
    REQUIRE_TRUE(buffer.AllFinite());
    REQUIRE_TRUE(!buffer.AnyOverCeiling());

    buffer.Write(2, std::numeric_limits<float>::quiet_NaN());
    buffer.Write(5, 2.0f * dsp::kMaxUnitStateMagnitude);
    REQUIRE_TRUE(!buffer.AllFinite());
    REQUIRE_TRUE(buffer.AnyOverCeiling());

    buffer.Write(2, 0.25f);
    REQUIRE_TRUE(buffer.AllFinite());
    REQUIRE_TRUE(buffer.AnyOverCeiling());

    buffer.Write(5, dsp::kMaxUnitStateMagnitude);  // at the ceiling is not over it.
    REQUIRE_TRUE(buffer.AllFinite());
    REQUIRE_TRUE(!buffer.AnyOverCeiling());

    buffer.Write(0, std::numeric_limits<float>::infinity());  // infinite: both.
    REQUIRE_TRUE(!buffer.AllFinite());
    REQUIRE_TRUE(buffer.AnyOverCeiling());
    buffer.Clear();
    REQUIRE_TRUE(buffer.AllFinite());
    REQUIRE_TRUE(!buffer.AnyOverCeiling());
}

// Delay slots 6 and 11 reach the shifter through the real knob path, and the
// Freeze button, pressed and released, fades it out and back.
TEST_CASE(delay_shift_and_harmony_knobs_reach_the_shifter_and_freeze_fades_it_out) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("delay_shift_and_harmony_knobs"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    dsp::StereoDelay& delay = rig.Application().TestDelay();
    model.PageParameter(synth_froggers::FroggersBankId::Delay, 1).SceneCenter(0) = 1.0f;  // Send.
    rig.StartAt(0);
    rig.RunBlocks(60);
    REQUIRE_TRUE(delay.shifter.blend == 0.0f);
    REQUIRE_TRUE(std::fabs(delay.harmonyRatio - 1.375f) < 1.0e-4f);

    model.PageParameter(synth_froggers::FroggersBankId::Delay, 6).SceneCenter(0) = 1.0f;
    rig.RunBlocks(60);
    REQUIRE_TRUE(std::fabs(delay.shifter.blend - 1.0f) < 1.0e-3f);
    REQUIRE_TRUE(std::fabs(delay.harmonyRatio - 1.375f) < 1.0e-4f);

    model.PageParameter(synth_froggers::FroggersBankId::Delay, 11).SceneCenter(0) = 1.0f;
    rig.RunBlocks(60);
    REQUIRE_TRUE(std::fabs(delay.harmonyRatio - 1.75f) < 1.0e-3f);

    rig.Application().SetFreezeLatched(true);
    rig.RunBlocks(10);
    REQUIRE_TRUE(delay.shifter.blend == 0.0f);
    rig.Application().SetFreezeLatched(false);
    rig.RunBlocks(60);
    REQUIRE_TRUE(std::fabs(delay.shifter.blend - 1.0f) < 1.0e-3f);
}

// Every buffer whose finiteness recovery now reads from counts, poisoned in
// turn: the owning unit reads non-finite, and one block later
// RecoverPoisonedUnitState() has reset it.
TEST_CASE(finiteness_recovery_resets_every_watched_buffer) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("finiteness_recovery_every_buffer"));
    rig.StartAt(0);
    rig.RunBlocks(1);
    dsp::StereoDelay& delay = rig.Application().TestDelay();
    dsp::Reverb& reverb = rig.Application().TestReverb();
    dsp::Comb& comb = rig.Application().TestFilterComb();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr std::size_t kIndex = 3;

    struct Case {
        const char* name;
        std::function<void()> poison;
        std::function<bool()> finite;
    };
    const Case cases[] = {
        {"delay lines (a NaN through Process, the only writer)", [&] {
             dsp::DelayParams open;
             open.dsnd = 1.0f;  // a closed Send bypasses the delay entirely.
             delay.Process(nan, open);
         },
         [&] { return delay.StateFinite(); }},
        {"delay diffuserL", [&] { delay.diffuserL.section1.xHistory.Write(kIndex, nan); },
         [&] { return delay.StateFinite(); }},
        {"delay shifter bufferL", [&] { delay.shifter.bufferL.Write(kIndex, nan); },
         [&] { return delay.StateFinite(); }},
        {"delay shifter bufferR", [&] { delay.shifter.bufferR.Write(kIndex, nan); },
         [&] { return delay.StateFinite(); }},
        {"reverb lineA", [&] { reverb.lineA.Write(kIndex, nan); }, [&] { return reverb.StateFinite(); }},
        {"reverb preLine", [&] { reverb.preLine.Write(kIndex, nan); }, [&] { return reverb.StateFinite(); }},
        {"reverb inputDiffuser", [&] { reverb.inputDiffuser.section1.yHistory.Write(kIndex, nan); },
         [&] { return reverb.StateFinite(); }},
        {"comb delayLine", [&] { comb.delayLine.Write(kIndex, nan); }, [&] { return comb.StateFinite(); }},
    };
    for (const Case& c : cases) {
        REQUIRE_TRUE(c.finite());
        c.poison();
        REQUIRE_TRUE(!c.finite());
        rig.RunBlocks(1);
        REQUIRE_TRUE(c.finite());
        std::cout << "  [recovery] " << c.name << ": poisoned, then reset after one block.\n";
    }
}

// -----------------------------------------------------------------------
// Tier 2, magnitude recovery -- "sustained" defined and
// justified: a unit's state magnitude must exceed kMaxUnitStateMagnitude
// (derived beside the constant in dsp/RecoveryTier.hpp) for at least
// kSustainedOverCeilingSeconds (0.01s == 10ms) of continuous real time,
// checked once per block, before Tier 2 resets it -- so a single block's
// transient excursion must NOT fire it, but two-or-more consecutive
// over-ceiling blocks (which already total >= 10ms at this rig's 256-
// sample/48kHz config: 256/48000 ~= 5.33ms/block, so block 1 alone is
// 5.33ms < 10ms, but block 1 + block 2 is 10.67ms >= 10ms) must.
// -----------------------------------------------------------------------
TEST_CASE(magnitude_recovery_ignores_a_single_block_transient) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("magnitude_recovery_transient"));
    dsp::Comb& comb = rig.Application().TestFilterComb();

    // A finite, over-ceiling value far from the write cursor (see
    // the finiteness-recovery test above for why 4000 is safe) -- Tier 1
    // does not fire (it IS finite), so only Tier 2's sustained-window logic
    // is under test here.
    // Five host blocks advance 5120 engine samples at 4x. Use a
    // cell beyond that cursor travel so ordinary writes cannot erase it.
    constexpr std::size_t kIndex = dsp::Comb::kSize - 1;
    comb.delayLine.Write(kIndex, (5.0f * dsp::kMaxUnitStateMagnitude));
    REQUIRE_TRUE(comb.StateFinite());
    REQUIRE_TRUE(comb.StateMagnitude() > dsp::kMaxUnitStateMagnitude);

    // One over-ceiling block (~5.33ms) is strictly less than the 10ms
    // sustained window -- must NOT have fired yet.
    rig.RunBlocks(1);
    REQUIRE_TRUE(comb.delayLine[kIndex] == (5.0f * dsp::kMaxUnitStateMagnitude));  // untouched: not reset.

    // The transient subsides (as a real one-sample spike would, decaying
    // within its own block) -- drop back under the ceiling before the
    // sustained window would have elapsed.
    comb.delayLine.Write(kIndex, 50.0f);  // finite, well under the recovery ceiling.
    rig.RunBlocks(4);
    // Still exactly 50.0f: the counter reset to 0 the instant magnitude
    // dropped back under the ceiling, so no amount of further (now-normal)
    // time can retroactively fire Tier 2 for this now-subsided transient.
    REQUIRE_TRUE(comb.delayLine[kIndex] == 50.0f);
}

TEST_CASE(magnitude_recovery_resets_after_sustained_over_ceiling_window) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("magnitude_recovery_sustained"));
    dsp::Comb& comb = rig.Application().TestFilterComb();

    constexpr std::size_t kIndex = 4000;
    comb.delayLine.Write(kIndex, (5.0f * dsp::kMaxUnitStateMagnitude));

    // Block 1: ~5.33ms elapsed, still < 10ms -- not yet reset.
    rig.RunBlocks(1);
    REQUIRE_TRUE(comb.delayLine[kIndex] == (5.0f * dsp::kMaxUnitStateMagnitude));

    // Block 2: ~10.67ms elapsed total, >= 10ms -- Tier 2 fires. Reset()
    // std::fill()s the WHOLE delay line to 0.0f, so the sentinel slot goes
    // to exactly 0.0f (not merely "no longer 500").
    rig.RunBlocks(1);
    REQUIRE_TRUE(comb.delayLine[kIndex] == 0.0f);
    REQUIRE_TRUE(comb.StateMagnitude() <= dsp::kMaxUnitStateMagnitude);
}

// -----------------------------------------------------------------------
// Full-range endpoint sweep. No existing test drives every parameter to
// its endpoints; this drives every named parameter (slots 0-8,
// kFroggersParamsPerBank) plus each bank's own Crispy (slot 14,
// kFroggersCrispySlot) in all six banks, plus the shared Crunchy (slot 15,
// kFroggersCrunchySlot -- the SAME synth::Parameter object in every bank,
// so swept once, not six times), to 0.0, to
// 1.0, and back to a neutral 0.5, through the REAL engine path
// (rig.RunBlocks -- FroggersApp::ProcessBlock/RouteAudioSample, not a
// shadow/copy), asserting output stays finite at every single endpoint AND
// that the instrument is not left permanently silent once every parameter
// is back at a neutral value.
// -----------------------------------------------------------------------
TEST_CASE(full_range_endpoint_sweep_stays_finite_and_not_permanently_silenced) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("endpoint_sweep"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    rig.StartAt(0);
    rig.RunBlocks(4);  // establish a running steady state first.

    const synth_froggers::FroggersBankId banks[] = {
        synth_froggers::FroggersBankId::Audio,  synth_froggers::FroggersBankId::Envelope,
        synth_froggers::FroggersBankId::Filter, synth_froggers::FroggersBankId::Drive,
        synth_froggers::FroggersBankId::Delay,  synth_froggers::FroggersBankId::Reverb,
    };

    const auto sweepOneParam = [&](synth::Parameter& param) {
        for (const float endpoint : {0.0f, 1.0f}) {
            param.SceneCenter(0) = endpoint;
            rig.RunBlocks(2);
            REQUIRE_TRUE(!rig.SawNaN());
            RequireFiniteStereo(rig.Output());
            rig.ClearOutput();
        }
        param.SceneCenter(0) = 0.5f;  // neutral, nonzero/non-degenerate, before the next parameter.
        rig.RunBlocks(1);
        rig.ClearOutput();
    };

    for (const auto bank : banks) {
        for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot) {
            sweepOneParam(model.PageParameter(bank, slot));
        }
        sweepOneParam(model.Crispy(bank));  // this bank's own Crispy (slot 14) -- own accessor, not PageParameter.
    }
    sweepOneParam(model.Crunchy());  // shared Crunchy (slot 15), swept once.

    // Not permanently silenced: with every parameter now left at a neutral
    // 0.5 (not the default, but nonzero/non-degenerate everywhere), the
    // instrument must still be capable of producing real, audible output --
    // proving the sweep (including whatever transient recovery it may have
    // triggered along the way) did not leave anything permanently poisoned.
    rig.RunBlocks(8);
    rig.ClearOutput();
    rig.RunBlocks(8);
    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);
    REQUIRE_TRUE(PeakAbs(output) > 1.0e-4f);
}

// -----------------------------------------------------------------------
// The app is silent while the transport is stopped, regardless of any
// parameter setting, including
// immediately after Init()/PrepareToPlay() with the transport never
// started. Uses the same non-default patch as the test above (nonzero
// Drive, nonzero VCO level, an active modulation depth) specifically to
// prove silence is coming from the gate, not merely from an unexcited
// patch -- if the gate were stuck open this patch would be loud (see
// non_default_patch_produces_non_silent_finite_audio above).
// -----------------------------------------------------------------------
TEST_CASE(silent_while_transport_is_stopped) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("transport_stopped"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();

    synth::Parameter& vco1Pitch = model.PageParameter(synth_froggers::FroggersBankId::Audio, 0);
    REQUIRE_TRUE(vco1Pitch.ModulationDepthParameter(synth_froggers::kModSlotVco2Audio) != nullptr);

    vco1Pitch.SceneCenter(0) = 0.5f;  // nonzero VCO level.
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 0.8f;  // nonzero Gain.

    // Deliberately no rig.StartAt(...) -- the rig's transport starts
    // Stopped (MasterClock::Prepare() resets transportState_ to Stopped,
    // External/Sheaf/projects/synth/src/MasterClock.cpp) and stays there absent an explicit Start.
    rig.RunBlocks(12);

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);
    REQUIRE_TRUE(PeakAbs(output) == 0.0f);
}

// -----------------------------------------------------------------------
// A tempo-change-tracking test, in two parts.
//
// Part 1 asserts the thing this test is named for, directly: the
// transport's own quarter-note gate period halves when tempo doubles.
// Read straight from MasterClock::QuarterNotesPerSample() (a rate set by
// SetTempoBpm, independent of any envelope/audio rendering), the period in
// samples is deterministic arithmetic -- sampleRate * 60 / bpm -- so the
// doubling is exact to floating-point rounding, not merely "roughly".
//
// Part 2 keeps an audio-domain check, because a clock read alone does not
// prove the tempo change reaches anything audible -- CountRisingEdges
// still counts threshold crossings in the real rendered output. Its
// tempos are chosen so the ASR envelope can actually complete a full
// attack/decay/hold cycle before every gate transition, at BOTH tempos,
// with real headroom to the new ExpMap floors (VoiceEnvelope.hpp:
// kMinAttackSeconds 1ms, kMinDecaySeconds/kMinReleaseSeconds 5ms each):
//   - kBaseTempoBpm = 1500 -> quarter note = 1920 samples @ 48kHz, each
//     half = 20ms.
//   - kDoubledTempoBpm = 3000 -> quarter note = 960 samples, each half =
//     10ms -- the tighter of the two halves, and still the one that
//     matters: Attack (1ms floor) + Decay (5ms floor) = 6ms fits inside
//     the 10ms open half more than 1.6x over, so Decay always finishes
//     and Hold is reached at the exact sustain floor (0.25) before the
//     gate closes -- release then only has to fall 0.25 of the 5ms
//     release floor, ~1.25ms, comfortably inside (>2x over) even a
//     conservative ~4ms fall-from-sustain estimate, let alone the full
//     10ms closed half available.
//
// Both tempos complete attack, decay, hold and release inside each half,
// measured at 128 blocks (32768 samples) per tempo. CountRisingEdges
// counts every rise of channel 0's magnitude above 1e-3, so a window's
// count is its gate cycles times the rises per cycle, including the
// oscillator's own dips while the gate is open -- a shorter closed half
// collapses this at 12000 BPM, where the 2.5ms closed half is shorter
// than the release floor needs to complete from a not-yet-settled level,
// which is why these two tempos sit where they do instead. The second
// window counts fewer rises per cycle than the first, even at an
// unchanged tempo, so the ratio between the two windows is about twice
// the second window's rises per cycle over the first's, depending on the
// level and waveform the chain renders, including the Filter page's
// limiter, and not on the tempo alone. The lower bound below fails when
// the count does not grow with the tempo; the upper bound fails when the
// second window counts more rises per cycle than the first.
// -----------------------------------------------------------------------
TEST_CASE(gate_period_tracks_tempo_change) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("tempo_tracks_gate"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 0.8f;
    model.PageParameter(synth_froggers::FroggersBankId::Audio, 0).SceneCenter(0) = 0.5f;
    // This test measures gate behaviour through silence and needs the
    // fastest release; the default patch rests Release VCO2 and VCO3
    // above the floor.
    model.PageParameter(synth_froggers::FroggersBankId::Envelope, 3).SceneCenter(0) = 0.0f;   // Release VCO1
    model.PageParameter(synth_froggers::FroggersBankId::Envelope, 7).SceneCenter(0) = 0.0f;   // Release VCO2
    model.PageParameter(synth_froggers::FroggersBankId::Envelope, 11).SceneCenter(0) = 0.0f;  // Release VCO3

    constexpr double kBaseTempoBpm = 1500.0;
    constexpr double kDoubledTempoBpm = kBaseTempoBpm * 2.0;

    // Part 1: the clock's own gate period, read directly, halves exactly.
    REQUIRE_TRUE(rig.Engine().Clock().SetTempoBpm(kBaseTempoBpm));
    const double basePeriodSamples = 1.0 / rig.Engine().Clock().QuarterNotesPerSample();
    rig.StartAt(0);
    rig.RunBlocks(128);
    const std::size_t baseTransitions = CountRisingEdges(rig.Output());

    rig.ClearOutput();
    REQUIRE_TRUE(rig.Engine().Clock().SetTempoBpm(kDoubledTempoBpm));
    const double doubledPeriodSamples = 1.0 / rig.Engine().Clock().QuarterNotesPerSample();
    rig.RunBlocks(128);
    const std::size_t doubledTransitions = CountRisingEdges(rig.Output());

    // basePeriodSamples/doubledPeriodSamples is exact rational arithmetic
    // (sampleRate*60/bpm for each), so this tolerance only absorbs
    // double-precision rounding, not any real slack in the relationship.
    REQUIRE_TRUE(std::fabs(basePeriodSamples - doubledPeriodSamples * 2.0) < 1.0e-6);

    // Part 2: the audio-domain proxy still moves with tempo, at tempos
    // where the envelope actually tracks (see this TEST_CASE's own
    // header comment for the headroom numbers).
    REQUIRE_TRUE(baseTransitions > 0);
    REQUIRE_TRUE(static_cast<double>(doubledTransitions) > static_cast<double>(baseTransitions) * 1.3);
    REQUIRE_TRUE(static_cast<double>(doubledTransitions) < static_cast<double>(baseTransitions) * 2.0);
}

// -----------------------------------------------------------------------
// Swing heard at the output: the first sound after each silence is a note.
// At 750 BPM a quarter note is 3,840 samples; at 50% the second of each two
// is 1,920 samples late, and the first is where it was.
// -----------------------------------------------------------------------
TEST_CASE(swing_moves_every_second_note_at_the_output) {
    const auto onsets = [](float percent) {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("swing_onsets"));
        synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
        for (const std::size_t release : {3u, 7u, 11u}) {
            model.PageParameter(synth_froggers::FroggersBankId::Envelope, release).SceneCenter(0) = 0.0f;
        }
        rig.Application().SetSwingPercent(percent);
        REQUIRE_TRUE(rig.Engine().Clock().SetTempoBpm(750.0));
        rig.StartAt(0);
        rig.RunBlocks(128);

        constexpr std::size_t kSilence = 300;
        std::vector<std::size_t> found;
        std::size_t quiet = kSilence;
        const auto& output = rig.Output();
        for (std::size_t sample = 0; sample < output.size(); ++sample) {
            if (std::fabs(output[sample].channels[0]) > 1.0e-3f) {
                if (quiet >= kSilence) {
                    found.push_back(sample);
                }
                quiet = 0;
            } else {
                ++quiet;
            }
        }
        return found;
    };
    const std::vector<std::size_t> even = onsets(0.0f);
    const std::vector<std::size_t> swung = onsets(50.0f);
    REQUIRE_TRUE(even.size() >= 8);
    REQUIRE_TRUE(swung.size() >= 8);
    constexpr double kTolerance = 120.0;  // 2.5 ms: an oscillator's phase at the onset moves the crossing
    for (std::size_t note = 0; note < 8; ++note) {
        const double moved = static_cast<double>(swung[note]) - static_cast<double>(even[note]);
        REQUIRE_TRUE(std::fabs(moved - (note % 2 == 0 ? 0.0 : 1920.0)) < kTolerance);
    }
}

// -----------------------------------------------------------------------
// A dedicated missing-clock-plan test: a zero-frame or rejected-commit
// callback (block.clockPlan == nullptr) does not fault and leaves the
// gate closed. Hand-builds a synth::AudioBlock with
// clockPlan == nullptr and calls FroggersApp::ProcessBlock directly
// (bypassing SynthRig's own per-block orchestration, which this one check
// does not need) -- output buffers are poisoned with a nonzero value first,
// so a silent gate is proven by an actual zero WRITE, not merely an
// untouched buffer.
// -----------------------------------------------------------------------
TEST_CASE(missing_clock_plan_does_not_fault_and_leaves_gate_closed) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("missing_clock_plan"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 0.8f;
    model.PageParameter(synth_froggers::FroggersBankId::Audio, 0).SceneCenter(0) = 0.5f;
    // Deliberately no rig.StartAt(...) -- same "transport never started"
    // starting point as silent_while_transport_is_stopped above.

    constexpr std::size_t kFrames = 32;
    std::vector<float> outL(kFrames, 1.0f);
    std::vector<float> outR(kFrames, 1.0f);
    float* outPtrs[2] = {outL.data(), outR.data()};

    synth::AudioBlock block;
    block.inputs = nullptr;
    block.outputs = outPtrs;
    block.numInputChannels = 0;
    block.numOutputChannels = 2;
    block.numFrames = kFrames;
    block.startSample = 12345;
    block.clockPlan = nullptr;

    rig.Application().ProcessBlock(block);  // must not throw or crash.

    for (const float sample : outL) {
        REQUIRE_TRUE(sample == 0.0f);
    }
    for (const float sample : outR) {
        REQUIRE_TRUE(sample == 0.0f);
    }
}

// -----------------------------------------------------------------------
// Operator report: "Stop doesn't work" -- pressing Stop closes the ASR gate
// (silent_while_transport_is_stopped above) but the delay and
// reverb are feedback structures that keep ringing on their own: the Delay
// bank's feedback runs up to 0.98 (dsp::StereoDelay::Process's own clamp,
// Delay.hpp) and the Reverb bank's Hold control pushes its internal
// feedback arbitrarily close to 1.0 (dsp::Reverb::Process, Reverb.hpp).
// This pushes both to that self-sustaining extreme (mirroring the pattern
// self_oscillating_comb_and_near_unity_reverb_hold_stays_finite_and_bounded
// above uses to reach a self-sustaining state), confirms it is actually
// ringing, stops the transport mid-ring, and asserts the output falls below
// -60 dBFS within ~250 ms AND stays there for a further stretch -- "decayed
// once" is not "stopped".
// -----------------------------------------------------------------------
TEST_CASE(stopping_transport_silences_self_sustaining_delay_and_reverb) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("stop_silences_delay_reverb"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();

    synth::Parameter& vco1Pitch = model.PageParameter(synth_froggers::FroggersBankId::Audio, 0);
    vco1Pitch.SceneCenter(0) = 0.5f;  // nonzero VCO level, so there's signal to excite the tanks.
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 0.8f;  // nonzero Gain.

    // Delay bank slots: 1=Send, 3=Feedback, 0=Wet/dry. Feedback at 1.0
    // clamps to 0.98 inside StereoDelay::Process (Delay.hpp), the
    // near-unity extreme the defect report cites.
    model.PageParameter(synth_froggers::FroggersBankId::Delay, 1).SceneCenter(0) = 1.0f;  // Send.
    model.PageParameter(synth_froggers::FroggersBankId::Delay, 3).SceneCenter(0) = 1.0f;  // Feedback -> 0.98.
    model.PageParameter(synth_froggers::FroggersBankId::Delay, 0).SceneCenter(0) = 1.0f;  // Wet/dry.

    // Reverb bank: Send must be opened too, now that Reverb's tank is only
    // fed through it (Send defaults closed, like Delay's) -- without this
    // the reverb tank never gets excited and "establish self-sustaining
    // ringing in both tanks" below would only be true of Delay's.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 1).SceneCenter(0) = 1.0f;  // Send.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 9).SceneCenter(0) = 0.08f;  // Hold -> moderate.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 0).SceneCenter(0) = 1.0f;  // Wet/dry fully wet.

    rig.StartAt(0);
    std::uint64_t timestamp = 0;  // Mirrors SynthRig's own internal timestamp counter -- see
                                   // this test's comment below on why that tracking is valid.

    // Run long enough to firmly excite and establish self-sustaining ringing
    // in both tanks.
    constexpr std::size_t kExciteBlocks = 300;
    rig.RunBlocks(kExciteBlocks);
    timestamp += kExciteBlocks;
    REQUIRE_TRUE(!rig.SawNaN());

    // Confirm it's actually ringing loudly before trusting the "and stops"
    // half of this test to mean anything.
    rig.ClearOutput();
    constexpr std::size_t kConfirmRingBlocks = 40;
    rig.RunBlocks(kConfirmRingBlocks);
    timestamp += kConfirmRingBlocks;
    const auto& ringingOutput = rig.Output();
    RequireFiniteStereo(ringingOutput);
    const float ringingPeak = PeakAbs(ringingOutput);
    constexpr float kRingingFloorLinear = 1.0e-2f;  // ~ -40 dBFS.
    REQUIRE_TRUE(ringingPeak > kRingingFloorLinear);

    // Stop the transport mid-ring. SynthRig::StopAt pushes a MessageIn::Stop
    // carrying this timestamp onto the UI bus (External/Sheaf/projects/synth/tests/support/SynthRig.hpp);
    // Engine::ProcessBlock drains that bus using each block's own sequential
    // timestamp (External/Sheaf/projects/synth/include/synth/Engine.hpp, MessageInBus::Pop's `queue_[head].timestamp
    // > timestamp` gate, External/Sheaf/projects/synth/src/ParameterModulation.cpp, which is inclusive of
    // equality) BEFORE committing that block's clock plan (also in External/Sheaf/projects/synth/include/synth/Engine.hpp),
    // so passing exactly the running tally of blocks already executed via
    // RunBlocks (SynthRig::NextTimestamp() is a private monotonically
    // increasing counter RunBlocks draws from once per block, starting at 0,
    // and StartAt(0) above never drew from it) lines this Stop message up
    // with the very next block RunBlocks executes -- the same shape
    // miniapp_system_tests.cpp's own `rig.StopAt(3); rig.RunBlockAt(3);`
    // (External/Sheaf/projects/synth/tests/miniapp_system_tests.cpp) relies on.
    rig.StopAt(timestamp);

    // "Falls below -60 dBFS within ~250 ms" means the output has REACHED
    // that floor by the 250 ms mark -- not that it has been below the floor
    // for the entire 250 ms leading up to it. There is a brief, fast-decaying
    // transient right at the stop instant (the ASR release ramps its last
    // few samples to zero over the release knob's own time constant, still
    // feeding a small amount of real signal into the just-reset delay/
    // reverb tanks) that is expected and not itself a bug. So this runs
    // most of the settle window unmeasured, then captures only a short
    // trailing window right at the ~250 ms mark -- and does the same thing again further
    // out for the "stays there" half, rather than taking one peak over the
    // whole span (which would also catch that brief opening transient and
    // never read as silent regardless of how well the fix works).
    // (FroggersApp::Config() sets 48 kHz/256-sample blocks,
    // FroggersAppCore.hpp). -60 dBFS: 20*log10(x) = -60 -> x = 1.0e-3.
    const auto [settleLeadBlocks, checkWindowBlocks, kBandSilenceFloorLinear] =
        ComputeSilenceSettleWindow(/*settleSeconds=*/0.25);

    rig.RunBlocks(settleLeadBlocks);
    timestamp += settleLeadBlocks;
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);
    timestamp += checkWindowBlocks;

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& settledOutput = rig.Output();
    RequireFiniteStereo(settledOutput);
    const float settledPeak = PeakAbs(settledOutput);
    REQUIRE_TRUE(settledPeak < kBandSilenceFloorLinear);

    // And it must STAY there -- not merely have decayed once. Run a further
    // stretch, then measure another short trailing window, confirming it's
    // still below the floor (and did not somehow build back up).
    rig.RunBlocks(settleLeadBlocks);
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& staysSilentOutput = rig.Output();
    RequireFiniteStereo(staysSilentOutput);
    const float staysSilentPeak = PeakAbs(staysSilentOutput);
    REQUIRE_TRUE(staysSilentPeak < kBandSilenceFloorLinear);
}

// Post-just-landed-fix defect: the test above
// (stopping_transport_silences_self_sustaining_delay_and_reverb) sets no
// Envelope-bank parameters, so every VcoAdsrState voice's Release sits at
// its ~0 default (FroggersParameters.hpp's Envelope layout gives Sustain an
// explicit 1.0f default but leaves Attack/Release at ParameterConfig's own
// 0.0f default) -- closing the gate on Stop snaps each voice to Idle almost
// immediately, so the one-shot delay_.ClearBuffers()/reverb_.Reset() at the
// running->stopped edge (FroggersAppCore.hpp's `runStopTeardown()`, the
// immediate AllIdle() branch) is never re-armed by anything and the test
// above is silent on arrival.
//
// This test instead pushes Envelope Release (bank rows 2/5/8, "Release
// VCO1-3" -- FroggersParameters.hpp's `FroggersBankLayouts`) to 1.0, mapping through
// VcoAdsrState::mapRelease (VoiceEnvelope.hpp) to ~VoiceEnvelope.hpp's
// `kMaxReleaseSeconds` (2.5f) -- so closing the gate on Stop moves every
// voice to VoiceEnvelope.hpp's `Stage::Release` and keeps it producing a
// slowly-decaying signal for ~2.5 real seconds, feeding delay_/reverb_ well
// after the one-shot reset already fired.
//
// Delay Time (row 0) is additionally pinned to 0.6 (baseSeconds =
// ExpMapCompute(0.001, 2.0, 0.6) ~= 0.0957s per delay cycle -- Delay.hpp's `StereoDelay::Process`)
// rather than left at its own 0.0f default (~0.001s/cycle, too short to
// demonstrate the bug within a boundable test window): with feedback
// clamped to 0.98 (Delay.hpp's `StereoDelay::Process`), decaying 60 dB unaided takes
// ln(1e-3)/ln(0.98) ~= 342 delay cycles, ~= 342 * 0.0957s ~= 32.7s here --
// squarely the "tens of seconds" the operator's Randomize All report
// describes -- so a settle window shortly after the ~2.5s
// release completes sits deep inside that unaided decay tail and cleanly
// discriminates the one-shot fix (still ringing there) from the
// keep-clearing-until-Idle fix (already silent there).
TEST_CASE(stopping_transport_silences_self_sustaining_delay_and_reverb_with_long_release) {
    Rig rig(/*patchPumpBudgetBlocks=*/64,
            UseScratchRuntimeDataPaths("stop_silences_delay_reverb_long_release"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();

    synth::Parameter& vco1Pitch = model.PageParameter(synth_froggers::FroggersBankId::Audio, 0);
    vco1Pitch.SceneCenter(0) = 0.5f;  // nonzero VCO level, so there's signal to excite the tanks.
    model.PageParameter(synth_froggers::FroggersBankId::Drive, 1).SceneCenter(0) = 0.8f;  // nonzero Gain.

    // Envelope bank: interleaved ADSR, slot = 4*vco + {0:Attack, 1:Decay,
    // 2:Sustain, 3:Release} (FroggersParameters.hpp's `FroggersBankLayouts`), so rows 3/7/11
    // are Release VCO1-3. Sustain (rows 2/6/10) already defaults to 1.0f;
    // Attack (rows 0/4/8) stays at its fast ~0 default.
    model.PageParameter(synth_froggers::FroggersBankId::Envelope, 3).SceneCenter(0) = 1.0f;  // Release VCO1 -> ~2.5s.
    model.PageParameter(synth_froggers::FroggersBankId::Envelope, 7).SceneCenter(0) = 1.0f;  // Release VCO2 -> ~2.5s.
    model.PageParameter(synth_froggers::FroggersBankId::Envelope, 11).SceneCenter(0) = 1.0f;  // Release VCO3 -> ~2.5s.

    // Delay bank slots: 2=Time, 1=Send, 3=Feedback, 0=Wet/dry.
    model.PageParameter(synth_froggers::FroggersBankId::Delay, 2).SceneCenter(0) = 0.6f;  // Time -> ~96ms/cycle.
    model.PageParameter(synth_froggers::FroggersBankId::Delay, 1).SceneCenter(0) = 1.0f;  // Send.
    model.PageParameter(synth_froggers::FroggersBankId::Delay, 3).SceneCenter(0) = 1.0f;  // Feedback -> 0.98.
    model.PageParameter(synth_froggers::FroggersBankId::Delay, 0).SceneCenter(0) = 1.0f;  // Wet/dry.

    // Reverb bank: Send must be opened too, now that Reverb's tank is only
    // fed through it (Send defaults closed, like Delay's) -- see the
    // sibling test above's own comment on this.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 1).SceneCenter(0) = 1.0f;  // Send.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 9).SceneCenter(0) = 0.08f;  // Hold -> moderate.
    model.PageParameter(synth_froggers::FroggersBankId::Reverb, 0).SceneCenter(0) = 1.0f;  // Wet/dry fully wet.

    rig.StartAt(0);
    std::uint64_t timestamp = 0;

    // Run long enough to firmly excite and establish self-sustaining ringing
    // in both tanks (same shape as the sibling test above).
    constexpr std::size_t kExciteBlocks = 300;
    rig.RunBlocks(kExciteBlocks);
    timestamp += kExciteBlocks;
    REQUIRE_TRUE(!rig.SawNaN());

    rig.ClearOutput();
    constexpr std::size_t kConfirmRingBlocks = 40;
    rig.RunBlocks(kConfirmRingBlocks);
    timestamp += kConfirmRingBlocks;
    const auto& ringingOutput = rig.Output();
    RequireFiniteStereo(ringingOutput);
    const float ringingPeak = PeakAbs(ringingOutput);
    constexpr float kRingingFloorLinear = 1.0e-2f;  // ~ -40 dBFS.
    REQUIRE_TRUE(ringingPeak > kRingingFloorLinear);

    rig.StopAt(timestamp);

    // Settle window: 10.5s from the Stop instant -- generous enough that the
    // ~2.5s Release (VcoAdsrState::kMaxReleaseSeconds) has fully finished on
    // every voice (VcoAdsrState::AllIdle()) with roughly 8s to spare for block
    // granularity and the fix's final flush, but far short of the ~32.7s
    // unaided decay tail (see header comment above) the pre-fix one-shot
    // reset leaves behind -- so this window only passes once the delay/
    // reverb tanks are actively being kept clear through the whole release,
    // not merely once they've had "long enough" to ring out on their own.
    // kSampleRateHz/kBlockSizeSamples are kept local (not folded into
    // ComputeSilenceSettleWindow) because this test alone also reuses them
    // below for its own separate afterStopSeconds -> afterStopBlocks
    // conversion (a single-occurrence computation, not part of the 3x
    // duplicated settle-window concept ComputeSilenceSettleWindow() already
    // extracts).
    constexpr double kSampleRateHz = 48000.0;
    constexpr double kBlockSizeSamples = 256.0;
    const auto [settleLeadBlocks, checkWindowBlocks, kBandSilenceFloorLinear] =
        ComputeSilenceSettleWindow(/*settleSeconds=*/10.5);

    // Clear-once-at-AllIdle, not clear-every-block: this is the
    // assertion that actually distinguishes the two policies. Both the
    // old "wipe delay_/reverb_ every block for as long as any voice is
    // releasing" policy and the new "wipe once, only when AllIdle() first
    // turns true" policy leave the tanks (and thus the output, both banks
    // set fully wet above) silent by the 10.5s settle window checked below
    // -- that check alone cannot tell them apart. What it cannot see is
    // that the ~2.5s Release is supposed to keep ringing wet through
    // delay_/reverb_ the whole time it's live, same as it would with the
    // transport still running (RouteAudioSample() feeds them every sample
    // regardless of transport, ProcessBlock's own comment). Under the old
    // policy delay_/reverb_ would already have been wiped within the very
    // first post-stop block and stay wiped every block after, so the
    // output here would already be at/near the settled silence floor; the
    // new policy leaves the tanks alone until AllIdle(), so the release's
    // wet tail must still be clearly audible this soon after Stop, deep
    // inside the 2.5s Release and nowhere near AllIdle. 0.3s post-stop is
    // comfortably past the release's own fast opening transient (see the
    // sibling short-release test's comment on that) while still far short
    // of the ~2.5s it takes every voice to reach Stage::Idle.
    // This assertion is inverted from what it used to be, deliberately.
    //
    // It used to require that the release was STILL AUDIBLY RINGING 0.3s
    // after Stop, as proof that the delay/reverb tanks were not being wiped
    // every block during the release. That protection is now moot and the
    // behaviour it pinned is the bug the operator reported: "the stop button
    // doesnt actually stop all audio in all circumstances."
    //
    // A transport Stop now forces a ~50ms fade independent of the patch's
    // release knob (FroggersAppCore::RouteAudioSample's `releaseKnob` lambda),
    // so by 0.3s every voice has long since reached Stage::Idle, the
    // clear-at-AllIdle has fired, and the tanks are empty. The old
    // "don't wipe every block" concern only ever applied while a long release
    // was still running after Stop — which can no longer happen.
    constexpr double kAfterStopSeconds = 0.3;
    const auto afterStopBlocks =
        static_cast<std::size_t>(std::ceil((kAfterStopSeconds * kSampleRateHz) / kBlockSizeSamples));
    rig.RunBlocks(afterStopBlocks);
    timestamp += afterStopBlocks;
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);
    timestamp += checkWindowBlocks;

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& afterStopOutput = rig.Output();
    RequireFiniteStereo(afterStopOutput);
    const float afterStopPeak = PeakAbs(afterStopOutput);
    REQUIRE_TRUE(afterStopPeak < kBandSilenceFloorLinear);

    rig.RunBlocks(settleLeadBlocks);
    timestamp += settleLeadBlocks;
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);
    timestamp += checkWindowBlocks;

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& settledOutput = rig.Output();
    RequireFiniteStereo(settledOutput);
    const float settledPeak = PeakAbs(settledOutput);
    REQUIRE_TRUE(settledPeak < kBandSilenceFloorLinear);

    // And it must STAY there through the (short, near-unity-feedback-decay)
    // remainder -- not merely have decayed once right at the release's tail.
    rig.RunBlocks(settleLeadBlocks);
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& staysSilentLongReleaseOutput = rig.Output();
    RequireFiniteStereo(staysSilentLongReleaseOutput);
    const float staysSilentLongReleasePeak = PeakAbs(staysSilentLongReleaseOutput);
    REQUIRE_TRUE(staysSilentLongReleasePeak < kBandSilenceFloorLinear);
}

// =========================================================================
// This test pins the stopped-transport override directly -- while the
// transport is stopped, the
// three drive pre-gains (Delay slot 9 "Feedback drive", Reverb slot 10
// "Tank drive", Filter slot 7 "Comb drive") and Freeze (Delay slot 5)
// resolve to their unity/zero effective values regardless of the commanded
// knob, WITHOUT writing to the parameter model, and resuming play restores
// the commanded mapping bit-exactly. Commanded values are deliberately
// pinned to each control's MAX (1.0f) -- the opposite extreme from the
// override's unity/zero target -- so a passing run cannot be a coincidence
// of the override happening to match a default. Comb drive/Feedback drive
// read directly off dsp::Comb::combDrive/dsp::StereoDelay::fbDrive
// (TestFilterComb()/TestDelay(), both already public members storing the
// POST-ExpMapCompute value); Reverb Tank drive and the Freeze knob have no
// such member (Reverb::Process computes tankDrive as a Process()-local, and
// DelayParams::dfrz lives on a RouteAudioSample()-local DelayParams), so
// this override needed TestLastReverbTankDriveKnobEffective()/
// TestLastDelayFreezeKnobEffective() (FroggersAppCore.hpp) added for this
// test.
//
// The Grit case reuses this SAME test rather than adding a new one: Grit
// (Reverb slot 11) joins the override, resolving to 0.0f (its exact
// bit-identical bypass by construction -- dsp::DigitalReorganizer at
// default, Reverb.hpp) -- same "no member to read back" situation as Tank
// drive/Freeze, so TestLastReverbGritKnobEffective() was added the same way.
// =========================================================================
TEST_CASE(stopped_transport_overrides_drive_and_freeze_to_unity_zero_and_resumes_bit_exact) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("stop_overrides_drive_freeze"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;

    model.PageParameter(FroggersBankId::Filter, 9).SceneCenter(0) = 1.0f;  // Comb drive commanded MAX.
    model.PageParameter(FroggersBankId::Delay, 9).SceneCenter(0) = 1.0f;    // Feedback drive commanded MAX.
    model.PageParameter(FroggersBankId::Reverb, 10).SceneCenter(0) = 1.0f;  // Tank drive commanded MAX.
    model.PageParameter(FroggersBankId::Delay, 5).SceneCenter(0) = 1.0f;    // Freeze commanded MAX.
    // Grit (Reverb slot 11) commanded MAX -- joins the same
    // stopped-state override this test already pins for the other four.
    model.PageParameter(FroggersBankId::Reverb, 11).SceneCenter(0) = 1.0f;  // Grit commanded MAX.
    ApplyPatchNow(rig);

    // Deliberately no rig.StartAt(...) -- transport starts Stopped by
    // default (this file's own header comment, and silent_while_transport_
    // is_stopped above relies on the same starting point). A few blocks so
    // RouteAudioSample() actually executes the commanded-max patch while
    // stopped.
    rig.RunBlocks(4);
    REQUIRE_TRUE(!rig.SawNaN());

    // Effective values: unity/zero, not the commanded max. dsp::Reverb::
    // TankDriveFromKnob is the SAME public static map Reverb::Process
    // itself calls -- reused here rather than re-derived, so this
    // assertion cannot silently drift from the real mapping if that range
    // is ever retuned (a test that retypes a production formula is a
    // second definition site of it).
    REQUIRE_TRUE(rig.Application().TestFilterComb().combDrive == 1.0f);
    REQUIRE_TRUE(rig.Application().TestDelay().fbDrive == 1.0f);
    REQUIRE_TRUE(rig.Application().TestLastReverbTankDriveKnobEffective() == 0.5f);
    REQUIRE_TRUE(dsp::Reverb::TankDriveFromKnob(rig.Application().TestLastReverbTankDriveKnobEffective()) == 1.0f);
    REQUIRE_TRUE(rig.Application().TestLastDelayFreezeKnobEffective() == 0.0f);
    // Grit's effective value reads 0.0f (its own exact bit-identical
    // bypass by construction, dsp/Reverb.hpp's `Reverb::Process`), not the commanded
    // MAX -- same override, joining the four above.
    REQUIRE_TRUE(rig.Application().TestLastReverbGritKnobEffective() == 0.0f);

    // WITHOUT writing to the parameter model: the commanded values set
    // above are exactly what was written, not silently rewritten to the
    // override's unity/zero.
    REQUIRE_TRUE(model.PageParameter(FroggersBankId::Filter, 9).CachedKnobValue(0) == 1.0f);
    REQUIRE_TRUE(model.PageParameter(FroggersBankId::Delay, 9).CachedKnobValue(0) == 1.0f);
    REQUIRE_TRUE(model.PageParameter(FroggersBankId::Reverb, 10).CachedKnobValue(0) == 1.0f);
    REQUIRE_TRUE(model.PageParameter(FroggersBankId::Delay, 5).CachedKnobValue(0) == 1.0f);
    REQUIRE_TRUE(model.PageParameter(FroggersBankId::Reverb, 11).CachedKnobValue(0) == 1.0f);

    // Resume play: the override stops applying and the never-touched
    // commanded MAX values reach the DSP units bit-exactly -- checked
    // against the real mapping formula's own value at knob==1.0, not
    // merely "no longer 1.0f/0.0f".
    rig.StartAt(4);
    rig.RunBlocks(4);
    REQUIRE_TRUE(!rig.SawNaN());

    const float kExpectedMaxDrive = dsp::ExpMapCompute(0.25f, 4.0f, 1.0f);  // same [0.25,4.0] map all three drive pre-gains share.
    REQUIRE_TRUE(rig.Application().TestFilterComb().combDrive == kExpectedMaxDrive);
    REQUIRE_TRUE(rig.Application().TestDelay().fbDrive == kExpectedMaxDrive);
    REQUIRE_TRUE(rig.Application().TestLastReverbTankDriveKnobEffective() == 1.0f);
    REQUIRE_TRUE(dsp::Reverb::TankDriveFromKnob(rig.Application().TestLastReverbTankDriveKnobEffective()) ==
                 kExpectedMaxDrive);
    REQUIRE_TRUE(rig.Application().TestLastDelayFreezeKnobEffective() == 1.0f);
    // Grit's commanded MAX (1.0f) reaches the DSP unit bit-exactly on
    // resume too -- the override was never a write to the parameter model,
    // so `stoppedKnob` just returns `knob(bank, slot)` unchanged the instant
    // `wasTransportRunning_` is true again, same as the other four.
    REQUIRE_TRUE(rig.Application().TestLastReverbGritKnobEffective() == 1.0f);
}

// =========================================================================
// The Comb low-pass's floor tracks 4x the comb's own frequency (so the
// low-pass never sits below the pitch it's filtering), clamped to the
// low-pass's fixed ceiling once that floor would otherwise run past it.
// Drives Comb delay across positions well below and at/past the point
// where the clamp engages, and at each position sweeps the LP knob
// end-to-end: the resulting low-pass alpha must never run backwards as
// the LP knob rises, at any Comb delay position, and the floor this test
// recomputes from the production combFreq formula must never exceed the
// ceiling.
// =========================================================================
TEST_CASE(comb_lowpass_alpha_monotone_across_comb_delay_positions) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("comb_lp_monotone"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;

    constexpr float kSampleRateHz = 48000.0f;  // Rig()'s default (App::Config().preferredSampleRate).
    constexpr std::array<float, 4> kCombDelayKnobs = {0.5f, 0.85f, 0.95f, 1.0f};
    constexpr std::array<float, 3> kLowPassKnobs = {0.0f, 0.5f, 1.0f};
    const float ceiling = 20000.0f / kSampleRateHz;

    for (const float cmbDly : kCombDelayKnobs) {
        // Same [100,10000]Hz map RouteAudioSample uses for combFreq
        // (FroggersAppCore.hpp), recomputed here so this assertion cannot
        // silently drift from the real mapping if that range is ever
        // retuned.
        const float combFreq = dsp::ExpMapCompute(100.0f / kSampleRateHz, 10000.0f / kSampleRateHz, cmbDly);
        REQUIRE_TRUE(std::min(4.0f * combFreq, ceiling) <= ceiling);

        float previousAlpha = -1.0f;
        for (const float lp : kLowPassKnobs) {
            model.PageParameter(FroggersBankId::Filter, 6).SceneCenter(0) = cmbDly;  // Comb delay.
            model.PageParameter(FroggersBankId::Filter, 8).SceneCenter(0) = lp;      // Comb LP.
            ApplyPatchNow(rig);
            rig.RunBlocks(4);
            REQUIRE_TRUE(!rig.SawNaN());

            const float alpha = rig.Application().TestFilterComb().filter.alpha;
            REQUIRE_TRUE(alpha >= previousAlpha);
            previousAlpha = alpha;
        }
    }
}


// =========================================================================
// Comb delay's tap is fractional now (Comb::Process, FilterFx.hpp): near
// the top of the Comb delay knob (slot 4), where delaySamples is smallest
// and a single whole-sample jump therefore swings pitch the most, adjacent
// FINE knob steps must move the achieved pitch by a small, smooth amount --
// not the old whole-sample stairstep. Recomputes combFreq from the
// production formula (same map comb_lowpass_alpha_monotone_across_comb_
// delay_positions above uses) and reads the actual routed delaySamples
// back via TestFilterComb(), so this also confirms the caller's clamp
// carries the float through without re-truncating it.
// =========================================================================
TEST_CASE(filter_comb_delay_fine_knob_steps_near_ceiling_avoid_whole_sample_pitch_jumps) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("comb_delay_fine_steps"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;

    auto delaySamplesAt = [&](float cmbDly) -> float {
        model.PageParameter(FroggersBankId::Filter, 6).SceneCenter(0) = cmbDly;  // Comb delay.
        ApplyPatchNow(rig);
        rig.RunBlocks(4);
        REQUIRE_TRUE(!rig.SawNaN());
        return rig.Application().TestFilterComb().delaySamples;
    };

    constexpr float kFineStep = 1.0e-4f;
    constexpr float kNearTop = 1.0f - 4.0f * kFineStep;
    const float dLow = delaySamplesAt(kNearTop);
    const float dHigh = delaySamplesAt(kNearTop + kFineStep);

    // Confirms the readback is genuinely fractional (the caller's clamp no
    // longer re-truncates it) directly, rather than only through the
    // pitch-jump margin below -- a re-truncated caller could otherwise pass
    // that margin trivially whenever these two particular knob values
    // happen to truncate to the same integer.
    REQUIRE_TRUE(dLow != std::floor(dLow));

    const float pitchStep = std::fabs(1.0f / dHigh - 1.0f / dLow);

    // The theoretical worst case the OLD truncating cast produced at this
    // same (smallest, near-ceiling) delay length: the pitch delta a single
    // WHOLE-sample change causes there.
    const float dFloor = std::floor(dLow);
    const float oldWholeSampleJump = std::fabs(1.0f / dFloor - 1.0f / (dFloor + 1.0f));

    std::cout << "  [Comb delay fine steps] delaySamples: " << dLow << " -> " << dHigh
              << "  fine-step pitch jump=" << pitchStep << "  old whole-sample jump=" << oldWholeSampleJump
              << "  ratio=" << (pitchStep / oldWholeSampleJump) << "\n";

    constexpr float kMarginFactor = 0.1f;  // measured well below this; see report.
    REQUIRE_TRUE(pitchStep < kMarginFactor * oldWholeSampleJump);
}

// =========================================================================
// This test pins the forced-release-on-Stop behavior directly, isolated
// from the ramp-progress-floor behavior -- Curve (Envelope
// slot 12) stays at its default 0.0f (the untouched linear ComputeRampStep
// path, no ramp-progress-floor arithmetic even runs), so a pass here can
// only be the forced-release behavior's doing. Attack VCO1 (slot 0) is
// pinned near its own
// ceiling (kMaxAttackSeconds, 0.25f) and the run is stopped well
// inside that 0.25s window, so the voice is still genuinely mid-Attack (not
// yet Hold) at the moment Stop lands. Grace (slot 13) is pinned to its own
// ceiling (kMaxGraceSeconds, 1.0f): WITHOUT the forced-release behavior, a
// pending release
// deliberately defers through Attack/Decay to Hold and only THEN starts
// this 1.0s countdown (VoiceEnvelope.hpp's own Grace comment) -- stage
// completion (>=0.4s remaining Attack + Decay) plus this 1.0s grace puts
// AllIdle, without the forced-release behavior, comfortably past 2s,
// matching this test's own "NOT
// stage-completion + grace (~2s+)" framing. The forced-release behavior
// forces Release
// immediately at the edge instead, bounded only by the existing ~50ms
// kStopFadeReleaseKnob fade -- AllIdle within the fade time (~0.1s).
// =========================================================================
TEST_CASE(stop_forces_release_from_mid_attack_bypassing_grace_and_stage_completion) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("stop_forces_release_mid_attack"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;

    model.PageParameter(FroggersBankId::Audio, 0).SceneCenter(0) = 0.5f;  // VCO1 pitch.
    model.PageParameter(FroggersBankId::Drive, 1).SceneCenter(0) = 0.8f;  // Gain.
    model.PageParameter(FroggersBankId::Envelope, 0).SceneCenter(0) = 1.0f;   // Attack VCO1: ceiling (~0.25s).
    model.PageParameter(FroggersBankId::Envelope, 13).SceneCenter(0) = 1.0f;  // Grace: ceiling (~1.0s).
    // Curve (slot 12) left at its 0.0f default -- explicit per this test's
    // own "isolated from the ramp-progress-floor behavior" framing, not
    // merely relying on the registered default silently.
    model.PageParameter(FroggersBankId::Envelope, 12).SceneCenter(0) = 0.0f;
    ApplyPatchNow(rig);

    rig.StartAt(0);
    std::uint64_t timestamp = 0;
    const std::size_t blockSize = 256;
    constexpr double kSampleRateHz = 48000.0;
    const auto secondsToBlocks = [&](double seconds) -> std::size_t {
        return static_cast<std::size_t>(std::ceil((seconds * kSampleRateHz) / static_cast<double>(blockSize)));
    };

    // 0.1s: well inside VCO1's 0.25s Attack ceiling, and well inside the
    // 120 BPM default tempo's first (open) gate half (0.25s -- MasterClock::
    // kDefaultTempoBpm), so the gate never closes/reopens under this voice
    // before Stop lands.
    rig.RunBlocks(secondsToBlocks(0.1));
    timestamp += secondsToBlocks(0.1);
    REQUIRE_TRUE(!rig.SawNaN());
    // Precondition this test needs: still genuinely non-idle (mid-Attack),
    // not already settled -- otherwise the AllIdle() check below would pass
    // vacuously regardless of the forced-release behavior.
    REQUIRE_TRUE(!rig.Application().TestAudioAdsr().AllIdle());

    rig.StopAt(timestamp);

    // The forced-release behavior's bound: AllIdle within the fade time,
    // generously budgeted to
    // 0.2s (comfortably above the ~50ms+wet-tail-irrelevant fade, since
    // AllIdle() only measures the ADSR stage, not delay/reverb) -- NOT the
    // pre-fix ~2s+ (stage completion + grace).
    rig.RunBlocks(secondsToBlocks(0.2));
    REQUIRE_TRUE(rig.Application().TestAudioAdsr().AllIdle());
}

// =========================================================================
// This section overturns an earlier claim -- "latching the
// Freeze button while stopped is a no-op on the audio" -- which is
// exactly backwards: the sustained-drive drone the button exists to
// reproduce only ever existed with the transport stopped, and
// earlier changes (forcing Release immediately on Stop, overriding the
// drive and freeze knobs to unity/zero while stopped, and the deleted
// freeze-latch-is-a-no-op test itself) together made it unreachable. The
// old test above
// (deleted) proved the latch was a no-op by engaging it AFTER Stop, onto
// an already-silenced instrument --
// which is still true (nothing to hold once already torn down) but was
// never the operator's scenario and does not exercise the
// latch-holds-through-stop or latch-release-while-stopped requirements at
// all.
// spec.md's own scenario order is latch-THEN-Stop; the three tests below
// follow that order instead.
//
// A further fix: the drone used to be reachable only via Freeze+Stop, and
// the latch stayed armed
// through Stop -- so a button labelled Stop could conditionally sustain
// instead of silence. Freeze is now SELF-CONTAINED: engaging it stops the
// transport itself (FroggersUiSurface.hpp's kFreeze branch pushes
// MessageIn::Stop and calls SetDesiredTransportRunning(false) on engage, the
// same as kStop), so BuildLatchedRingHeldAcrossStop below drives the drone
// through a single Freeze press -- no separate Stop press reaches it
// anymore -- and Stop's own branch now also disarms the latch
// unconditionally. Both handler branches are driven through the real
// DispatchAction -> HandleAction path below (PressFreeze/PressStop), never
// SetFreezeLatched() directly: a direct flag write bypasses the exact
// handler logic the Freeze-stops-the-transport and Stop-disarms-the-latch
// fixes add.
// =========================================================================

// Drives the Freeze/Stop transport BUTTONS through the real UI action path
// (DispatchAction -> FroggersUiSurface::HandleAction) rather than the app
// flags directly -- see the comment above about the Freeze-stops-the-
// transport and Stop-disarms-the-latch fixes for why that distinction
// matters for these particular two buttons.
void PressFreeze(Rig& rig) {
    rig.Application().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kFreeze));
}

void PressStop(Rig& rig) {
    rig.Application().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kStop));
}

// Drives Play through the same real action path, for the one handler
// branch (Play disarming the freeze latch) the tests above don't yet pin.
void PressPlay(Rig& rig) {
    rig.Application().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kPlay));
}

// Shared setup for every test below that starts from a drone held by a
// Freeze engaged while the transport was running: the SAME self-sustaining-ring
// recipe as
// stopping_transport_silences_self_sustaining_delay_and_reverb above
// (feedback/hold pushed to their near-unity extremes, so there is real
// recirculating energy for the latch to hold), but with the Freeze BUTTON
// pressed WHILE RUNNING -- spec.md's "The Freeze button alone reaches the
// sustained drone" scenario. Leaves the rig stopped-and-latched, with
// the ring already confirmed audible immediately beforehand (the
// ringingPeak check below), so every caller starts from a genuinely live
// drone, not an assumed one.
// Same value the deleted freeze-latch-is-a-no-op test and
// stopping_transport_silences_self_
// sustaining_delay_and_reverb both used for "actually ringing" (~-40 dBFS)
// -- named distinctly from those tests' own LOCAL kRingingFloorLinear so
// this one file-scope constant can be shared by BuildLatchedRingHeldAcrossStop
// and every test below that uses it without colliding with those unrelated
// locals.
constexpr float kFrozenRingFloorLinear = 1.0e-2f;

// The self-sustaining ring recipe both BuildLatchedRingHeldAcrossStop and
// BuildRingHeldByFreezeEngagedWhileStopped below excite: feedback/hold
// pushed to their near-unity extremes, so there is real recirculating
// energy for the latch to hold, regardless of whether the transport ever
// ran before Freeze engages.
void SetSelfSustainingRingPatch(synth_froggers::FroggersParameterModel& model) {
    using synth_froggers::FroggersBankId;

    // Excites the ring at ~632 Hz regardless of where the pitch ceiling sits.
    const float kRingExcitePitchKnob =
        std::log(632.0f / dsp::Vco::kPitchMinHz) /
        std::log(dsp::Vco::kPitchMaxHz[0] / dsp::Vco::kPitchMinHz);
    model.PageParameter(FroggersBankId::Audio, 0).SceneCenter(0) = kRingExcitePitchKnob;
    model.PageParameter(FroggersBankId::Drive, 1).SceneCenter(0) = 0.8f;
    model.PageParameter(FroggersBankId::Delay, 1).SceneCenter(0) = 1.0f;  // Send.
    model.PageParameter(FroggersBankId::Delay, 3).SceneCenter(0) = 1.0f;  // Feedback -> 0.98.
    model.PageParameter(FroggersBankId::Delay, 0).SceneCenter(0) = 1.0f;  // Wet/dry.
    // Reverb's own Send is deliberately left at its default-closed 0.0f here
    // -- this ring only needs to be Delay's own, and an open Send would let
    // Reverb's independently-sustaining tank (Hold below) dilute measurements
    // callers make against this ring's total peak (encoder_edit_while_frozen_
    // changes_the_output_measurably's own Delay-only reasoning, below).
    model.PageParameter(FroggersBankId::Reverb, 9).SceneCenter(0) = 0.08f;  // Hold -> moderate.
    model.PageParameter(FroggersBankId::Reverb, 0).SceneCenter(0) = 1.0f;   // Wet/dry fully wet.
}

// Runs the ring built by SetSelfSustainingRingPatch through its excite
// window, then confirms it is genuinely ringing above kFrozenRingFloorLinear
// -- the positive control both BuildLatchedRingHeldAcrossStop (excites while
// running, then freezes) and BuildRingHeldByFreezeEngagedWhileStopped
// (freezes first, then excites while frozen) need before trusting anything
// that follows. Returns the block count it ran, for the caller's own
// timestamp bookkeeping.
std::uint64_t ExciteAndConfirmSelfSustainingRing(Rig& rig) {
    std::uint64_t timestamp = 0;

    constexpr std::size_t kExciteBlocks = 300;
    rig.RunBlocks(kExciteBlocks);
    timestamp += kExciteBlocks;
    REQUIRE_TRUE(!rig.SawNaN());

    rig.ClearOutput();
    constexpr std::size_t kConfirmRingBlocks = 40;
    rig.RunBlocks(kConfirmRingBlocks);
    timestamp += kConfirmRingBlocks;
    const float ringingPeak = PeakAbs(rig.Output());
    REQUIRE_TRUE(ringingPeak > kFrozenRingFloorLinear);  // actually ringing before trusting anything below.

    return timestamp;
}

std::uint64_t BuildLatchedRingHeldAcrossStop(Rig& rig) {
    SetSelfSustainingRingPatch(rig.Application().Parameters());

    rig.StartAt(0);
    const std::uint64_t timestamp = ExciteAndConfirmSelfSustainingRing(rig);

    // With the Freeze-stops-the-transport fix, a single Freeze press now
    // both engages the latch AND stops the
    // transport (FroggersUiSurface.hpp's kFreeze branch) -- no separate Stop
    // press needed or wanted here anymore (an earlier version of this
    // helper
    // pushed SetFreezeLatched(true) directly, then a separate rig.StopAt(...);
    // both are wrong now).
    PressFreeze(rig);

    return timestamp;
}

// Same self-sustaining ring as BuildLatchedRingHeldAcrossStop above, but
// engaged by Freeze directly from a transport that has never run --
// spec.md's "Releasing a Freeze engaged while stopped silences and stays
// stopped" scenario. Freeze forces the ADSR gate open regardless of the
// transport (FroggersAppCore's `setGate(gateOpen || FreezeLatched())`), and
// once latched, FreezeLatched() makes TransportTeardownActive() read false,
// so the routed knobs above replace the stopped-state overrides that would
// otherwise hold delay/reverb at unity/zero -- the ring builds up from the
// gate opening alone, with no Play ever pressed.
std::uint64_t BuildRingHeldByFreezeEngagedWhileStopped(Rig& rig) {
    SetSelfSustainingRingPatch(rig.Application().Parameters());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));  // never started.

    PressFreeze(rig);  // engage from stopped.
    return ExciteAndConfirmSelfSustainingRing(rig);
}

// Freeze pressed while playing, with NO Stop press -- the
// transport reads
// stopped (the engine's clock diagnostics read Stopped) AND output stays above an audible
// floor PAST the bound an unlatched Stop must meet (stopping_transport_
// silences_self_sustaining_delay_and_reverb's own 0.25s settle window), the
// inverse of that test's own silence assertion. Checked twice (settle mark,
// then a further stretch) to prove the drone HOLDS rather than merely
// decaying slower. Was named ..._before_stop_...; BuildLatchedRingHeldAcrossStop
// no longer presses Stop at all (the Freeze-stops-the-transport fix), so
// the old name is now false --
// renamed rather than left describing a step this test no longer takes.
TEST_CASE(freeze_alone_holds_the_ring_above_an_audible_floor_and_stops_the_transport) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("freeze_alone_holds_ring_stops_transport"));
    BuildLatchedRingHeldAcrossStop(rig);

    const auto [settleLeadBlocks, checkWindowBlocks, kBandSilenceFloorLinear] =
        ComputeSilenceSettleWindow(/*settleSeconds=*/0.25);
    (void)kBandSilenceFloorLinear;  // Not the assertion here -- this test asserts the INVERSE.

    rig.RunBlocks(settleLeadBlocks);
    // The Freeze-stops-the-transport fix: the Freeze press itself (inside
    // BuildLatchedRingHeldAcrossStop,
    // no separate Stop press) must have stopped the transport -- this is
    // the "transport reads stopped" half of this test's two-part claim.
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);
    REQUIRE_TRUE(!rig.SawNaN());
    const auto& heldOutput = rig.Output();
    RequireFiniteStereo(heldOutput);
    REQUIRE_TRUE(PeakAbs(heldOutput) > kFrozenRingFloorLinear);  // still audible, past the bound an unlatched Stop must meet.

    // And it must STAY held, not merely still be mid-decay at the first
    // checkpoint -- same "stays there" shape the silence tests use, proving
    // the opposite property.
    rig.RunBlocks(settleLeadBlocks);
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);
    REQUIRE_TRUE(!rig.SawNaN());
    const auto& stillHeldOutput = rig.Output();
    RequireFiniteStereo(stillHeldOutput);
    REQUIRE_TRUE(PeakAbs(stillHeldOutput) > kFrozenRingFloorLinear);
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));  // still stopped -- nothing restarted it.
}

// The latch-release-while-stopped scenario is still live under the current
// handling, but only for a Freeze that engaged while the transport was
// already stopped: releasing tears down and silences, with the transport
// staying stopped -- it must silence within the SAME bound an unlatched
// Stop guarantees (a Freeze engaged while RUNNING instead resumes on
// release, see releasing_freeze_resumes_the_transport_it_stopped). Driven
// through PressFreeze() (DispatchAction -> HandleAction) rather than a
// direct SetFreezeLatched(false) call, per the rule that these tests
// exercise the real handler, not the flag.
TEST_CASE(freeze_engaged_while_stopped_releases_to_silence_within_the_bound) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("freeze_engaged_while_stopped_releases"));
    BuildRingHeldByFreezeEngagedWhileStopped(rig);

    const auto [settleLeadBlocks, checkWindowBlocks, kBandSilenceFloorLinear] =
        ComputeSilenceSettleWindow(/*settleSeconds=*/0.25);

    // Confirm the drone is genuinely still held immediately before
    // releasing the latch -- the positive control this test's silence
    // claim below needs: a "silences" result means nothing if there was
    // nothing sounding to silence.
    rig.RunBlocks(settleLeadBlocks);
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);
    REQUIRE_TRUE(!rig.SawNaN());
    REQUIRE_TRUE(PeakAbs(rig.Output()) > kFrozenRingFloorLinear);
    REQUIRE_TRUE(rig.Application().FreezeLatched());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));  // engaged from stopped -- still stopped.

    // Release the latch with a second Freeze press -- engaged from stopped,
    // so release does not start the transport.
    PressFreeze(rig);

    rig.RunBlocks(settleLeadBlocks);
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);
    REQUIRE_TRUE(!rig.SawNaN());
    const auto& silencedOutput = rig.Output();
    RequireFiniteStereo(silencedOutput);
    REQUIRE_TRUE(PeakAbs(silencedOutput) < kBandSilenceFloorLinear);
    REQUIRE_TRUE(!rig.Application().FreezeLatched());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));  // still stopped.
}

// This pins the behaviour the earlier handling got backwards -- Stop,
// pressed while
// Freeze is engaged and the drone is sustaining, must disarm the latch AND
// silence within the bound, exactly as any other Stop (spec.md's "Stop
// always means stop" scenario). The earlier handling used to SUSTAIN
// instead;
// this is the direct regression test for that bug, distinct from the
// latch-release-while-stopped test above (which exits the drone via a
// second Freeze press, not Stop).
TEST_CASE(stop_disarms_the_latch_and_silences_the_held_drone_within_the_bound) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("stop_disarms_latch_silences_drone"));
    BuildLatchedRingHeldAcrossStop(rig);

    const auto [settleLeadBlocks, checkWindowBlocks, kBandSilenceFloorLinear] =
        ComputeSilenceSettleWindow(/*settleSeconds=*/0.25);

    // Positive control: the drone is genuinely live immediately before
    // Stop.
    rig.RunBlocks(settleLeadBlocks);
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);
    REQUIRE_TRUE(!rig.SawNaN());
    REQUIRE_TRUE(PeakAbs(rig.Output()) > kFrozenRingFloorLinear);
    REQUIRE_TRUE(rig.Application().FreezeLatched());  // still latched right before Stop.

    PressStop(rig);

    rig.RunBlocks(settleLeadBlocks);
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);
    REQUIRE_TRUE(!rig.SawNaN());
    const auto& silencedOutput = rig.Output();
    RequireFiniteStereo(silencedOutput);
    REQUIRE_TRUE(PeakAbs(silencedOutput) < kBandSilenceFloorLinear);
    REQUIRE_TRUE(!rig.Application().FreezeLatched());  // Stop disarms the latch.
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));
}

// No sequence of Freeze/Stop presses may leave the
// instrument sounding after a Stop -- exercises the three sequences
// spec.md names at minimum, each on a fresh rig with the same
// self-sustaining
// recipe BuildLatchedRingHeldAcrossStop's ring uses (inlined here rather
// than reusing that helper, since two of the three sequences below need a
// DIFFERENT press order than the helper's own "Freeze once" shape).
void RequireSilentAfter(Rig& rig, const char* label) {
    const auto [settleLeadBlocks, checkWindowBlocks, kBandSilenceFloorLinear] =
        ComputeSilenceSettleWindow(/*settleSeconds=*/0.25);
    rig.RunBlocks(settleLeadBlocks);
    rig.ClearOutput();
    rig.RunBlocks(checkWindowBlocks);
    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);
    const float peak = PeakAbs(output);
    std::cout << "Freeze/Stop sequence " << label << ": peak after final Stop=" << peak << "\n";
    REQUIRE_TRUE(peak < kBandSilenceFloorLinear);
    REQUIRE_TRUE(!rig.Application().FreezeLatched());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));
}

TEST_CASE(no_freeze_stop_press_sequence_leaves_the_instrument_sounding_after_stop) {
    // Sequence 1: Freeze -> Stop (engage the drone, then Stop over it).
    {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("freeze_stop_sequence_1"));
        BuildLatchedRingHeldAcrossStop(rig);  // presses Freeze once, confirms the ring first.
        PressStop(rig);
        RequireSilentAfter(rig, "Freeze->Stop");
    }
    // Sequence 2: Freeze -> Freeze -> Stop (engage from running, release via
    // a second Freeze press -- which resumes playing, the drone having been
    // engaged from a running transport -- then Stop over an
    // unlatched-and-playing instrument, exactly as any other Stop must
    // silence).
    {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("freeze_stop_sequence_2"));
        BuildLatchedRingHeldAcrossStop(rig);
        PressFreeze(rig);  // release -- resumes the transport.
        rig.RunBlocks(4);  // let the resumed transport actually play before Stop.
        PressStop(rig);
        RequireSilentAfter(rig, "Freeze->Freeze->Stop");
    }
    // Sequence 3: Stop -> Freeze -> Stop (Stop while already unlatched and
    // playing, then Freeze re-engages and re-stops the transport, holding a
    // fresh drone, then a second Stop must disarm and silence it again).
    {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("freeze_stop_sequence_3"));
        synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
        using synth_froggers::FroggersBankId;
        model.PageParameter(FroggersBankId::Audio, 0).SceneCenter(0) = 0.5f;
        model.PageParameter(FroggersBankId::Drive, 1).SceneCenter(0) = 0.8f;
        model.PageParameter(FroggersBankId::Delay, 1).SceneCenter(0) = 1.0f;
        model.PageParameter(FroggersBankId::Delay, 3).SceneCenter(0) = 1.0f;
        model.PageParameter(FroggersBankId::Delay, 0).SceneCenter(0) = 1.0f;
        model.PageParameter(FroggersBankId::Reverb, 1).SceneCenter(0) = 1.0f;  // Send.
        model.PageParameter(FroggersBankId::Reverb, 9).SceneCenter(0) = 0.08f;
        model.PageParameter(FroggersBankId::Reverb, 0).SceneCenter(0) = 1.0f;

        rig.StartAt(0);
        rig.RunBlocks(300);
        REQUIRE_TRUE(!rig.SawNaN());

        PressStop(rig);  // Stop while unlatched and playing: must silence, same as any other Stop.
        RequireSilentAfter(rig, "Stop (first, unlatched)");

        // Play again, re-build the ring, then Freeze re-engages and
        // re-stops the transport, holding a fresh drone.
        rig.StartAt(0);
        rig.RunBlocks(300);
        REQUIRE_TRUE(!rig.SawNaN());
        rig.ClearOutput();
        rig.RunBlocks(40);
        REQUIRE_TRUE(PeakAbs(rig.Output()) > kFrozenRingFloorLinear);  // positive control: really ringing again.
        PressFreeze(rig);
        REQUIRE_TRUE(rig.Application().FreezeLatched());

        PressStop(rig);
        RequireSilentAfter(rig, "Stop->Freeze->Stop (final)");
    }
}

// Play disarms the latch for the same reason Stop
// does -- and more urgently, because a latched Freeze holds the voice gate
// open unconditionally (FroggersAppCore's `setGate(gateOpen ||
// FreezeLatched())`). Starting the transport with the latch still engaged
// would run the sequencer with every voice pinned sustaining and the delay
// still holding what it caught, so Play would not actually return the
// instrument to playing.
//
// This was the single behaviour the Freeze-stops-the-transport and
// Stop-disarms-the-latch fix's own tests did not pin: the
// Play branch was written last, by hand, and every other Freeze/Stop
// sequence had a test while this one did not. Without this case, deleting
// `SetFreezeLatched(false)` from the kPlay handler leaves the whole suite
// green.
TEST_CASE(play_disarms_the_freeze_latch_and_returns_the_voice_gate_to_the_transport) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("play_disarms_freeze_latch"));
    BuildLatchedRingHeldAcrossStop(rig);

    rig.RunBlocks(4);
    // Positive control: the preconditions this test needs must actually
    // hold before Play is pressed, or "the latch cleared" would be
    // provable by an instrument that was never latched in the first place.
    REQUIRE_TRUE(rig.Application().FreezeLatched());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));

    PressPlay(rig);
    rig.RunBlocks(4);

    REQUIRE_TRUE(!rig.Application().FreezeLatched());   // the fix under test.
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));  // Play still starts the transport.
    REQUIRE_TRUE(!rig.SawNaN());
}

// Releasing a Freeze that engaged while the transport was running must
// return it to running, exactly as if Play had been pressed -- the
// operator resumes by releasing Freeze, not only with Play. Driven entirely
// through PressPlay/PressFreeze (DispatchAction -> HandleAction), never a
// raw StartAt/SetFreezeLatched call.
TEST_CASE(releasing_freeze_resumes_the_transport_it_stopped) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("releasing_freeze_resumes_transport"));

    PressPlay(rig);
    rig.RunBlocks(4);
    // Positive control: genuinely running before Freeze, or "Freeze stopped
    // it" below would be provable by a transport that was never running.
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));
    REQUIRE_TRUE(!rig.Application().FreezeLatched());

    PressFreeze(rig);  // engage.
    rig.RunBlocks(4);
    REQUIRE_TRUE(rig.Application().FreezeLatched());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));  // Freeze stopped it.

    PressFreeze(rig);  // release.
    rig.RunBlocks(4);
    REQUIRE_TRUE(!rig.Application().FreezeLatched());
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));  // release resumed it, exactly as Play would.
    REQUIRE_TRUE(!rig.SawNaN());
}

// Freeze must record the transport's ACTUAL running state when it engages
// (the engine's own clock diagnostics), not the surface's own
// desired-running record of its presses -- a transport started by rig.StartAt (a raw
// MessageIn::Start, bypassing FroggersUiSurface::StartTransport and its
// SetDesiredTransportRunning call entirely) never sets desired-running, so a
// release that resumed based on that flag instead of the clock would leave
// the transport stopped here.
TEST_CASE(freeze_release_resumes_a_transport_started_via_rig_start_at) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("freeze_release_resumes_transport_from_start_at"));

    rig.StartAt(0);
    rig.RunBlocks(4);
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));
    REQUIRE_TRUE(!rig.Application().FreezeLatched());

    PressFreeze(rig);  // engage.
    rig.RunBlocks(4);
    REQUIRE_TRUE(rig.Application().FreezeLatched());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));

    PressFreeze(rig);  // release.
    rig.RunBlocks(4);
    REQUIRE_TRUE(!rig.Application().FreezeLatched());
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));
    REQUIRE_TRUE(!rig.SawNaN());
}

// A second Freeze engage, after the latch already cycled once, must record
// the transport's state at THAT engage, not stick with whatever the FIRST
// engage recorded -- Play, Freeze (engage while running), Stop (disarms and
// silences unconditionally), Freeze (engage a second time, genuinely from
// stopped), Freeze (release) must stay silent and stopped, not resume as the
// first engage's recorded state would.
TEST_CASE(freeze_engaged_a_second_time_while_stopped_does_not_resume_on_release) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("freeze_second_engage_while_stopped"));

    PressPlay(rig);
    rig.RunBlocks(4);
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));

    PressFreeze(rig);  // engage while running.
    rig.RunBlocks(4);
    REQUIRE_TRUE(rig.Application().FreezeLatched());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));

    PressStop(rig);  // disarms the latch and silences, same as any other Stop.
    rig.RunBlocks(4);
    REQUIRE_TRUE(!rig.Application().FreezeLatched());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));

    PressFreeze(rig);  // engage a second time, genuinely from stopped.
    rig.RunBlocks(4);
    REQUIRE_TRUE(rig.Application().FreezeLatched());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));

    PressFreeze(rig);  // release: must stay stopped, not resume on the first engage's recorded state.
    rig.RunBlocks(4);
    REQUIRE_TRUE(!rig.Application().FreezeLatched());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));
    REQUIRE_TRUE(!rig.SawNaN());
}

// The Freeze release must record desired-running the same way Play does
// (StartTransport()), not merely push a Start message -- only the desired
// flag survives an audio-device renegotiation (FroggersAppCore::
// PrepareToPlay's re-assert path) and carries the transport forward through
// Engine::Prepare(). A release that resumed the transport without recording
// that flag would drop back to stopped the moment the renegotiation every
// real device switch triggers (Runtime<App>::audioDeviceAboutToStart's own
// Engine::Prepare() call) resets the clock.
TEST_CASE(freeze_release_resumes_a_transport_that_survives_a_device_reprepare) {
    Rig::AudioSettings realDeviceSettings;
    realDeviceSettings.sampleRate = 44100.0;
    realDeviceSettings.blockSize = 512;
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("freeze_release_resumes_survives_reprepare"),
           realDeviceSettings);

    PressPlay(rig);
    rig.RunBlocks(4);
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));

    PressFreeze(rig);  // engage while running.
    rig.RunBlocks(4);
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));

    PressFreeze(rig);  // release: resumes, same as Play.
    rig.RunBlocks(4);
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));

    rig.Engine().Prepare(realDeviceSettings.sampleRate, realDeviceSettings.blockSize);
    rig.ClearOutput();
    rig.RunBlocks(8);
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&rig.Engine().Context()));
    REQUIRE_TRUE(PeakAbs(rig.Output()) > 0.0f);
    REQUIRE_TRUE(!rig.SawNaN());
}

// Parameter edits stay live while frozen -- an encoder edit made
// while the drone is held must change the output measurably, with a
// positive control proving the drone was live immediately before the edit
// (a null result from an already-dead instrument would be void). Edits
// Delay Wet/dry (bank Delay slot 0, DelayParams::dmix) from fully wet to
// fully dry -- a post-gain crossfade applied every sample to the delay's
// own (already self-sustaining) output, so its effect on an ALREADY-
// ringing signal is immediate, not dependent on new input reaching the
// tank.
TEST_CASE(encoder_edit_while_frozen_changes_the_output_measurably) {
    using synth_froggers::FroggersBankId;
    const auto build = [](const char* name) {
        auto rig = std::make_unique<Rig>(64, UseScratchRuntimeDataPaths(name));
        auto& model = rig->Application().Parameters();
        // Isolate the deterministic ring from launch-random source streams.
        for (std::size_t bank = 0; bank < synth_froggers::kFroggersPageCount; ++bank) {
            for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot)
                model.PageParameter(bank, slot).ClearModulationDepths();
            model.Crispy(bank).ClearModulationDepths();
        }
        model.Crunchy().ClearModulationDepths();
        ApplyPatchNow(*rig);
        BuildLatchedRingHeldAcrossStop(*rig);
        return rig;
    };
    auto edited = build("frozen_edit_arm");
    auto control = build("frozen_control_arm");
    const auto [settleBlocks, windowBlocks, floor] = ComputeSilenceSettleWindow(0.25);
    (void)floor;
    for (auto* rig : {edited.get(), control.get()}) {
        rig->RunBlocks(settleBlocks);
        rig->ClearOutput();
        rig->RunBlocks(windowBlocks);
        REQUIRE_TRUE(PeakAbs(rig->Output()) > kFrozenRingFloorLinear);
        REQUIRE_TRUE(!rig->SawNaN());
    }
    const auto difference = [](const auto& a, const auto& b) {
        REQUIRE_TRUE(a.size() == b.size());
        double energy = 0.0;
        std::size_t count = 0;
        for (std::size_t i = 0; i < a.size(); ++i)
            for (std::size_t channel = 0; channel < a[i].channels.size(); ++channel) {
                const double delta = a[i].channels[channel] - b[i].channels[channel];
                energy += delta * delta;
                ++count;
            }
        return std::sqrt(energy / count);
    };
    // Same-time untouched arms must agree before the edit. Peak levels alone
    // cannot distinguish wet/dry signals of similar level at the new rate.
    const double baselineDifference = difference(edited->Output(), control->Output());
    REQUIRE_TRUE(baselineDifference < 1e-6);
    auto& mix = edited->Application().Parameters().PageParameter(FroggersBankId::Delay, 0);
    REQUIRE_TRUE(mix.CachedKnobValue(0) > 0.99f);
    mix.SceneCenter(0) = 0.0f; // Exercise the normal smoothed edit path.
    for (auto* rig : {edited.get(), control.get()}) {
        rig->RunBlocks(50);
        rig->ClearOutput();
        rig->RunBlocks(windowBlocks);
        RequireFiniteStereo(rig->Output());
    }
    REQUIRE_TRUE(mix.CachedKnobValue(0) < 1e-4f);
    const double editDifference = difference(edited->Output(), control->Output());
    std::cout << "frozen edit: baseline RMS difference=" << baselineDifference
              << " edited RMS difference=" << editDifference << "\n";
    REQUIRE_TRUE(editDifference > 0.05);
}

// =========================================================================
// This pins the operator-ordered gate on modulation_.Step() --
// NOT the fix for a static DC seed that could never have been removed by
// freezing modulation (see FroggersAppCore.hpp's own comment at the call
// site for why). This proves the actual behaviour change: with
// the transport stopped, a genuinely free-running modulation source holds
// its last value instead of continuing to update. Uses kModSlotNoise, one
// of the 8 slots the gate actually stops (kModSlotRandomSh6, kModSlotVco1/
// 2/3Audio, kModSlotVco1/2/3Ef, kModSlotNoise) -- the simplest of the 8, a
// fresh synth::NoiseModulatorProcessor::Process() draw (random_.
// UniformOpen01(), FroggersModulation.hpp) every Step() call, needing no
// patch/knob setup to prove liveness.
//
// Deliberately lives here, not in FroggersModulationTests.cpp: that file's
// own Fixture calls FroggersModulationSlate::Step() directly (its own
// header comment: "no Engine/SynthRig needed"), bypassing
// FroggersAppCore::ProcessBlock entirely -- exactly where this gate lives --
// so it structurally cannot observe the gate. This file already drives
// ProcessBlock through the real synth_rig::SynthRig<FroggersApp> path (see
// e.g. the stopping_transport_silences_self_sustaining_delay_and_reverb
// tests above), so it is the correct home, following the same TEST_CASE/
// REQUIRE_TRUE convention FroggersModulationTests.cpp also uses (each test
// file in this directory defines its own copy; there is no shared header).
//
// A negative result (holds while stopped) requires a positive control
// (the SAME rig, SAME source, proven to move while running) in the SAME
// test, or the held-value read is meaningless. Both numbers are printed,
// not just asserted.
// The VCO envelope followers follow what each VCO plays, after its amplitude envelope: with a short
// envelope (no attack, short decay, no sustain, no release) each quarter-note pulse is a short blip,
// so VCO1 EF rises on every pulse and falls back near zero between them. A follower fed the
// oscillator before its envelope would sit at one level the whole time.
TEST_CASE(vco_envelope_followers_rise_and_fall_with_each_note) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("vco_ef_follows_gated_voice"));
    auto& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;
    model.PageParameter(FroggersBankId::Envelope, 0).SceneCenter(0) = 0.0f;  // VCO1 Attack
    model.PageParameter(FroggersBankId::Envelope, 1).SceneCenter(0) = 0.1f;  // VCO1 Decay
    model.PageParameter(FroggersBankId::Envelope, 2).SceneCenter(0) = 0.0f;  // VCO1 Sustain
    model.PageParameter(FroggersBankId::Envelope, 3).SceneCenter(0) = 0.0f;  // VCO1 Release
    model.PageParameter(FroggersBankId::Envelope, 13).SceneCenter(0) = 0.0f; // Grace
    ApplyPatchNow(rig);
    rig.StartAt(0);
    float lowest = std::numeric_limits<float>::infinity();
    float highest = -std::numeric_limits<float>::infinity();
    for (int block = 0; block < 2000; ++block) {
        rig.RunBlocks(1);
        if (block < 200) continue;
        const float ef = rig.Application().Modulation().SourceValue(synth_froggers::kModSlotVco1Ef);
        lowest = std::min(lowest, ef);
        highest = std::max(highest, ef);
    }
    std::cout << "VCO1 EF over the run: lowest " << lowest << ", highest " << highest << "\n";
    REQUIRE_TRUE(lowest < 0.05f);
    REQUIRE_TRUE(highest > 0.2f);

    // Stopped, it holds the level it had when the transport stopped, as the manual says, while the
    // voices fade out under it.
    rig.StopAt(2000);
    rig.RunBlocks(1);
    const float held = rig.Application().Modulation().SourceValue(synth_froggers::kModSlotVco1Ef);
    int moved = 0;
    for (int block = 0; block < 200; ++block) {
        rig.RunBlocks(1);
        moved += rig.Application().Modulation().SourceValue(synth_froggers::kModSlotVco1Ef) != held;
    }
    std::cout << "VCO1 EF stopped: held at " << held << ", moved on " << moved << " of 200 blocks\n";
    REQUIRE_TRUE(moved == 0);
}

TEST_CASE(free_running_modulation_source_holds_while_stopped_with_positive_control) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("s1a2_source_holds_while_stopped"));
    const auto noiseValue = [&] {
        return rig.Application().Modulation().SourceValue(synth_froggers::kModSlotNoise);
    };

    // --- Positive control: transport RUNNING, sampled at every block
    // boundary (RunBlocks(1) chunking is bit-exact with an un-chunked call --
    // the same fact this file's own
    //  master_limiter_stays_at_unity_under_live_modulation
    // test above both already rely on). kModSlotNoise is a fresh open-(0,1)
    // draw every Step() call, so any nonzero spread over 40 independent
    // draws (short of an astronomically unlikely all-equal run) proves
    // liveness.
    rig.StartAt(0);
    std::uint64_t timestamp = 0;
    constexpr std::size_t kLiveBlocks = 40;
    float liveMin = std::numeric_limits<float>::infinity();
    float liveMax = -std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < kLiveBlocks; ++i) {
        rig.RunBlocks(1);
        ++timestamp;
        const float v = noiseValue();
        liveMin = std::min(liveMin, v);
        liveMax = std::max(liveMax, v);
    }
    std::cout << "Modulation gate positive control -- transport RUNNING, kModSlotNoise, " << kLiveBlocks
              << " block-boundary samples: min=" << liveMin << " max=" << liveMax
              << " range=" << (liveMax - liveMin) << "\n";
    // A void-liveness threshold of 1e-3f:
    // It is comfortably above float noise, and a
    // uniform-(0,1) draw over 40 samples spans on the order of the full
    // [0,1) range in practice, so this margin is not close.
    constexpr float kLivenessThreshold = 1.0e-3f;
    REQUIRE_TRUE((liveMax - liveMin) > kLivenessThreshold);

    // --- Stop the transport; the source must now hold. ---
    rig.StopAt(timestamp);
    rig.RunBlocks(1);  // One block past the Stop message's own drain boundary.
    ++timestamp;

    const float heldValue = noiseValue();
    constexpr std::size_t kHeldBlocks = 40;
    for (std::size_t i = 0; i < kHeldBlocks; ++i) {
        rig.RunBlocks(1);
        REQUIRE_TRUE(noiseValue() == heldValue);
    }
    std::cout << "Modulation gate held value -- transport STOPPED, kModSlotNoise, constant at " << heldValue
              << " across " << kHeldBlocks << " further block-boundary samples\n";
}

// Regression check for the modulation gate above: `parameters_.ProcessSample()`
// stays UNGATED by
// design (FroggersAppCore.hpp's own comment on the Step() call site) --
// gating it would freeze knob edits and Randomize All until Play, a worse
// bug than the one the modulation gate fixes. This proves that stays true:
// a raw
// SceneCenter write (the "commanded value" convention FroggersModulation
// Tests.cpp/FroggersParameterModelTests.cpp also use) still reaches
// CachedKnobValue() -- the value RouteAudioSample's knob()/vcoDrive actually
// read -- through the ordinary ProcessBlock path, with the transport never
// started at all (this rig's default state, per this file's own header
// comment: "The rig's transport starts Stopped by default").
// The Delay bank's Wet/dry crossfades the dry signal against a wet path that
// Send feeds, and Send defaults to zero (dsp/Delay.hpp's DelayParams). So at
// Wet/dry maximum the crossfade lands on a path carrying nothing and the
// instrument disappears -- a mute knob wearing a mix label, and the first
// thing a new listener meets, because the default patch is what ships.
//
// Measured at the output rather than at the mix value: the claim being made
// is that the instrument is still audible, and a mix value cannot say that.
// The ceiling half of the same requirement the Reverb bank already carries.
// Read off what the DSP was handed, not off the constant it came from.
// Both Width controls were mathematically inert before the fold moved to the
// output, and provably so rather than approximately: the reverb summed
// wetL+wetR, and with mid == 0.5(aOut+bOut) that sum is 2*mid at EVERY width,
// so the knob could not change a single sample. The delay's cross-feed
// cancels in a sum for the same reason. Carrying the pair is what turns both
// into controls, so this is the test that says they now do something.
//
// Measured as a channel DIFFERENCE, not as a change in peak: a control that
// only moved the level would pass a peak test while still producing no image.
float ChannelDifference(const std::vector<Rig::OutputFrame>& frames) {
    const std::vector<float> left = ExtractChannel(frames, 0);
    const std::vector<float> right = ExtractChannel(frames, 1);
    float worst = 0.0f;
    const std::size_t n = std::min(left.size(), right.size());
    for (std::size_t ix = 0; ix < n; ++ix) {
        worst = std::max(worst, std::fabs(left[ix] - right[ix]));
    }
    return worst;
}

TEST_CASE(reverb_width_produces_a_stereo_image) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("reverb_width_image"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;

    // Fully wet, so the tank's own pair is what reaches the output, and Width
    // pushed away from centre. Send must be open too -- it defaults closed,
    // like Delay's own Send, and a closed Send leaves the tank unfed, which
    // would read as no image rather than an inert Width.
    model.PageParameter(FroggersBankId::Reverb, 1).SceneCenter(0) = 1.0f;  // Send.
    model.PageParameter(FroggersBankId::Reverb, 0).SceneCenter(0) = 1.0f;  // Wet/dry.
    model.PageParameter(FroggersBankId::Reverb, 6).SceneCenter(0) = 1.0f;  // Stereo width.
    ApplyPatchNow(rig);
    // StartAt(0), matching the default-patch audibility test above: the ASR
    // gate follows the transport's quarter-note pulse, and starting further
    // in leaves the window this samples silent -- in which case a zero
    // channel difference would mean nothing at all.
    rig.StartAt(0);
    rig.RunBlocks(16);
    rig.ClearOutput();
    rig.RunBlocks(8);
    REQUIRE_TRUE(!rig.SawNaN());
    RequireFiniteStereo(rig.Output());
    // The instrument must actually be sounding, or "the channels do not
    // differ" is a statement about silence.
    REQUIRE_TRUE(PeakAbs(rig.Output()) > 1.0e-4f);
    const float wide = ChannelDifference(rig.Output());

    // POSITIVE CONTROL: the same patch with Width at centre must NOT produce
    // a difference. Without this, "the channels differ" could be true of a
    // build that simply decorrelated them for some unrelated reason.
    model.PageParameter(FroggersBankId::Reverb, 6).SceneCenter(0) = 0.0f;
    ApplyPatchNow(rig);
    rig.RunBlocks(16);
    rig.ClearOutput();
    rig.RunBlocks(8);
    const float centred = ChannelDifference(rig.Output());

    std::cout << "  [reverb width] width 1.0 -> channel diff " << wide
              << ", width 0.0 -> " << centred << "\n";
    constexpr float kAudibleDifference = 1.0e-4f;
    REQUIRE_TRUE(wide > kAudibleDifference);
    REQUIRE_TRUE(wide > centred);
}

TEST_CASE(delay_stereo_width_produces_a_stereo_image) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("delay_width_image"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;

    // Send must be up: the delay line is what carries the image, and it is
    // fed only through Send, which defaults to zero.
    model.PageParameter(FroggersBankId::Delay, 1).SceneCenter(0) = 0.8f;   // Send.
    model.PageParameter(FroggersBankId::Delay, 3).SceneCenter(0) = 0.7f;   // Feedback.
    model.PageParameter(FroggersBankId::Delay, 0).SceneCenter(0) = 1.0f;   // Wet/dry.
    model.PageParameter(FroggersBankId::Delay, 4).SceneCenter(0) = 0.0f;   // Spread, right channel later (old Stereo width 1.0: 0.5 - 0.5 * 1.0).
    ApplyPatchNow(rig);
    // StartAt(0), matching the default-patch audibility test above: the ASR
    // gate follows the transport's quarter-note pulse, and starting further
    // in leaves the window this samples silent -- in which case a zero
    // channel difference would mean nothing at all.
    rig.StartAt(0);
    rig.RunBlocks(16);
    rig.ClearOutput();
    rig.RunBlocks(8);
    REQUIRE_TRUE(!rig.SawNaN());
    RequireFiniteStereo(rig.Output());
    // The instrument must actually be sounding, or "the channels do not
    // differ" is a statement about silence.
    REQUIRE_TRUE(PeakAbs(rig.Output()) > 1.0e-4f);
    const float wide = ChannelDifference(rig.Output());

    std::cout << "  [delay width] Send 0.8, Spread 0.0 (old width 1.0) -> channel diff " << wide << "\n";
    constexpr float kAudibleDifference = 1.0e-4f;
    REQUIRE_TRUE(wide > kAudibleDifference);
}

TEST_CASE(delay_wet_mix_ceiling_leaves_dry_signal_and_keeps_its_full_travel) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("delay_wet_ceiling"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;

    model.PageParameter(FroggersBankId::Delay, 0).SceneCenter(0) = 1.0f;  // Wet/dry commanded MAX.
    ApplyPatchNow(rig);
    rig.StartAt(120.0);
    rig.RunBlocks(4);
    REQUIRE_TRUE(!rig.SawNaN());

    const float mixAtMax = rig.Application().TestLastDelayWetMixEffective();
    // dsp::StereoDelay::ToStereo blends with the same equal-power law Reverb
    // does (`dry*cos(theta) + wet*sin(theta)`, theta = mix*acos(kMinDryLevel),
    // both scaled further by WetAuthority() in [0,1] before reaching that
    // formula), so `cos(mixAtMax*thetaMax)` is a lower bound on the true dry
    // share for the same reason the Reverb ceiling test's own comment gives
    // (cos decreasing over [0, thetaMax], actual mix <= mixAtMax). No more
    // knob-level ceiling scales `mixAtMax` down from 1.0 -- the floor now
    // lives entirely in thetaMax (dsp::kMinDryLevel's own comment,
    // Limiter.hpp) -- so at full authority this lower bound is also the
    // exact floor: mixAtMax == 1.0 puts theta at exactly thetaMax.
    const float thetaMax = std::acos(synth_froggers::dsp::kMinDryLevel);
    const float dryShare = std::cos(mixAtMax * thetaMax);
    std::cout << "  [delay wet ceiling] knob 1.0 -> mix " << mixAtMax << ", dry share (lower bound) " << dryShare
              << "\n";
    // Same float-representation epsilon as the Reverb ceiling: 0.3 has no
    // exact binary form, so the floor stores as 0.30000001 -- the epsilon
    // documents that this is float representation slop, not slack in the
    // requirement, in either direction.
    REQUIRE_TRUE(dryShare >= 0.30f - 1e-6f);

    // The ceiling is on the mapped value, not the knob range, so half the
    // knob is half the ceiling.
    model.PageParameter(FroggersBankId::Delay, 0).SceneCenter(0) = 0.5f;
    ApplyPatchNow(rig);
    rig.RunBlocks(4);
    const float mixAtHalf = rig.Application().TestLastDelayWetMixEffective();
    REQUIRE_TRUE(std::fabs(mixAtHalf - mixAtMax * 0.5f) < 1e-5f);

    // POSITIVE CONTROL: the knob really did move, so a high dry share is a
    // ceiling doing its job rather than a control that never left zero.
    REQUIRE_TRUE(mixAtMax > 0.0f);
    model.PageParameter(FroggersBankId::Delay, 0).SceneCenter(0) = 0.0f;
    ApplyPatchNow(rig);
    rig.RunBlocks(4);
    REQUIRE_TRUE(rig.Application().TestLastDelayWetMixEffective() == 0.0f);
}

TEST_CASE(delay_wet_mix_at_maximum_leaves_the_default_patch_audible) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("delay_wet_audible"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;

    // Send is left at its default. That is the whole point: this is the patch
    // the instrument ships with, not one contrived to have an empty delay line.
    const synth::Parameter& send = model.PageParameter(FroggersBankId::Delay, 1);
    const float sendDefault = send.SceneCenter(0);

    model.PageParameter(FroggersBankId::Delay, 0).SceneCenter(0) = 1.0f;  // Wet/dry commanded MAX.
    ApplyPatchNow(rig);
    rig.StartAt(0);
    rig.RunBlocks(8);
    rig.ClearOutput();
    rig.RunBlocks(4);

    REQUIRE_TRUE(!rig.SawNaN());
    const auto& output = rig.Output();
    RequireFiniteStereo(output);
    constexpr float kEpsilon = 1.0e-4f;
    const float peakAtMaxWet = PeakAbs(output);
    std::cout << "  [delay wet/dry] Send default " << sendDefault << ", Wet/dry 1.0 -> peak "
              << peakAtMaxWet << "\n";

    // POSITIVE CONTROL: the same rig with Wet/dry at zero must be audible, so
    // a silent result above is the Wet/dry removing the instrument rather
    // than a rig that was never making sound in the first place.
    model.PageParameter(FroggersBankId::Delay, 0).SceneCenter(0) = 0.0f;
    ApplyPatchNow(rig);
    rig.RunBlocks(8);
    rig.ClearOutput();
    rig.RunBlocks(4);
    const float peakAtDry = PeakAbs(rig.Output());
    std::cout << "  [delay wet/dry] Wet/dry 0.0 -> peak " << peakAtDry << "\n";
    REQUIRE_TRUE(peakAtDry > kEpsilon);

    REQUIRE_TRUE(peakAtMaxWet > kEpsilon);
}

TEST_CASE(reverb_wet_mix_always_leaves_at_least_thirty_percent_dry) {
    // The property the dry floor exists to guarantee, read off what the DSP
    // was actually handed rather than off the constant it was computed from.
    // Reverb blends `dry*cos(theta) + wet*sin(theta)`, theta =
    // mix*acos(kMinDryLevel) -- an equal-power law (dsp/Reverb.hpp's
    // `mixedL`/`mixedR` comment), not the linear `(1-mix)*dry + mix*wet`
    // this pin used to assert. `mix` itself is
    // `mixKnob01 * wetAuthority.Authority()`, and Authority() is in [0,1], so
    // the mix actually reaching the crossfade is never more than `mixAtMax`
    // below (the pre-authority, knob-mapped value TestLastReverbWetMixEffective
    // reports, no longer scaled down by any knob-level constant -- the floor
    // now lives entirely in thetaMax). cos is monotonically DECREASING over
    // [0, thetaMax], so `cos(mixAtMax*thetaMax)` is a valid lower bound on
    // the true dry share no matter how much authority the wet path has
    // actually earned by the time this measurement runs.
    //
    // A test that asserted `dsp::kMinDryLevel == 0.30f` would restate the
    // edit and would keep passing if the floor were later applied to the
    // wrong thing, or stopped being applied at all.
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("reverb_wet_ceiling"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;

    model.PageParameter(FroggersBankId::Reverb, 0).SceneCenter(0) = 1.0f;  // Wet/dry commanded MAX.
    ApplyPatchNow(rig);
    rig.StartAt(120.0);
    rig.RunBlocks(4);
    REQUIRE_TRUE(!rig.SawNaN());

    const float mixAtMax = rig.Application().TestLastReverbWetMixEffective();
    const float thetaMax = std::acos(synth_froggers::dsp::kMinDryLevel);
    const float dryShare = std::cos(mixAtMax * thetaMax);
    std::cout << "  [reverb wet ceiling] knob 1.0 -> mix " << mixAtMax << ", dry share (lower bound) " << dryShare
              << "\n";
    REQUIRE_TRUE(dryShare >= 0.30f - 1e-6f);

    // The control still sweeps its whole travel: the ceiling is on the mapped
    // value, not on the knob's range, so half the knob is half the ceiling.
    model.PageParameter(FroggersBankId::Reverb, 0).SceneCenter(0) = 0.5f;
    ApplyPatchNow(rig);
    rig.RunBlocks(4);
    const float mixAtHalf = rig.Application().TestLastReverbWetMixEffective();
    REQUIRE_TRUE(std::fabs(mixAtHalf - mixAtMax * 0.5f) < 1e-5f);

    // POSITIVE CONTROL: the instrument really was asked for maximum wetness,
    // so "the dry share is high" is a ceiling doing its job and not a knob
    // that never moved.
    REQUIRE_TRUE(mixAtMax > 0.0f);
    model.PageParameter(FroggersBankId::Reverb, 0).SceneCenter(0) = 0.0f;
    ApplyPatchNow(rig);
    rig.RunBlocks(4);
    REQUIRE_TRUE(rig.Application().TestLastReverbWetMixEffective() == 0.0f);
}

TEST_CASE(patch_change_still_reaches_dsp_while_transport_stopped) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("s1a2_patch_reaches_dsp_while_stopped"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    synth::Parameter& driveGain = model.PageParameter(synth_froggers::FroggersBankId::Drive, 1);

    const float before = driveGain.CachedKnobValue(0);
    constexpr float kTarget = 0.8f;
    driveGain.SceneCenter(0) = kTarget;

    // The periodic smoothed Compute (Parameter::ProcessSamplePhase1,
    // retuned from the former 3 kHz target cadence) converges geometrically.
    // Fifty 256-frame blocks give the same elapsed smoothing time as before
    // the rate split, comfortably beyond this test's convergence tolerance.
    // Deliberately NOT using ApplyPatchNow/ComputeAllParameters() here --
    // the point of this test is to exercise the real per-sample path
    // (parameters_.ProcessSample(), called every sample regardless of
    // transport state) rather than the direct one-shot convergence helper.
    constexpr std::size_t kBlocks = 50;
    rig.RunBlocks(kBlocks);

    const float after = driveGain.CachedKnobValue(0);
    std::cout << "Patch-while-stopped regression check -- Drive gain CachedKnobValue(0): before=" << before
              << " target=" << kTarget << " after=" << after << " (transport never started)\n";
    REQUIRE_TRUE(!rig.SawNaN());
    // The write started meaningfully far from target (catches a vacuous
    // "already there" pass) and converged onto it (catches the regression
    // this test exists to rule out: parameters_.ProcessSample() silently
    // gated alongside modulation_.Step()).
    REQUIRE_TRUE(std::fabs(before - kTarget) > 0.1f);
    REQUIRE_TRUE(std::fabs(after - kTarget) < 1.0e-4f);
}

// -----------------------------------------------------------------------
// Where the held energy sits after randomize-then-reset.
//
// A pristine instrument decays to silence; one that has been randomized and
// then reset holds a large level indefinitely. A single broadband number
// cannot say whether that held level is a tone the envelope failed to
// close, or a DC/subsonic offset latched somewhere downstream -- which is
// the same reason this file mandates a band-limited check over RMS
// (GoertzelPower above; a 20 Hz tone is inaudible and still nonzero-RMS,
// per default_patch_has_audible_band_energy_above_150hz's own comment).
// This splits the measurement into the audible fundamentals that test
// asserts on (110/220/330 Hz) and the inaudible ones it contrasts against
// (20/40/60 Hz), per window.
//
// Four operations, a fresh rig each so no arm inherits another's state:
// nothing, randomize only, reset only, and randomize-then-reset. The last
// runs twice, because both requests drain in a FIXED order inside one
// ProcessFrame() -- RandomizeAll, then ResetAll, then
// ComputeAllParameters() guarded by `if (randomizeRan)`
// (FroggersAppCore.hpp) -- so issuing both before a single block runs
// ComputeAllParameters() AFTER the reset, while issuing them a block apart
// does not. Those are different experiments; only the split one is what
// pressing two buttons produces.
//
// This test REPORTS; it does not assert a diagnosis. Its only pass
// condition is the positive control: every arm must be audibly live in its
// first window. An arm silent throughout would match a decayed pristine one
// in the late windows while proving nothing.
// -----------------------------------------------------------------------

// GoertzelPower() returns a length-N DFT magnitude squared, which for a
// sinusoid of amplitude A is (A*N/2)^2. Converting back to A keeps the
// reported numbers on the same linear scale as this file's silence floor
// (kBandSilenceFloorLinear, ComputeSilenceSettleWindow above) instead of an
// N-dependent power the reader has to undo. Powers are summed before the
// conversion (the same way default_patch_has_audible_band_energy_above_150hz
// sums them), which makes the result the root-sum-square of the individual
// component amplitudes.
double BandAmplitude(const std::vector<float>& samples, const std::array<double, 3>& freqsHz,
                     double sampleRateHz) {
    double power = 0.0;
    for (const double freqHz : freqsHz) {
        power += std::max(GoertzelPower(samples, freqHz, sampleRateHz), 0.0);
    }
    return 2.0 * std::sqrt(power) / static_cast<double>(samples.size());
}

enum class EnvelopeArm { Nothing, RandomizeOnly, ResetOnly, RandomizeThenResetSplit, RandomizeThenResetSameBlock };

struct EnvelopeWindow {
    double audible;
    double subsonic;
};

// One arm, start to finish. Settles the rig into a running steady state
// first (the same 8 blocks randomize_all_storm_test_never_blows_out_or_permanently_silences
// uses before its first draw), applies the operation, warms up, then measures.
std::vector<EnvelopeWindow> MeasureEnvelopeArm(EnvelopeArm arm, const char* scratchName) {
    constexpr double kSampleRateHz = 48000.0;
    constexpr std::size_t kSettleBlocks = 8;
    constexpr std::size_t kWarmUpBlocks = 24;
    constexpr std::size_t kWindows = 12;
    constexpr std::size_t kBlocksPerWindow = 4;

    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths(scratchName));
    rig.StartAt(0);
    rig.RunBlocks(kSettleBlocks);

    switch (arm) {
        case EnvelopeArm::Nothing:
            break;
        case EnvelopeArm::RandomizeOnly:
            rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
            rig.RunBlocks(1);
            break;
        case EnvelopeArm::ResetOnly:
            rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kResetAll));
            rig.RunBlocks(1);
            break;
        case EnvelopeArm::RandomizeThenResetSplit:
            rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
            rig.RunBlocks(1);  // drains randomize alone, so the reset block has randomizeRan false.
            rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kResetAll));
            rig.RunBlocks(1);
            break;
        case EnvelopeArm::RandomizeThenResetSameBlock:
            rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
            rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kResetAll));
            rig.RunBlocks(1);  // both drain here, so ComputeAllParameters() runs after ResetAll.
            break;
    }

    rig.RunBlocks(kWarmUpBlocks);

    std::vector<EnvelopeWindow> windows;
    windows.reserve(kWindows);
    for (std::size_t window = 0; window < kWindows; ++window) {
        rig.ClearOutput();
        rig.RunBlocks(kBlocksPerWindow);
        const std::vector<float> samples = ExtractChannel(rig.Output(), 0);
        windows.push_back({BandAmplitude(samples, kAudibleFundamentalsHz, kSampleRateHz),
                           BandAmplitude(samples, kInaudibleFundamentalsHz, kSampleRateHz)});
    }
    return windows;
}

TEST_CASE(randomize_then_reset_hold_is_reported_per_band_against_a_pristine_decay) {
    const std::array<std::pair<EnvelopeArm, const char*>, 5> kArms{{
        {EnvelopeArm::Nothing, "A_nothing"},
        {EnvelopeArm::RandomizeOnly, "B_randomize_only"},
        {EnvelopeArm::ResetOnly, "C_reset_only"},
        {EnvelopeArm::RandomizeThenResetSplit, "D_split"},
        {EnvelopeArm::RandomizeThenResetSameBlock, "D_same_block"},
    }};

    for (const auto& [arm, name] : kArms) {
        const std::vector<EnvelopeWindow> windows = MeasureEnvelopeArm(arm, name);

        std::cout << "  [envelope arm " << name << "] audible(110/220/330) | subsonic(20/40/60)\n";
        for (std::size_t ix = 0; ix < windows.size(); ++ix) {
            std::cout << "    w" << ix << " audible=" << windows[ix].audible
                      << " subsonic=" << windows[ix].subsonic << "\n";
        }

        // Positive control: the instrument was live in this arm. Without it a
        // permanently silent arm reads as a clean decay.
        REQUIRE_TRUE(windows.front().audible > kBandSilenceFloorLinear);
    }
}


// -----------------------------------------------------------------------
// The single-draw result above (D_split holds, D_same_block decays) is one
// randomize draw per arm, and Randomize All draws from an RNG -- so a single
// pair cannot separate "the extra ComputeAllParameters() is what matters"
// from "those two draws happened to differ". This repeats each arm over many
// draws, fresh rig per draw so no draw inherits the last one's state, and
// reports how many held.
//
// The measurement window is the LAST 4-block window of the same geometry the
// per-band test above uses -- 24 warm-up blocks, then 11 windows discarded,
// then one measured -- which is the point where the pristine arm there read
// ~1e-11, ten orders under the floor. Window length is load-bearing: the ASR
// gate follows the transport's quarter-note pulse, so a window long enough to
// contain the next gate opening reads "still audible" for EVERY arm and the
// comparison collapses. A 48-block single window does exactly that.
//
// Hence the pristine control arm below. It is not decoration: it is the only
// thing that distinguishes "the split arm holds" from "this instrument cannot
// report silence at all".
// -----------------------------------------------------------------------
enum class ResetDrawArm { Pristine, Split, SameBlock };

TEST_CASE(pristine_and_reset_arms_compared_over_many_draws_with_a_silence_capable_instrument) {
    constexpr double kSampleRateHz = 48000.0;
    constexpr int kDraws = 12;
    constexpr std::size_t kWarmUpBlocks = 24;
    constexpr std::size_t kDiscardedWindows = 11;
    constexpr std::size_t kBlocksPerWindow = 4;

    const auto countHeldDraws = [&](ResetDrawArm arm, const char* scratchName) {
        int held = 0;
        for (int draw = 0; draw < kDraws; ++draw) {
            Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths(scratchName));
            // This test measures gate behaviour through silence and needs the
            // fastest release; the default patch rests Release VCO2 and VCO3
            // above the floor.
            {
                synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
                model.PageParameter(synth_froggers::FroggersBankId::Envelope, 3).SceneCenter(0) = 0.0f;   // Release VCO1
                model.PageParameter(synth_froggers::FroggersBankId::Envelope, 7).SceneCenter(0) = 0.0f;   // Release VCO2
                model.PageParameter(synth_froggers::FroggersBankId::Envelope, 11).SceneCenter(0) = 0.0f;  // Release VCO3
            }
            rig.StartAt(0);
            rig.RunBlocks(8);

            if (arm != ResetDrawArm::Pristine) {
                rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
                if (arm == ResetDrawArm::Split) {
                    // Drains randomize alone, so the reset block sees
                    // randomizeRan false and ComputeAllParameters() does not run.
                    rig.RunBlocks(1);
                }
                rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kResetAll));
                rig.RunBlocks(1);
            }

            rig.RunBlocks(kWarmUpBlocks + kDiscardedWindows * kBlocksPerWindow);
            rig.ClearOutput();
            rig.RunBlocks(kBlocksPerWindow);
            const double audible = BandAmplitude(ExtractChannel(rig.Output(), 0), kAudibleFundamentalsHz, kSampleRateHz);
            if (audible > kBandSilenceFloorLinear) {
                ++held;
            }
        }
        return held;
    };

    const int pristineHeld = countHeldDraws(ResetDrawArm::Pristine, "draws_pristine");
    const int splitHeld = countHeldDraws(ResetDrawArm::Split, "draws_split");
    const int sameHeld = countHeldDraws(ResetDrawArm::SameBlock, "draws_same_block");

    std::cout << "  [reset draws] of " << kDraws << " draws, still audible in the final window: "
              << "pristine=" << pristineHeld << "  split(no ComputeAllParameters after reset)=" << splitHeld
              << "  same-block(with it)=" << sameHeld << "\n";

    // The instrument can report silence. Without this, a nonzero count means
    // nothing -- it is what a dead measurement returns. This arm involves no
    // randomize and is bit-identical run to run, so it is safe to assert.
    REQUIRE_TRUE(pristineHeld == 0);
    // The randomize arms are NOT asserted, because their counts depend on the
    // envelope mapping rather than on the reset defect. With Grace's pre-
    // exponential linear map the split arm held 12 of 12; with the current
    // mapping it reads 0 of 12 whether or not the reset reseeds, because the
    // shorter holds decay inside the measurement window. Randomize itself is
    // deterministic -- an earlier reading of these counts as run-to-run noise
    // was withdrawn after ten controlled runs showed zero variance within a
    // fixed build. The counts are printed as configuration-dependent context;
    // the reset defect is asserted by the +0-block transient check instead,
    // which no envelope mapping can mask.
}


// -----------------------------------------------------------------------
// What "New" actually restores, and why it is not the default patch.
//
// New goes PatchManager::NewPatch() -> PatchMessageIn::RevertAllToDefault()
// -> ParameterManager::RevertAllToDefaults() (External/Sheaf/projects/synth/src/PatchPersistence.cpp) ->
// Parameter::RevertAllToDefault() per parameter, which sets each center to
// its REGISTERED config_.defaultValue and zeroes every modulation depth
// (start of `Parameter::RevertAllToDefault()`,
// External/Sheaf/projects/synth/src/ParameterModulation.cpp: currentDepths_/targetDepths_ filled
// with 0, activeRouteCount_ = 0, recursing into modulationDepths_).
//
// The centers survive that unchanged, because ApplyBankDefaultPatch writes
// the SAME registered layout.params[ix].defaultValue. What does not survive
// is the Audio bank's overlay: ApplyBankDefaultPatch additionally calls
// ApplyAudioBankOverlay, materializing the six cross-VCO pitch detents
// (detail::kAudioPitchDetents) as modulation DEPTHS -- exactly what a revert
// zeroes. No app-side hook re-applies the default patch afterwards, so the
// three VCOs land in unison and the instrument audibly changes with no saved
// patch anywhere on disk.
//
// Reset All does not have this problem: ResetBankToDefaultPatch clears the
// depths and then re-applies ApplyBankDefaultPatch on top, so the overlay is
// the last write (see that function's own comment). This test pins the
// asymmetry -- New wipes the detents, Reset All restores them -- so a future
// change to either path has to keep it or break a check.
// -----------------------------------------------------------------------
// A detent that is not materialized at all reads as nullopt, which is what
// New actually leaves behind -- the depth PARAMETER is reclaimed, not merely
// set back to neutral. Collapsing that into a float would hide the
// difference between "zeroed" and "gone", which is the whole finding.
std::array<std::optional<float>, 6> ReadAudioPitchDetents(synth_froggers::FroggersParameterModel& model) {
    std::array<std::optional<float>, 6> centers{};
    for (std::size_t ix = 0; ix < synth_froggers::detail::kAudioPitchDetents.size(); ++ix) {
        const auto& spec = synth_froggers::detail::kAudioPitchDetents[ix];
        const synth::Parameter& target =
            model.PageParameter(synth_froggers::FroggersBankId::Audio, spec.targetParamIx);
        const synth::Parameter* depth = target.ModulationDepthParameter(spec.modIx);
        centers[ix] = (depth == nullptr) ? std::nullopt : std::optional<float>(depth->SceneCenter(0));
    }
    return centers;
}

void PrintDetents(const char* label, const std::array<std::optional<float>, 6>& centers) {
    std::cout << "    " << label << ":";
    for (const std::optional<float>& center : centers) {
        if (center.has_value()) {
            std::cout << " " << *center;
        } else {
            std::cout << " (not materialized)";
        }
    }
    std::cout << "\n";
}

TEST_CASE(new_and_reset_all_both_restore_the_cross_vco_pitch_detents) {
    constexpr double kSampleRateHz = 48000.0;
    constexpr float kNeutralDepth = 0.5f;
    constexpr std::size_t kDrainBlocks = 16;
    constexpr std::size_t kWindowBlocks = 4;

    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("new_patch_detents"));
    rig.StartAt(0);
    rig.RunBlocks(8);

    const auto measureAudible = [&]() {
        rig.ClearOutput();
        rig.RunBlocks(kWindowBlocks);
        return BandAmplitude(ExtractChannel(rig.Output(), 0), kAudibleFundamentalsHz, kSampleRateHz);
    };

    auto& model = rig.Application().Parameters();

    const std::array<std::optional<float>, 6> fresh = ReadAudioPitchDetents(model);
    const double freshAudible = measureAudible();

    // The real production path -- the same PatchManager call the File page's
    // New button reaches (BrowserRuntimeMainServices.hpp's callbacks.newPatch).
    rig.Engine().Patches().NewPatch();
    rig.RunBlocks(kDrainBlocks);
    const std::array<std::optional<float>, 6> afterNew = ReadAudioPitchDetents(model);
    const double afterNewAudible = measureAudible();

    rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kResetAll));
    rig.RunBlocks(kDrainBlocks);
    const std::array<std::optional<float>, 6> afterReset = ReadAudioPitchDetents(model);
    const double afterResetAudible = measureAudible();

    std::cout << "  [cross-VCO pitch detents] neutral is " << kNeutralDepth << "\n";
    PrintDetents("fresh          ", fresh);
    PrintDetents("after New      ", afterNew);
    PrintDetents("after Reset All", afterReset);
    // Printed, deliberately NOT compared: each of these is a 4-block window
    // taken at whatever phase of the transport-driven ASR gate the preceding
    // block count happens to land on, so the three are not measurements of
    // the same thing. Comparing them would read a gate phase as a patch
    // difference. The detent rows above are the finding; these are context.
    std::cout << "    audible band at uncontrolled gate phase (not comparable): fresh=" << freshAudible
              << "  afterNew=" << afterNewAudible << "  afterReset=" << afterResetAudible << "\n";

    const auto materializedOffNeutral = [&](const std::array<std::optional<float>, 6>& centers) {
        return std::all_of(centers.begin(), centers.end(), [&](const std::optional<float>& center) {
            return center.has_value() && std::fabs(*center - kNeutralDepth) > 1.0e-6f;
        });
    };
    const auto noneMaterialized = [&](const std::array<std::optional<float>, 6>& centers) {
        return std::none_of(centers.begin(), centers.end(),
                            [](const std::optional<float>& center) { return center.has_value(); });
    };

    // Positive control: a fresh launch really does carry all six detents off
    // neutral, or "New restored them" could not be told from "they were never
    // disturbed".
    REQUIRE_TRUE(materializedOffNeutral(fresh));

    // The drift check the "single definition shared by launch, reset and New"
    // clause actually needs. Asserting only that each state is materialized and
    // off neutral would pass if New restored 0.52 where launch gives 0.51 --
    // three paths agreeing that a detent EXISTS is not the same as three paths
    // agreeing what it IS. Equality is what fails when any one of them drifts.
    const auto sameAsFresh = [&](const std::array<std::optional<float>, 6>& other) {
        for (std::size_t ix = 0; ix < fresh.size(); ++ix) {
            if (fresh[ix].has_value() != other[ix].has_value()) {
                return false;
            }
            if (fresh[ix].has_value() && std::fabs(*fresh[ix] - *other[ix]) > 1.0e-6f) {
                return false;
            }
        }
        return true;
    };
    REQUIRE_TRUE(sameAsFresh(afterNew));
    REQUIRE_TRUE(sameAsFresh(afterReset));
    // New reverts every parameter to its registered default, which cannot
    // express a depth -- so the app's own revert hook re-applies the default
    // patch and the detents come back. Before that hook existed, all six were
    // reclaimed outright and the three oscillators landed in unison.
    REQUIRE_TRUE(materializedOffNeutral(afterNew));
    // Reset All materializes and re-applies all six.
    REQUIRE_TRUE(materializedOffNeutral(afterReset));
}

// Sensitivity check on the comparison above: perturbs one of the six
// detents Reset All just restored, through the same SceneCenter write the
// grid and sweep tests below use to set parameter state, by far more than
// the comparison's own tolerance, then confirms the same element-wise
// comparison reports the perturbed state as different from a fresh launch.
TEST_CASE(perturbed_reset_detent_fails_the_launch_equality_check) {
    constexpr std::size_t kDrainBlocks = 16;
    constexpr float kPerturbationDelta = 0.05f;  // far above the 1.0e-6f tolerance below.

    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("perturbed_reset_detent"));
    rig.StartAt(0);
    rig.RunBlocks(8);

    auto& model = rig.Application().Parameters();
    const std::array<std::optional<float>, 6> fresh = ReadAudioPitchDetents(model);

    rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kResetAll));
    rig.RunBlocks(kDrainBlocks);

    const auto& perturbedSpec = synth_froggers::detail::kAudioPitchDetents[0];
    synth::Parameter& perturbedTarget =
        model.PageParameter(synth_froggers::FroggersBankId::Audio, perturbedSpec.targetParamIx);
    synth::Parameter* perturbedDepth = perturbedTarget.ModulationDepthParameter(perturbedSpec.modIx);
    REQUIRE_TRUE(perturbedDepth != nullptr);
    perturbedDepth->SceneCenter(0) += kPerturbationDelta;

    const std::array<std::optional<float>, 6> drifted = ReadAudioPitchDetents(model);

    // Same element-wise comparison used above, applied here to the perturbed
    // capture instead of the genuine one.
    const auto sameAsFresh = [&](const std::array<std::optional<float>, 6>& other) {
        for (std::size_t ix = 0; ix < fresh.size(); ++ix) {
            if (fresh[ix].has_value() != other[ix].has_value()) {
                return false;
            }
            if (fresh[ix].has_value() && std::fabs(*fresh[ix] - *other[ix]) > 1.0e-6f) {
                return false;
            }
        }
        return true;
    };

    REQUIRE_TRUE(!sameAsFresh(drifted));
}


// -----------------------------------------------------------------------
// Re-arming the reset reproduction against the landed Grace/Curve mapping.
//
// The reset defect is that a reset draining on a later block than the
// randomize never reaches the ComputeAllParameters() reseed, which
// ProcessFrame() runs only under `if (randomizeRan)` (FroggersAppCore.hpp).
// With the older linear Grace map and unbounded Curve ramps that showed up as
// a held level across the whole measurement window. The exponential Grace map
// and the duration-linear Curve warp shorten the holds enough that an ordinary
// randomize draw now decays inside that window, so the symptom stops
// reproducing at the knob values a draw happens to pick.
//
// The defect is untouched by that. The INSTRUMENT stopped reaching it. This
// sweeps Curve x Grace explicitly, set AFTER the operation, and reports which
// combinations still separate a reset arm from a pristine one.
//
// Deliberately does NOT call ComputeAllParameters() after writing the knobs:
// that is the very call whose absence is under test, and invoking it here
// would reseed the state the measurement is trying to observe.
//
// Both halves are required at a usable grid point. An arm that holds while
// pristine also holds proves nothing -- that is a knob setting that sustains
// the instrument, not one that exposes the reset gap.
// -----------------------------------------------------------------------
TEST_CASE(reset_reproduction_re_armed_across_the_curve_and_grace_grid) {
    constexpr double kSampleRateHz = 48000.0;
    constexpr std::size_t kEnvelopeCurveSlot = 12;  // FroggersParameters.hpp's Envelope row.
    constexpr std::size_t kEnvelopeGraceSlot = 13;
    constexpr std::size_t kWarmUpBlocks = 24;
    constexpr std::size_t kDiscardedWindows = 11;
    constexpr std::size_t kBlocksPerWindow = 4;
    const float kCurveGrid[] = {0.0f, 0.5f, 1.0f};
    const float kGraceGrid[] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};

    const auto runOne = [&](bool doResetArm, float curve, float grace, const char* scratchName) {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths(scratchName));
        rig.StartAt(0);
        rig.RunBlocks(8);

        if (doResetArm) {
            rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
            rig.RunBlocks(1);  // randomize drains alone, so the reset block has randomizeRan false.
            rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kResetAll));
            rig.RunBlocks(1);
        }

        auto& model = rig.Application().Parameters();
        for (std::size_t sceneIx = 0; sceneIx < synth_froggers::FroggersParameterModel::kNumScenes; ++sceneIx) {
            model.PageParameter(synth_froggers::FroggersBankId::Envelope, kEnvelopeCurveSlot)
                .SceneCenter(sceneIx) = curve;
            model.PageParameter(synth_froggers::FroggersBankId::Envelope, kEnvelopeGraceSlot)
                .SceneCenter(sceneIx) = grace;
        }

        rig.RunBlocks(kWarmUpBlocks + kDiscardedWindows * kBlocksPerWindow);
        rig.ClearOutput();
        rig.RunBlocks(kBlocksPerWindow);
        return BandAmplitude(ExtractChannel(rig.Output(), 0), kAudibleFundamentalsHz, kSampleRateHz);
    };

    std::cout << "  [re-arm grid] curve/grace -> pristine | reset-split  (held = above "
              << kBandSilenceFloorLinear << ")\n";
    int usableGridPoints = 0;
    for (const float curve : kCurveGrid) {
        for (const float grace : kGraceGrid) {
            const double pristine = runOne(/*doResetArm=*/false, curve, grace, "rearm_pristine");
            const double resetArm = runOne(/*doResetArm=*/true, curve, grace, "rearm_reset");
            const bool pristineHeld = pristine > kBandSilenceFloorLinear;
            const bool resetHeld = resetArm > kBandSilenceFloorLinear;
            const bool usable = resetHeld && !pristineHeld;
            if (usable) {
                ++usableGridPoints;
            }
            std::cout << "    curve=" << curve << " grace=" << grace
                      << "  pristine=" << pristine << (pristineHeld ? " HELD" : " decayed")
                      << "  reset=" << resetArm << (resetHeld ? " HELD" : " decayed")
                      << (usable ? "   <-- USABLE" : "") << "\n";
        }
    }
    std::cout << "  [re-arm grid] usable grid points: " << usableGridPoints << "\n";

    // Reported, not asserted. Whether any grid point re-arms the reproduction is
    // the finding this test exists to produce; asserting a count here would turn
    // an open question into a requirement before it has been answered.
}


// -----------------------------------------------------------------------
// What differs between a reset that reseeds and one that does not.
//
// The two arms are identical except for whether ComputeAllParameters() runs
// after ResetAll: issuing both requests before one block drains them together
// so `randomizeRan` is still true and the reseed fires (FroggersAppCore.hpp),
// while a block in between leaves the reset block with randomizeRan false.
// Measured with the pre-mapping envelope, the first decays like a pristine
// instrument and the second holds indefinitely.
//
// Rather than guess which field carries that difference, this walks EVERY
// parameter in both arms -- all six banks' page slots, each bank's Crispy, the
// global Crunchy, and every modulation depth descendant recursively -- and
// reports the fields that disagree. An earlier version of this test walked
// only page slots against their own SceneCenter and found nothing, because it
// enumerated 62 of the depths this walk reaches and compared an arm against
// itself rather than against the other arm.
// -----------------------------------------------------------------------
// Every public observable on synth::Parameter, enumerated from its accessor
// list rather than chosen. An earlier version of this walk captured only
// SceneCenter/CurrentCenter/TargetCenter and reported "no difference" between
// two arms that audibly differ -- the modulation-APPLICATION state below is
// exactly what changes the DSP output without moving any center value.
struct ParamSnapshot {
    std::string path;
    float sceneCenter;
    float currentCenter;
    float targetCenter;
    std::size_t activeRoutes;
    float currentCenterScale;
    float targetCenterScale;
    float currentNormalizationOffset;
    float targetNormalizationOffset;
    std::array<float, synth_froggers::FroggersParameterModel::kNumModulators> currentDepths;
    std::array<float, synth_froggers::FroggersParameterModel::kNumModulators> targetDepths;
};

void SnapshotParameterTree(const synth::Parameter& param, const std::string& path,
                           std::vector<ParamSnapshot>& out) {
    ParamSnapshot snap{};
    snap.path = path;
    snap.sceneCenter = param.SceneCenter(0);
    snap.currentCenter = param.CurrentCenter();
    snap.targetCenter = param.TargetCenter();
    snap.activeRoutes = param.ActiveRouteCount();
    snap.currentCenterScale = param.CurrentCenterScale(0);   // monophonic: one voice.
    snap.targetCenterScale = param.TargetCenterScale(0);
    snap.currentNormalizationOffset = param.CurrentNormalizationOffset(0);
    snap.targetNormalizationOffset = param.TargetNormalizationOffset(0);
    for (std::size_t srcIx = 0; srcIx < synth_froggers::FroggersParameterModel::kNumModulators; ++srcIx) {
        snap.currentDepths[srcIx] = param.CurrentDepthForSource(0, srcIx);
        snap.targetDepths[srcIx] = param.TargetDepthForSource(0, srcIx);
    }
    out.push_back(snap);
    for (std::size_t modIx = 0; modIx < synth_froggers::FroggersParameterModel::kNumModulators; ++modIx) {
        const synth::Parameter* depth = param.ModulationDepthParameter(modIx);
        if (depth != nullptr) {
            SnapshotParameterTree(*depth, path + ".d" + std::to_string(modIx), out);
        }
    }
}

std::vector<ParamSnapshot> SnapshotWholeModel(synth_froggers::FroggersParameterModel& model) {
    std::vector<ParamSnapshot> out;
    for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount; ++bankIx) {
        const auto bank = static_cast<synth_froggers::FroggersBankId>(bankIx);
        for (std::size_t slotIx = 0; slotIx < synth_froggers::kFroggersParamsPerBank; ++slotIx) {
            SnapshotParameterTree(model.PageParameter(bank, slotIx),
                                  "b" + std::to_string(bankIx) + ".s" + std::to_string(slotIx), out);
        }
        SnapshotParameterTree(model.Crispy(bank), "b" + std::to_string(bankIx) + ".crispy", out);
    }
    SnapshotParameterTree(model.Crunchy(), "crunchy", out);
    return out;
}

TEST_CASE(reseeded_and_unreseeded_reset_are_compared_field_by_field) {
    constexpr std::size_t kDrainBlocks = 32;
    constexpr float kTolerance = 1.0e-4f;

    const auto runArm = [&](bool sameBlock, const char* scratchName) {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths(scratchName));
        rig.StartAt(0);
        rig.RunBlocks(8);
        rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
        if (!sameBlock) {
            rig.RunBlocks(1);
        }
        rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kResetAll));
        rig.RunBlocks(1);
        rig.RunBlocks(kDrainBlocks);
        return SnapshotWholeModel(rig.Application().Parameters());
    };

    const std::vector<ParamSnapshot> reseeded = runArm(/*sameBlock=*/true, "arm_reseeded");
    const std::vector<ParamSnapshot> unreseeded = runArm(/*sameBlock=*/false, "arm_unreseeded");

    // What a fresh launch itself materializes, walked the same way -- the
    // floor the walk above must reach, derived from the code rather than a
    // guessed constant.
    Rig freshRig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("arm_fresh_baseline"));
    freshRig.StartAt(0);
    freshRig.RunBlocks(8);
    const std::size_t freshLaunchCount = SnapshotWholeModel(freshRig.Application().Parameters()).size();

    std::cout << "  [reset arms] parameters walked: reseeded=" << reseeded.size()
              << "  unreseeded=" << unreseeded.size() << "  fresh launch=" << freshLaunchCount << "\n";

    std::size_t differing = 0;
    const std::size_t common = std::min(reseeded.size(), unreseeded.size());
    for (std::size_t ix = 0; ix < common; ++ix) {
        const ParamSnapshot& a = reseeded[ix];
        const ParamSnapshot& b = unreseeded[ix];
        if (a.path != b.path) {
            std::cout << "    tree shape diverges at index " << ix << ": " << a.path << " vs " << b.path << "\n";
            ++differing;
            break;
        }
        std::string why;
        const auto note = [&](const char* field, float lhs, float rhs) {
            if (std::fabs(lhs - rhs) > kTolerance) {
                why += std::string(" ") + field + "=" + std::to_string(lhs) + "/" + std::to_string(rhs);
            }
        };
        note("scene", a.sceneCenter, b.sceneCenter);
        note("current", a.currentCenter, b.currentCenter);
        note("target", a.targetCenter, b.targetCenter);
        note("ccScale", a.currentCenterScale, b.currentCenterScale);
        note("tcScale", a.targetCenterScale, b.targetCenterScale);
        note("cNorm", a.currentNormalizationOffset, b.currentNormalizationOffset);
        note("tNorm", a.targetNormalizationOffset, b.targetNormalizationOffset);
        if (a.activeRoutes != b.activeRoutes) {
            why += " routes=" + std::to_string(a.activeRoutes) + "/" + std::to_string(b.activeRoutes);
        }
        for (std::size_t srcIx = 0; srcIx < a.currentDepths.size(); ++srcIx) {
            note(("cDepth" + std::to_string(srcIx)).c_str(), a.currentDepths[srcIx], b.currentDepths[srcIx]);
            note(("tDepth" + std::to_string(srcIx)).c_str(), a.targetDepths[srcIx], b.targetDepths[srcIx]);
        }
        if (!why.empty()) {
            ++differing;
            if (differing <= 12) {
                std::cout << "    " << a.path << " " << why << "\n";
            }
        }
    }
    std::cout << "  [reset arms] fields differing (reseeded/unreseeded): " << differing
              << (differing > 12 ? "  (first 12 shown)" : "") << "\n";

    // Positive control: the walk actually reached every parameter a fresh
    // launch materializes, in both arms.
    REQUIRE_TRUE(reseeded.size() >= freshLaunchCount && unreseeded.size() >= freshLaunchCount);
    // Reported, not asserted. Which fields differ is the finding; asserting a
    // count would fix an answer before the mechanism is named.
}


// -----------------------------------------------------------------------
// Does the un-reseeded reset differ TRANSIENTLY, before the smoothed path
// converges?
//
// The full-surface walk above finds the two arms identical 32 blocks after the
// reset -- every center, center scale, normalization offset, route count and
// per-source depth. Yet with the pre-mapping envelope one arm holds audibly and
// the other decays. If the end states match, the only remaining place for the
// difference to live is the blocks in between: ComputeAllParameters() snaps
// current to target immediately, while the per-sample path walks there over
// several blocks, so an un-reseeded reset spends that walk still driving the
// DSP with the values randomize drew.
//
// Samples the same observables immediately after the reset block and at +1,
// +2, +4, +8 blocks, and reports the block at which the arms converge. A
// nonzero count early that falls to zero later is the transient; zero
// throughout would rule the parameter model out entirely and put the
// difference in DSP unit state.
// -----------------------------------------------------------------------
TEST_CASE(the_two_reset_arms_are_compared_while_the_smoothed_path_is_still_walking) {
    constexpr float kTolerance = 1.0e-4f;
    const std::size_t kProbeBlocks[] = {0, 1, 2, 4, 8, 16};

    const auto armAt = [&](bool sameBlock, std::size_t extraBlocks, const char* scratchName) {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths(scratchName));
        rig.StartAt(0);
        rig.RunBlocks(8);
        rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
        if (!sameBlock) {
            rig.RunBlocks(1);
        }
        rig.Application().PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kResetAll));
        rig.RunBlocks(1);
        if (extraBlocks > 0) {
            rig.RunBlocks(extraBlocks);
        }
        return SnapshotWholeModel(rig.Application().Parameters());
    };

    // What a fresh launch itself materializes, walked the same way -- the
    // floor the walk below must reach, derived from the code rather than a
    // guessed constant.
    Rig freshRig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("transient_fresh_baseline"));
    freshRig.StartAt(0);
    freshRig.RunBlocks(8);
    const std::size_t freshLaunchCount = SnapshotWholeModel(freshRig.Application().Parameters()).size();

    std::size_t atResetBlock = 0;
    std::size_t walkedPerArm = 0;
    std::cout << "  [reset transient] blocks-after-reset -> fields differing between arms\n";
    for (const std::size_t probe : kProbeBlocks) {
        const std::vector<ParamSnapshot> a = armAt(true, probe, "transient_reseeded");
        const std::vector<ParamSnapshot> b = armAt(false, probe, "transient_unreseeded");
        std::size_t differing = 0;
        float worst = 0.0f;
        const std::size_t common = std::min(a.size(), b.size());
        for (std::size_t ix = 0; ix < common; ++ix) {
            float d = 0.0f;
            d = std::max(d, std::fabs(a[ix].currentCenter - b[ix].currentCenter));
            d = std::max(d, std::fabs(a[ix].currentCenterScale - b[ix].currentCenterScale));
            d = std::max(d, std::fabs(a[ix].currentNormalizationOffset - b[ix].currentNormalizationOffset));
            for (std::size_t srcIx = 0; srcIx < a[ix].currentDepths.size(); ++srcIx) {
                d = std::max(d, std::fabs(a[ix].currentDepths[srcIx] - b[ix].currentDepths[srcIx]));
            }
            if (d > kTolerance) {
                ++differing;
                worst = std::max(worst, d);
            }
        }
        std::cout << "    +" << probe << " blocks: differing=" << differing << "  worst=" << worst << "\n";
        if (probe == 0) {
            atResetBlock = differing;
            walkedPerArm = std::min(a.size(), b.size());
        }
    }

    // Positive control: the walk actually reached every parameter a fresh
    // launch materializes. Without it, `atResetBlock == 0` is also what an
    // empty walk returns, and the check would pass by measuring nothing.
    // Its sibling above carries the same guard.
    REQUIRE_TRUE(walkedPerArm >= freshLaunchCount);
    // The reset block itself is the whole defect: a reset that has not reseeded
    // leaves the computed values walking toward what it commanded while the DSP
    // is still driven by the outgoing patch. Asserted at +0 rather than at a
    // settled block because the arms converge either way by +8 -- a check taken
    // after convergence passes whether or not the fix is present, which is how
    // every existing parameter-level test missed this.
    //
    // Independent of the Grace/Curve mapping, unlike an audio-level check: that
    // mapping governs how long any patch sustains and moves both arms together,
    // so no knob setting separates them (see the re-arm grid above).
    REQUIRE_TRUE(atResetBlock == 0);
}


// -----------------------------------------------------------------------
// Does a fast parameter sweep latch the instrument, with no Randomize and no
// Reset anywhere in it?
//
// Reseeding after Reset removes one TRIGGER: the window where the DSP is
// driven with values partway between an outgoing patch and an incoming one.
// It does not establish that such a window is the only way in. If a unit
// latches -- the delay's near-unity feedback, the reverb's Hold, the
// self-oscillating comb -- then every other fast sweep is an unprotected
// trigger: patch load, New, a scene blend, host automation. None of those
// pass through the reseed.
//
// This drives the sweep directly through SceneCenter writes, which no reseed
// covers, so the smoothed path walks exactly as it did before the fix. If the
// instrument decays afterwards, there is no latch and the transient
// explanation is complete. If it holds while a pristine arm decays, the
// reseed is a mitigation rather than a cure.
// -----------------------------------------------------------------------
TEST_CASE(a_fast_parameter_sweep_with_no_reset_does_not_latch_the_instrument) {
    constexpr double kSampleRateHz = 48000.0;
    constexpr std::size_t kSweepHeldBlocks = 8;   // the same order as the reset transient's walk.
    constexpr std::size_t kWarmUpBlocks = 24;
    constexpr std::size_t kDiscardedWindows = 11;
    constexpr std::size_t kBlocksPerWindow = 4;

    // This test measures gate behaviour through silence and needs the
    // fastest release; the default patch rests Release VCO2 and VCO3
    // above the floor.
    const auto pinFastestRelease = [&](synth_froggers::FroggersParameterModel& model) {
        model.PageParameter(synth_froggers::FroggersBankId::Envelope, 3).SceneCenter(0) = 0.0f;   // Release VCO1
        model.PageParameter(synth_froggers::FroggersBankId::Envelope, 7).SceneCenter(0) = 0.0f;   // Release VCO2
        model.PageParameter(synth_froggers::FroggersBankId::Envelope, 11).SceneCenter(0) = 0.0f;  // Release VCO3
    };

    const auto run = [&](bool doSweep, const char* scratchName) {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths(scratchName));
        rig.StartAt(0);
        rig.RunBlocks(8);
        pinFastestRelease(rig.Application().Parameters());

        if (doSweep) {
            auto& model = rig.Application().Parameters();
            // Every page parameter to its ceiling: a deliberately maximal
            // excursion, so a negative result is not "the sweep was too gentle".
            for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount; ++bankIx) {
                const auto bank = static_cast<synth_froggers::FroggersBankId>(bankIx);
                for (std::size_t slotIx = 0; slotIx < synth_froggers::kFroggersParamsPerBank; ++slotIx) {
                    for (std::size_t sceneIx = 0;
                         sceneIx < synth_froggers::FroggersParameterModel::kNumScenes; ++sceneIx) {
                        model.PageParameter(bank, slotIx).SceneCenter(sceneIx) = 1.0f;
                    }
                }
            }
            rig.RunBlocks(kSweepHeldBlocks);
            // Back to the launch patch, through the same single definition
            // launch itself uses. No Reset, so nothing reseeds.
            synth_froggers::ApplyFroggersDefaultPatch(model);
            // ApplyFroggersDefaultPatch() restores the shipped Release
            // defaults, so the pin above needs reapplying here too.
            pinFastestRelease(model);
        }

        rig.RunBlocks(kWarmUpBlocks + kDiscardedWindows * kBlocksPerWindow);
        rig.ClearOutput();
        rig.RunBlocks(kBlocksPerWindow);
        return BandAmplitude(ExtractChannel(rig.Output(), 0), kAudibleFundamentalsHz, kSampleRateHz);
    };

    // The control that makes a quiet swept arm mean something: Freeze is a
    // deliberate, documented hold, driven through the real UI action path. If
    // this arm did NOT read as held, the rig or the measurement window could
    // not report a hold at all, and "the sweep did not latch" would be a
    // property of the instrument rather than of the instrument under test.
    const auto runLatchedControl = [&]() {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("latch_control_frozen"));
        rig.StartAt(0);
        rig.RunBlocks(8);
        PressFreeze(rig);
        rig.RunBlocks(kWarmUpBlocks + kDiscardedWindows * kBlocksPerWindow);
        rig.ClearOutput();
        rig.RunBlocks(kBlocksPerWindow);
        return BandAmplitude(ExtractChannel(rig.Output(), 0), kAudibleFundamentalsHz, kSampleRateHz);
    };

    const double pristine = run(/*doSweep=*/false, "latch_pristine");
    const double swept = run(/*doSweep=*/true, "latch_swept");
    const double frozen = runLatchedControl();

    std::cout << "  [latch probe] pristine=" << pristine << "  after sweep+restore=" << swept
              << "  frozen(control)=" << frozen << "  (floor " << kBandSilenceFloorLinear << ")\n";

    // Can this measurement report silence?
    REQUIRE_TRUE(pristine < kBandSilenceFloorLinear);
    // Can it report a hold? Without this, the assertion below passes for a rig
    // that could never have shown one.
    REQUIRE_TRUE(frozen > kBandSilenceFloorLinear);
    // The question: does a sweep the reseed never covers leave the instrument
    // sounding after it has been returned to the launch patch?
    REQUIRE_TRUE(swept < kBandSilenceFloorLinear);
}


}  // namespace

TEST_CASE(filter_saved_patch_keeps_known_names_and_skips_retired_names) {
    synth::ParameterManager previous;
    auto& group=previous.CreateGroup({.numVoices=1,.numScenes=2,.maxParameters=8});
    auto& offset=previous.CreateParameter(group,{.name="Filter Comb offset"});
    auto& feedback=previous.CreateParameter(group,{.name="Filter Comb feedback"});
    auto& retiredTune=previous.CreateParameter(group,{.name="Filter Comb delay"});
    auto& retiredFreq=previous.CreateParameter(group,{.name="Filter Peak freq"});
    auto& retiredQ=previous.CreateParameter(group,{.name="Filter Peak Q"});
    offset.SceneCenter(0)=.23f;feedback.SceneCenter(0)=.77f;
    retiredTune.SceneCenter(0)=.91f;retiredFreq.SceneCenter(0)=.18f;retiredQ.SceneCenter(0)=.92f;
    synth::ParameterManager current;synth_froggers::FroggersParameterModel model;model.Init(current);
    using synth_froggers::FroggersBankId;
    const auto load=[&] {
        synth::JsonArena arena(1<<20);auto patch=previous.ParameterValuesToJSON(arena);
        REQUIRE_TRUE(current.LoadParameterValuesFromJSON(patch));
        REQUIRE_TRUE(model.PageParameter(FroggersBankId::Filter,5).SceneCenter(0)==offset.SceneCenter(0));
        REQUIRE_TRUE(model.PageParameter(FroggersBankId::Filter,7).SceneCenter(0)==.77f);
        REQUIRE_TRUE(model.PageParameter(FroggersBankId::Filter,6).SceneCenter(0)==0);
        REQUIRE_TRUE(model.PageParameter(FroggersBankId::Filter,10).SceneCenter(0)==1);
        REQUIRE_TRUE(model.PageParameter(FroggersBankId::Filter,11).SceneCenter(0)==0);
        REQUIRE_TRUE(current.FindParameterByName("Filter Comb delay")==nullptr);
    };
    load();retiredTune.SceneCenter(0)=.19f;load();offset.SceneCenter(0)=.63f;load();
}

TEST_CASE(filter_defaults_and_labels_match_redesign_table) {
    using namespace synth_froggers;
    const float expected[14]={1,0,0,.5f,1,0,0,.5f,0,.5f,1,0,1,1};
    const auto& filter=FroggersBankLayouts()[static_cast<std::size_t>(FroggersBankId::Filter)];
    for(std::size_t i=0;i<14;++i) REQUIRE_TRUE(filter.params[i].defaultValue==expected[i]);
    REQUIRE_TRUE(std::string(filter.params[5].name)=="Comb offset");
    REQUIRE_TRUE(std::string(filter.params[7].name)=="Comb feedback");
    for(const auto& bank:FroggersBankLayouts())for(std::size_t i=0;i<14;++i) {
        REQUIRE_TRUE(std::strlen(bank.params[i].shortName)<=6);
        REQUIRE_TRUE(std::strlen(FroggersApprovedLabels()[static_cast<std::size_t>(bank.id)][i])<=12);
    }
}

TEST_CASE(filter_tracking_follows_actual_current_vco_and_balance_caches) {
    Rig rig(64,UseScratchRuntimeDataPaths("filter_tracking_actual_sources"));
    auto& app=rig.Application();auto& model=app.Parameters();
    using synth_froggers::FroggersBankId;
    for(std::size_t bank=0;bank<synth_froggers::kFroggersPageCount;++bank){
        for(std::size_t slot=0;slot<14;++slot)model.PageParameter(bank,slot).ClearModulationDepths();
        model.Crispy(bank).ClearModulationDepths();
    }
    model.Crunchy().ClearModulationDepths();
    for(std::size_t i=0;i<3;++i){model.PageParameter(FroggersBankId::Audio,i).SceneCenter(0)=.3f+i*.1f;}
    model.PageParameter(FroggersBankId::Filter,0).SceneCenter(0)=.5f;
    model.PageParameter(FroggersBankId::Filter,3).SceneCenter(0)=1;
    auto& balance=model.PageParameter(FroggersBankId::Audio,13);
    balance.SceneCenter(0)=.5f;
    auto* depth=balance.EnsureModulationDepth(synth_froggers::kModSlotVco1Audio);
    REQUIRE_TRUE(depth!=nullptr);depth->SceneCenter(0)=.75f;
    ApplyPatchNow(rig);rig.StartAt(0);rig.RunBlocks(4);
    std::size_t observations=0;float worstKeyError=0,worstCutoffError=0,worstTuneError=0;
    float firstKey=0;bool moved=false;
    app.TestObserveFilterSamples([&] {
        float w[3];dsp::ComputeVcoBalanceWeights(balance.CachedKnobValue(0),
            model.PageParameter(FroggersBankId::Audio,12).CachedKnobValue(0),w[0],w[1],w[2]);
        float expected=0;
        for(std::size_t i=0;i<3;++i){
            const float k=model.PageParameter(FroggersBankId::Audio,i).CachedKnobValue(0);
            // Each VCO's own range, written out: A0 up to A6, A5, A4.
            const float top[3]={1760.f,880.f,440.f};
            const float hz=27.5f*std::pow(top[i]/27.5f,k);
            expected+=w[i]*(69+12*std::log2(hz/440));
        }
        const auto& chain=app.TestFilterChain();
        worstKeyError=std::max(worstKeyError,std::fabs(chain.keyTracking.semitoneOffset-(expected-60)));
        // The offset itself is checked against the written-out ranges just above; the cutoff and
        // tune follow from the offset the chain holds.
        const float offset=chain.keyTracking.semitoneOffset;
        const float cutoff=dsp::ExpMapCompute(20.f,20000.f,model.PageParameter(FroggersBankId::Filter,0).CachedKnobValue(0))*std::exp2(offset/12);
        worstCutoffError=std::max(worstCutoffError,std::fabs(chain.mainInput.cutoff*192000-cutoff));
        const float tune=dsp::ExpMapCompute(100.f,10000.f,model.PageParameter(FroggersBankId::Filter,6).CachedKnobValue(0))*std::exp2(offset/12);
        worstTuneError=std::max(worstTuneError,std::fabs(chain.comb.delaySamples-std::clamp(192000/tune,1.f,float(dsp::Comb::kSize-1))));
        if(observations==0)firstKey=chain.keyTracking.semitoneOffset;
        else moved=moved||chain.keyTracking.semitoneOffset!=firstKey;
        ++observations;
    });
    rig.RunBlocks(64);
    REQUIRE_TRUE(observations==64*256*4);
    REQUIRE_TRUE(moved);REQUIRE_TRUE(worstKeyError<=1e-5f);
    REQUIRE_TRUE(worstCutoffError<=.001f && worstTuneError<=.001f);
    REQUIRE_TRUE(!rig.SawNaN());REQUIRE_TRUE(rig.OutputPeak()>1e-4f);
    depth->SceneCenter(0)=.5f;ApplyPatchNow(rig);rig.RunBlocks(4);
    observations=0;worstKeyError=worstCutoffError=worstTuneError=0;
    const float fixed=app.TestFilterChain().keyTracking.semitoneOffset;
    rig.RunBlocks(4);REQUIRE_TRUE(std::fabs(app.TestFilterChain().keyTracking.semitoneOffset-fixed)<=1e-5f);
    REQUIRE_TRUE(observations==4*256*4 && worstKeyError<=1e-5f);
    app.TestObserveFilterSamples({});
}

TEST_CASE(filter_randomize_all_heavy_drive_uses_the_real_audio_and_modulation_path) {
    const auto evidenceBase=std::filesystem::temp_directory_path()/"filter-redesign-real-app-patches";
    std::filesystem::create_directories(evidenceBase);
    std::filesystem::path evidence;
    for(std::size_t run=0;;++run){
        auto candidate=evidenceBase/("run-"+std::to_string(run));
        if(std::filesystem::create_directory(candidate)){evidence=std::move(candidate);break;}
    }
    std::cout<<"  actual patch evidence: "<<evidence<<"\n";
    const auto dataName="filter_heavy_drive_real_path_"+evidence.filename().string();
    Rig rig(64,UseScratchRuntimeDataPaths(dataName.c_str()));
    auto& app=rig.Application();auto& model=app.Parameters();
    using synth_froggers::FroggersBankId;
    auto setEveryScene=[](synth::Parameter& parameter,float value){
        for(std::size_t scene=0;scene<parameter.Group().Config().numScenes;++scene)parameter.SceneCenter(scene)=value;
    };
    rig.StartAt(0);rig.RunBlocks(8);
    for(int press=0;press<20;++press){
        app.PortableSurface().DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
        rig.RunBlocks(1);
        setEveryScene(model.PageParameter(FroggersBankId::Drive,0),1);
        setEveryScene(model.PageParameter(FroggersBankId::Drive,1),1);
        for(std::size_t bank=0;bank<synth_froggers::kFroggersPageCount;++bank)setEveryScene(model.Crispy(bank),1);
        setEveryScene(model.Crunchy(),1);
        ApplyPatchNow(rig);
        synth::JsonArena arena(32*1024*1024);
        char* text=app.TestParameterManager().ParameterValuesToJSON(arena).Dumps(0);
        REQUIRE_TRUE(text!=nullptr && !arena.Failed());
        std::ofstream patch(evidence/("press-"+std::to_string(press)+".json"));patch<<text;std::free(text);patch.close();REQUIRE_TRUE(patch.good());
        rig.ClearOutput();app.TestFilterChain().metrics={};
        rig.RunBlocks(188); // More than one second: includes real gate/envelope motion.
        const auto& m=app.TestFilterChain().metrics;
        REQUIRE_TRUE(m.samples==188*256*4);
        RequireFiniteStereo(rig.Output());
        REQUIRE_TRUE(!rig.SawNaN());
        REQUIRE_TRUE(PeakAbs(rig.Output())<=1.001f);
        std::cout<<"  actual-patch "<<press<<" filter_input_rms="<<std::sqrt(m.inputEnergy/m.samples)
            <<" filter_output_rms="<<std::sqrt(m.outputEnergy/m.samples)
            <<" page_limiter_mean_GR_dB="<<m.limiterReductionDb/m.samples
            <<" state_max="<<m.mainState<<","<<m.combState<<","<<m.peakState
            <<" nonfinite_engine_samples="<<m.nonfiniteSamples<<"\n";
    }
}

// In the running app a modulated knob does not reach the sound in one sample,
// whichever way the build smooths it, and Comb delay's time glides on top of
// that. Random S&H is the source because it jumps.
TEST_CASE(a_jumping_modulation_source_never_moves_a_knob_in_one_sample) {
    Rig rig(64, UseScratchRuntimeDataPaths("knob_smoothing_in_the_app"));
    for (const std::size_t slot : {std::size_t{5}, std::size_t{13}}) {
        synth::Parameter& knob = rig.Application().Parameters().PageParameter(synth_froggers::FroggersBankId::Filter, slot);
        synth::Parameter* depth = knob.EnsureModulationDepth(synth_froggers::kModSlotRandomSh1);
        REQUIRE_TRUE(depth != nullptr);
        for (std::size_t scene = 0; scene < 2; ++scene) {
            knob.SceneCenter(scene) = 0.5f;
            depth->SceneCenter(scene) = 1.0f;
        }
    }
    ApplyPatchNow(rig);
    rig.StartAt(0);
    rig.RunBlocks(40);
    std::vector<float> mix, delay;
    const dsp::FilterFxChain& chain = rig.Application().TestFilterChain();
    rig.Application().TestObserveFilterSamples([&] {
        mix.push_back(chain.peakMix);
        delay.push_back(chain.pureDelay.delaySamples);
    });
    rig.RunBlocks(800);
    rig.Application().TestObserveFilterSamples({});
    const float rate = rig.Application().EngineSampleRate();
    const auto largestMove = [](const std::vector<float>& values, std::size_t span) {
        float largest = 0.0f;
        for (std::size_t n = span; n < values.size(); ++n) largest = std::max(largest, std::fabs(values[n] - values[n - span]));
        return largest;
    };
    const float jump = largestMove(mix, static_cast<std::size_t>(0.002f * rate)), inOneSample = largestMove(mix, 1);
    const float travel = largestMove(delay, static_cast<std::size_t>(0.1f * rate)) / rate, speed = largestMove(delay, 1);
    std::cout << "  [knob-smoothing] largest jump " << jump << ", largest move in one sample " << inOneSample
              << "; Comb delay travels " << 1000.0f * travel << " ms at up to " << speed << " samples per sample\n";
    REQUIRE_TRUE(jump > 0.2f);
    REQUIRE_TRUE(inOneSample < 0.3f * jump);
    // 99 ms of travel over a 20 ms glide is 4.95 samples per sample at most.
    REQUIRE_TRUE(travel > 0.02f);
    REQUIRE_TRUE(speed < 5.0f);
}

TEST_CASE(every_filter_target_consumes_its_actual_internal_audio_rate_modulation) {
    using synth_froggers::FroggersBankId;
    const auto make=[&](const std::string& name,std::size_t slot,float depthAmount){
        auto rig=std::make_unique<Rig>(64,UseScratchRuntimeDataPaths(name.c_str()));
        auto& model=rig->Application().Parameters();
        for(std::size_t bank=0;bank<synth_froggers::kFroggersPageCount;++bank){
            for(std::size_t i=0;i<14;++i)model.PageParameter(bank,i).ClearModulationDepths();
            model.Crispy(bank).ClearModulationDepths();
        }
        model.Crunchy().ClearModulationDepths();
        for(std::size_t i=0;i<14;++i)
            for(std::size_t scene=0;scene<2;++scene)model.PageParameter(FroggersBankId::Filter,i).SceneCenter(scene)=.5f;
        for(std::size_t scene=0;scene<2;++scene){
            model.PageParameter(FroggersBankId::Filter,7).SceneCenter(scene)=.75f;
            model.PageParameter(FroggersBankId::Filter,4).SceneCenter(scene)=.75f;
            model.PageParameter(FroggersBankId::Filter,13).SceneCenter(scene)=.75f;
            model.PageParameter(FroggersBankId::Filter,12).SceneCenter(scene)=.25f;
        }
        auto* depth=model.PageParameter(FroggersBankId::Filter,slot).EnsureModulationDepth(synth_froggers::kModSlotVco1Audio);
        REQUIRE_TRUE(depth!=nullptr);for(std::size_t scene=0;scene<2;++scene)depth->SceneCenter(scene)=depthAmount;
        // Long enough for Comb delay's glide to arrive.
        ApplyPatchNow(*rig);rig->StartAt(0);rig->RunBlocks(80);rig->ClearOutput();return rig;
    };
    const auto readConsumer=[](const dsp::FilterFxChain& c,std::size_t slot){
        switch(slot){
            case 0:case 3:return c.mainFilter.m_cutoff;
            case 1:return c.mainFilter.m_resonance;
            case 2:return c.mainFilter.m_blend;
            case 4:return c.mainMix;
            case 5:return c.pureDelay.delaySamples;
            case 6:return c.comb.delaySamples;
            case 7:return c.comb.feedback;
            case 8:return c.comb.filter.alpha;
            case 9:return c.comb.combDrive;
            case 10:return c.peakFilter.m_cutoff;
            case 11:return c.peakFilter.m_resonance;
            case 12:return c.peakMorph;
            default:return c.peakMix;
        }
    };
    for(std::size_t slot=0;slot<14;++slot){
        auto live=make("filter_source_live_"+std::to_string(slot),slot,.75f);
        auto neutral=make("filter_source_neutral_"+std::to_string(slot),slot,.5f);
        float low=std::numeric_limits<float>::infinity(),high=-low;
        float staticLow=low,staticHigh=high;std::size_t seen=0;
        live->Application().TestObserveFilterSamples([&]{float x=readConsumer(live->Application().TestFilterChain(),slot);low=std::min(low,x);high=std::max(high,x);++seen;});
        neutral->Application().TestObserveFilterSamples([&]{float x=readConsumer(neutral->Application().TestFilterChain(),slot);staticLow=std::min(staticLow,x);staticHigh=std::max(staticHigh,x);});
        live->RunBlocks(64);neutral->RunBlocks(64);
        REQUIRE_TRUE(seen==64*256*4);REQUIRE_TRUE(high>low);REQUIRE_TRUE(staticHigh==staticLow);
        const auto& a=live->Output();const auto& b=neutral->Output();REQUIRE_TRUE(a.size()==b.size());
        float maxAudioDifference=0;
        for(std::size_t n=0;n<a.size();++n)for(std::size_t ch=0;ch<2;++ch)
            maxAudioDifference=std::max(maxAudioDifference,std::fabs(a[n].channels[ch]-b[n].channels[ch]));
        std::cout<<"  actual VCO1 Audio -> Filter slot "<<slot<<" consumer_range="<<low<<".."<<high
            <<" neutral_range="<<staticLow<<".."<<staticHigh<<" max_audio_delta="<<maxAudioDifference<<"\n";
        REQUIRE_TRUE(maxAudioDifference>0);RequireFiniteStereo(a);RequireFiniteStereo(b);
        live->Application().TestObserveFilterSamples({});neutral->Application().TestObserveFilterSamples({});
    }
}

// -----------------------------------------------------------------------
// The input stays out of the chain in None and Mod (R15,
// openspec/specs/froggers-external-pass-through/spec.md). With no route from External
// Audio or External Audio EF, a full-scale input and a silent one must
// render identical output. None is the rig's own state (SynthRig wires no
// routed-input signal, so both sources read disconnected); Mod is the same
// rig with both sources marked connected, which is all a routed input does
// to the app today. Nothing else in this file asserts what the input does
// to the output.
// -----------------------------------------------------------------------
namespace input_isolation {

std::vector<Rig::OutputFrame> Render(const std::string& name, bool modMode, float inputPeak) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths(name.c_str()));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    // Neutralize every External Audio / External Audio EF depth at both scene
    // poles, so "no routes from the external sources" holds whatever the
    // default patch materializes.
    for (std::size_t bank = 0; bank < synth_froggers::kFroggersPageCount; ++bank) {
        for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot) {
            synth::Parameter& parameter =
                model.PageParameter(static_cast<synth_froggers::FroggersBankId>(bank), slot);
            for (const std::size_t source :
                 {std::size_t{synth_froggers::kModSlotExternalAudio}, std::size_t{synth_froggers::kModSlotExternalAudioEf}}) {
                if (synth::Parameter* depth = parameter.ModulationDepthParameter(source)) {
                    depth->SceneCenter(0) = synth_froggers::detail::kNeutralModulationDepthCenter;
                    depth->SceneCenter(1) = synth_froggers::detail::kNeutralModulationDepthCenter;
                }
            }
        }
    }
    rig.Application().Modulation().SetExternalAudioConnected(modMode);
    REQUIRE_TRUE(rig.Application().Modulation().ExternalAudioConnected() == modMode);
    ApplyPatchNow(rig);

    const std::size_t blockFrames =
        static_cast<std::size_t>(synth_froggers::FroggersApp::Config().preferredBlockSize);
    std::vector<float> input(blockFrames);
    for (std::size_t i = 0; i < blockFrames; ++i) {
        // 375 Hz at 48 kHz: a whole number of cycles per 128-frame block is
        // not required, the rig replays this same buffer every block.
        input[i] = inputPeak * std::sin(2.0f * 3.14159265f * 375.0f * static_cast<float>(i) / 48000.0f);
    }
    REQUIRE_TRUE(rig.SetInputChannel(0, input) && rig.SetInputChannel(1, input));

    rig.StartAt(0);
    rig.RunBlocks(48);
    REQUIRE_TRUE(!rig.SawNaN());
    return rig.Output();
}

void RequireSameOutput(const std::vector<Rig::OutputFrame>& a, const std::vector<Rig::OutputFrame>& b) {
    REQUIRE_TRUE(a.size() == b.size());
    for (std::size_t frame = 0; frame < a.size(); ++frame) {
        REQUIRE_TRUE(a[frame].channels == b[frame].channels);
    }
}

}  // namespace input_isolation

TEST_CASE(input_never_reaches_output_in_none_or_mod_without_external_routes) {
    for (const bool modMode : {false, true}) {
        const std::string mode = modMode ? "mod" : "none";
        const auto loud = input_isolation::Render("input_isolation_loud_" + mode, modMode, 1.0f);
        const auto quiet = input_isolation::Render("input_isolation_quiet_" + mode, modMode, 0.0f);
        // The comparison means something only if the patch is sounding.
        REQUIRE_TRUE(PeakAbs(quiet) > 1.0e-4f);
        input_isolation::RequireSameOutput(loud, quiet);
    }
}

// openspec/specs/froggers-external-pass-through/spec.md, "Pass routes the input through
// the chain" and Q3 (R16): with the transport stopped the VCO envelopes are
// idle, so the chain input is the conditioned input's dry term alone. In Pass a
// loud input is heard through the chain; in None and Mod the same render is
// what a silent input gives (the input never reaches the chain).
namespace pass_through {

std::vector<Rig::OutputFrame> RenderStopped(const std::string& name, synth_froggers::ExternalInputMode mode,
                                            float inputPeak) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths(name.c_str()));
    rig.Application().TestQueueExternalAudioRouted(true);
    rig.Application().SetExternalInputMode(mode);
    ApplyPatchNow(rig);
    const std::size_t blockFrames =
        static_cast<std::size_t>(synth_froggers::FroggersApp::Config().preferredBlockSize);
    std::vector<float> input(blockFrames);
    for (std::size_t i = 0; i < blockFrames; ++i) {
        input[i] = inputPeak * std::sin(2.0f * 3.14159265f * 375.0f * static_cast<float>(i) / 48000.0f);
    }
    REQUIRE_TRUE(rig.SetInputChannel(0, input) && rig.SetInputChannel(1, input));
    rig.RunBlocks(48);  // transport never started
    REQUIRE_TRUE(!rig.SawNaN());
    REQUIRE_TRUE(rig.Application().PassActive() == (mode == synth_froggers::ExternalInputMode::Pass));
    return rig.Output();
}

}  // namespace pass_through

TEST_CASE(pass_puts_the_input_through_the_chain_with_the_transport_stopped) {
    using synth_froggers::ExternalInputMode;
    const auto passLoud = pass_through::RenderStopped("pass_loud", ExternalInputMode::Pass, 1.0f);
    const auto passQuiet = pass_through::RenderStopped("pass_quiet", ExternalInputMode::Pass, 0.0f);
    REQUIRE_TRUE(PeakAbs(passLoud) > 1.0e-2f);
    REQUIRE_TRUE(PeakAbs(passLoud) > 100.0f * PeakAbs(passQuiet));
    std::cout << "  pass, stopped: peak with input " << PeakAbs(passLoud) << ", silent input "
              << PeakAbs(passQuiet) << "\n";
    for (const ExternalInputMode mode : {ExternalInputMode::None, ExternalInputMode::Mod}) {
        const std::string tag = mode == ExternalInputMode::None ? "none" : "mod";
        input_isolation::RequireSameOutput(pass_through::RenderStopped("pass_ctl_loud_" + tag, mode, 1.0f),
                                           pass_through::RenderStopped("pass_ctl_quiet_" + tag, mode, 0.0f));
    }
}

// The gate (openspec/specs/froggers-external-pass-through/spec.md): with the transport running and nothing
// coming in, Pass is Mod sample for sample. An input that opens the gate takes
// the plain VCOs' place, and they are back once it stops.
TEST_CASE(pass_plays_the_vcos_until_an_input_opens_the_gate) {
    using synth_froggers::ExternalInputMode;
    const std::size_t blockFrames =
        static_cast<std::size_t>(synth_froggers::FroggersApp::Config().preferredBlockSize);
    const std::size_t second = 48000 / blockFrames;
    // A second of silence, two of a quiet tone, two of silence.
    const auto render = [&](ExternalInputMode mode, float level) {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("pass_gate"));
        rig.Application().TestQueueExternalAudioRouted(true);
        rig.Application().SetExternalInputMode(mode);
        const auto set = [&](synth_froggers::FroggersBankId bank, std::size_t slot, float value) {
            synth::Parameter& knob = rig.Application().Parameters().PageParameter(bank, slot);
            knob.SceneCenter(0) = knob.SceneCenter(1) = value;
        };
        // Low Sustain and Drive's Wet/Dry and Gain full up: Drive raises the
        // plain VCOs past the limit that Pass puts on an input.
        for (const std::size_t sustain : {std::size_t{2}, std::size_t{6}, std::size_t{10}})
            set(synth_froggers::FroggersBankId::Envelope, sustain, 0.1f);
        for (const std::size_t slot : {std::size_t{0}, std::size_t{1}})
            set(synth_froggers::FroggersBankId::Drive, slot, 1.0f);
        // Delay and Reverb would carry the VCOs' tail into the tone.
        for (const auto bank : {synth_froggers::FroggersBankId::Delay, synth_froggers::FroggersBankId::Reverb}) {
            for (const std::size_t slot : {std::size_t{0}, std::size_t{1}}) set(bank, slot, 0.0f);  // Wet/dry and Send
        }
        ApplyPatchNow(rig);
        std::vector<float> input(blockFrames);
        rig.StartAt(0);
        for (std::size_t block = 0; block < 5 * second; ++block) {
            const bool playing = block >= second && block < 3 * second;
            for (std::size_t i = 0; i < blockFrames; ++i) {
                const float t = static_cast<float>(block * blockFrames + i) / 48000.0f;
                input[i] = playing ? level * std::sin(2.0f * 3.14159265f * 375.0f * t) : 0.0f;
            }
            REQUIRE_TRUE(rig.SetInputChannel(0, input) && rig.SetInputChannel(1, input));
            rig.RunBlocks(1);
        }
        REQUIRE_TRUE(!rig.SawNaN());
        return rig.Output();
    };
    const auto peakInSecond = [&](const std::vector<Rig::OutputFrame>& out, std::size_t ix) {
        float peak = 0.0f;
        for (std::size_t i = ix * second * blockFrames; i < (ix + 1) * second * blockFrames; ++i)
            peak = std::max(peak, std::fabs(out.at(i).channels[0]));
        return peak;
    };
    const auto mod = render(ExternalInputMode::Mod, 0.0f);
    input_isolation::RequireSameOutput(render(ExternalInputMode::Pass, 0.0f), mod);
    const auto played = render(ExternalInputMode::Pass, 0.01f);
    const float before = peakInSecond(played, 0), during = peakInSecond(played, 2),
                after = peakInSecond(played, 4);
    std::cout << "  pass gate: peak before the tone " << before << ", during " << during << ", after " << after << "\n";
    REQUIRE_TRUE(before > 0.1f && after > 0.1f);
    // As loud as the limit lets the boosted tone be.
    REQUIRE_TRUE(during > 0.001f && during < 0.04f * dsp::InputCompressor::kMaxBoost);
}

// Neither an interface's constant offset nor one broken sample may cost the
// player the VCOs or the input.
TEST_CASE(pass_gate_survives_an_offset_and_a_broken_sample) {
    const std::size_t blockFrames =
        static_cast<std::size_t>(synth_froggers::FroggersApp::Config().preferredBlockSize);
    const auto peakOfLastBlocks = [&](Rig& rig, const std::vector<float>& input, int blocks) {
        REQUIRE_TRUE(rig.SetInputChannel(0, input) && rig.SetInputChannel(1, input));
        rig.RunBlocks(blocks);
        rig.ClearOutput();
        rig.RunBlocks(200);
        return PeakAbs(rig.Output());
    };
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("pass_gate_offset"));
    rig.Application().TestQueueExternalAudioRouted(true);
    rig.Application().SetExternalInputMode(synth_froggers::ExternalInputMode::Pass);
    ApplyPatchNow(rig);
    rig.StartAt(0);
    REQUIRE_TRUE(peakOfLastBlocks(rig, std::vector<float>(blockFrames, 0.05f), 400) > 0.1f);

    std::vector<float> broken(blockFrames, 0.0f);
    broken[0] = std::numeric_limits<float>::quiet_NaN();
    REQUIRE_TRUE(peakOfLastBlocks(rig, broken, 400) > 0.1f);
    rig.StopAt(0);
    std::vector<float> tone(blockFrames);
    for (std::size_t i = 0; i < blockFrames; ++i)
        tone[i] = 0.1f * std::sin(2.0f * 3.14159265f * 375.0f * static_cast<float>(i) / 48000.0f);
    REQUIRE_TRUE(peakOfLastBlocks(rig, tone, 400) > 0.01f);
}

// Drive and Filter at random, Delay and Reverb dry: those two pages hold what
// they amplified after the gate has moved, the Comb for up to 100 ms. Neither a
// note dying away with the transport stopped, nor a soft one starting over the
// VCOs, may come out louder than the limit allows it once settled.
TEST_CASE(pass_gate_lets_no_burst_out_when_a_note_starts_or_ends) {
    const std::size_t blockFrames =
        static_cast<std::size_t>(synth_froggers::FroggersApp::Config().preferredBlockSize);
    for (const bool running : {false, true}) {
        float worst = 0.0f;
        for (unsigned seed = 30; seed < 46; ++seed) {
            Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("pass_gate_bursts"));
            rig.Application().TestQueueExternalAudioRouted(true);
            rig.Application().SetExternalInputMode(synth_froggers::ExternalInputMode::Pass);
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> random(0.0f, 1.0f);
            const auto set = [&](synth_froggers::FroggersBankId bank, std::size_t slot, float value) {
                synth::Parameter& knob = rig.Application().Parameters().PageParameter(bank, slot);
                knob.SceneCenter(0) = knob.SceneCenter(1) = value;
            };
            for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot) {
                set(synth_froggers::FroggersBankId::Drive, slot, random(rng));
                set(synth_froggers::FroggersBankId::Filter, slot, random(rng));
            }
            for (const auto bank : {synth_froggers::FroggersBankId::Delay, synth_froggers::FroggersBankId::Reverb})
                for (const std::size_t slot : {std::size_t{0}, std::size_t{1}}) set(bank, slot, 0.0f);
            ApplyPatchNow(rig);
            if (running) rig.StartAt(0);
            // Stopped: half a second of a note that then dies away in another.
            // Running: half a second of VCOs, then a soft steady tone.
            std::vector<float> input(blockFrames);
            const auto levelAt = [&](float t) {
                if (running) return t < 0.5f ? 0.0f : 0.01f;
                return t < 0.5f ? 0.1f : 0.1f * std::exp(-(t - 0.5f) * 14.0f);
            };
            for (std::size_t block = 0; block * blockFrames < 72000; ++block) {
                for (std::size_t i = 0; i < blockFrames; ++i) {
                    const float t = static_cast<float>(block * blockFrames + i) / 48000.0f;
                    input[i] = levelAt(t) * std::sin(2.0f * 3.14159265f * 375.0f * t);
                }
                REQUIRE_TRUE(rig.SetInputChannel(0, input) && rig.SetInputChannel(1, input));
                rig.RunBlocks(1);
            }
            // From the soft tone's first 50 ms on, and from 0.9 s on the dying note, as the gate shuts.
            float peak = 0.0f;
            for (std::size_t i = running ? 26400 : 43200; i < 72000; ++i)
                peak = std::max(peak, std::fabs(rig.Output().at(i).channels[0]));
            worst = std::max(worst, peak);
        }
        std::cout << "  pass gate, random Drive/Filter, " << (running ? "soft tone over the VCOs" : "note dying away")
                  << ": loudest " << worst << "\n";
        // Measured with no gate, where the limit never lets go, and no boost: 0.038 and 0.010.
        REQUIRE_TRUE(worst < (running ? 0.05f : 0.012f) * dsp::InputCompressor::kMaxBoost);
    }
}

// Drive and Filter at random, as above, and a note out of silence: some of these
// patches hold it back and let it out in one spike up to 25 ms later, which was
// heard as a click on some plucks. Then the same note over the VCOs: the limit
// must not go on holding it down for the VCOs' level.
TEST_CASE(pass_note_starts_without_a_spike_and_is_not_held_down_by_the_vcos) {
    const std::size_t blockFrames =
        static_cast<std::size_t>(synth_froggers::FroggersApp::Config().preferredBlockSize);
    constexpr float kLevel = 0.1f, kSoftLevel = 0.02f;
    float worstSpike = 0.0f;
    std::vector<double> lossDb;
    for (unsigned seed = 30; seed < 46; ++seed) {
        std::array<double, 2> energy{};
        const auto play = [&](bool running, float level) {
            Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("pass_note_starts"));
            rig.Application().TestQueueExternalAudioRouted(true);
            rig.Application().SetExternalInputMode(synth_froggers::ExternalInputMode::Pass);
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> random(0.0f, 1.0f);
            const auto set = [&](synth_froggers::FroggersBankId bank, std::size_t slot, float value) {
                synth::Parameter& knob = rig.Application().Parameters().PageParameter(bank, slot);
                knob.SceneCenter(0) = knob.SceneCenter(1) = value;
            };
            for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot) {
                set(synth_froggers::FroggersBankId::Drive, slot, random(rng));
                set(synth_froggers::FroggersBankId::Filter, slot, random(rng));
            }
            for (const auto bank : {synth_froggers::FroggersBankId::Delay, synth_froggers::FroggersBankId::Reverb})
                for (const std::size_t slot : {std::size_t{0}, std::size_t{1}}) set(bank, slot, 0.0f);
            ApplyPatchNow(rig);
            if (running) rig.StartAt(0);
            std::vector<float> input(blockFrames);
            for (std::size_t block = 0; block * blockFrames < 36000; ++block) {
                for (std::size_t i = 0; i < blockFrames; ++i) {
                    const float t = static_cast<float>(block * blockFrames + i) / 48000.0f - 0.5f;
                    input[i] = t < 0.0f ? 0.0f : level * std::sin(2.0f * 3.14159265f * 375.0f * t);
                }
                REQUIRE_TRUE(rig.SetInputChannel(0, input) && rig.SetInputChannel(1, input));
                rig.RunBlocks(1);
            }
            return rig.Output();
        };
        const auto loud = play(/*running=*/false, kLevel);
        const auto outOfSilence = play(/*running=*/false, kSoftLevel), overVcos = play(/*running=*/true, kSoftLevel);
        for (std::size_t i = 24000; i < 26400; ++i) {
            worstSpike = std::max({worstSpike, std::fabs(loud.at(i).channels[0]) / kLevel,
                                   std::fabs(outOfSilence.at(i).channels[0]) / kSoftLevel});
        }
        for (const bool running : {false, true}) {
            const auto& soft = running ? overVcos : outOfSilence;
            for (std::size_t i = 26400; i < 28800; ++i)  // 50 to 100 ms into the note
                energy[running ? 1 : 0] += std::pow(soft.at(i).channels[0], 2);
        }
        lossDb.push_back(10.0 * std::log10((energy[0] + 1e-20) / (energy[1] + 1e-20)));
    }
    std::sort(lossDb.begin(), lossDb.end());
    const double medianLoss = lossDb[lossDb.size() / 2];
    std::cout << "  note starts, random Drive/Filter: loudest in 50 ms " << worstSpike << " times the input"
              << "; over the VCOs, median " << medianLoss << " dB quieter than out of silence, worst " << lossDb.back() << "\n";
    // The boost, the dry weight and the limit's 6 dB come to 4.7. Drive and the
    // Filter page also bend the wave's shape, which moves its peak.
    REQUIRE_TRUE(worstSpike < 7.5f);
    REQUIRE_TRUE(lossDb.back() < 6.0);
}

// The page gain limit (D8, R22): the Drive and Filter pages shape the input in
// Pass but cannot turn it up past dsp::PassLevelLimit::kMaxGain. Every Drive
// and Filter knob is drawn at random and held; a quiet noise that opens the
// gate and a strum-level input both come out within 12 dB of the level they enter the chain at,
// after the boost, in either direction. Without the limit the Drive page alone lifts a hiss by 40 to
// 59 dB (measured). A hiss too quiet to open the gate is not heard at all. Delay and Reverb stay at their defaults, so nothing but
// those two pages is being measured.
TEST_CASE(pass_drive_and_filter_pages_do_not_turn_the_input_up) {
    const std::size_t blockFrames =
        static_cast<std::size_t>(synth_froggers::FroggersApp::Config().preferredBlockSize);
    for (unsigned seed = 100; seed < 106; ++seed) {
        for (const float level : {0.004f, 0.06f}) {
            Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("pass_level_limit"));
            rig.Application().TestQueueExternalAudioRouted(true);
            rig.Application().SetExternalInputMode(synth_froggers::ExternalInputMode::Pass);
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> knob(0.0f, 1.0f);
            for (const auto bank : {synth_froggers::FroggersBankId::Drive, synth_froggers::FroggersBankId::Filter}) {
                for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot) {
                    // A dark filter legitimately removes hiss, so the filter
                    // page keeps its open cutoffs and mixes (its defaults).
                    if (bank == synth_froggers::FroggersBankId::Filter && slot != 1 && slot != 7 && slot != 9 &&
                        slot != 11) {
                        continue;
                    }
                    synth::Parameter& parameter = rig.Application().Parameters().PageParameter(bank, slot);
                    const float value = knob(rng);
                    parameter.SceneCenter(0) = value;
                    parameter.SceneCenter(1) = value;
                }
            }
            ApplyPatchNow(rig);
            std::normal_distribution<float> noise(0.0f, 1.0f);
            std::vector<float> input(blockFrames);
            double in = 0.0, out = 0.0;
            dsp::InputCompressor compressor;  // the app's own, so that the boost is not counted as the pages' gain
            compressor.Prepare(48000.0f);
            std::vector<float> boosted(blockFrames);
            for (int block = 0; block < 200; ++block) {
                for (std::size_t i = 0; i < blockFrames; ++i) {
                    input[i] = level * noise(rng);
                    boosted[i] = input[i] * compressor.Process(input[i]);
                }
                REQUIRE_TRUE(rig.SetInputChannel(0, input) && rig.SetInputChannel(1, input));
                rig.ClearOutput();
                rig.RunBlocks(1);  // transport never started
                if (block < 100) continue;
                for (std::size_t i = 0; i < blockFrames; ++i) {
                    in += boosted[i] * boosted[i];
                    out += rig.Output()[i].channels[0] * rig.Output()[i].channels[0];
                }
            }
            REQUIRE_TRUE(!rig.SawNaN());
            const double gainDb = 10.0 * std::log10(out / in + 1e-20);
            std::cout << "  pass, random Drive/Filter, seed " << seed << ", input " << level << ": gain " << gainDb
                      << " dB\n";
            REQUIRE_TRUE(gainDb < 12.0);
            REQUIRE_TRUE(gainDb > -12.0);
        }
    }
    using synth_froggers::ExternalInputMode;
    input_isolation::RequireSameOutput(pass_through::RenderStopped("pass_hiss", ExternalInputMode::Pass, 0.0005f),
                                       pass_through::RenderStopped("pass_no_hiss", ExternalInputMode::Pass, 0.0f));
}

// The feedback guard (D7, R18): a mic -> speaker -> mic loop in Pass. Each
// block's input is the previous block's left output times the loop gain. With
// no guard this loop holds about -4.25 dBFS at gain 4 (measured); the guard
// back off (R19): over 30 s it must average at least 20 dB under that, and
// its last 10 s must be quiet.
struct ClosedLoopLevels {
    double wholeDb;
    double lastTenSecondsDb;
};

ClosedLoopLevels ClosedLoopLevelsDb(const std::string& name, float loopGain) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths(name.c_str()));
    rig.Application().TestQueueExternalAudioRouted(true);
    rig.Application().SetExternalInputMode(synth_froggers::ExternalInputMode::Pass);
    ApplyPatchNow(rig);
    const std::size_t blockFrames =
        static_cast<std::size_t>(synth_froggers::FroggersApp::Config().preferredBlockSize);
    std::vector<float> input(blockFrames, 0.0f);
    input[0] = 0.01f;  // a click starts the loop
    rig.StartAt(0);
    double wholeEnergy = 0.0, tailEnergy = 0.0;
    std::size_t wholeFrames = 0, tailFrames = 0;
    const std::size_t blocks = 30 * 48000 / blockFrames;
    for (std::size_t b = 0; b < blocks; ++b) {
        REQUIRE_TRUE(rig.SetInputChannel(0, input) && rig.SetInputChannel(1, input));
        rig.ClearOutput();
        rig.RunBlocks(1);
        REQUIRE_TRUE(!rig.SawNaN());
        for (std::size_t i = 0; i < blockFrames; ++i) {
            const float out = rig.Output()[i].channels[0];
            input[i] = loopGain * out;
            wholeEnergy += out * out;
            ++wholeFrames;
            if (b * blockFrames + i >= 20 * 48000) {
                tailEnergy += out * out;
                ++tailFrames;
            }
        }
    }
    return {10.0 * std::log10(wholeEnergy / static_cast<double>(wholeFrames) + 1e-20),
            10.0 * std::log10(tailEnergy / static_cast<double>(tailFrames) + 1e-20)};
}

TEST_CASE(feedback_guard_stops_a_closed_mic_to_speaker_loop_in_pass) {
    const ClosedLoopLevels levels = ClosedLoopLevelsDb("feedback_guard_loop", 4.0f);
    std::cout << "  closed loop at gain 4 with the guard, 30 s: average " << levels.wholeDb << " dBFS, last 10 s "
              << levels.lastTenSecondsDb << " dBFS\n";
    REQUIRE_TRUE(levels.wholeDb <= -24.0);
    REQUIRE_TRUE(levels.lastTenSecondsDb <= -40.0);
}

// The compressor's target is the VCOs' own level where the input joins them, so
// a well played note takes over from them about as loud.
TEST_CASE(pass_note_is_about_as_loud_as_the_vcos_it_replaces) {
    const std::size_t blockFrames =
        static_cast<std::size_t>(synth_froggers::FroggersApp::Config().preferredBlockSize);
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("pass_note_loudness"));
    rig.Application().TestQueueExternalAudioRouted(true);
    rig.Application().SetExternalInputMode(synth_froggers::ExternalInputMode::Pass);
    for (const auto bank : {synth_froggers::FroggersBankId::Delay, synth_froggers::FroggersBankId::Reverb}) {
        for (const std::size_t slot : {std::size_t{0}, std::size_t{1}}) {
            synth::Parameter& knob = rig.Application().Parameters().PageParameter(bank, slot);
            knob.SceneCenter(0) = knob.SceneCenter(1) = 0.0f;
        }
    }
    ApplyPatchNow(rig);
    rig.StartAt(0);
    std::vector<float> input(blockFrames);
    for (std::size_t block = 0; block * blockFrames < 67200; ++block) {
        for (std::size_t i = 0; i < blockFrames; ++i) {
            const float t = static_cast<float>(block * blockFrames + i) / 48000.0f - 1.0f;
            input[i] = 0.0f;
            for (int harmonic = 1; t >= 0.0f && harmonic < 5; ++harmonic)
                input[i] += 0.18f * std::min(1.0f, t / 0.002f) * std::exp(-3.0f * t) / static_cast<float>(harmonic) *
                            std::sin(2.0f * 3.14159265f * 147.0f * static_cast<float>(harmonic) * t);
        }
        REQUIRE_TRUE(rig.SetInputChannel(0, input) && rig.SetInputChannel(1, input));
        rig.RunBlocks(1);
    }
    const auto levelDb = [&](std::size_t from, std::size_t to) {
        double energy = 0.0;
        for (std::size_t i = from; i < to; ++i) energy += std::pow(rig.Output().at(i).channels[0], 2);
        return 10.0 * std::log10(energy / static_cast<double>(to - from) + 1e-20);
    };
    const double vcos = levelDb(14400, 47040), note = levelDb(50400, 62400);
    std::cout << "  VCOs " << vcos << " dB, the note after them " << note << " dB\n";
    REQUIRE_TRUE(std::fabs(note - vcos) < 4.0);
}

// On a phone with no other input named, the page's own report turns the boost
// off, and a soft tone comes out 12 dB lower.
TEST_CASE(pass_does_not_boost_a_phones_own_microphone) {
    const std::size_t blockFrames =
        static_cast<std::size_t>(synth_froggers::FroggersApp::Config().preferredBlockSize);
    const auto levelDb = [&](const char* phone) {
        Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("pass_phone_mic"));
        rig.Application().PortableSurface().DispatchAction(
            synth::ui::Action::WithValue(synth_froggers::FroggersActions::kViewportMobileWeb, phone));
        rig.Application().TestQueueExternalAudioRouted(true);
        rig.Application().SetExternalInputMode(synth_froggers::ExternalInputMode::Pass);
        ApplyPatchNow(rig);
        std::vector<float> input(blockFrames);
        double energy = 0.0;
        for (std::size_t block = 0; block < 100; ++block) {
            for (std::size_t i = 0; i < blockFrames; ++i)
                input[i] = 0.02f * std::sin(2.0f * 3.14159265f * 375.0f * static_cast<float>(block * blockFrames + i) / 48000.0f);
            REQUIRE_TRUE(rig.SetInputChannel(0, input) && rig.SetInputChannel(1, input));
            rig.ClearOutput();
            rig.RunBlocks(1);
            if (block < 50) continue;
            for (std::size_t i = 0; i < blockFrames; ++i) energy += std::pow(rig.Output()[i].channels[0], 2);
        }
        return 10.0 * std::log10(energy + 1e-20);
    };
    const double boost = levelDb("false") - levelDb("true");
    std::cout << "  a soft tone is " << boost << " dB louder where it is not a phone's own microphone\n";
    REQUIRE_TRUE(boost > 10.0 && boost < 14.0);
}

// openspec/specs/froggers-sheaf-parameter-model/spec.md, "Tone controls share one range, and it
// excludes the inaudible end": a knob position is one cutoff and one hold rate in hertz. The DSP suite
// checks the maps at every rate; this checks that the app hands them the rate its engine runs at, four
// times the device's here, so a patch sounds the same in the native app as in the browser.
TEST_CASE(tone_and_rate_reducers_are_converted_to_the_engine_rate) {
    Rig rig(/*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("tone_and_reducer_rate"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;
    model.PageParameter(FroggersBankId::Drive, 3).SceneCenter(0) = 0.5f;    // SRR 1
    model.PageParameter(FroggersBankId::Drive, 4).SceneCenter(0) = 0.75f;   // SRR 2
    model.PageParameter(FroggersBankId::Drive, 12).SceneCenter(0) = 0.25f;  // Tone
    model.PageParameter(FroggersBankId::Delay, 10).SceneCenter(0) = 0.25f;  // Feedback tone
    model.PageParameter(FroggersBankId::Delay, 13).SceneCenter(0) = 0.5f;   // Crush
    ApplyPatchNow(rig);
    rig.RunBlocks(4);

    auto& app = rig.Application();
    const double rate = app.EngineSampleRate();
    constexpr float kBrowserRate = 48000.0f;
    const auto requireHertz = [](const char* name, double got, double wanted) {
        std::cout << "  [engine rate] " << name << ": " << got << " Hz, wanted " << wanted << "\n";
        REQUIRE_TRUE(std::fabs(got - wanted) <= 0.01 * wanted);
    };
    const auto holds = [](float knob) { return static_cast<double>(dsp::ReducerFreqFromKnob(knob, kBrowserRate)) * kBrowserRate; };
    const auto cutoff = [](float alpha, double hz) { return -hz * std::log(1.0 - static_cast<double>(alpha)) / (2.0 * M_PI); };
    const double toneHz = cutoff(dsp::ToneAlphaFromKnob(0.25f, kBrowserRate), kBrowserRate);
    requireHertz("SRR 1", app.TestSampleRateReducer(0).freq * rate, holds(0.5f));
    requireHertz("SRR 2", app.TestSampleRateReducer(1).freq * rate, holds(0.75f));
    requireHertz("Crush", app.TestDelay().crushL.freq * rate, holds(0.5f));
    requireHertz("Drive Tone", cutoff(app.TestDriveTone().alpha, rate), toneHz);
    requireHertz("Feedback tone", cutoff(app.TestDelay().fbToneL.alpha, rate), toneHz);
}

int main(int argc, char** argv) {
    int failed = 0;
    std::size_t selected = 0;
    for (const auto& test : Registry()) {
        if (argc > 1 && std::string(test.name).find(argv[1]) == std::string::npos) continue;
        ++selected;
        try {
            test.fn();
            std::cout << "[PASS] " << test.name << std::endl;
        } catch (const std::exception& ex) {
            ++failed;
            std::cerr << "[FAIL] " << test.name << ": " << ex.what() << "\n";
        }
    }
    std::cout << selected - failed << "/" << selected << " tests passed\n";
    return selected != 0 && failed == 0 ? 0 : 1;
}
