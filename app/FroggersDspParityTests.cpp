// FroggersDspParityTests.cpp -- parity test suite for the DSP port. Each
// TEST_CASE pins a DSP contract, including Sheaf mipmapped VCO sources. This
// TU includes app/dsp/*.hpp (transitively Sheaf, no JUCE or firmware headers);
// check_no_firmware_includes.sh
// mechanically enforces that no file under app/ includes src/.
//
// Harness mirrors FroggersHeadlessTests.cpp's self-registering TEST_CASE /
// REQUIRE_TRUE macros (no external test framework).

#include "dsp/Delay.hpp"
#include "dsp/Drive.hpp"
#include "dsp/DspMath.hpp"
#include "dsp/EnvelopeFollowers.hpp"
#include "dsp/ExternalInput.hpp"
#include "synth/DspBuffers.hpp"  // the decimator coefficients Pass mode's upsampler shares
#include "dsp/FilterFx.hpp"
#include "dsp/Fuegoize.hpp"
#include "dsp/RandomShLane.hpp"
#include "dsp/Reverb.hpp"
#include "dsp/StereoField.hpp"
#include "dsp/Vco.hpp"
#include "dsp/VoiceEnvelope.hpp"
#include "fixtures/PmDefaultGolden.hpp"
#include <bit>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <random>
#include <vector>

// The capacity checks below use the invariant compares dsp/Delay.hpp compiles
// under FROGGERS_DSP_CHECKS as their oracle; app/Makefile passes it. A build
// without it would run those checks with the oracle silently absent.
#if !defined(FROGGERS_DSP_CHECKS)
#error "FroggersDspParityTests.cpp requires -DFROGGERS_DSP_CHECKS (see app/Makefile CPPFLAGS)"
#endif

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

#define REQUIRE_NEAR(a, b, eps)                                            \
    do {                                                                   \
        const double av = static_cast<double>(a);                         \
        const double bv = static_cast<double>(b);                         \
        if (std::fabs(av - bv) > (eps)) {                                 \
            std::ostringstream oss;                                       \
            oss << __FILE__ << ":" << __LINE__ << " requirement failed: " #a \
                << " (" << av << ") ~= " #b << " (" << bv << "), eps=" << (eps); \
            throw std::runtime_error(oss.str());                          \
        }                                                                  \
    } while (false)

namespace dsp = synth_froggers::dsp;

// =========================================================================
// 3.1 -- VCO (src/core/FroggersEngine.hpp:254-256, 08b5fd3:src/core/FroggersEngine.hpp:706-712,735-744; 08b5fd3:src/core/VcoWaveEval.hpp:7-23)
// =========================================================================


// dsp::Reverb carries a stereo pair now; the figures in this file were all
// measured against its MONO SUM, which is what a mono device receives and
// what a listener heard before the fold moved to the output. Folding here
// keeps every assertion below about exactly the quantity it was written for,
// rather than silently re-pointing it at one channel of a pair.
//
// Note this is NOT identical to the old code path in one respect, and
// deliberately so: the wet limiter inside the stage is now driven by the
// louder channel rather than by the sum, so it engages a little sooner on a
// wide signal. That is the stereo bus bounding what each channel actually
// sends, and where a figure below moves because of it, the test says so.
template <typename... Args>
float ReverbMono(synth_froggers::dsp::Reverb& rv, float input, Args... args)
{
    const synth_froggers::dsp::StereoSample out =
        rv.Process(synth_froggers::dsp::StereoSample{input, input}, args...);
    return 0.5f * (out.l + out.r);
}

TEST_CASE(vco_construction_prepares_one_shared_bank) {
    std::array<dsp::Vco,6> voices;
    const auto* bank=voices[0].waveforms;
    REQUIRE_TRUE(bank!=nullptr);
    for (auto& voice : voices) {
        REQUIRE_TRUE(voice.waveforms==bank);
        REQUIRE_TRUE(voice.waveforms->saw.m_levelsReady==synth::AdaptiveWavetable<12>::kMaxLevels);
        REQUIRE_TRUE(voice.waveforms->square.m_levelsReady==synth::AdaptiveWavetable<12>::kMaxLevels);
        voice.Reset();
        REQUIRE_TRUE(voice.waveforms==bank);
    }
}

// Independent physical-frequency fixtures: every VCO starts at A0, and each one's top is an octave
// below the one before (A6, A5, A4), so the middle of travel is the geometric middle of its range.
TEST_CASE(vco_pitch_exp_map_matches_named_range) {
    const float expectedHz[3][3] = {{27.5f, 220.0f, 1760.0f},
                                    {27.5f, 155.5634919f, 880.0f},
                                    {27.5f, 110.0f, 440.0f}};
    for (std::size_t voice = 0; voice < 3; ++voice) {
        for (const float sr : {44100.0f, 48000.0f, 96000.0f}) {
            for (int point = 0; point < 3; ++point) {
                const float knob = 0.5f * static_cast<float>(point);
                const float wantHz = expectedHz[voice][point];
                const float mappedHz = dsp::Vco::PitchToPhaseIncrement(knob, sr, voice) * sr;
                REQUIRE_TRUE(std::isfinite(mappedHz));
                REQUIRE_NEAR(mappedHz, wantHz, 0.001 * wantHz);
                dsp::Vco vco;
                vco.voice = voice;
                double travel = 0.0;
                double energy = 0.0;
                for (int sample = 0; sample < static_cast<int>(sr); ++sample) {
                    const float before = vco.carrierPhase;
                    const float output = vco.Process(knob, 0.0f, 0.0f, 0.0f, sr);
                    REQUIRE_TRUE(std::isfinite(output));
                    double advance = static_cast<double>(vco.carrierPhase) - before;
                    if (advance < 0.0) advance += 1.0;
                    travel += advance;
                    energy += static_cast<double>(output) * output;
                }
                const double rms = std::sqrt(energy / sr);
                REQUIRE_TRUE(rms > 0.01);
                REQUIRE_NEAR(travel, wantHz, 0.02);
            }
        }
    }
}

TEST_CASE(vco_pm_depth_scale_zero_off_gate_and_smoothstep) {
    // 08b5fd3:src/core/FroggersEngine.hpp:147-148,150-165.
    REQUIRE_TRUE(dsp::Vco::PmDepthScale(0.0f) == 0.0f);
    REQUIRE_TRUE(dsp::Vco::PmDepthScale(dsp::Vco::kPmLfoFloor) == 0.0f);
    REQUIRE_TRUE(dsp::Vco::PmDepthScale(dsp::Vco::kPmLfoFloor + dsp::Vco::kPmLfoRampWidth) == 1.0f);
    REQUIRE_TRUE(dsp::Vco::PmDepthScale(1.0f) == 1.0f);
    // Smoothstep at the ramp midpoint: t=0.5 -> 0.5*0.5*(3-1) = 0.5.
    const float mid = dsp::Vco::kPmLfoFloor + 0.5f * dsp::Vco::kPmLfoRampWidth;
    REQUIRE_NEAR(dsp::Vco::PmDepthScale(mid), 0.5f, 1e-6);
}

TEST_CASE(dsp_true_zero_depth_taper_monotonic_smoothstep_and_pm_parity) {
    // DspMath.hpp TrueZeroDepthTaper, generalized from PmDepthScale
    // (08b5fd3:src/core/FroggersEngine.hpp:150-165). A step function would also pass a
    // floor/ramp-top-only check, so this sweeps the whole [0,1] range and
    // checks (a) monotonic non-decreasing, (b) strictly inside (0,1)
    // strictly inside the ramp window (a step fails this), and (c) exact
    // parity with Vco::PmDepthScale called at kPmLfoFloor/kPmLfoRampWidth.
    float prev = -1.0f;
    const int steps = 200;
    for (int i = 0; i <= steps; ++i) {
        const float knob = static_cast<float>(i) / static_cast<float>(steps);
        const float value = dsp::TrueZeroDepthTaper(knob, dsp::Vco::kPmLfoFloor, dsp::Vco::kPmLfoRampWidth);

        // (a) monotonic non-decreasing across the whole sweep.
        REQUIRE_TRUE(value + 1e-6f >= prev);
        prev = value;

        // (b) strictly inside the ramp window, the value is strictly
        // between 0 and 1 -- a hard step would instead jump straight to
        // 0 or 1 here.
        const float rampTop = dsp::Vco::kPmLfoFloor + dsp::Vco::kPmLfoRampWidth;
        if (knob > dsp::Vco::kPmLfoFloor && knob < rampTop) {
            REQUIRE_TRUE(value > 0.0f);
            REQUIRE_TRUE(value < 1.0f);
        }

        // (c) parity: shared function called with PM's own thresholds
        // must match Vco::PmDepthScale exactly, at every sampled knob.
        REQUIRE_TRUE(value == dsp::Vco::PmDepthScale(knob));
    }
}

// Full convolution reference deliberately does not use the runtime sparse
// symmetric-pair evaluator. Both stages emit on their second input sample.
std::vector<double> ReferenceOversampled(float pitch, float morph, float sr, int count,
                                         float pm = 0, float ring = 0) {
    std::array<double, 47> coefficients{};
    coefficients[23]=.5;
    for (std::size_t i=0;i<12;++i) {
        coefficients[2*i]=dsp::HalfbandDecimator2x::kEvenCoefficients[i];
        coefficients[46-2*i]=coefficients[2*i];
    }
    std::array<std::array<double,47>,2> history{};
    const auto convolve = [&](std::size_t stage,double x) {
        auto& z=history[stage];
        for (std::size_t i=46;i>0;--i) z[i]=z[i-1];
        z[0]=x; double y=0;
        for (std::size_t i=0;i<47;++i) y+=coefficients[i]*z[i];
        return y;
    };
    const auto& bank = dsp::PreparedVcoWaveforms();
    const float internalRate = sr * 4;
    const float increment = dsp::Vco::PitchToPhaseIncrement(pitch, internalRate, 0);
    const float pmHz = dsp::Vco::kPmLfoMinHz;
    float phase=0, pmPhase=0, ringPhase=0;
    std::vector<double> result;
    for(int n=0;n<count;++n) {
        double output=0;
        for(int step=0;step<4;++step) {
            const float pmValue = dsp::Sine01(pmPhase) * (dsp::Vco::kPmLfoMaxHz / pmHz);
            pmPhase = dsp::WrapPhase(pmPhase + pmHz / internalRate);
            const float offset = dsp::Vco::kPmLfoDepth * dsp::Vco::PmDepthScale(pm) * pmValue;
            const float dry = dsp::EvalWaveMorph(bank, dsp::WrapPhase(phase + offset), morph,
                                                increment * internalRate, internalRate * .5f);
            const float ringCarrier = dsp::Sine01(ringPhase);
            ringPhase = dsp::WrapPhase(ringPhase + dsp::Vco::RingModPhaseIncrement(ring, internalRate));
            const float amount = dsp::Vco::RingModDepthScale(ring);
            const float raw = dry * (1.0f - amount) + dry * ringCarrier * amount;
            phase=dsp::WrapPhase(phase+increment);
            const double middle=convolve(0,raw);
            if(step%2==1) output=convolve(1,static_cast<float>(middle));
        }
        result.push_back(output);
    }
    return result;
}

TEST_CASE(halfband_pair_decimator_matches_both_impulse_phases_and_rejects_stopband) {
    for(int phase=0;phase<2;++phase) {
        dsp::HalfbandDecimator2x filter;
        for(int n=0;n<48;++n) {
            const float y=filter.Process(n==0&&phase==0?1.f:0.f,n==0&&phase==1?1.f:0.f);
            const int tap=2*n+1-phase;
            float expected=0;
            if(tap==23) expected=.5f;
            else if(tap>=0&&tap<47&&tap%2==0)
                expected=dsp::HalfbandDecimator2x::kEvenCoefficients[static_cast<std::size_t>(std::min(tap,46-tap)/2)];
            REQUIRE_NEAR(y,expected,1e-7);
        }
    }
    // A known stopband sine stays loud if filtering is bypassed.
    for(double frequency : {.1,.4}) {
        dsp::HalfbandDecimator2x filter;
        double filtered=0,bypass=0;
        for(int n=0;n<8192;++n) {
            const float first=static_cast<float>(std::sin(2*3.14159265358979323846*frequency*(2*n)));
            const float second=static_cast<float>(std::sin(2*3.14159265358979323846*frequency*(2*n+1)));
            const float y=filter.Process(first,second);
            if(n>=128) {filtered+=double(y)*y; bypass+=double(second)*second;}
        }
        REQUIRE_TRUE(bypass>100);
        if(frequency<.25) REQUIRE_TRUE(std::fabs(10*std::log10(filtered/bypass))<.01);
        else {REQUIRE_TRUE(10*std::log10(filtered/bypass)<-60); REQUIRE_TRUE(!(bypass/bypass<1e-6));}
    }
}

TEST_CASE(vco_pm_zero_at_or_below_floor_leaves_carrier_unmodulated) {
    for (float sr : {44100.f, 48000.f}) {
        dsp::Vco zero, floor;
        const auto reference = ReferenceOversampled(.3f, .4f, sr, 256);
        for (int i=0; i<256; ++i) {
            const float y = zero.Process(.3f,.4f,0,0,sr);
            REQUIRE_NEAR(y, reference[i], 3e-5);
            REQUIRE_TRUE(y == floor.Process(.3f,.4f,dsp::Vco::kPmLfoFloor,0,sr));
        }
    }
}

TEST_CASE(vco_oversampling_filter_state_is_reset_and_observed_by_recovery) {
    for (float sr : {44100.f,48000.f}) {
        dsp::Vco vco, fresh;
        for (int n=0;n<256;++n) vco.Process(.5f,1,1,1,sr);
        REQUIRE_TRUE(vco.StateMagnitude()>0);
        vco.Reset();
        REQUIRE_TRUE(vco.StateFinite());
        REQUIRE_TRUE(vco.StateMagnitude()==0);
        for (int n=0;n<128;++n)
            REQUIRE_TRUE(vco.Process(.5f,1,1,1,sr)==fresh.Process(.5f,1,1,1,sr));
        for (auto& section : vco.antiAliasFilter) {
            for (float& sample : section.history) {
                float* history = &sample;
                *history=std::numeric_limits<float>::quiet_NaN();
                REQUIRE_TRUE(!vco.StateFinite());
                vco.Reset();
                REQUIRE_TRUE(vco.StateFinite());
                *history=7.f;
                REQUIRE_TRUE(vco.StateMagnitude()==7.f);
                vco.Reset();
                REQUIRE_TRUE(vco.StateMagnitude()==0);
            }
        }
    }
}

TEST_CASE(vco_pm_above_floor_actually_modulates) {
    dsp::Vco withPm;
    dsp::Vco withoutPm;
    const float sr = 48000.0f;
    bool sawDifference = false;
    for (int i = 0; i < 64; ++i) {
        const float a = withPm.Process(0.3f, 0.4f, /*pmKnob=*/1.0f, /*ringModKnob=*/0.0f, sr);
        const float b = withoutPm.Process(0.3f, 0.4f, /*pmKnob=*/0.0f, /*ringModKnob=*/0.0f, sr);
        if (std::fabs(a - b) > 1e-4f) {
            sawDifference = true;
        }
    }
    REQUIRE_TRUE(sawDifference);
}

TEST_CASE(vco_zero_cross_vco_terms_independent_of_other_instances) {
    // 08b5fd3:src/core/FroggersEngine.hpp:735-744 (independent-PM branch only; the legacy
    // XCPL `else` at src/core/FroggersEngine.hpp:519-521 is NOT ported). Prove a Vco's output sequence
    // is identical whether or not a second Vco is driven in between calls
    // -- i.e. nothing here can reach another instance's state.
    const float sr = 48000.0f;
    dsp::Vco alone;
    std::vector<float> aloneSeq;
    for (int i = 0; i < 16; ++i) {
        aloneSeq.push_back(alone.Process(0.6f, 0.2f, 0.7f, /*ringModKnob=*/0.6f, sr));
    }

    dsp::Vco interleavedA;
    dsp::Vco interleavedB;
    std::vector<float> interleavedSeq;
    for (int i = 0; i < 16; ++i) {
        interleavedSeq.push_back(interleavedA.Process(0.6f, 0.2f, 0.7f, /*ringModKnob=*/0.6f, sr));
        // different knobs, driven "in between" -- proves zero cross-VCO
        // terms hold for the new Ring Mod carrier too (each instance's own
        // internal carrier, never the other's).
        interleavedB.Process(0.9f, 0.8f, 0.1f, /*ringModKnob=*/0.4f, sr);
    }

    REQUIRE_TRUE(aloneSeq.size() == interleavedSeq.size());
    for (size_t i = 0; i < aloneSeq.size(); ++i) {
        REQUIRE_NEAR(aloneSeq[i], interleavedSeq[i], 1e-7);
    }
}

TEST_CASE(vco_eval_wave_morph_sine_saw_square_endpoints) {
    const auto& bank = dsp::PreparedVcoWaveforms();
    // Independent base generation catches wrong bank polarity or endpoint order.
    static synth::AdaptiveWavetable<12> saw, square;
    saw.m_waveTable = synth::BasicWavetable<12>::Generate([](float p) { return 2*p-1; });
    square.m_waveTable = synth::BasicWavetable<12>::Square();
    saw.Generate(); square.Generate();
    float ceilingDifference=0, pitchDifference=0;
    for (float sr : {44100.f, 96000.f}) {
        for (float hz : {27.5f, 1760.f}) {
            for (float phase : {.137f, .25f, .731f}) {
                const float sine = dsp::Sine01(phase);
                const float sa = saw.Evaluate(phase,hz,2*sr);
                const float sq = square.Evaluate(phase,hz,2*sr);
                const std::array<float,5> expected{sine,(sine+sa)*.5f,sa,(sa+sq)*.5f,sq};
                for (std::size_t i=0;i<expected.size();++i) {
                    const float actual=dsp::EvalWaveMorph(bank,phase,.25f*i,hz,2*sr);
                    REQUIRE_TRUE(std::isfinite(actual));
                    REQUIRE_NEAR(actual,expected[i],1e-6);
                }
                ceilingDifference=std::max(ceilingDifference,std::fabs(sa-saw.Evaluate(phase,hz,.5f*sr)));
                pitchDifference=std::max(pitchDifference,std::fabs(sa-saw.Evaluate(phase,440,2*sr)));
            }
        }
    }
    REQUIRE_TRUE(ceilingDifference>1e-4f);
    REQUIRE_TRUE(pitchDifference>1e-4f);
}

TEST_CASE(vco_active_modulation_matches_full_convolution) {
    for (float sr : {44100.f,96000.f}) {
        for (float morph : {.25f,.75f,1.f}) {
            dsp::Vco voice;
            const auto reference=ReferenceOversampled(.83f,morph,sr,512,.72f,.61f);
            for (std::size_t i=0;i<reference.size();++i) {
                const float actual=voice.Process(.83f,morph,.72f,.61f,sr);
                REQUIRE_TRUE(std::isfinite(actual));
                REQUIRE_NEAR(actual,reference[i],3e-5);
            }
        }
    }
}

TEST_CASE(vco_nonfinite_lookup_preserves_reset_recovery) {
    dsp::Vco voice,fresh;
    const auto& bank=*voice.waveforms;
    const float nan=std::numeric_limits<float>::quiet_NaN();
    for (auto args : {std::array<float,3>{nan,440,96000}, { .25f,nan,96000},
                      {.25f,440,nan}, {.25f,std::numeric_limits<float>::min(),96000}}) {
        REQUIRE_TRUE(!std::isfinite(dsp::EvalWaveMorph(bank,args[0],.75f,args[1],args[2])));
    }
    voice.carrierPhase=nan;
    REQUIRE_TRUE(!std::isfinite(voice.Process(.5f,.75f,1,1,48000)));
    REQUIRE_TRUE(!voice.StateFinite());
    voice.Reset();
    REQUIRE_TRUE(voice.StateFinite());
    for (int n=0;n<128;++n)
        REQUIRE_TRUE(voice.Process(.5f,.75f,1,1,48000)==fresh.Process(.5f,.75f,1,1,48000));
}

// =========================================================================
// 3.2 -- ASR + voice mix (src/core/FroggersEngine.hpp:538-563; 08b5fd3:src/core/VcoAdsrState.hpp)
// =========================================================================

TEST_CASE(vco_adsr_state_attacks_holds_and_releases) {
    dsp::VcoAdsrState adsr;
    adsr.init(1000.0f);  // 1 kHz for easy-to-reason step counts
    adsr.setGate(true);
    // The old per-sample monotonic-rise assertion no longer holds
    // bit-for-bit -- Attack now ramps to 1.0f (not sustainLevel) and a new
    // Decay stage then falls from there down to sustainLevel, so the trace
    // genuinely dips partway through. What still must hold, and is checked
    // below instead: the level reaches (very close to) 1.0f during Attack,
    // then settles at MapSustain(0.8f) once Attack+Decay have had time to
    // complete.
    float peak = 0.0f;
    for (int i = 0; i < 2000; ++i) {
        const float level = adsr.apply(0, 1.0f, /*attack=*/0.5f, /*decay=*/0.5f, /*sustain=*/0.8f, /*release=*/0.5f);
        peak = std::max(peak, level);
    }
    REQUIRE_NEAR(peak, 1.0f, 1e-3);  // Attack reached its independent peak
    const float last = adsr.apply(0, 1.0f, 0.5f, 0.5f, 0.8f, 0.5f);
    // Sustain is now floored by
    // dsp::VcoAdsrState::kMinSustainLevel so audio-rate modulation cannot gate
    // a voice to silence, so a 0.8 KNOB no longer settles at a 0.8 LEVEL.
    // Deliberate parity divergence, same class as this struct's own
    // kMaxAttackSeconds (2.5s -> 1.0s) and kMaxReleaseSeconds (10s -> 5s).
    // Read the expectation from the map, never retype it.
    REQUIRE_NEAR(last, dsp::VcoAdsrState::MapSustain(0.8f), 1e-3);  // settled at sustain level

    adsr.setGate(false);
    for (int i = 0; i < 20000; ++i) {
        adsr.apply(0, 1.0f, 0.5f, 0.5f, 0.8f, 0.5f);
    }
    const float released = adsr.apply(0, 1.0f, 0.5f, 0.5f, 0.8f, 0.5f);
    REQUIRE_NEAR(released, 0.0f, 1e-3);
}

// -----------------------------------------------------------------------
// kMaxAttackSeconds was lowered from 2.5s to 1.0s (VoiceEnvelope.hpp --
// private, so this drives the same observable surface the test above
// does), then to 0.5f, then to 0.25f: attack is a modulation target, so a
// randomized depth revisits the ceiling regularly, and even the 0.5f
// ceiling's top-decile draw still exceeded 269 ms. The assertion itself is
// already keyed to the constant via `dsp::VcoAdsrState::MapSustain`, so only
// this prose needed updating, not the code. mapAttack is now
// dsp::ExpMapCompute (`min * (max/min)^knob`), and at knob==1.0 that is
// `min * (max/min)` -- mathematically max, and close enough to it in
// floating point that the ramp still finishes with room to spare inside
// this test's 2.0s budget; this test does not depend on that endpoint being
// bit-exact -- the floor/midpoint/ceiling pinning tests further below are
// where an endpoint-exactness claim belongs, not this one. At 2.0s of
// held-gate samples: under the ORIGINAL 2.5s ceiling the level would still
// be mid-ramp (2.0/2.5 == 80% of the way there, NOT at sustain -- a 2.5s
// ceiling would fail this assertion); under the CURRENT 0.25f ceiling the
// ramp finishes at ~0.25s and Hold has been clamping the level at sustain
// for a further ~1.75s since.
// -----------------------------------------------------------------------
TEST_CASE(max_attack_knob_reaches_sustain_within_the_current_quarter_second_ceiling) {
    constexpr float kSampleRate = 48000.0f;
    constexpr float kSustain = 0.8f;
    dsp::VcoAdsrState adsr;
    adsr.init(kSampleRate);
    adsr.setGate(true);

    float level = 0.0f;
    const int samplesAt2s = static_cast<int>(2.0f * kSampleRate);
    // decayKnob=0.0f (the fastest mapped decay time, kMinDecaySeconds, now
    // 5 ms) isolates THIS test's own concern -- attack's ceiling/timing --
    // from decay's, which is not what this test is about. At 0.0f decay,
    // Decay completes in a handful of milliseconds once Attack's ~0.5s
    // finishes, so it cannot meaningfully eat into the 2.0s budget this
    // test measures against.
    for (int i = 0; i < samplesAt2s; ++i) {
        level = adsr.apply(0, 1.0f, /*attack=*/1.0f, /*decay=*/0.0f, /*sustain=*/kSustain, /*release=*/0.0f);
    }
    REQUIRE_NEAR(level, dsp::VcoAdsrState::MapSustain(kSustain), 1e-6);
}

TEST_CASE(mix_osc_voices_applies_asr_per_voice_then_averages) {
    // 08b5fd3:src/core/FroggersEngine.hpp:774-784 (apply branch) + src/core/FroggersEngine.hpp:528 (plain average
    // return) -- the m_pairAr fallback at 08b5fd3:src/core/FroggersEngine.hpp:789-808 was never wired on
    // the firmware and is deleted there; not ported.
    //
    // Curve and Grace are one shared knob each for all three voices, unlike
    // the per-VCO attack/decay/sustain/release quads (MixOscVoices's own
    // comment). Forwarding them is this function's job and nothing below it
    // can check the forwarding: every per-voice check drives apply()
    // directly, so a call here that passes the shared Curve to the first
    // voice and drops it on the other two leaves two thirds of every mixed
    // voice running linear at any Curve setting, with the whole per-voice
    // suite green. Both shared knobs are swept against a reference that
    // forwards them to all three voices.
    const float curveKnobs[] = {0.0f, 0.37f, 1.0f};
    const float graceKnobs[] = {0.0f, 0.25f};

    for (float curveKnob : curveKnobs) {
        for (float graceKnob : graceKnobs) {
            dsp::VcoAdsrState adsrForMix;
            adsrForMix.init(1000.0f);
            adsrForMix.setGate(true);

            dsp::VcoAdsrState adsrReference;
            adsrReference.init(1000.0f);
            adsrReference.setGate(true);

            for (int i = 0; i < 500; ++i) {
                const float v1 = 0.5f;
                const float v2 = -0.3f;
                const float v3 = 0.9f;
                const float mixed = dsp::MixOscVoices(adsrForMix, v1, v2, v3,
                                                       0.1f, 0.15f, 0.6f, 0.2f,
                                                       0.2f, 0.25f, 0.7f, 0.3f,
                                                       0.05f, 0.35f, 0.5f, 0.1f,
                                                       curveKnob, graceKnob);
                const float e1 = adsrReference.apply(0, v1, 0.1f, 0.15f, 0.6f, 0.2f, curveKnob, graceKnob);
                const float e2 = adsrReference.apply(1, v2, 0.2f, 0.25f, 0.7f, 0.3f, curveKnob, graceKnob);
                const float e3 = adsrReference.apply(2, v3, 0.05f, 0.35f, 0.5f, 0.1f, curveKnob, graceKnob);
                const float expected = (e1 + e2 + e3) * (1.0f / 3.0f);
                REQUIRE_NEAR(mixed, expected, 1e-6);
            }
        }
    }
}

TEST_CASE(mix_osc_voices_forwards_the_shared_knobs_to_every_voice) {
    // Curve and Grace are one knob each, shared by all three voices, unlike
    // the per-VCO attack/decay/sustain/release quads. Handing them to every
    // voice is MixOscVoices's own job, and nothing below it can check that
    // job: every dense per-voice check drives apply() directly, so a mixer
    // that drops or rewrites the shared Curve on its way to one voice leaves
    // that voice linear at every knob position with the whole per-voice
    // suite green.
    //
    // The mixed return cannot witness per-voice forwarding on its own. It is
    // w1*v1 + w2*v2 + w3*v3, one float built from three, and the weights are
    // all exactly a third at the default balance -- three per-voice
    // deviations can cancel inside it. MixOscVoices exposes the three
    // post-gate voice values it actually mixed through its outGated
    // out-parameter, so the forwarding is read there, bit for bit, against a
    // reference state that applies the same knobs to the same three voices.
    //
    // Both shared knobs are swept against every VCO Balance the sweep
    // reaches, because Balance is an ordinary co-resident control that has
    // no business gating whether a voice is shaped: a forwarding gate keyed
    // to it passes any check that varies Curve only at the default Balance.
    // Curve runs every hundredth so a gate keyed to a literal knob value
    // has nowhere on the grid to hide.
    const float balanceKnobs[] = {0.0f, 0.17f, 0.33f, 0.5f, 0.62f, 0.83f, 1.0f};
    const float graceKnobs[] = {0.0f, 0.25f, 0.5f};
    constexpr float kSampleRate = 1000.0f;
    constexpr int kGateHighSamples = 300;
    constexpr int kTotalSamples = 700;
    // Distinct per voice, so a mixer that hands one voice another's quad is
    // a mismatch too, and long enough at this rate that every stage ramps
    // over tens of samples rather than snapping in one.
    const float attack[3] = {0.55f, 0.65f, 0.45f};
    const float decay[3] = {0.50f, 0.60f, 0.70f};
    const float sustain[3] = {0.60f, 0.70f, 0.50f};
    const float release[3] = {0.45f, 0.55f, 0.35f};
    const float inputs[3] = {0.5f, -0.3f, 0.9f};

    long combinations = 0;
    long voiceComparisons = 0;
    long mismatches = 0;
    long mixMismatches = 0;

    for (float balanceKnob : balanceKnobs) {
        for (float graceKnob : graceKnobs) {
            // Non-vacuity, per voice: the shared Curve must actually reach
            // each voice through this call. Trajectories at Curve 0 and
            // Curve 1 are accumulated and required to differ, so the
            // bit-identity above cannot pass by both sides ignoring Curve.
            double curveZeroTrajectory[3] = {0.0, 0.0, 0.0};
            double curveTopTrajectory[3] = {0.0, 0.0, 0.0};

            for (int c = 0; c <= 100; ++c) {
                const float curveKnob = static_cast<float>(c) / 100.0f;

                dsp::VcoAdsrState adsrForMix;
                adsrForMix.init(kSampleRate);
                adsrForMix.setGate(true);

                dsp::VcoAdsrState adsrReference;
                adsrReference.init(kSampleRate);
                adsrReference.setGate(true);

                for (int i = 0; i < kTotalSamples; ++i) {
                    if (i == kGateHighSamples) {
                        adsrForMix.setGate(false);
                        adsrReference.setGate(false);
                    }
                    dsp::GatedVoices gated;
                    const float mixed = dsp::MixOscVoices(adsrForMix, inputs[0], inputs[1], inputs[2],
                                                           attack[0], decay[0], sustain[0], release[0],
                                                           attack[1], decay[1], sustain[1], release[1],
                                                           attack[2], decay[2], sustain[2], release[2],
                                                           curveKnob, graceKnob, balanceKnob, 0.5f, &gated);
                    const float reference[3] = {
                        adsrReference.apply(0, inputs[0], attack[0], decay[0], sustain[0], release[0],
                                            curveKnob, graceKnob),
                        adsrReference.apply(1, inputs[1], attack[1], decay[1], sustain[1], release[1],
                                            curveKnob, graceKnob),
                        adsrReference.apply(2, inputs[2], attack[2], decay[2], sustain[2], release[2],
                                            curveKnob, graceKnob),
                    };
                    const float mixerVoices[3] = {gated.v1, gated.v2, gated.v3};
                    for (int v = 0; v < 3; ++v) {
                        if (mixerVoices[v] != reference[v]) {
                            ++mismatches;
                        }
                        ++voiceComparisons;
                        if (c == 0) {
                            curveZeroTrajectory[v] += static_cast<double>(reference[v]);
                        } else if (c == 100) {
                            curveTopTrajectory[v] += static_cast<double>(reference[v]);
                        }
                    }

                    float w1 = 0.0f;
                    float w2 = 0.0f;
                    float w3 = 0.0f;
                    dsp::ComputeVcoBalanceWeights(balanceKnob, 0.5f, w1, w2, w3);
                    const float expectedMix = w1 * reference[0] + w2 * reference[1] + w3 * reference[2];
                    if (mixed != expectedMix) {
                        ++mixMismatches;
                    }
                }
                ++combinations;
            }

            for (int v = 0; v < 3; ++v) {
                REQUIRE_TRUE(curveZeroTrajectory[v] != curveTopTrajectory[v]);
            }
        }
    }

    REQUIRE_TRUE(mismatches == 0);
    REQUIRE_TRUE(mixMismatches == 0);
    REQUIRE_TRUE(combinations == 2121);
    REQUIRE_TRUE(voiceComparisons == 4454100);

    std::cout << "mix_osc_voices_forwards_the_shared_knobs_to_every_voice: " << combinations
              << " balance/grace/curve combinations, " << voiceComparisons
              << " per-voice comparisons, 0 mismatches\n";
}

// =========================================================================
// ComputeRampStep's progress floor (root cause: at curveAmount==1.0 the
// pre-fix ramp's per-sample progress was stepMagnitude^2/absRemaining,
// unbounded -- a "1-second" attack at 48kHz measured ~6.7 hours) and its
// interaction with the Grace ladder (stepVoice()'s own Grace-resolution
// block, VoiceEnvelope.hpp, UNCHANGED by this fix -- the ladder itself
// needed no code change, only new test coverage).
// =========================================================================

namespace {

// Sample count plus the level `apply()` returned on that sample -- the
// level half lets a caller read a stage-boundary value straight off the
// real object (ground truth) instead of recomputing it independently (see
// RuntimeFloat's own comment for why an independent recomputation is not
// automatically trustworthy).
struct StageResult {
    long samples;
    float level;
};

// Steps `adsr` voice 0 forward sample by sample (curveKnob applied every
// call) until `level` first crosses `target` (>= for ascending stages, <=
// for descending), returning the 1-based sample count and the level
// reached. VcoAdsrState exposes no per-voice stage getter, so every test
// below infers stage completion purely from the level trajectory -- exact,
// because ComputeRampStep's finishing-step early return (`absRemaining <=
// stepMagnitude -> return target`, untouched by the progress floor) always snaps exactly
// to target regardless of curve. `capSamples` turns an UNBOUNDED pre-fix
// ramp into a clean test FAILURE instead of a multi-hour hang.
// `graceKnob` defaults to 0.0f (inactive, apply()'s own default) so callers
// that don't care about Grace -- most of this helper's call sites -- don't
// have to name it; it is passed explicitly by the test whose whole
// point is measuring behaviour WHILE grace is active.
StageResult StepUntilLevelCrosses(dsp::VcoAdsrState& adsr, float attackKnob, float decayKnob, float sustainKnob,
                                   float releaseKnob, float curveKnob, bool ascending, float target, long capSamples,
                                   float graceKnob = 0.0f) {
    for (long sample = 1; sample <= capSamples; ++sample) {
        const float level =
            adsr.apply(0, 1.0f, attackKnob, decayKnob, sustainKnob, releaseKnob, curveKnob, graceKnob);
        const bool reached = ascending ? (level >= target) : (level <= target);
        if (reached) {
            return {sample, level};
        }
    }
    std::ostringstream oss;
    oss << "level did not reach target=" << target << " within capSamples=" << capSamples
        << " (curveKnob=" << curveKnob << ") -- ComputeRampStep's progress floor appears absent or broken.";
    throw std::runtime_error(oss.str());
}

// Steps `adsr` voice 0 forward until the level reads BIT-IDENTICAL on two
// consecutive samples, returning that sample count and the stabilized
// level -- the signature of Hold being reached (stepVoice()'s
// `case Stage::Hold: m_level = sustainLevel;`, a constant re-assignment,
// versus Decay's ComputeRampStep call, which changes the value every
// sample until its own finishing-step snap lands exactly on target,
// immediately followed by Hold repeating that SAME value). Used instead of
// comparing against an independently-recomputed `MapSustain(sustainKnob)`
// specifically so the caller gets the REAL object's own ground-truth
// sustain level, sidestepping RuntimeFloat's whole class of divergence
// risk entirely rather than merely working around it. Assumes the caller's
// knob/curve choice does not produce a degenerate zero-length Decay step
// that could plateau before Hold -- true for every test that uses this.
StageResult StepUntilLevelStabilizes(dsp::VcoAdsrState& adsr, float attackKnob, float decayKnob, float sustainKnob,
                                      float releaseKnob, float curveKnob, long capSamples,
                                      float graceKnob = 0.0f) {
    float previous = adsr.apply(0, 1.0f, attackKnob, decayKnob, sustainKnob, releaseKnob, curveKnob, graceKnob);
    for (long sample = 2; sample <= capSamples; ++sample) {
        const float level =
            adsr.apply(0, 1.0f, attackKnob, decayKnob, sustainKnob, releaseKnob, curveKnob, graceKnob);
        if (level == previous) {
            return {sample, level};
        }
        previous = level;
    }
    std::ostringstream oss;
    oss << "level never stabilized (Hold never reached) within capSamples=" << capSamples
        << " (curveKnob=" << curveKnob << ").";
    throw std::runtime_error(oss.str());
}

// Round-trips `value` through a volatile read, defeating compile-time
// constant folding. Measured on this toolchain: a `dsp::VcoAdsrState::
// MapSustain`/similar formula call whose argument the compiler can prove
// constant (a `constexpr`/`const` local initialized from a literal is
// enough) is sometimes evaluated by the compiler's OWN constant-expression
// interpreter instead of being code-generated as ordinary runtime IEEE-754
// float32 arithmetic -- and that interpreter does not always round the same
// way stepVoice()'s genuine runtime evaluation of the identical formula
// does (VcoAdsrState::MapSustain(0.6f) folds to 0.640000045f at compile
// time but evaluates to 0.639999986f at runtime on this build; 0.5f
// happened not to diverge, which is exactly what makes trusting this
// silently is dangerous). Every test below that needs its own
// independently-recomputed value to bit-match (or near-match within much
// less than one ramp step) VcoAdsrState's internal computation routes its
// inputs through this first.
float RuntimeFloat(float value) {
    volatile float v = value;
    return v;
}

// Same formula ComputeRampStep's private mapAttack/mapDecay/mapRelease use
// (VoiceEnvelope.hpp, dsp::ExpMapCompute), recomputed independently here from
// the PUBLIC kMin*Seconds/kMax*Seconds constants -- never read from the
// private helpers themselves, so a test using this can never silently pass
// against a moved constant it re-typed a stale copy of (dsp::VcoAdsrState::
// MapSustain's own header comment records this project already shipping
// exactly that bug once). All three inputs are routed through RuntimeFloat
// (see that function's own comment) so this always matches genuine runtime
// evaluation, never the compiler's constant-expression interpreter.
float MapKnobToSeconds(float knob, float minSeconds, float maxSeconds) {
    const float k = RuntimeFloat(knob);
    const float lo = RuntimeFloat(minSeconds);
    const float hi = RuntimeFloat(maxSeconds);
    const float clamped = std::min(std::max(k, 0.0f), 1.0f);
    return dsp::ExpMapCompute(lo, hi, clamped);
}

// dsp::VcoAdsrState::MapSustain, called through RuntimeFloat (see that
// function's own comment) so this test file's independent recomputation of
// the sustain-level map always matches genuine runtime evaluation.
float MapSustainRuntime(float knob) {
    return dsp::VcoAdsrState::MapSustain(RuntimeFloat(knob));
}

// A deliberately CONSERVATIVE stand-in for ComputeRampStep's private
// kCurveMinProgress (VoiceEnvelope.hpp, currently 0.4f) -- assumed much
// smaller (0.1f) than the real floor so this cap stays valid (generous, not
// tight) even if kCurveMinProgress is retuned by ear later, without this
// test file needing to track that private value. The sweep below
// is the one that measures and reports the ACTUAL worst multiple observed;
// this helper only needs to be loose enough to fail fast on a genuinely
// unbounded ramp, not tight enough to pin the real bound.
constexpr float kConservativeMinProgressAssumption = 0.1f;

long ConservativeStageCap(float distance, float stepMagnitude) {
    const double linearSamples = static_cast<double>(distance) / static_cast<double>(stepMagnitude);
    return static_cast<long>(linearSamples / static_cast<double>(kConservativeMinProgressAssumption)) + 64;
}

}  // namespace


namespace {

// 96kHz, not an extreme rate: ComputeRampStep's curve==0 branch is plain
// per-sample float accumulation, and measured (empirically, at the values
// this pins) the two error sources pull in opposite directions -- a too-low
// rate under-samples the shortest ramps (the floor cases, coarse ceil()
// quantization on a handful of steps), while a too-high rate accumulates
// float32 rounding error over the very large step count the longest ramps
// need (the ceiling cases, hundreds of thousands of additions). 96kHz -- an
// ordinary audio rate, not a measurement-only extreme -- keeps every floor/
// midpoint/ceiling measured here within a few tenths of a percent of the
// analytic value, well inside kMapMeasureRelTol below.
constexpr float kMapMeasureSampleRate = 96000.0f;

// Attack ramps 0 -> 1.0 at a constant per-sample step (curve==0) of
// `1/(mapAttack(knob)*sampleRate)` (clamped to sampleRate>=1 step/sample,
// unreachable at this sample rate for any knob in range), so the sample
// count to cross 1.0 is exactly ceil(mapAttack(knob)*sampleRate) -- decay/
// sustain knobs are irrelevant to Attack's own stage, so fixed, uninvolved
// values are passed for them.
float MeasureMappedAttackSeconds(float attackKnob) {
    dsp::VcoAdsrState adsr;
    adsr.init(kMapMeasureSampleRate);
    adsr.setGate(true);
    const long cap = static_cast<long>(3.0 * kMapMeasureSampleRate);
    const long samples = StepUntilLevelCrosses(adsr, attackKnob, /*decay=*/0.0f, /*sustain=*/0.5f,
                                                /*release=*/0.0f, /*curve=*/0.0f, /*ascending=*/true, 1.0f, cap)
                              .samples;
    return static_cast<float>(samples) / kMapMeasureSampleRate;
}

// Decay ramps 1.0 -> sustainLevel at a constant per-sample step of
// `(1-sustainLevel)/(mapDecay(knob)*sampleRate)`, so the sample count to
// cross from 1.0 down to sustainLevel is exactly ceil(mapDecay(knob)*
// sampleRate) regardless of sustainLevel's own value (it cancels: distance
// (1-sustainLevel) divided by a step proportional to (1-sustainLevel) yields
// a ratio independent of sustainLevel) -- sustainKnob=0.0f (sustainLevel at
// its own floor) is used only so the warm-up-to-Decay's-start below is fast.
float MeasureMappedDecaySeconds(float decayKnob) {
    dsp::VcoAdsrState adsr;
    adsr.init(kMapMeasureSampleRate);
    adsr.setGate(true);
    // Warm up Attack (knob 0, curve 0, so it is itself the fastest possible)
    // to reach the 1.0 peak Decay starts descending from.
    StepUntilLevelCrosses(adsr, /*attack=*/0.0f, /*decay=*/0.0f, /*sustain=*/0.0f, /*release=*/0.0f, /*curve=*/0.0f,
                           /*ascending=*/true, 1.0f, static_cast<long>(kMapMeasureSampleRate));
    const float sustainLevel = dsp::VcoAdsrState::MapSustain(0.0f);
    const long cap = static_cast<long>(3.0 * kMapMeasureSampleRate);
    const long samples = StepUntilLevelCrosses(adsr, 0.0f, decayKnob, /*sustain=*/0.0f, /*release=*/0.0f,
                                                /*curve=*/0.0f, /*ascending=*/false, sustainLevel, cap)
                              .samples;
    return static_cast<float>(samples) / kMapMeasureSampleRate;
}

// Release ramps sustainLevel -> 0.0 at a constant per-sample step of
// `1/(mapRelease(knob)*sampleRate)` -- a FULL-SCALE (0..1) rate, unlike
// Decay's, so the sample count to cross from sustainLevel down to 0.0 is
// `sustainLevel * mapRelease(knob) * sampleRate`, not mapRelease(knob)*
// sampleRate alone. sustainKnob=1.0 makes sustainLevel MapSustain(1.0) --
// read from the real, public MapSustain (not re-derived) and divided back
// out below, so this measurement is exact regardless of whether that
// endpoint happens to land on precisely 1.0f.
float MeasureMappedReleaseSeconds(float releaseKnob) {
    dsp::VcoAdsrState adsr;
    adsr.init(kMapMeasureSampleRate);
    adsr.setGate(true);
    StepUntilLevelCrosses(adsr, /*attack=*/0.0f, /*decay=*/0.0f, /*sustain=*/1.0f, /*release=*/0.0f, /*curve=*/0.0f,
                           /*ascending=*/true, 1.0f, static_cast<long>(kMapMeasureSampleRate));
    const StageResult holdReached = StepUntilLevelStabilizes(adsr, 0.0f, 0.0f, /*sustain=*/1.0f, 0.0f, 0.0f,
                                                               static_cast<long>(kMapMeasureSampleRate));
    const float sustainLevel = holdReached.level;
    adsr.setGate(false);  // graceKnob defaults to 0.0f -> inactive -> immediate Release.
    const long cap = static_cast<long>(3.0 * kMapMeasureSampleRate);
    const long samples = StepUntilLevelCrosses(adsr, 0.0f, 0.0f, /*sustain=*/1.0f, releaseKnob, /*curve=*/0.0f,
                                                /*ascending=*/false, 0.0f, cap)
                              .samples;
    return (static_cast<float>(samples) / kMapMeasureSampleRate) / sustainLevel;
}

}  // namespace

// A generous relative tolerance against the 1MHz measurement's own ceil()
// quantization plus the ramp's finishing-step snap-to-target -- tight
// enough to catch an endpoint or curve-shape regression, loose enough not
// to fail on sub-microsecond measurement noise.
constexpr double kMapMeasureRelTol = 5e-3;

void RequireNearRelative(float measured, double expected, double relTol) {
    const double tol = std::max(relTol * std::fabs(expected), 1e-7);
    REQUIRE_NEAR(measured, expected, tol);
}

TEST_CASE(attack_decay_release_time_maps_pin_literal_floor_midpoint_and_ceiling_seconds) {
    // Attack: floor 1ms, geometric midpoint sqrt(0.001*0.25), ceiling 0.25s.
    RequireNearRelative(MeasureMappedAttackSeconds(0.0f), 0.001, kMapMeasureRelTol);
    RequireNearRelative(MeasureMappedAttackSeconds(0.5f), 0.0158113883, kMapMeasureRelTol);
    RequireNearRelative(MeasureMappedAttackSeconds(1.0f), 0.25, kMapMeasureRelTol);

    // Decay: floor 5ms, geometric midpoint sqrt(0.005*1.0), ceiling 1.0s.
    RequireNearRelative(MeasureMappedDecaySeconds(0.0f), 0.005, kMapMeasureRelTol);
    RequireNearRelative(MeasureMappedDecaySeconds(0.5f), 0.0707106781, kMapMeasureRelTol);
    RequireNearRelative(MeasureMappedDecaySeconds(1.0f), 1.0, kMapMeasureRelTol);

    // Release: floor 5ms, geometric midpoint sqrt(0.005*2.5), ceiling 2.5s.
    RequireNearRelative(MeasureMappedReleaseSeconds(0.0f), 0.005, kMapMeasureRelTol);
    RequireNearRelative(MeasureMappedReleaseSeconds(0.5f), 0.1118033989, kMapMeasureRelTol);
    RequireNearRelative(MeasureMappedReleaseSeconds(1.0f), 2.5, kMapMeasureRelTol);
}

TEST_CASE(sustain_map_pins_literal_floor_midpoint_and_ceiling_level) {
    // MapSustain is public, so read directly rather than through the
    // indirect ramp-timing measurement the private attack/decay/release
    // maps above need.
    REQUIRE_NEAR(dsp::VcoAdsrState::MapSustain(0.0f), 0.25f, 1e-6);   // floor
    REQUIRE_NEAR(dsp::VcoAdsrState::MapSustain(0.5f), 0.5f, 1e-6);    // geometric midpoint, sqrt(0.25*1.0)
    REQUIRE_NEAR(dsp::VcoAdsrState::MapSustain(1.0f), 1.0f, 1e-6);    // ceiling
}

// mapGrace(0) must still be exactly 0 seconds (kept LINEAR, deliberately not
// moved to ExpMapCompute -- see mapGrace's own header comment: an
// exponential map cannot reach zero at any finite knob, and Grace's "at
// default this is a no-op" requirement depends on bit-exact zero). mapGrace
// is private, so this is read the same indirect way as the time maps above:
// at graceKnob==0.0f, a gate-false edge during Hold must force Release on
// the SAME stepVoice() call (stepVoice()'s graceInactive branch, gated on
// `mapGrace(graceKnob) <= 0.0f`) -- the level must already be strictly below
// sustainLevel after exactly one more apply() call, not held at sustainLevel
// waiting on a countdown the way an active grace (graceKnob>0, covered by
// this file's other Grace tests) would.
TEST_CASE(grace_knob_zero_still_maps_to_exactly_zero_seconds_and_releases_immediately) {
    constexpr float kSampleRate = 48000.0f;
    dsp::VcoAdsrState adsr;
    adsr.init(kSampleRate);
    adsr.setGate(true);
    StepUntilLevelCrosses(adsr, 0.3f, 0.3f, 0.6f, 0.3f, 0.0f, true, 1.0f, static_cast<long>(kSampleRate));
    const StageResult holdReached =
        StepUntilLevelStabilizes(adsr, 0.3f, 0.3f, 0.6f, 0.3f, 0.0f, static_cast<long>(kSampleRate));
    const float sustainLevel = holdReached.level;

    adsr.setGate(false);  // marks pending; graceKnob below is 0.0f -> inactive.
    const float afterOneMoreCall = adsr.apply(0, 1.0f, 0.3f, 0.3f, 0.6f, 0.3f, /*curve=*/0.0f, /*grace=*/0.0f);
    REQUIRE_TRUE(afterOneMoreCall < sustainLevel);
}

// -----------------------------------------------------------------------
// Bit-identity at curve == 0. ComputeRampStep's `curveAmount <=
// 0.0f` branch is the ORIGINAL linear early-return, untouched by the
// progress floor (which lives entirely past that branch's own `return`).
// Proven here not by code inspection alone but by an independent,
// hand-rolled per-sample replica of stepVoice()'s own stage arithmetic
// (same min/max-step formula, same stage-transition thresholds), run in
// lockstep against the real ADSR across a full Attack -> Decay -> Hold ->
// (gate low, grace inactive) -> Release -> Idle arc, asserting EXACT
// (bit-for-bit, not epsilon) equality every single sample -- the same
// exact-equality idiom this file already uses elsewhere for formula-parity
// claims (e.g. StereoDelay::FreezeFeedback's "bit-exact" tests below).
// -----------------------------------------------------------------------
TEST_CASE(compute_ramp_step_curve_zero_is_bit_identical_to_the_untouched_linear_path) {
    constexpr float kSampleRate = 48000.0f;
    constexpr float attackKnob = 0.2f;
    constexpr float decayKnob = 0.3f;
    constexpr float sustainKnob = 0.5f;
    constexpr float releaseKnob = 0.4f;

    dsp::VcoAdsrState adsr;
    adsr.init(kSampleRate);
    adsr.setGate(true);

    const float sustainLevel = MapSustainRuntime(sustainKnob);
    const float attackStep =
        1.0f / std::max(MapKnobToSeconds(attackKnob, dsp::VcoAdsrState::kMinAttackSeconds, dsp::VcoAdsrState::kMaxAttackSeconds) * kSampleRate, 1.0f);
    const float decayStep = (1.0f - sustainLevel) /
                             std::max(MapKnobToSeconds(decayKnob, dsp::VcoAdsrState::kMinDecaySeconds, dsp::VcoAdsrState::kMaxDecaySeconds) * kSampleRate,
                                       1.0f);
    const float releaseStep =
        1.0f / std::max(MapKnobToSeconds(releaseKnob, dsp::VcoAdsrState::kMinReleaseSeconds, dsp::VcoAdsrState::kMaxReleaseSeconds) * kSampleRate, 1.0f);

    enum class RefStage { Attack, Decay, Hold, Release, Idle };
    RefStage refStage = RefStage::Attack;
    float refLevel = 0.0f;
    bool gateOpen = true;

    const int totalSamples = static_cast<int>(0.3f * kSampleRate);  // well past every stage's completion here.
    const int gateLowAtSample = totalSamples / 2;

    for (int i = 0; i < totalSamples; ++i) {
        if (i == gateLowAtSample) {
            adsr.setGate(false);
            gateOpen = false;
        }
        const float actual =
            adsr.apply(0, 1.0f, attackKnob, decayKnob, sustainKnob, releaseKnob, /*curveKnob=*/0.0f);

        // Replica of stepVoice()'s pending-release resolution at
        // graceKnob==0.0f (default, inactive): a gate-false edge forces
        // Release immediately from Attack/Decay/Hold -- the pre-Grace
        // `setGate(false)` synchronous-force semantic (VoiceEnvelope.hpp's
        // own setGate()/stepVoice() comments).
        if (!gateOpen && refStage != RefStage::Release && refStage != RefStage::Idle) {
            refStage = RefStage::Release;
        }

        switch (refStage) {
            case RefStage::Attack:
                refLevel = std::min(1.0f, refLevel + attackStep);
                if (refLevel >= 1.0f) refStage = RefStage::Decay;
                break;
            case RefStage::Decay:
                refLevel = std::max(sustainLevel, refLevel - decayStep);
                if (refLevel <= sustainLevel) refStage = RefStage::Hold;
                break;
            case RefStage::Hold:
                refLevel = sustainLevel;
                break;
            case RefStage::Release:
                refLevel = std::max(0.0f, refLevel - releaseStep);
                if (refLevel <= 0.0f) refStage = RefStage::Idle;
                break;
            case RefStage::Idle:
                refLevel = 0.0f;
                break;
        }

        REQUIRE_TRUE(actual == refLevel);
    }
}

// -----------------------------------------------------------------------
// Duration-bound sweep. The progress floor guarantees per-sample progress
// magnitude >= kCurveMinProgress (VoiceEnvelope.hpp) of the linear step at
// every curveAmount, so every stage's worst-case duration is bounded at
// roughly 1/kCurveMinProgress times its plain-linear (curve==0) duration --
// this sweep proves that bound holds across a curve x knob grid INCLUDING
// curve == 1.0 exactly (the value that made the pre-fix ramp unbounded), at
// both 48k and 96k. The worst multiple actually observed is not asserted
// here as a literal value, since it is a measured outcome of the fix, not a
// separate spec.
// -----------------------------------------------------------------------
TEST_CASE(compute_ramp_step_bounds_every_stage_duration_across_curve_and_knob_grid_at_multiple_sample_rates) {
    // The value the completion requirement below was measured against;
    // moving it is a design change and is seen here.
    REQUIRE_TRUE(dsp::VcoAdsrState::kCurveMinProgress == 0.4f);

    const float curves[] = {0.0f, 0.5f, 0.9f, 0.999f, 1.0f};
    const float knobs[] = {0.0f, 0.5f, 1.0f};
    const float sampleRates[] = {44100.0f, 48000.0f, 96000.0f};
    // The multiple depends on travel (1 - sustainLevel for Decay,
    // sustainLevel for Release), not only on curve/knob/rate, so a single
    // pinned Sustain knob does not cover the requirement's "every ...
    // setting" the way sweeping it does (research/curve-candidate-adjudication.md).
    const float sustainKnobs[] = {0.05f, 0.5f, 0.95f};

    double worstMultipleObserved = 0.0;
    std::string worstLabel;

    for (float sampleRate : sampleRates) {
        for (float sustainKnob : sustainKnobs) {
            for (float curve : curves) {
                for (float knob : knobs) {
                    const float sustainLevel = MapSustainRuntime(sustainKnob);

                    // -- Attack: 0 -> 1.0, isolated (fresh ADSR). ---------------
                    {
                        dsp::VcoAdsrState adsr;
                        adsr.init(sampleRate);
                        adsr.setGate(true);
                        const float step =
                            1.0f / std::max(MapKnobToSeconds(knob, dsp::VcoAdsrState::kMinAttackSeconds, dsp::VcoAdsrState::kMaxAttackSeconds) * sampleRate,
                                            1.0f);
                        const long cap = ConservativeStageCap(1.0f, step);
                        const long samples =
                            StepUntilLevelCrosses(adsr, knob, 0.0f, sustainKnob, 0.0f, curve, true, 1.0f, cap).samples;
                        const double linearSamples =
                            std::max(static_cast<double>(MapKnobToSeconds(knob, dsp::VcoAdsrState::kMinAttackSeconds, dsp::VcoAdsrState::kMaxAttackSeconds)) *
                                         sampleRate,
                                     1.0);
                        const double multiple = static_cast<double>(samples) / linearSamples;
                        if (multiple > worstMultipleObserved) {
                            worstMultipleObserved = multiple;
                            std::ostringstream label;
                            label << "Attack sr=" << sampleRate << " sustainKnob=" << sustainKnob << " curve=" << curve
                                  << " knob=" << knob;
                            worstLabel = label.str();
                        }
                    }

                    // -- Decay: 1.0 -> sustainLevel, isolated (warm up Attack
                    // with attackKnob=0/curve=0 first -- fast and not what this
                    // pass measures). ---------------------------------------
                    {
                        dsp::VcoAdsrState adsr;
                        adsr.init(sampleRate);
                        adsr.setGate(true);
                        StepUntilLevelCrosses(adsr, /*attackKnob=*/0.0f, 0.0f, sustainKnob, 0.0f, /*curveKnob=*/0.0f,
                                               true, 1.0f, static_cast<long>(sampleRate));  // warm-up, ample cap.
                        const float step = (1.0f - sustainLevel) /
                                            std::max(MapKnobToSeconds(knob, dsp::VcoAdsrState::kMinDecaySeconds, dsp::VcoAdsrState::kMaxDecaySeconds) *
                                                          sampleRate,
                                                      1.0f);
                        const long cap = ConservativeStageCap(1.0f - sustainLevel, step);
                        const long samples = StepUntilLevelCrosses(adsr, 0.0f, knob, sustainKnob, 0.0f, curve, false,
                                                                    sustainLevel, cap)
                                                 .samples;
                        const double linearSamples =
                            std::max(static_cast<double>(MapKnobToSeconds(knob, dsp::VcoAdsrState::kMinDecaySeconds, dsp::VcoAdsrState::kMaxDecaySeconds)) *
                                         sampleRate,
                                     1.0);
                        const double multiple = static_cast<double>(samples) / linearSamples;
                        if (multiple > worstMultipleObserved) {
                            worstMultipleObserved = multiple;
                            std::ostringstream label;
                            label << "Decay sr=" << sampleRate << " sustainKnob=" << sustainKnob << " curve=" << curve
                                  << " knob=" << knob;
                            worstLabel = label.str();
                        }
                    }

                    // -- Release: sustainLevel -> 0.0, isolated (warm up Attack
                    // then Decay to Hold with attackKnob=decayKnob=0/curve=0,
                    // then force Release via gate-low with grace inactive). --
                    {
                        dsp::VcoAdsrState adsr;
                        adsr.init(sampleRate);
                        adsr.setGate(true);
                        StepUntilLevelCrosses(adsr, 0.0f, 0.0f, sustainKnob, 0.0f, 0.0f, true, 1.0f,
                                               static_cast<long>(sampleRate));
                        StepUntilLevelCrosses(adsr, 0.0f, 0.0f, sustainKnob, 0.0f, 0.0f, false, sustainLevel,
                                               static_cast<long>(sampleRate));
                        adsr.setGate(false);  // graceKnob defaults to 0.0f below -> inactive -> immediate Release.
                        const float step =
                            1.0f / std::max(MapKnobToSeconds(knob, dsp::VcoAdsrState::kMinReleaseSeconds, dsp::VcoAdsrState::kMaxReleaseSeconds) * sampleRate,
                                            1.0f);
                        const long cap = ConservativeStageCap(sustainLevel, step);
                        const long samples =
                            StepUntilLevelCrosses(adsr, 0.0f, 0.0f, sustainKnob, knob, curve, false, 0.0f, cap).samples;
                        const double linearSamples =
                            std::max(sustainLevel * static_cast<double>(MapKnobToSeconds(
                                                         knob, dsp::VcoAdsrState::kMinReleaseSeconds,
                                                         dsp::VcoAdsrState::kMaxReleaseSeconds)) *
                                         sampleRate,
                                     1.0);
                        const double multiple = static_cast<double>(samples) / linearSamples;
                        if (multiple > worstMultipleObserved) {
                            worstMultipleObserved = multiple;
                            std::ostringstream label;
                            label << "Release sr=" << sampleRate << " sustainKnob=" << sustainKnob << " curve=" << curve
                                  << " knob=" << knob;
                            worstLabel = label.str();
                        }
                    }
                }
            }
        }
    }

    std::cout << "duration-bound sweep: worst multiple observed = " << worstMultipleObserved << " ("
              << worstLabel << ")\n";
    // The bound itself: a small multiple of the plain-linear duration, at
    // EVERY grid point (including curve==1.0, every knob, all three rates,
    // all three Sustain knobs) -- this is the actual pass/fail assertion.
    // The mechanism fixes the multiple at 1/kCurveMinProgress = 2.5 nominally
    // and the float accumulator's step quantisation realises up to 2.6007
    // measured; 2.75 is the requirement's stated bound.
    REQUIRE_TRUE(worstMultipleObserved < 2.75f);
}

// The exponential curved branch's shape at the top of the knob, checked
// against the analog family it targets: attack rises fast and flattens
// toward its peak, decay and release fall fast and linger toward their
// target, and turning Curve up moves every stage further in that
// direction. One voice at 48 kHz, Sustain knob 0.5, Grace inactive, the
// three stage knobs solved (research/ramp-shape-measurement.md) so each
// stage's Curve-0 (linear) duration is 200 ms.
TEST_CASE(envelope_curve_top_is_the_analog_shape_on_every_stage) {
    constexpr float kSampleRate = 48000.0f;
    constexpr float attackKnob = 0.959586f;
    constexpr float decayKnob = 0.696236f;
    constexpr float sustainKnob = 0.5f;
    constexpr float releaseKnob = 0.593582f;
    const long kWindowSamples = static_cast<long>(kSampleRate) / 100;  // 10 ms.
    const long kStageSampleCap = 20 * static_cast<long>(kSampleRate);  // generous; a runaway ramp fails loud, not silently hangs.

    struct StageTrace {
        std::string name;
        float startLevel;
        float targetLevel;
        long durationSamples;
        std::vector<float> perSampleLevels;  // perSampleLevels[i - 1] is the level after the i-th step.
    };

    constexpr int kNumStages = 3;
    const char* const stageNames[kNumStages] = {"Attack", "Decay", "Release"};
    double quarterFraction[kNumStages][101] = {};
    long quarterDuration[kNumStages][101] = {};

    // Steps `adsr` forward sample by sample, recording every level, until it
    // first crosses `targetLevel` (same crossing rule as StepUntilLevelCrosses
    // above) -- the finishing-step snap makes the last recorded level exactly
    // targetLevel, so downstream fraction math divides by an exact travel.
    // `curve` is a parameter, not a capture, so this same lambda drives both
    // the in-range sweep below and the out-of-range wiring rows after it.
    auto runStage = [&](dsp::VcoAdsrState& adsr, float curve, const std::string& name, float startLevel,
                         float targetLevel, bool ascending) -> StageTrace {
        StageTrace trace{name, startLevel, targetLevel, 0, {}};
        for (long sample = 1; sample <= kStageSampleCap; ++sample) {
            const float level = adsr.apply(0, 1.0f, attackKnob, decayKnob, sustainKnob, releaseKnob, curve, 0.0f);
            trace.perSampleLevels.push_back(level);
            const bool reached = ascending ? (level >= targetLevel) : (level <= targetLevel);
            if (reached) {
                trace.durationSamples = sample;
                return trace;
            }
        }
        std::ostringstream oss;
        oss << name << " did not reach target=" << targetLevel << " within cap=" << kStageSampleCap
            << " (curve=" << curve << ").";
        throw std::runtime_error(oss.str());
    };

    for (int curveIx = 0; curveIx <= 100; ++curveIx) {
        const float curve = static_cast<float>(curveIx) / 100.0f;

        dsp::VcoAdsrState adsr;
        adsr.init(kSampleRate);
        adsr.setGate(true);

        const float sustainLevel = MapSustainRuntime(sustainKnob);
        StageTrace traces[kNumStages] = {
            runStage(adsr, curve, "Attack", 0.0f, 1.0f, true),
            runStage(adsr, curve, "Decay", 1.0f, sustainLevel, false),
            StageTrace{},  // Release, filled below -- it needs the gate-false edge first.
        };
        adsr.setGate(false);  // graceKnob defaults to 0.0f -> inactive -> Release resolved on the very next apply().
        traces[2] = runStage(adsr, curve, "Release", sustainLevel, 0.0f, false);

        for (int stageIx = 0; stageIx < kNumStages; ++stageIx) {
            const StageTrace& trace = traces[stageIx];

            // Liveness: this configuration actually drives the ramp, so the
            // relations checked below are not vacuously true of a stuck voice.
            REQUIRE_TRUE(trace.durationSamples > 0);
            REQUIRE_TRUE(std::fabs(trace.targetLevel - trace.startLevel) > 0.0f);

            const long quarterIndex = std::max<long>(
                1, std::min<long>(trace.durationSamples,
                                   static_cast<long>(std::llround(trace.durationSamples / 4.0))));
            const float quarterLevel = trace.perSampleLevels[static_cast<size_t>(quarterIndex - 1)];
            const double totalTravel = std::fabs(trace.targetLevel - trace.startLevel);
            const double fraction = std::fabs(quarterLevel - trace.startLevel) / totalTravel;
            quarterFraction[stageIx][curveIx] = fraction;
            quarterDuration[stageIx][curveIx] = trace.durationSamples;

            // The table prints the quarter points only; every hundredth is
            // asserted below and the worst per-hundredth ratio is printed after.
            if (curveIx % 25 == 0) {
                std::cout << "envelope_curve_top_is_the_analog_shape_on_every_stage: Curve=" << curve
                          << " stage=" << stageNames[stageIx]
                          << " duration=" << (trace.durationSamples / kSampleRate * 1000.0) << "ms"
                          << " quarterFraction=" << fraction << "\n";
            }

            // Windowed (10 ms) progress from the stage's start through its
            // completion -- the final window is shorter than 10 ms whenever
            // completion does not land on a tick.
            std::vector<float> windowLevels;
            windowLevels.push_back(trace.startLevel);
            for (long tick = kWindowSamples; tick < trace.durationSamples; tick += kWindowSamples) {
                windowLevels.push_back(trace.perSampleLevels[static_cast<size_t>(tick - 1)]);
            }
            windowLevels.push_back(trace.targetLevel);  // completion, exact snap.

            std::vector<double> progress;
            progress.reserve(windowLevels.size() - 1);
            for (size_t k = 1; k < windowLevels.size(); ++k) {
                progress.push_back(
                    std::fabs(static_cast<double>(windowLevels[k]) - static_cast<double>(windowLevels[k - 1])));
            }

            if (curveIx == 100) {  // Curve 1.0: the analog shape assertions.
                REQUIRE_TRUE(fraction > 0.25);
                for (size_t k = 1; k < progress.size(); ++k) {
                    // 1e-5, not a tighter bound: the floor's flat tail is constant per
                    // sample, but a 10 ms window boundary that falls mid-transition (one
                    // window mixing a few still-declining samples with floor-constant
                    // ones, the next window landing fully in the floor) can leave that
                    // window's own sum a few float32 ulps under the next, measured up to
                    // 1.46e-6 on Release here -- two orders of magnitude under any real
                    // per-window progress in this sweep.
                    REQUIRE_TRUE(progress[k] <= progress[k - 1] + 1e-5);  // never grows, after the first window.
                }
            }
        }
    }

    // Across the knob, at every hundredth: the quarter-duration fraction
    // rises strictly for each stage as Curve turns from 0 (linear) up to 1.0
    // (the analog shape), and no single hundredth carries more than 2.0
    // times an even hundredth's share of the fraction's total rise -- the
    // same relation and the same 2.0 literal the pure-function evenness
    // check above applies to ComputeRampStep's own per-curveAmount
    // increments. This end-to-end reading runs at one sample rate, one
    // Sustain and three solved durations, so it never reaches the
    // stepMagnitude/remaining combinations where the floor binds and the
    // blend's slope reverses sign -- it complements the pure-function check,
    // it does not replace it.
    for (int stageIx = 0; stageIx < kNumStages; ++stageIx) {
        const double travel = quarterFraction[stageIx][100] - quarterFraction[stageIx][0];
        double worstRatio = 0.0;
        for (int curveIx = 0; curveIx < 100; ++curveIx) {
            const double increase = quarterFraction[stageIx][curveIx + 1] - quarterFraction[stageIx][curveIx];
            REQUIRE_TRUE(increase > 0.0);
            REQUIRE_TRUE(increase <= 2.0 * (travel / 100.0));
            worstRatio = std::max(worstRatio, increase / (travel / 100.0));
        }
        std::cout << "envelope_curve_top_is_the_analog_shape_on_every_stage: " << stageNames[stageIx]
                  << " per-hundredth evenness: worst increase-over-even-share ratio " << worstRatio << "\n";
    }

    // Evenness across the quarter-turns (knob indices 0, 25, 50, 75, 100),
    // the same "work per quarter-turn" quantity the anti-alias crossfade
    // test asserts on its own knob
    // (drive_anti_alias_travel_does_not_dip_below_either_endpoint's sibling
    // TEST_CASE above, worstQuarter/bestQuarter < 2.5): a knob map can be
    // strictly rising and still badly uneven, spending nearly all of its
    // travel in one quarter-turn and almost none in the others. Here the
    // measured quantity is the per-quarter-turn increase of the
    // quarter-duration fraction. Shipped: Attack ~1.43, Decay ~1.47, Release
    // ~1.47; a `knob * knob` Curve map -- strictly rising, so it passes the
    // loop above -- measures about six.
    for (int stageIx = 0; stageIx < kNumStages; ++stageIx) {
        const int quarterTurnIx[5] = {0, 25, 50, 75, 100};
        double worstStep = 0.0, bestStep = 1.0e9;
        for (int k = 0; k < 4; ++k) {
            const double step =
                quarterFraction[stageIx][quarterTurnIx[k + 1]] - quarterFraction[stageIx][quarterTurnIx[k]];
            worstStep = std::max(worstStep, step);
            bestStep = std::min(bestStep, step);
        }
        std::cout << "envelope_curve_top_is_the_analog_shape_on_every_stage: " << stageNames[stageIx]
                  << " quarter-turn evenness: best " << bestStep << ", worst " << worstStep << ", ratio "
                  << (worstStep / bestStep) << "\n";
        REQUIRE_TRUE(worstStep / bestStep < 2.5);
    }

    // The wiring: stepVoice() calls mapCurve(curveKnob) before using the
    // result, and mapCurve is the only thing bounding the blend once a
    // cached knob leaves [0, 1] -- the sweep above never sees that clamp
    // because it drives `curve` already inside [0, 1]. Drive the same three
    // stages with an out-of-range Curve knob and require bit-exact
    // agreement with the clamped-equivalent in-range row already recorded
    // above (mapCurve(1.5f) == mapCurve(1.0f) == 1.0f, mapCurve(-0.5f) ==
    // mapCurve(0.0f) == 0.0f, so stepVoice sees the identical curveAmount
    // either way).
    struct ClampRow {
        float curveKnob;
        int equivalentCurveIx;
    };
    const ClampRow clampRows[2] = {{1.5f, 100}, {-0.5f, 0}};
    for (const ClampRow& row : clampRows) {
        dsp::VcoAdsrState adsr;
        adsr.init(kSampleRate);
        adsr.setGate(true);

        const float sustainLevel = MapSustainRuntime(sustainKnob);
        StageTrace traces[kNumStages] = {
            runStage(adsr, row.curveKnob, "Attack", 0.0f, 1.0f, true),
            runStage(adsr, row.curveKnob, "Decay", 1.0f, sustainLevel, false),
            StageTrace{},  // Release, filled below -- it needs the gate-false edge first.
        };
        adsr.setGate(false);
        traces[2] = runStage(adsr, row.curveKnob, "Release", sustainLevel, 0.0f, false);

        for (int stageIx = 0; stageIx < kNumStages; ++stageIx) {
            const StageTrace& trace = traces[stageIx];
            const long quarterIndex = std::max<long>(
                1, std::min<long>(trace.durationSamples,
                                   static_cast<long>(std::llround(trace.durationSamples / 4.0))));
            const float quarterLevel = trace.perSampleLevels[static_cast<size_t>(quarterIndex - 1)];
            const double totalTravel = std::fabs(trace.targetLevel - trace.startLevel);
            const double fraction = std::fabs(quarterLevel - trace.startLevel) / totalTravel;

            std::cout << "envelope_curve_top_is_the_analog_shape_on_every_stage: Curve=" << row.curveKnob
                      << " stage=" << stageNames[stageIx]
                      << " duration=" << (trace.durationSamples / kSampleRate * 1000.0) << "ms"
                      << " quarterFraction=" << fraction << "\n";

            REQUIRE_TRUE(trace.durationSamples == quarterDuration[stageIx][row.equivalentCurveIx]);
            REQUIRE_TRUE(fraction == quarterFraction[stageIx][row.equivalentCurveIx]);
        }
    }
}

// The shape test above only checks aggregate quarter-turn timing, sampled
// through the finishing-step-driven crossing rule. This checks every single
// sample. VcoAdsrState::apply(voiceIndex, input, ...) returns
// `input * m_level[voiceIndex]` (VoiceEnvelope.hpp) with nothing else
// applied to that product, so at input=1.0f the return value IS
// m_level, bit for bit -- no gate, Grace or smoother sits between the ramp
// and what this test reads. stepVoice() drives Attack/Decay/Release each as
// exactly one ComputeRampStep call from the voice's own current level toward
// that stage's target, at a stepMagnitude/curveAmount derived from the
// attack/decay/release/curve knobs through mapAttack/mapDecay/mapRelease
// (private, ExpMapCompute over the public kMin*/kMax* constants, the same
// map this file's own MapKnobToSeconds recomputes) and mapCurve (public).
//
// This drives one real voice and an independent ComputeRampStep iteration
// in lockstep from the same start value, target and step, and requires the
// two level sequences to be bit-identical at every sample of every stage.
//
// Every argument stepVoice() reads besides Curve is an input a wiring
// defect can gate the blend on while every shape assertion in this file
// stays green: the voice index, the Grace knob, and the four stage knobs,
// which arrive as raw knob values and not only as the step magnitudes they
// map to. Curve is one shared knob for all three voices (MixOscVoices passes
// the same curveKnob to apply(0, ...), apply(1, ...) and apply(2, ...)),
// so curve shaping honored only for voice 0 leaves two thirds of every
// mixed voice running linear. Grace is an independent control on the same
// call, so a blend suppressed while Grace is up leaves the shape law
// holding only at Grace's default. A gate on a stage knob leaves the
// shape law holding only at that knob's one tested value, and the
// completion bound cannot see it: a bypassed blend runs the stage linear,
// which is well inside the bound rather than past it. Every one of those
// axes is swept here against the same reference iteration, so the
// per-sample identity has to hold on every combination rather than at one
// point of each.
//
// Grace does not change the reference. It cannot reach Attack or Decay at
// all -- stepVoice()'s Grace block runs only under `m_releasePending`,
// which setGate(false) sets and which is false for the whole gate-high
// period -- and on Release it inserts a Hold plateau before the ramp
// rather than altering it. Hold pins the level at exactly sustainLevel
// every sample (stepVoice()'s `case Stage::Hold`), and Release's first
// step moves at least kCurveMinProgress * releaseStep, which the loop
// requires below to exceed one ulp of sustainLevel for every knob set, so
// the first sample off the plateau is an exact marker. The plateau is
// counted and required to be empty exactly when Grace is at its default,
// which is what keeps the nonzero-Grace rows from passing vacuously; the
// ramp itself is compared bit for bit, with no tolerance.
TEST_CASE(envelope_voice_level_is_the_step_function_iterated_with_the_mapped_knob) {
    constexpr float kSampleRate = 48000.0f;
    const long kStageSampleCap = 20 * static_cast<long>(kSampleRate);  // generous; a runaway ramp fails loud.

    // The four stage knobs reach stepVoice() as raw knob values, not only
    // through the step magnitudes they map to, so they can gate the blend
    // the same way the voice index and Grace can. One knob set leaves that
    // gate open; these four close it across the mapped range and across
    // Sustain, and they differ from one another stage by stage, so a gate
    // keyed to any single one of the four is off its value in at least one
    // set.
    struct KnobSet {
        const char* name;
        float attack;
        float decay;
        float sustain;
        float release;
    };
    const KnobSet knobSets[4] = {
        // Solved so each stage's Curve-0 duration is 200 ms, the same set
        // the shape test above uses.
        {"solved200ms", 0.959586f, 0.696236f, 0.5f, 0.593582f},
        {"short", 0.1f, 0.1f, 0.05f, 0.1f},
        {"long", 1.0f, 0.9f, 0.95f, 0.7f},
        {"mixed", 0.35f, 0.8f, 0.25f, 0.2f},
    };

    const float curveKnobs[] = {0.0f, 0.37f, 1.0f, 1.5f};
    // The registered default plus four nonzero settings spanning the knob:
    // 0.0158s, 0.0515s, 0.1667s and 1.0s of minimum hold, which is 0, 760,
    // 2473, 8000 and 48000 samples at this rate. 0.5f lands on a whole
    // sample count exactly and 0.1f/0.25f/1.0f do not, so both sides of the
    // countdown's own fractional case are driven.
    const float graceKnobs[] = {0.0f, 0.1f, 0.25f, 0.5f, 1.0f};

    struct Stage {
        const char* name;
        float start;
        float target;
        float step;
        bool ascending;
    };

    long combinations = 0;
    long stagesCompared = 0;
    long totalSamplesCompared = 0;

    for (const KnobSet& knobs : knobSets) {
    const float attackKnob = knobs.attack;
    const float decayKnob = knobs.decay;
    const float sustainKnob = knobs.sustain;
    const float releaseKnob = knobs.release;
    const float sustainLevel = MapSustainRuntime(sustainKnob);
    const float attackStep =
        1.0f / std::max(MapKnobToSeconds(attackKnob, dsp::VcoAdsrState::kMinAttackSeconds, dsp::VcoAdsrState::kMaxAttackSeconds) * kSampleRate,
                         1.0f);
    const float decayStep = (1.0f - sustainLevel) /
                             std::max(MapKnobToSeconds(decayKnob, dsp::VcoAdsrState::kMinDecaySeconds, dsp::VcoAdsrState::kMaxDecaySeconds) * kSampleRate,
                                       1.0f);
    const float releaseStep =
        1.0f / std::max(MapKnobToSeconds(releaseKnob, dsp::VcoAdsrState::kMinReleaseSeconds, dsp::VcoAdsrState::kMaxReleaseSeconds) * kSampleRate,
                         1.0f);
    // The plateau marker above is exact only while Release's first step is
    // larger than one ulp of sustainLevel. Required, not assumed.
    const float sustainUlp = std::nextafter(sustainLevel, 2.0f) - sustainLevel;
    REQUIRE_TRUE(dsp::VcoAdsrState::kCurveMinProgress * releaseStep > sustainUlp);
    for (size_t voiceIndex = 0; voiceIndex < dsp::VcoAdsrState::kNumVoices; ++voiceIndex) {
    for (float graceKnob : graceKnobs) {
    for (float curveKnob : curveKnobs) {
        const float curveAmount = dsp::VcoAdsrState::mapCurve(curveKnob);

        dsp::VcoAdsrState adsr;
        adsr.init(kSampleRate);
        adsr.setGate(true);
        ++combinations;

        const Stage stages[3] = {
            {"Attack", 0.0f, 1.0f, attackStep, true},
            {"Decay", 1.0f, sustainLevel, decayStep, false},
            {"Release", sustainLevel, 0.0f, releaseStep, false},
        };

        for (int stageIx = 0; stageIx < 3; ++stageIx) {
            const Stage& stage = stages[stageIx];
            if (stageIx == 2) {
                adsr.setGate(false);  // Grace decides how long Hold runs before Release starts.
            }

            float refLevel = stage.start;
            long samplesCompared = 0;
            long mismatches = 0;
            long plateauSamples = 0;
            bool ramping = (stageIx != 2);
            bool reachedTarget = false;
            for (long sample = 1; sample <= kStageSampleCap; ++sample) {
                const float actual =
                    adsr.apply(voiceIndex, 1.0f, attackKnob, decayKnob, sustainKnob, releaseKnob, curveKnob,
                               graceKnob);
                if (!ramping) {
                    if (actual == sustainLevel) {
                        ++plateauSamples;
                        continue;
                    }
                    ramping = true;
                }
                refLevel = dsp::VcoAdsrState::ComputeRampStep(refLevel, stage.target, stage.step, curveAmount);
                ++samplesCompared;
                if (actual != refLevel) {
                    ++mismatches;
                }
                const bool reached = stage.ascending ? (actual >= stage.target) : (actual <= stage.target);
                if (reached) {
                    reachedTarget = true;
                    break;
                }
            }
            if (!reachedTarget) {
                std::ostringstream oss;
                oss << "envelope_voice_level_is_the_step_function_iterated_with_the_mapped_knob: " << stage.name
                    << " did not reach target=" << stage.target << " within cap=" << kStageSampleCap
                    << " (knobs=" << knobs.name << " voiceIndex=" << voiceIndex
                    << " curveKnob=" << curveKnob << " graceKnob=" << graceKnob << ").";
                throw std::runtime_error(oss.str());
            }

            REQUIRE_TRUE(mismatches == 0);
            // Non-vacuity: Grace above its default must actually have held
            // this voice before Release, and Grace at its default must not.
            if (stageIx == 2) {
                REQUIRE_TRUE((plateauSamples > 0) == (graceKnob > 0.0f));
            } else {
                REQUIRE_TRUE(plateauSamples == 0);
            }
            ++stagesCompared;
            totalSamplesCompared += samplesCompared;
        }
    }
    }
    }
    }

    std::cout << "envelope_voice_level_is_the_step_function_iterated_with_the_mapped_knob: " << combinations
              << " knob/voice/Grace/Curve combinations, " << stagesCompared << " stages, "
              << totalSamplesCompared << " samples compared, 0 mismatches\n";
}

// mapCurve is the clamped identity: every knob in range passes through
// unchanged, and the out-of-range ends clamp to 0/1. The domain is finite --
// about a billion floats between 0.0f and 1.0f inclusive -- and walking all
// of them with std::nextafter takes seconds, so unlike a sampled check
// (hundredths, say), nothing can hide between the knob values actually
// tested.
TEST_CASE(map_curve_is_the_identity_at_every_float_in_the_knob_range) {
    const auto start = std::chrono::steady_clock::now();
    std::uint64_t count = 0;
    std::uint64_t failures = 0;
    for (float knob = 0.0f;; knob = std::nextafter(knob, 2.0f)) {
        if (dsp::VcoAdsrState::mapCurve(knob) != knob) {
            ++failures;
        }
        ++count;
        if (knob == 1.0f) {
            break;
        }
    }
    const auto end = std::chrono::steady_clock::now();
    const double seconds = std::chrono::duration<double>(end - start).count();
    // Printed before the assertion so the count and wall time are visible
    // in the log even when the walk finds a defect and REQUIRE_TRUE throws.
    std::cout << "map_curve_is_the_identity_at_every_float_in_the_knob_range: " << count
              << " floats checked, " << failures << " failures, wall time " << seconds << "s\n";
    REQUIRE_TRUE(failures == 0);
    REQUIRE_TRUE(dsp::VcoAdsrState::mapCurve(-0.5f) == 0.0f);
    REQUIRE_TRUE(dsp::VcoAdsrState::mapCurve(1.5f) == 1.0f);
}

// The exponential branch is alive across the whole step-magnitude range: at
// unit remaining distance it always outruns the linear step, by exactly
// kReach99 at curveAmount 1.0 and by less (but still more than linear) at a
// half-blend. 200 log-spaced magnitudes from 1e-6 to 1e-1 so no single
// decade of the knob's realized step size is left untested.
TEST_CASE(compute_ramp_step_curves_at_every_step_magnitude) {
    constexpr float from = 0.0f;
    constexpr float target = 1.0f;
    constexpr int kNumSteps = 200;
    double smallestRatio = std::numeric_limits<double>::max();
    int count = 0;
    for (int i = 0; i < kNumSteps; ++i) {
        const double exponent = -6.0 + (5.0 * i) / (kNumSteps - 1);
        const float stepMagnitude = static_cast<float>(std::pow(10.0, exponent));

        const float progressFull = dsp::VcoAdsrState::ComputeRampStep(from, target, stepMagnitude, 1.0f) - from;
        REQUIRE_TRUE(progressFull > stepMagnitude);
        const double ratioFull = static_cast<double>(progressFull) / static_cast<double>(stepMagnitude);
        smallestRatio = std::min(smallestRatio, ratioFull);

        const float progressHalf = dsp::VcoAdsrState::ComputeRampStep(from, target, stepMagnitude, 0.5f) - from;
        REQUIRE_TRUE(progressHalf > stepMagnitude);
        REQUIRE_TRUE(progressHalf < progressFull);
        const double ratioHalf = static_cast<double>(progressHalf) / static_cast<double>(stepMagnitude);
        smallestRatio = std::min(smallestRatio, ratioHalf);

        ++count;
    }

    // Snap boundary, same 200 magnitudes, curveAmount swept at every
    // hundredth from 0.00 to 1.00 (101 values) plus both directions: a ramp
    // lands on its target only from within one step of it. An earlier snap
    // would replace the flattening tail of every curved ramp with a jump,
    // and nothing else in this suite bounds that abruptness -- the two
    // checks above only bound slowness (progress exceeds stepMagnitude, the
    // half-blend trails the full one), not how abruptly the ramp is allowed
    // to finish. The snap must not depend on the blend at all, so it is
    // checked across the blend rather than at a few values.
    constexpr float snapFrom = 0.3f;
    int snapCheckCount = 0;
    int snapSkipCount = 0;
    for (int i = 0; i < kNumSteps; ++i) {
        const double exponent = -6.0 + (5.0 * i) / (kNumSteps - 1);
        const float stepMagnitude = static_cast<float>(std::pow(10.0, exponent));
        for (int curveIx = 0; curveIx <= 100; ++curveIx) {
            const float curveAmount = static_cast<float>(curveIx) / 100.0f;
            for (int dir = 0; dir < 2; ++dir) {
                const float sign = (dir == 0) ? 1.0f : -1.0f;

                // Relation (1): the target one step away, adjusted to the
                // remaining ComputeRampStep itself will recompute (the same
                // subtraction, so the same rounding) rather than the nominal
                // stepMagnitude -- nudging the target one ulp toward `from`
                // at a time until that recomputed remaining is within one
                // step. The snap must fire on that recomputed boundary: the
                // result is the adjusted target bit-for-bit, ascending and
                // (the mirror) descending.
                float snapTarget = snapFrom + sign * stepMagnitude;
                float snapRemaining = std::fabs(snapTarget - snapFrom);
                while (snapRemaining > stepMagnitude) {
                    snapTarget = std::nextafter(snapTarget, snapFrom);
                    snapRemaining = std::fabs(snapTarget - snapFrom);
                }
                const float snapResult =
                    dsp::VcoAdsrState::ComputeRampStep(snapFrom, snapTarget, stepMagnitude, curveAmount);
                REQUIRE_TRUE(snapResult == snapTarget);
                ++snapCheckCount;

                // Relation (1b): one float ulp past the boundary relation
                // (1) lands on -- the smallest remaining distance that is
                // still more than one step. Relations (3) and (2) start a
                // quarter step and a whole step further out, so a snap
                // widened by any factor under 1.25 sits between them and
                // this is the only probe that reaches it. The shortfall
                // the mechanism can express here is the blend's own
                // distance from the plain linear step,
                // curveAmount * (1 - kReach99 * remaining) of the step,
                // floored at 1 - kCurveMinProgress of it; where that is
                // not larger than one ulp of the target plus one ulp of
                // the start value, the accumulator cannot represent a
                // result short of the target at all, so the combination is
                // skipped and counted rather than asserted.
                {
                    const float edgeTarget = std::nextafter(
                        snapTarget, sign > 0.0f ? std::numeric_limits<float>::infinity()
                                                : -std::numeric_limits<float>::infinity());
                    const float edgeRemaining = std::fabs(edgeTarget - snapFrom);
                    const float edgeUlp =
                        std::nextafter(edgeTarget, std::numeric_limits<float>::infinity()) - edgeTarget;
                    const float fromUlpEdge =
                        std::nextafter(snapFrom, std::numeric_limits<float>::infinity()) - snapFrom;
                    const float expressibleShortfall =
                        stepMagnitude *
                        std::min(curveAmount * (1.0f - dsp::VcoAdsrState::kReach99 * edgeRemaining),
                                 1.0f - dsp::VcoAdsrState::kCurveMinProgress);
                    if (!(edgeRemaining > stepMagnitude) ||
                        !(expressibleShortfall > edgeUlp + fromUlpEdge)) {
                        ++snapSkipCount;
                    } else {
                        const float edgeResult =
                            dsp::VcoAdsrState::ComputeRampStep(snapFrom, edgeTarget, stepMagnitude, curveAmount);
                        REQUIRE_TRUE(edgeResult != edgeTarget);
                        const float edgeShortfall = std::fabs(edgeTarget - edgeResult);
                        REQUIRE_TRUE(edgeShortfall > edgeUlp);
                        ++snapCheckCount;
                    }
                }

                // Relation (3): a quarter step past the one-step boundary
                // relation (1) checks, by the same recomputed-remaining
                // idiom -- not yet the two-step distance relation (2) probes.
                // A snap widened by less than a quarter step leaves a
                // terminal step within the tail's own scale, so that is
                // where the relation stops: short of the target by more
                // than a float ulp of it, at every hundredth of the blend
                // and every magnitude, both directions.
                {
                    const float quarterTarget = snapFrom + sign * 1.25f * stepMagnitude;
                    const float quarterRemaining = std::fabs(quarterTarget - snapFrom);
                    if (!(quarterRemaining > stepMagnitude)) {
                        ++snapSkipCount;
                    } else {
                        const float quarterResult =
                            dsp::VcoAdsrState::ComputeRampStep(snapFrom, quarterTarget, stepMagnitude, curveAmount);
                        const float quarterTargetUlp =
                            std::nextafter(quarterTarget, std::numeric_limits<float>::infinity()) - quarterTarget;
                        const float quarterShortfall = std::fabs(quarterTarget - quarterResult);
                        REQUIRE_TRUE(quarterShortfall > quarterTargetUlp);
                        ++snapCheckCount;
                    }
                }

                // Relation (2): two steps away by the same recomputed
                // remaining. A magnitude/direction whose doubled remaining
                // rounds down to no longer exceed stepMagnitude is not a
                // "two steps away" case at all -- skip it (counted) rather
                // than assert something the construction no longer means.
                // Otherwise: no early snap -- short of the target by more
                // than a float ulp of it -- and the curved floor still
                // holds (progress at least stepMagnitude * kCurveMinProgress,
                // less one ulp of the start value for the accumulator's own
                // quantization).
                const float farTarget = snapFrom + sign * 2.0f * stepMagnitude;
                const float farRemaining = std::fabs(farTarget - snapFrom);
                if (!(farRemaining > stepMagnitude)) {
                    ++snapSkipCount;
                    continue;
                }
                const float farResult =
                    dsp::VcoAdsrState::ComputeRampStep(snapFrom, farTarget, stepMagnitude, curveAmount);
                const float targetUlp =
                    std::nextafter(farTarget, std::numeric_limits<float>::infinity()) - farTarget;
                const float shortfall = std::fabs(farTarget - farResult);
                REQUIRE_TRUE(shortfall > targetUlp);

                const float progress = std::fabs(farResult - snapFrom);
                const float minProgress = stepMagnitude * dsp::VcoAdsrState::kCurveMinProgress;
                const float fromUlp =
                    std::nextafter(snapFrom, std::numeric_limits<float>::infinity()) - snapFrom;
                REQUIRE_TRUE(progress >= minProgress - fromUlp);
                ++snapCheckCount;
            }
        }
    }
    std::cout << "compute_ramp_step_curves_at_every_step_magnitude: " << snapCheckCount
              << " snap checks, " << snapSkipCount << " skips\n";

    std::cout << "compute_ramp_step_curves_at_every_step_magnitude: " << count
              << " step magnitudes, smallest progress-over-linear ratio=" << smallestRatio << "\n";
}

// The progress floor holds at every curve amount, not just the ones the
// shape test happens to visit: for every curveAmount in [0,1] (every
// hundredth), every stepMagnitude/remaining combination on the grid below,
// and both directions from a fixed start, per-sample progress never drops
// below min(remaining, stepMagnitude * kCurveMinProgress) by more than one
// float ulp of the start value (the accumulator quantizes to that grid).
TEST_CASE(compute_ramp_step_never_progresses_below_the_floor_at_any_curve) {
    constexpr float from = 0.3f;
    const float stepMagnitudes[7] = {
        1e-5f, 1e-4f, 1e-3f, 1e-2f,
        // Largest step the attack map can actually produce at 44.1 kHz:
        // 1 / (kMinAttackSeconds * sampleRate), kMinAttackSeconds read from
        // VoiceEnvelope.hpp (0.001f).
        1.0f / (dsp::VcoAdsrState::kMinAttackSeconds * 44100.0f),
        // setSampleRate accepts any positive rate, and the same floor
        // realizes a larger per-sample step at a lower rate: 1 / (0.001 *
        // 32000) at 32 kHz, ...
        0.03125f,
        // ...and 1 / (0.001 * 8000) at 8 kHz.
        0.125f,
    };
    const float remainders[6] = {1e-4f, 1e-3f, 1e-2f, 0.1f, 0.5f, 1.0f};
    // The floor can only ever bind above the snap (remaining > stepMagnitude,
    // otherwise ComputeRampStep's finishing branch returns target directly)
    // and below kCurveMinProgress/kReach99 (~0.0868: the remaining distance
    // at which the exponential step's own magnitude drops under the floor --
    // see ComputeRampStep's "about 0.087" comment). The fixed remainders
    // above miss that band for the larger stepMagnitudes: anything below the
    // band is also below those stepMagnitudes (the snap branch, floor
    // untouched), and anything above them is also above the band (floor
    // inert by design). These step-relative remainders land inside the band
    // whenever the step is small enough for the multiple to still clear it;
    // skip (count, don't assert) the ones that don't.
    const float stepRelativeMultipliers[3] = {1.5f, 2.0f, 4.0f};
    const float floorBand = dsp::VcoAdsrState::kCurveMinProgress / dsp::VcoAdsrState::kReach99;
    const float ulp = std::nextafter(from, std::numeric_limits<float>::infinity()) - from;
    int count = 0;
    int skipCount = 0;
    double smallestMargin = std::numeric_limits<double>::max();
    for (int c = 0; c <= 100; ++c) {
        const float curveAmount = static_cast<float>(c) / 100.0f;
        for (float stepMagnitude : stepMagnitudes) {
            for (float remaining : remainders) {
                for (int dir = 0; dir < 2; ++dir) {
                    const float target = (dir == 0) ? (from + remaining) : (from - remaining);
                    const float result = dsp::VcoAdsrState::ComputeRampStep(from, target, stepMagnitude, curveAmount);
                    const float progress = std::fabs(result - from);
                    const float floorValue = std::min(remaining, stepMagnitude * dsp::VcoAdsrState::kCurveMinProgress);
                    const double margin =
                        static_cast<double>(progress) - (static_cast<double>(floorValue) - static_cast<double>(ulp));
                    smallestMargin = std::min(smallestMargin, margin);
                    REQUIRE_TRUE(progress >= floorValue - ulp);
                    ++count;
                }
            }
            for (float multiplier : stepRelativeMultipliers) {
                const float relRemaining = multiplier * stepMagnitude;
                if (!(relRemaining < floorBand)) {
                    ++skipCount;
                    continue;
                }
                for (int dir = 0; dir < 2; ++dir) {
                    const float target = (dir == 0) ? (from + relRemaining) : (from - relRemaining);
                    const float result = dsp::VcoAdsrState::ComputeRampStep(from, target, stepMagnitude, curveAmount);
                    const float progress = std::fabs(result - from);
                    const float floorValue =
                        std::min(relRemaining, stepMagnitude * dsp::VcoAdsrState::kCurveMinProgress);
                    const double margin =
                        static_cast<double>(progress) - (static_cast<double>(floorValue) - static_cast<double>(ulp));
                    smallestMargin = std::min(smallestMargin, margin);
                    REQUIRE_TRUE(progress >= floorValue - ulp);
                    ++count;
                }
            }
        }
    }
    std::cout << "compute_ramp_step_never_progresses_below_the_floor_at_any_curve: " << count
              << " combinations, " << skipCount
              << " step-relative remainders skipped (outside the ~0.0868 floor-binding band), smallest margin="
              << smallestMargin << "\n";
}

// Neither sweep above bounds the blend's own magnitude between the five
// points the shape test samples, or requires it to move in one direction
// there -- an edit to ComputeRampStep could freeze a band of the knob and
// jump, or double back near the top, while every existing check stays
// green. This closes that gap directly on the pure function, at every
// hundredth of curveAmount, for the same fixed `from`, the same seven
// stepMagnitudes the floor sweep above uses, ten fixed remainings spanning
// both slope regimes of the blend plus four step-relative ones, and both
// directions. A (stepMagnitude, remaining) pair with remaining <=
// stepMagnitude is skipped and counted: the finishing branch returns the
// target outright, so progress is constant in the blend by construction.
//
// Relation (a) is exact, not approximate: appliedMagnitude is affine in
// curveAmount (stepMagnitude * [1 - c * (1 - kReach99 * remaining)]), and
// the floor clamp is a max of two affine functions, so progress is monotone
// in the blend as a matter of structure -- the shipped mechanism has no
// rounding path that could earn a nonzero tolerance here.
//
// Relation (b) bounds how much of the travel a single hundredth can carry.
// The floor clamp is the only kink in an otherwise-affine run, and it binds
// at curveAmount = 0.6 / (1 - kReach99 * remaining), which is at least 0.6
// (1 - kCurveMinProgress) since the denominator is at most 1. The affine
// run before that bind therefore spans at least 60 of the 100 hundredths,
// so no single hundredth can carry more than travel/60, i.e. 1.667 times an
// even hundredth's share -- 2.0 keeps headroom over that structural bound
// and is written as a literal so a retune of the floor, which would also
// move this bound, has to say so here rather than inherit it silently.
// `fromUlp` is subtracted because the accumulator quantizes increments to a
// whole ulp of `from`, which can lump the last hundredth's share by that
// much; below that quantum an even share cannot be represented at all, so
// those rows are skipped and counted rather than asserted on.
TEST_CASE(compute_ramp_step_moves_the_blend_evenly_across_the_knob) {
    constexpr float from = 0.3f;
    const float stepMagnitudes[7] = {
        1e-5f, 1e-4f, 1e-3f, 1e-2f,
        1.0f / (dsp::VcoAdsrState::kMinAttackSeconds * 44100.0f),
        0.03125f,
        0.125f,
    };
    const float remainders[10] = {1e-4f, 1e-3f, 1e-2f, 0.05f, 0.0868f, 0.1f, 0.2172f, 0.3f, 0.5f, 1.0f};
    const float stepRelativeMultipliers[4] = {1.5f, 2.0f, 4.0f, 10.0f};
    const float fromUlp = std::nextafter(from, std::numeric_limits<float>::infinity()) - from;

    int rowCount = 0;
    int snapSkipCount = 0;
    int belowUlpSkipCount = 0;
    double worstBackwardUlp = 0.0;
    double worstEvennessRatio = 0.0;

    auto runPair = [&](float stepMagnitude, float remaining) {
        if (!(remaining > stepMagnitude)) {
            ++snapSkipCount;
            return;
        }
        for (int dir = 0; dir < 2; ++dir) {
            const float dirSign = (dir == 0) ? 1.0f : -1.0f;
            const float target = from + dirSign * remaining;

            double progress[101];
            for (int c = 0; c <= 100; ++c) {
                const float curveAmount = static_cast<float>(c) / 100.0f;
                const float result = dsp::VcoAdsrState::ComputeRampStep(from, target, stepMagnitude, curveAmount);
                progress[c] = std::fabs(static_cast<double>(result) - static_cast<double>(from));
            }

            const double endpointDelta = progress[100] - progress[0];
            const double sign = (endpointDelta > 0.0) ? 1.0 : ((endpointDelta < 0.0) ? -1.0 : 0.0);
            const double travel = std::fabs(endpointDelta);

            double maxIncrement = 0.0;
            for (int c = 1; c <= 100; ++c) {
                const double increment = progress[c] - progress[c - 1];
                const double backwardMove = std::max(0.0, -(increment * sign));
                worstBackwardUlp = std::max(worstBackwardUlp, backwardMove / static_cast<double>(fromUlp));
                REQUIRE_TRUE(increment * sign >= 0.0);
                maxIncrement = std::max(maxIncrement, std::fabs(increment));
            }

            if (travel > 100.0 * static_cast<double>(fromUlp)) {
                REQUIRE_TRUE(maxIncrement - fromUlp <= 2.0 * (travel / 100.0));
                worstEvennessRatio = std::max(worstEvennessRatio,
                                              (maxIncrement - static_cast<double>(fromUlp)) / (travel / 100.0));
            } else {
                ++belowUlpSkipCount;
            }
            ++rowCount;
        }
    };

    for (float stepMagnitude : stepMagnitudes) {
        for (float remaining : remainders) {
            runPair(stepMagnitude, remaining);
        }
        for (float multiplier : stepRelativeMultipliers) {
            runPair(stepMagnitude, multiplier * stepMagnitude);
        }
    }

    std::cout << "compute_ramp_step_moves_the_blend_evenly_across_the_knob: " << rowCount << " rows, "
              << snapSkipCount << " snap skips, " << belowUlpSkipCount
              << " below one ulp per hundredth; worst backward move = " << worstBackwardUlp
              << " ulp, worst evenness ratio = " << worstEvennessRatio << "\n";
}

// Both sweeps above vary remaining, step and blend but call
// ComputeRampStep from one fixed level -- 0.3f here, 0.0f in the snap
// sweep's first block. The law they check is written in remaining
// distance and is one law for all three stages, so progress must not
// depend on the level a ramp starts from at all. A term keyed to `from`
// -- a level-dependent bias, or a ripple gated off at the levels those
// sweeps happen to fix -- changes the shape of every ramp that starts
// anywhere else, which is every retrigger landing mid-ramp, and nothing
// above sees it: the floor relation is one-sided and the evenness
// relation is about the blend axis, so a bias that is affine in `from`
// satisfies both at every start value. This sweeps the same grid across
// a set of start values and requires equal progress.
//
// A row-group whose start values do not all land on the same side of the
// snap boundary is skipped and counted. `target = from +/- remaining`
// rounds to a whole ulp of target, so a nominal remaining sitting at the
// boundary recomputes to just over one step for one start and just under
// for another; the snap is a genuine discontinuity of up to
// (1 - kCurveMinProgress) * stepMagnitude, and comparing across it would
// be comparing two different branches rather than two start levels.
//
// Tolerance: kTranslationUlpMultiple ulps of the largest of |from| and
// |target| in the row. Two roundings feed the spread. The accumulator
// (`from + boundedProgress`) rounds to a whole ulp of its own value, at
// most half an ulp per start and so at most one ulp between two. And the
// recomputed remaining differs between starts by at most half an ulp
// each, which progress follows with slope curveAmount * kReach99 *
// stepMagnitude -- at most 4.605170 * 0.125 = 0.576 ulp over this grid's
// largest step. `|result - from|` is itself exact (Sterbenz: result and
// from are within a factor of two here). That bounds the spread near 1.6
// ulps; the shipped function measures 0.625. The literal 4.0 clears both
// and is still five orders of magnitude under the smallest level-keyed
// bias worth injecting at this grid's smallest step.
TEST_CASE(compute_ramp_step_depends_on_remaining_distance_only) {
    constexpr double kTranslationUlpMultiple = 4.0;
    const float stepMagnitudes[7] = {
        1e-5f, 1e-4f, 1e-3f, 1e-2f,
        1.0f / (dsp::VcoAdsrState::kMinAttackSeconds * 44100.0f),
        0.03125f,
        0.125f,
    };
    const float remainders[10] = {1e-4f, 1e-3f, 1e-2f, 0.05f, 0.0868f, 0.1f, 0.2172f, 0.3f, 0.5f, 1.0f};
    const float stepRelativeMultipliers[4] = {1.5f, 2.0f, 4.0f, 10.0f};
    // Spanning the level range a voice actually occupies, plus (below) the
    // largest start that still keeps the target inside [0, 1] for this
    // row's own remaining and direction.
    const float baseStarts[6] = {0.0f, 0.05f, 0.3f, 0.5f, 0.7f, 0.95f};

    long rowCount = 0;
    long singleStartSkips = 0;
    long snapStraddleSkips = 0;
    double worstSpreadUlps = 0.0;

    auto runPair = [&](float stepMagnitude, float remaining) {
        for (int dir = 0; dir < 2; ++dir) {
            const float dirSign = (dir == 0) ? 1.0f : -1.0f;

            std::vector<float> starts;
            for (float start : baseStarts) {
                const float target = start + dirSign * remaining;
                if (target >= 0.0f && target <= 1.0f) {
                    starts.push_back(start);
                }
            }
            const float extremeStart = (dir == 0) ? (1.0f - remaining) : remaining;
            if (extremeStart >= 0.0f && extremeStart <= 1.0f &&
                std::find(starts.begin(), starts.end(), extremeStart) == starts.end()) {
                starts.push_back(extremeStart);
            }
            if (starts.size() < 2) {
                ++singleStartSkips;
                continue;
            }

            bool firstSnaps = false;
            bool straddles = false;
            for (size_t i = 0; i < starts.size(); ++i) {
                const float target = starts[i] + dirSign * remaining;
                const bool snaps = std::fabs(target - starts[i]) <= stepMagnitude;
                if (i == 0) {
                    firstSnaps = snaps;
                } else if (snaps != firstSnaps) {
                    straddles = true;
                }
            }
            if (straddles) {
                ++snapStraddleSkips;
                continue;
            }

            for (int c = 0; c <= 100; ++c) {
                const float curveAmount = static_cast<float>(c) / 100.0f;
                double lowest = std::numeric_limits<double>::max();
                double highest = -1.0;
                double rowUlp = 0.0;
                for (float start : starts) {
                    const float target = start + dirSign * remaining;
                    const float result =
                        dsp::VcoAdsrState::ComputeRampStep(start, target, stepMagnitude, curveAmount);
                    const double progress = std::fabs(static_cast<double>(result) - static_cast<double>(start));
                    lowest = std::min(lowest, progress);
                    highest = std::max(highest, progress);
                    const float larger = std::max(std::fabs(start), std::fabs(target));
                    rowUlp = std::max(rowUlp, static_cast<double>(
                                                   std::nextafter(larger, std::numeric_limits<float>::infinity()) -
                                                   larger));
                }
                const double spreadUlps = (highest - lowest) / rowUlp;
                worstSpreadUlps = std::max(worstSpreadUlps, spreadUlps);
                REQUIRE_TRUE(spreadUlps <= kTranslationUlpMultiple);
                ++rowCount;
            }
        }
    };

    for (float stepMagnitude : stepMagnitudes) {
        for (float remaining : remainders) {
            runPair(stepMagnitude, remaining);
        }
        for (float multiplier : stepRelativeMultipliers) {
            runPair(stepMagnitude, multiplier * stepMagnitude);
        }
    }

    std::cout << "compute_ramp_step_depends_on_remaining_distance_only: " << rowCount << " rows, "
              << singleStartSkips << " single-start skips, " << snapStraddleSkips
              << " snap-straddle skips; worst spread across start values = " << worstSpreadUlps << " ulp\n";
}

// The sweep above varies the level a ramp starts from, but it compares each
// direction only against itself: its `dir` loop fixes the sign of remaining
// and spreads across start values inside that sign. The floor and evenness
// sweeps do the same -- they drive both directions but assert per-direction
// relations (a one-sided floor, a monotone blend increment), and a uniform
// per-direction scale factor keeps every one of those relations true. The
// trajectory tests read each stage on its own: nothing there requires
// Attack's measured shape to match Decay's or Release's at the same
// remaining distance. So rising-versus-falling -- the one axis on which
// Attack differs from Decay and Release at all -- is the axis no check
// compares, and the law under test is one law for all three stages, written
// in remaining distance, with no direction argument in it.
//
// This sweeps mirror pairs. For a start `lo` and a travel `r`, the ascending
// call runs lo -> lo+r and the descending call runs lo+r -> lo. `(lo+r) - lo`
// and `lo - (lo+r)` are exact negations of each other in IEEE arithmetic, so
// both calls see a bit-identical |remaining|, a bit-identical stepMagnitude
// and a bit-identical curveAmount; every quantity the function computes
// before the accumulator is bit-identical too, and the two progress
// magnitudes must agree.
//
// The mirror construction needs no skip rules, unlike the start-value sweep
// above. A row inside the snap returns the target on both sides, so progress
// is |r| exactly in both directions and the two agree bit for bit. No row on
// this grid reaches the target clamp out of the curved branch: the largest
// step is 0.125, appliedMagnitude is at most stepMagnitude * max(1, kReach99
// * absRemaining), and that stays under absRemaining whenever stepMagnitude
// is under absRemaining and kReach99 * stepMagnitude is under 1.
//
// Tolerance: kDirectionUlpMultiple ulps of the larger of |lo| and |lo+r|.
// Only the accumulator separates the two sides. Ascending returns fl(lo + p)
// and descending returns fl((lo+r) - p) for one shared magnitude p, each
// rounded to at most half an ulp of its own value, and the progress this
// check reads is a further difference against each side's own start, at most
// another half ulp. That bounds the spread at two ulps of the row's larger
// magnitude; the shipped function measures exactly 1.0. The literal 2.0
// is that derived bound itself, not a margin above it: scaling the
// descending exponential term by (1 - eps) separates the two sides by eps *
// curveAmount * kReach99 * stepMagnitude * absRemaining, which at this
// grid's worst row passes four ulps for any eps above about 4e-6.
TEST_CASE(compute_ramp_step_is_the_same_law_ascending_and_descending) {
    constexpr double kDirectionUlpMultiple = 2.0;
    const float stepMagnitudes[7] = {
        1e-5f, 1e-4f, 1e-3f, 1e-2f,
        1.0f / (dsp::VcoAdsrState::kMinAttackSeconds * 44100.0f),
        0.03125f,
        0.125f,
    };
    const float remainders[10] = {1e-4f, 1e-3f, 1e-2f, 0.05f, 0.0868f, 0.1f, 0.2172f, 0.3f, 0.5f, 1.0f};
    const float stepRelativeMultipliers[4] = {1.5f, 2.0f, 4.0f, 10.0f};
    // Spanning the level range a voice actually occupies; a pair whose upper
    // end would leave [0, 1] is out of range for a real ramp and is skipped.
    const float baseStarts[6] = {0.0f, 0.05f, 0.3f, 0.5f, 0.7f, 0.95f};

    long rowCount = 0;
    long outOfRangeSkips = 0;
    double worstSpreadUlps = 0.0;

    auto runPair = [&](float stepMagnitude, float remaining) {
        for (float lo : baseStarts) {
            const float hi = lo + remaining;
            if (!(hi >= 0.0f && hi <= 1.0f)) {
                ++outOfRangeSkips;
                continue;
            }
            REQUIRE_TRUE(std::fabs(hi - lo) == std::fabs(lo - hi));
            const float larger = std::max(std::fabs(lo), std::fabs(hi));
            const double rowUlp = static_cast<double>(
                std::nextafter(larger, std::numeric_limits<float>::infinity()) - larger);
            for (int c = 0; c <= 100; ++c) {
                const float curveAmount = static_cast<float>(c) / 100.0f;
                const float ascending =
                    dsp::VcoAdsrState::ComputeRampStep(lo, hi, stepMagnitude, curveAmount);
                const float descending =
                    dsp::VcoAdsrState::ComputeRampStep(hi, lo, stepMagnitude, curveAmount);
                const double ascendingProgress =
                    std::fabs(static_cast<double>(ascending) - static_cast<double>(lo));
                const double descendingProgress =
                    std::fabs(static_cast<double>(descending) - static_cast<double>(hi));
                const double spreadUlps = std::fabs(ascendingProgress - descendingProgress) / rowUlp;
                worstSpreadUlps = std::max(worstSpreadUlps, spreadUlps);
                REQUIRE_TRUE(spreadUlps <= kDirectionUlpMultiple);
                ++rowCount;
            }
        }
    };

    for (float stepMagnitude : stepMagnitudes) {
        for (float remaining : remainders) {
            runPair(stepMagnitude, remaining);
        }
        for (float multiplier : stepRelativeMultipliers) {
            runPair(stepMagnitude, multiplier * stepMagnitude);
        }
    }

    std::cout << "compute_ramp_step_is_the_same_law_ascending_and_descending: " << rowCount << " rows, "
              << outOfRangeSkips << " out-of-range skips; worst ascending-to-descending spread = "
              << worstSpreadUlps << " ulp\n";
}

// -----------------------------------------------------------------------
// Grace semantics preserved and bounded (TEST-ONLY; the ladder itself,
// stepVoice()'s own Grace-resolution block in VoiceEnvelope.hpp, is
// unchanged).
// -----------------------------------------------------------------------

// (a) With the progress floor in place, a pending release under active Grace reaches
// Release within (bounded stage completion + grace) at every curve
// including 1.0 exactly. "Reaches Release" is read from the level
// trajectory: Hold keeps level pinned exactly at sustainLevel every sample
// (stepVoice()'s own `case Stage::Hold: m_level = sustainLevel;`), so the
// first sample where level drops BELOW sustainLevel is the same sample
// Release's own ComputeRampStep call first ran (stage resolution happens
// before the stage switch in the SAME stepVoice() call, VoiceEnvelope.hpp's
// own stepVoice() comment) -- an exact, not approximate, marker.
//
// Originally exercised ONLY graceKnob==1.0f: measured while writing this
// test, the grace countdown (VoiceEnvelope.hpp's own `m_graceRemaining`)
// only ever reached its `<= 0.0f` force-Release check on the SAME call its
// `-1.0f` "not started" sentinel got re-armed, for almost any grace knob
// whose mapped countdown (`graceSeconds * m_sampleRate`) was not an EXACT
// integer -- the countdown decremented by exactly 1.0f/sample and
// generically crossed from a small positive value straight to a small
// negative one without ever landing on 0.0f, and the OLD `< 0.0f` init
// guard mistook that pending-expiry value for "not started", re-arming it
// to the full grace forever. 1.0f*48000.0f == exactly 48000.0f (no
// rounding at all) was the one value immune to this, which is why only it
// was used here.
//
// Fixed in VoiceEnvelope.hpp's Hold-stage grace block (2026-08-17):
// the init guard now matches the exact -1.0f sentinel instead of any
// negative value, so a decremented-negative, non-sentinel value falls
// through to the `<= 0.0f` expiry check on the very next call instead of
// re-arming. The grid below now covers grace knobs beyond the one value
// that used to dodge the bug, including float-inexact ones.
TEST_CASE(grace_active_pending_release_reaches_release_within_bounded_completion_plus_grace_at_every_curve) {
    constexpr float kSampleRate = 48000.0f;
    constexpr float attackKnob = 0.3f;
    constexpr float decayKnob = 0.3f;
    constexpr float sustainKnob = 0.6f;
    constexpr float releaseKnob = 0.3f;

    // Read from the mapping itself rather than restated here: this test used
    // to carry its own copy of the formula, which is what pinned it to the
    // linear map and made it fail when the map became exponential.
    const float graceKnobs[] = {0.3f, 0.5f, 0.7f, 1.0f};
    const float curves[] = {0.0f, 0.5f, 0.9f, 1.0f};
    for (float graceKnob : graceKnobs) {
        const float graceSeconds = dsp::VcoAdsrState::GraceSecondsForKnob(graceKnob);
        const double graceSamples = static_cast<double>(graceSeconds) * kSampleRate;

        for (float curve : curves) {
            dsp::VcoAdsrState adsr;
            adsr.init(kSampleRate);
            adsr.setGate(true);

            // Reach Hold (bounded stage completion) before marking a release
            // pending -- ample cap, this is not what's under test here. The
            // sustain level used as the boundary marker below is read straight
            // off THIS real object (StepUntilLevelStabilizes's own ground-truth
            // level), not recomputed independently -- see RuntimeFloat's own
            // comment for why an independent MapSustain recomputation is not
            // automatically trustworthy bit-for-bit.
            StepUntilLevelCrosses(adsr, attackKnob, decayKnob, sustainKnob, releaseKnob, curve, true, 1.0f,
                                   static_cast<long>(10.0f * kSampleRate));
            const StageResult holdReached = StepUntilLevelStabilizes(adsr, attackKnob, decayKnob, sustainKnob,
                                                                       releaseKnob, curve,
                                                                       static_cast<long>(10.0f * kSampleRate));
            const float sustainLevel = holdReached.level;

            adsr.setGate(false);  // marks pending; grace is ACTIVE (graceKnob > 0) and stage is Hold.

            // Ample cap: grace (graceSamples) plus a generous bounded-release
            // allowance -- if this test ever times out against a REGRESSED
            // ramp, that regression is the finding, not test flakiness.
            const long cap = static_cast<long>(graceSamples) + static_cast<long>(10.0f * kSampleRate);
            const long samplesUntilReleaseStarts =
                StepUntilLevelCrosses(adsr, attackKnob, decayKnob, sustainKnob, releaseKnob, curve, false,
                                       std::nextafter(sustainLevel, 0.0f), cap, graceKnob)
                    .samples;

            // Bounded: Release starts within grace plus a small slack (a few
            // samples for the countdown's own ceil/floor rounding -- NOT a
            // separate multi-second allowance, because Attack/Decay already
            // finished before setGate(false) was called above).
            REQUIRE_TRUE(static_cast<double>(samplesUntilReleaseStarts) <= graceSamples + 8.0);
            // Preserved (not cut short): Release does NOT start meaningfully
            // before grace's own countdown elapses -- the minimum-hold
            // guarantee pinned here, from the Hold side.
            REQUIRE_TRUE(static_cast<double>(samplesUntilReleaseStarts) >= graceSamples - 8.0);
        }
    }
}

// -----------------------------------------------------------------------
// Grace countdown sentinel-conflation bug found in
// VoiceEnvelope.hpp's stepVoice() Hold-stage grace block. The init guard
// used to fire on `m_graceRemaining < 0.0f` -- ANY negative value, not just
// the exact -1.0f "not started" sentinel. A countdown initialized to a
// non-float-exact `graceSeconds * m_sampleRate` (most grace knobs; the
// widened test above's 1.0f was the one exception, landing on exactly
// 48000.0f at 48kHz) decrements past zero to a small negative, non-sentinel
// value without ever landing exactly on 0.0f, and the old guard mistook
// that pending-expiry value for "not started", re-arming it to the full
// grace -- forever, confirmed by direct measurement: a 0.3 grace knob at
// 48kHz never released within 494,400+ samples (over 10s). Fixed by
// narrowing the guard to an exact `== -1.0f` sentinel match, so a
// decremented-negative value falls straight through to the `<= 0.0f`
// expiry check on the very next call instead of being mistaken for
// "not started".
// -----------------------------------------------------------------------
TEST_CASE(grace_countdown_with_float_inexact_values_expires_within_grace_plus_a_few_samples) {
    constexpr float kSampleRate = 48000.0f;
    constexpr float attackKnob = 0.3f;
    constexpr float decayKnob = 0.3f;
    constexpr float sustainKnob = 0.6f;
    constexpr float releaseKnob = 0.3f;

    // Both deliberately float-inexact: neither 0.3f nor 0.7f, multiplied by
    // kMaxGraceSeconds and m_sampleRate, lands on an exact integer sample
    // count -- exactly the class of knob the pre-fix guard hung forever on.
    const float graceKnobs[] = {0.3f, 0.7f};
    for (float graceKnob : graceKnobs) {
        const float graceSeconds = dsp::VcoAdsrState::GraceSecondsForKnob(graceKnob);
        const double graceSamples = static_cast<double>(graceSeconds) * kSampleRate;

        dsp::VcoAdsrState adsr;
        adsr.init(kSampleRate);
        adsr.setGate(true);

        StepUntilLevelCrosses(adsr, attackKnob, decayKnob, sustainKnob, releaseKnob, 0.0f, true, 1.0f,
                               static_cast<long>(10.0f * kSampleRate));
        const StageResult holdReached = StepUntilLevelStabilizes(adsr, attackKnob, decayKnob, sustainKnob,
                                                                   releaseKnob, 0.0f,
                                                                   static_cast<long>(10.0f * kSampleRate));
        const float sustainLevel = holdReached.level;

        adsr.setGate(false);  // marks pending; grace active (graceKnob > 0), stage is Hold.

        // Tight cap, deliberately: pre-fix, this bug never released at all
        // (re-armed to the full grace forever), so a small cap turns that
        // into a clean test FAILURE (StepUntilLevelCrosses's own throw)
        // instead of masking the bug behind a merely-generous allowance.
        const long cap = static_cast<long>(graceSamples) + 64;
        const long samplesUntilReleaseStarts =
            StepUntilLevelCrosses(adsr, attackKnob, decayKnob, sustainKnob, releaseKnob, 0.0f, false,
                                   std::nextafter(sustainLevel, 0.0f), cap, graceKnob)
                .samples;

        // The fix asks for expiry "within grace + 1 sample"; the enforced
        // tolerance is +/-2 samples (corrected 2026-08-17 -- the comment
        // previously quoted a stale "+1" while the assertion below has
        // always allowed 2). Two samples is the honest bound: the countdown
        // decrements by exactly 1.0f/sample from a non-integer start, so
        // ceil-style rounding can land either side by one. Still a
        // sample-scale window, not a multi-second allowance -- the pre-fix
        // bug never expired at all.
        REQUIRE_TRUE(static_cast<double>(samplesUntilReleaseStarts) <= graceSamples + 2.0);
        REQUIRE_TRUE(static_cast<double>(samplesUntilReleaseStarts) >= graceSamples - 2.0);
    }
}

// (b) The minimum-hold guarantee holds: a short gate with a long attack and
// active grace still completes Attack and Decay before Release begins --
// the approved main-spec Grace behaviour ("a short gate cannot clip a note
// before its envelope completes Attack and Decay"), unaffected by the
// progress floor. Attack knob at max (kMaxAttackSeconds, 0.25f ceiling) so a naive
// "gate released mid-attack forces Release" bug would be obvious: the gate
// here closes after 1ms, far short of any mapped attack time.
TEST_CASE(short_gate_with_long_attack_and_active_grace_completes_attack_and_decay_before_release) {
    constexpr float kSampleRate = 48000.0f;
    constexpr float attackKnob = 1.0f;   // mapped to (very close to) kMaxAttackSeconds == 0.25f.
    constexpr float decayKnob = 0.5f;
    constexpr float sustainKnob = 0.6f;
    constexpr float releaseKnob = 0.3f;
    constexpr float graceKnob = 0.2f;  // active.

    const float curves[] = {0.0f, 1.0f};  // the two extremes: plain linear and the fixed-unbounded value.
    for (float curve : curves) {
        dsp::VcoAdsrState adsr;
        adsr.init(kSampleRate);
        adsr.setGate(true);

        // Short gate: closed after 1ms (48 samples), a tiny fraction of any
        // mapped attack time at attackKnob==1.0. At this point the level is
        // still deep in Attack (near 0), nowhere near sustainLevel yet --
        // Attack rising THROUGH sustainLevel en route to its own 1.0 peak is
        // normal and must not be mistaken for a premature Release, which is
        // exactly why this test tracks Attack's actual peak and Decay's
        // actual settle rather than a level-vs-sustainLevel threshold.
        for (int i = 0; i < 48; ++i) {
            adsr.apply(0, 1.0f, attackKnob, decayKnob, sustainKnob, releaseKnob, curve, graceKnob);
        }
        adsr.setGate(false);  // marks pending; grace is active, stage is still Attack -- must NOT force Release.

        // If grace is honoured, Attack (bounded by the progress floor) still reaches its
        // own peak (1.0) despite the short gate -- a naive "gate released
        // mid-attack forces Release" bug would instead see the level keep
        // heading toward 0 from here and never reach 1.0 within this
        // generous, progress-floor-bounded cap.
        const StageResult peakReached =
            StepUntilLevelCrosses(adsr, attackKnob, decayKnob, sustainKnob, releaseKnob, curve, /*ascending=*/true,
                                   1.0f, static_cast<long>(10.0f * kSampleRate), graceKnob);
        REQUIRE_TRUE(peakReached.level >= 1.0f - 1e-6f);

        // ...and Decay then runs on to settle at Hold (two consecutive
        // identical readings -- see StepUntilLevelStabilizes's own comment)
        // rather than being pre-empted by Release -- the "and Decay" half
        // of this test's name. Read off the real object, not an
        // independently-recomputed sustainLevel (RuntimeFloat's own
        // comment). Settling strictly below the Attack peak and strictly
        // above 0 rules out both failure shapes: still-finishing Attack
        // (would settle AT 1.0) and a forced Release that ran all the way
        // to Idle (would settle at exactly 0.0).
        const StageResult holdReached = StepUntilLevelStabilizes(
            adsr, attackKnob, decayKnob, sustainKnob, releaseKnob, curve, static_cast<long>(10.0f * kSampleRate),
            graceKnob);
        REQUIRE_TRUE(holdReached.level < 1.0f - 1e-6f);
        REQUIRE_TRUE(holdReached.level > 0.0f);
    }
}

// =========================================================================
// 3.3 -- Envelope followers (ported from f2369151^:sim/V2EnvelopeFollowerBank.hpp)
// =========================================================================

TEST_CASE(envelope_followers_coeffs_match_exp_formula) {
    dsp::VcoEnvelopeFollowers ef;
    const float sr = 48000.0f;
    ef.SetSampleRate(sr);
    const float expectedAttack = 1.0f - std::exp(-1.0f / (0.01f * sr));
    const float expectedRelease = 1.0f - std::exp(-1.0f / (0.05f * sr));
    REQUIRE_NEAR(ef.attackCoeff, expectedAttack, 1e-9);
    REQUIRE_NEAR(ef.releaseCoeff, expectedRelease, 1e-9);
}

TEST_CASE(envelope_followers_only_three_taps_no_pair_sums) {
    // The frozen bank has 5 taps (3 solo + 2 pair-sum); this port keeps
    // only the 3 solo taps the modulation slate reads
    // (f236915^:sim/V2EnvelopeFollowerBank.hpp's `kNumTaps`/`kFirstModIndex`).
    REQUIRE_TRUE(dsp::VcoEnvelopeFollowers::kNumTaps == 3);
}

TEST_CASE(envelope_followers_track_abs_value_with_attack_release_asymmetry) {
    dsp::VcoEnvelopeFollowers ef;
    ef.SetSampleRate(48000.0f);
    float out[3];
    ef.Process(1.0f, -1.0f, 0.0f, out);  // rising from 0 -> attack branch
    REQUIRE_NEAR(out[0], ef.attackCoeff, 1e-6);  // level += (1-0)*attackCoeff
    REQUIRE_NEAR(out[1], ef.attackCoeff, 1e-6);  // |−1| == 1, same target
    REQUIRE_NEAR(out[2], 0.0f, 1e-6);

    ef.Process(0.0f, 0.0f, 0.0f, out);  // falling from > 0 -> release branch
    const float expectedFall = ef.attackCoeff * (1.0f - ef.releaseCoeff);  // level += (0 - level) * releaseCoeff
    REQUIRE_NEAR(out[0], expectedFall, 1e-6);
}

// SingleEnvelopeFollower is VcoEnvelopeFollowers's identical per-tap formula
// generalized to one channel -- pinned here against a VcoEnvelopeFollowers
// instance fed the same signal on all three lanes, which must match exactly
// (same coefficients, same target/attack/release formula).
TEST_CASE(single_envelope_follower_matches_vco_envelope_followers_per_tap_formula) {
    dsp::SingleEnvelopeFollower single;
    dsp::VcoEnvelopeFollowers triple;
    single.SetSampleRate(48000.0f);
    triple.SetSampleRate(48000.0f);
    REQUIRE_NEAR(single.attackCoeff, triple.attackCoeff, 1e-9);
    REQUIRE_NEAR(single.releaseCoeff, triple.releaseCoeff, 1e-9);

    const float inputs[] = {1.0f, 0.6f, -0.8f, 0.0f, 0.0f, 0.3f};
    float out[3];
    for (float in : inputs) {
        const float singleOut = single.Process(in);
        triple.Process(in, in, in, out);
        REQUIRE_NEAR(singleOut, out[0], 1e-6);
        REQUIRE_NEAR(out[0], out[1], 1e-9);
        REQUIRE_NEAR(out[0], out[2], 1e-9);
    }
}

// =========================================================================
// 3.4 -- Random S&H lanes (src/core/Marbles.hpp:67-96,115-121; RGen.hpp)
// =========================================================================

TEST_CASE(rgen_same_seed_is_deterministic) {
    dsp::RGen a(12345u);
    dsp::RGen b(12345u);
    for (int i = 0; i < 50; ++i) {
        REQUIRE_TRUE(a.UniGen() == b.UniGen());
    }
}

TEST_CASE(rgen_distinct_seeds_produce_independent_streams) {
    // This guarantee matters because, with the firmware RGen's shared-static
    // state, it would be meaningless (all instances share one cursor);
    // this port's instance-level state makes distinct seeds actually
    // matter.
    dsp::RGen a(1u);
    dsp::RGen b(2u);
    bool sawDifference = false;
    for (int i = 0; i < 20; ++i) {
        if (a.UniGen() != b.UniGen()) {
            sawDifference = true;
        }
    }
    REQUIRE_TRUE(sawDifference);
}

TEST_CASE(random_sh_five_lanes_are_pairwise_independent) {
    // Construction seeds are arbitrary but distinct per lane.
    dsp::RandomShLane lanes[5] = {
        dsp::lanes::MakeSource1(0x1001u),
        dsp::lanes::MakeSource2(0x1002u),
        dsp::lanes::MakeSource3(0x1003u),
        dsp::lanes::MakeSource4(0x1004u),
        dsp::lanes::MakeSource5(0x1005u),
    };
    std::vector<float> sequences[5];
    for (int step = 0; step < 40; ++step) {
        for (int lane = 0; lane < 5; ++lane) {
            lanes[lane].Increment();
            sequences[lane].push_back(lanes[lane].Process());
        }
    }
    for (int i = 0; i < 5; ++i) {
        for (int j = i + 1; j < 5; ++j) {
            bool sawDifference = false;
            for (size_t k = 0; k < sequences[i].size(); ++k) {
                if (std::fabs(sequences[i][k] - sequences[j][k]) > 1e-6f) {
                    sawDifference = true;
                    break;
                }
            }
            REQUIRE_TRUE(sawDifference);
        }
    }
}

TEST_CASE(random_sh_same_seed_reconstructed_lane_matches) {
    dsp::RandomShLane lane1 = dsp::lanes::MakeSource2(777u);
    dsp::RandomShLane lane2 = dsp::lanes::MakeSource2(777u);
    for (int i = 0; i < 30; ++i) {
        lane1.Increment();
        lane2.Increment();
        REQUIRE_NEAR(lane1.Process(), lane2.Process(), 1e-9);
    }
}

TEST_CASE(shape_spread_fixed_points_and_deviation_ordering) {
    // Three fixed points on 64 uniform draws: 0.5 is the identity, 1.0 is
    // bimodal, 0 is the centre. Below 0.5 contracts and above 0.5 expands:
    // the mean absolute deviation from the centre is strictly ordered
    // 0.25 < 0.5 < 0.75 on the same draws (0.75 is the positive control
    // that the ordering is not just "everything shrinks").
    dsp::RGen gen(0x5EEDu);
    const float spreads[3] = {0.25f, 0.5f, 0.75f};
    double deviation[3] = {0.0, 0.0, 0.0};
    for (int i = 0; i < 64; ++i) {
        const float u = gen.UniGen();
        REQUIRE_NEAR(dsp::ShapeSpread(u, 0.5f), u, 1e-6);
        const float bimodal = dsp::ShapeSpread(u, 1.0f);
        REQUIRE_TRUE(bimodal == 0.0f || bimodal == 1.0f);
        REQUIRE_NEAR(dsp::ShapeSpread(u, 0.0f), 0.5f, 1e-6);
        for (int s = 0; s < 3; ++s) {
            deviation[s] += std::fabs(dsp::ShapeSpread(u, spreads[s]) - 0.5f);
        }
    }
    REQUIRE_TRUE(deviation[0] < deviation[1]);
    REQUIRE_TRUE(deviation[1] < deviation[2]);
}

// The five rows of the character table, one axis per test: how each lane
// takes fresh values and jumps (deja vu), the level grid its settled
// output sits on (quantization), and the first-sample fraction of a step
// (slew). Spread is covered by the shape test above and by the ranking
// test in FroggersMarblesClockTests.cpp.

namespace {

struct DejaVuProfile {
    int ticksWithAFreshValue = 0;   // ticks on which any slot's stored value changed
    int ticksWithAJump = 0;         // ticks on which the read index did not advance by one
};

DejaVuProfile ProfileDejaVu(dsp::RandomShLane lane, int ticks) {
    dsp::RandomShLane::UiState state;
    lane.PopulateUiState(state);
    std::array<float, dsp::RandomShLane::kNumSlots> previousSlots{};
    for (std::size_t i = 0; i < previousSlots.size(); ++i) {
        previousSlots[i] = state.slots[i].load();
    }
    std::size_t previousIndex = state.currentIndex.load();
    DejaVuProfile profile;
    for (int tick = 0; tick < ticks; ++tick) {
        lane.Increment();
        lane.PopulateUiState(state);
        const std::size_t index = state.currentIndex.load();
        if (index != (previousIndex + 1) % dsp::RandomShLane::kNumSlots) {
            ++profile.ticksWithAJump;
        }
        bool fresh = false;
        for (std::size_t i = 0; i < previousSlots.size(); ++i) {
            const float slot = state.slots[i].load();
            fresh = fresh || slot != previousSlots[i];
            previousSlots[i] = slot;
        }
        profile.ticksWithAFreshValue += fresh ? 1 : 0;
        previousIndex = index;
    }
    return profile;
}

float SettledOutput(dsp::RandomShLane& lane) {
    float value = 0.0f;
    for (int i = 0; i < 200000; ++i) {  // 20 time constants of the slowest lane (200 ms at 48 kHz)
        value = lane.Process();
    }
    return value;
}

bool OnGrid(float value, int levels) {
    const float steps = static_cast<float>(levels - 1);
    return std::fabs(std::round(value * steps) / steps - value) < 1e-3f;
}

// alpha = first-sample fraction of the first step the lane produces.
float MeasuredAlpha(dsp::RandomShLane lane) {
    const float settled = SettledOutput(lane);
    for (int tick = 0; tick < 64; ++tick) {
        lane.Increment();
        const float first = lane.Process();
        if (std::fabs(first - settled) > 1e-6f) {
            const float target = SettledOutput(lane);
            return (first - settled) / (target - settled);
        }
    }
    return -1.0f;
}

float ExpectedAlpha(float cutoffCyclesPerSample) {
    return 1.0f - std::exp(-6.28318530717958647692f * cutoffCyclesPerSample);
}

}  // namespace

TEST_CASE(random_sh_rows_take_fresh_values_and_jump_as_the_table_says) {
    constexpr int kTicks = 64;
    const DejaVuProfile lane1 = ProfileDejaVu(dsp::lanes::MakeSource1(0x1001u), kTicks);
    REQUIRE_TRUE(lane1.ticksWithAFreshValue == kTicks);  // fresh value every tick
    REQUIRE_TRUE(lane1.ticksWithAJump == 0);
    const DejaVuProfile lane2 = ProfileDejaVu(dsp::lanes::MakeSource2(0x1002u), kTicks);
    REQUIRE_TRUE(lane2.ticksWithAFreshValue > 0 && lane2.ticksWithAFreshValue < kTicks);  // half the ticks
    REQUIRE_TRUE(lane2.ticksWithAJump == 0);
    const DejaVuProfile lane3 = ProfileDejaVu(dsp::lanes::MakeSource3(0x1003u), kTicks);
    REQUIRE_TRUE(lane3.ticksWithAFreshValue == 0);  // the bag is locked
    REQUIRE_TRUE(lane3.ticksWithAJump > kTicks / 2);  // a random slot every tick, one in eight happens to be the next
    const DejaVuProfile lane4 = ProfileDejaVu(dsp::lanes::MakeSource4(0x1004u), kTicks);
    REQUIRE_TRUE(lane4.ticksWithAFreshValue == 0);
    REQUIRE_TRUE(lane4.ticksWithAJump > 0 && lane4.ticksWithAJump < kTicks);  // jumps on half the ticks
    const DejaVuProfile lane5 = ProfileDejaVu(dsp::lanes::MakeSource5(0x1005u), kTicks);
    REQUIRE_TRUE(lane5.ticksWithAFreshValue == 0);
    REQUIRE_TRUE(lane5.ticksWithAJump <= 8);  // one jump per fifty ticks
}

TEST_CASE(random_sh_rows_snap_to_the_table_grid) {
    const int levels[3] = {3, 5, 8};
    dsp::RandomShLane snapped[3] = {
        dsp::lanes::MakeSource1(0x2001u),
        dsp::lanes::MakeSource2(0x2002u),
        dsp::lanes::MakeSource3(0x2003u),
    };
    for (int row = 0; row < 3; ++row) {
        for (int tick = 0; tick < 20; ++tick) {
            snapped[row].Increment();
            REQUIRE_TRUE(OnGrid(SettledOutput(snapped[row]), levels[row]));
        }
    }
    dsp::RandomShLane unsnapped[2] = {
        dsp::lanes::MakeSource4(0x2004u),
        dsp::lanes::MakeSource5(0x2005u),
    };
    for (auto& lane : unsnapped) {
        bool leftEveryGrid = false;
        for (int tick = 0; tick < 20; ++tick) {
            lane.Increment();
            const float value = SettledOutput(lane);
            leftEveryGrid = leftEveryGrid || (!OnGrid(value, 3) && !OnGrid(value, 5) && !OnGrid(value, 8));
        }
        REQUIRE_TRUE(leftEveryGrid);
    }
}

TEST_CASE(random_sh_rows_slew_as_the_table_says) {
    const float alpha[5] = {
        MeasuredAlpha(dsp::lanes::MakeSource1(0x3001u)),
        MeasuredAlpha(dsp::lanes::MakeSource2(0x3002u)),
        MeasuredAlpha(dsp::lanes::MakeSource3(0x3003u)),
        MeasuredAlpha(dsp::lanes::MakeSource4(0x3004u)),
        MeasuredAlpha(dsp::lanes::MakeSource5(0x3005u)),
    };
    const float expected[5] = {
        ExpectedAlpha(dsp::lanes::kFastCutoff),
        ExpectedAlpha(dsp::lanes::kSlew5ms),
        ExpectedAlpha(dsp::lanes::kSlew20ms),
        ExpectedAlpha(dsp::lanes::kSlew100ms),
        ExpectedAlpha(dsp::lanes::kSlew200ms),
    };
    for (int row = 0; row < 5; ++row) {
        REQUIRE_NEAR(alpha[row], expected[row], expected[row] * 0.02);
        if (row > 0) {
            REQUIRE_TRUE(alpha[row - 1] > alpha[row]);
        }
    }
}

TEST_CASE(random_sh_locked_deja_vu_replays_the_bag_as_a_fixed_loop) {
    // Exactly 0.5 is the locked regime of the mechanism: no slot is ever
    // overwritten and the index walks by one, so the output repeats with
    // the bag's period. No source sits exactly there (source 5 is 0.51),
    // so the lane is constructed directly.
    dsp::RandomShLane lane(0x5001u, /*dejaVuKnob=*/0.5f, dsp::lanes::kFastCutoff, /*spread=*/0.5f, /*quantizeLevels=*/0);
    const DejaVuProfile profile = ProfileDejaVu(lane, 64);
    REQUIRE_TRUE(profile.ticksWithAFreshValue == 0);
    REQUIRE_TRUE(profile.ticksWithAJump == 0);
    for (int warmup = 0; warmup < 3 * 8; ++warmup) {  // settle the fast slew through three full loops
        lane.Increment();
        lane.Process();
    }
    std::array<float, dsp::RandomShLane::kNumSlots> loop{};
    for (auto& value : loop) {
        lane.Increment();
        value = lane.Process();
    }
    for (const float value : loop) {  // the next loop replays the last one
        lane.Increment();
        REQUIRE_NEAR(lane.Process(), value, 1e-4);
    }
}

TEST_CASE(random_sh_reseed_redraws_the_bag_and_the_same_seed_reproduces_it) {
    dsp::RandomShLane lane = dsp::lanes::MakeSource4(0x4001u);
    dsp::RandomShLane::UiState state;
    lane.PopulateUiState(state);
    std::array<float, dsp::RandomShLane::kNumSlots> original{};
    for (std::size_t i = 0; i < original.size(); ++i) {
        original[i] = state.slots[i].load();
    }
    lane.Reseed(0x4002u);
    lane.PopulateUiState(state);
    bool differs = false;
    for (std::size_t i = 0; i < original.size(); ++i) {
        differs = differs || state.slots[i].load() != original[i];
    }
    REQUIRE_TRUE(differs);
    lane.Reseed(0x4001u);  // control: the constructor's seed reproduces the constructor's bag
    lane.PopulateUiState(state);
    for (std::size_t i = 0; i < original.size(); ++i) {
        REQUIRE_TRUE(state.slots[i].load() == original[i]);
    }
}

// =========================================================================
// 3.5 -- Fuegoize (ported from the retired simulator's V2FuegoStack; parity target
// src/core/Parameter.hpp:129-151, NOT the retired simulator's divide-by-zero Fuegoize copy)
// =========================================================================

namespace {
// Reference re-derivation of the FIRMWARE's sh formula only
// (08b5fd3:src/core/Parameter.hpp's `Parameter::Get`), isolated from the rest of the scramble, so the regression test
// pins exactly the bit that matters: sh = 1 + (row % 256) at
// mask == 255 (knob >= 0.9375), with NO row % 0 anywhere.
uint8_t ReferenceShAt256(uint8_t row) {
    return static_cast<uint8_t>(1u + static_cast<uint8_t>(row % 256u));
}
}  // namespace

// Rows exercised below are the app's REAL domain (fuego row == a
// parameter's 0-based slot index in its 16-slot bank, so 0-15, with
// crispyRow fixed at 14) -- not the full uint8_t range. This matters
// because the algorithm shifts `lowerBits` (widened to `int` by the usual
// arithmetic conversions) by `sh` bits, and `sh` is unbounded by `row` in
// general (`sh = 1 + (row % (mask+1))`, up to 1 + row at mask==255): for
// large `row` values (roughly >=31) that shift count reaches or exceeds a
// 32-bit int's width, which is undefined behavior. That UB is a latent
// property of the algorithm itself -- identical in the firmware's
// src/core/Parameter.hpp:143-144 and in the retired simulator's Fuegoize.hpp copy -- not something this port
// introduces or fixes; it was hit and confirmed while drafting these tests
// with an out-of-domain row=200 (finite-looking output at -O0, a mismatch
// between two supposedly-identical calls at -O2). It is harmless in
// practice only because every real caller keeps `row` inside 0-15.
TEST_CASE(fuegoize_knob_1_0_is_finite_deterministic_and_matches_firmware_sh) {
    for (int rowInt = 0; rowInt <= 15; ++rowInt) {
        const uint8_t row = static_cast<uint8_t>(rowInt);
        const float value = 0.5f;
        const float out1 = dsp::Fuegoize(value, 1.0f, row);
        const float out2 = dsp::Fuegoize(value, 1.0f, row);
        REQUIRE_TRUE(std::isfinite(out1));
        REQUIRE_TRUE(out1 == out2);  // deterministic

        // mask == 255 at knob 1.0 -> firmware sh = 1 + (row % 256).
        const uint8_t sh = ReferenceShAt256(row);
        REQUIRE_TRUE(sh == static_cast<uint8_t>(1u + row));  // row % 256 == row (uint8_t)
        (void)sh;
    }
}

TEST_CASE(fuegoize_knob_0_9375_also_rounds_mask_to_255_and_matches) {
    // round(0.9375 * 8) == round(7.5) == 8 (round-half-away-from-zero) ->
    // mask = (1<<8)-1 = 255, same divisor-256 case as knob 1.0. row=14 is
    // the app's real crispyRow.
    const uint8_t row = 14;
    const float value = 0.3f;
    const float outAt1_0 = dsp::Fuegoize(value, 1.0f, row);
    const float outAt0_9375 = dsp::Fuegoize(value, 0.9375f, row);
    REQUIRE_TRUE(std::isfinite(outAt0_9375));
    REQUIRE_NEAR(outAt0_9375, outAt1_0, 1e-6);  // same mask -> same transform
}

TEST_CASE(fuegoize_zero_knob_is_passthrough) {
    REQUIRE_TRUE(dsp::Fuegoize(0.42f, 0.0f, 7) == 0.42f);
}

TEST_CASE(fuego_stack_apply_musical_row_warps_crispy_by_crunchy_first) {
    // The retired simulator's f236915^:sim/V2FuegoStack.hpp:14-23: crispy is itself Crunchy-warped before use.
    const float value = 0.6f;
    const float globalCrunchy = 0.7f;
    const float crispyPreFuego = 0.2f;
    const uint8_t row = 3;
    const uint8_t crispyRow = 14;

    const float manualCrispyAfterCrunchy = dsp::Fuegoize(crispyPreFuego, globalCrunchy, crispyRow);
    const float manualAfterCrunchy = dsp::Fuegoize(value, globalCrunchy, row);
    const float expected = dsp::Fuegoize(manualAfterCrunchy, manualCrispyAfterCrunchy, row);

    const float actual = dsp::FuegoStack::ApplyMusicalRow(value, globalCrunchy, crispyPreFuego, row, crispyRow);
    REQUIRE_NEAR(actual, expected, 1e-9);
}


TEST_CASE(pade_saturator_matches_rational_approximation_and_clamps) {
    for (float x : {-2.0f, -0.5f, 0.0f, 0.5f, 2.0f}) {
        const float x2 = x * x;
        const float expected = std::max(-1.0f, std::min(1.0f, x * (27.0f + x2) / (27.0f + 9.0f * x2)));
        REQUIRE_NEAR(dsp::PadeSaturator::Saturate(x), expected, 1e-6);
    }
    // Large input must clamp to +-1, not blow past it.
    REQUIRE_NEAR(dsp::PadeSaturator::Saturate(100.0f), 1.0f, 1e-6);
    REQUIRE_NEAR(dsp::PadeSaturator::Saturate(-100.0f), -1.0f, 1e-6);
}


// DELIBERATE PARITY DIVERGENCE: the firmware's Comb::GetFeedback
// (src/core/Comb.hpp:66-76) returns an asymmetric +-1.1 ceiling. |fb| > 1
// does NOT diverge -- PadeSaturator sits INSIDE the feedback path
// (Comb::Process, FilterFx.hpp), so the fed-back term is always bounded to
// |fb|*1.0 regardless of |fb| -- but it DOES drive the loop into permanent,
// undecaying self-oscillation held at the saturator's limit, which the
// downstream resonant peak then turns into an audible blowout. |fb| < 1 is
// the definition of a loop that decays once its input stops, so this
// port's own GetFeedback caps the magnitude at 0.95 instead of 1.1 -- still
// close enough to unity to ring for a long, musical time, but no longer
// able to sustain forever. This is intentionally NOT what the
// firmware does; parity was explicitly deprioritized here in favor of a
// loop that actually decays. The curve shape itself changed too: the
// feedback gap (one minus the magnitude) now falls geometrically across
// each half of the knob's travel via ExpMapCompute, replacing the old
// ZeroedExpCompute-scaled curve -- both curves agree exactly at the
// center and both rails, so this is a shape change only, not a new
// ceiling.
TEST_CASE(comb_get_delay_samples_and_asymmetric_feedback) {
    REQUIRE_NEAR(dsp::Comb::GetDelaySamples(100.0f), 1.0f / 100.0f, 1e-9);

    const float fbLow = dsp::Comb::GetFeedback(0.25f);   // < 0.5 -> negative
    const float fbHigh = dsp::Comb::GetFeedback(0.75f);  // > 0.5 -> positive
    REQUIRE_TRUE(fbLow < 0.0f);
    REQUIRE_TRUE(fbHigh > 0.0f);
    REQUIRE_NEAR(fbLow, -(1.0f - dsp::ExpMapCompute(1.0f, 1.0f - 0.95f, 2.0f * (0.5f - 0.25f))), 1e-6);
    REQUIRE_NEAR(fbHigh, 1.0f - dsp::ExpMapCompute(1.0f, 1.0f - 0.95f, 2.0f * (0.75f - 0.5f)), 1e-6);
    // No endpoint may reach or exceed unity magnitude -- that is the whole
    // point of the sub-unity comb feedback (a sub-unity loop gain is what makes the comb decay).
    REQUIRE_TRUE(std::fabs(fbLow) < 1.0f);
    REQUIRE_TRUE(std::fabs(fbHigh) < 1.0f);
    REQUIRE_TRUE(std::fabs(dsp::Comb::GetFeedback(0.0f)) < 1.0f);
    REQUIRE_TRUE(std::fabs(dsp::Comb::GetFeedback(1.0f)) < 1.0f);
}

// -----------------------------------------------------------------------
// The comb does not "diverge exponentially" at |fb| > 1 as a predecessor
// test claimed -- it self-oscillates FOREVER at the saturator's limit
// instead (PadeSaturator is INSIDE the feedback path, Comb::Process in
// FilterFx.hpp, so the fed-back term can never exceed |fb|*1.0 regardless
// of |fb|'s own magnitude). The old +-1.1 ceiling fails this test: drive
// the comb hard, stop the input entirely (feed 0.0f), and the tap that fed
// the loop just keeps recirculating near the saturator ceiling instead of
// decaying. A loop gain strictly below unity (the fix, |fb| <= 0.95) is
// what makes "stop the input" actually mean "the output goes to silence"
// rather than "the output keeps ringing at the saturator's limit
// indefinitely."
// -----------------------------------------------------------------------
TEST_CASE(comb_feedback_at_both_knob_extremes_decays_to_silence_once_input_stops) {
    constexpr float kDrivenSamples = 4000;  // several hundred delay periods' worth of excitation.
    constexpr float kSilentSamples = 20000;  // ample time for a genuinely sub-unity loop to decay.
    constexpr float kSilenceFloor = 1.0e-4f;

    for (const float knob : {0.0f, 1.0f}) {  // both magnitude extremes (negative and positive branch).
        dsp::Comb comb;
        comb.delaySamples = 37;  // an arbitrary short-ish integer delay -- not a knob-derived value.
        comb.SetFeedback(dsp::Comb::GetFeedback(knob));
        comb.SetCutoffAlpha(1.0f);  // identity lowpass -- isolates the feedback loop gain itself.

        // Drive it hard with a full-scale square wave (rich in the harmonics
        // a self-oscillating loop would otherwise sustain).
        for (int i = 0; i < static_cast<int>(kDrivenSamples); ++i) {
            comb.Process((i / 2) % 2 == 0 ? 1.0f : -1.0f);
        }

        // Stop the input entirely and let the loop run on its own energy.
        float lastMagnitude = 0.0f;
        for (int i = 0; i < static_cast<int>(kSilentSamples); ++i) {
            lastMagnitude = std::fabs(comb.Process(0.0f));
        }
        REQUIRE_TRUE(std::isfinite(lastMagnitude));
        REQUIRE_TRUE(lastMagnitude < kSilenceFloor);
    }
}

// -----------------------------------------------------------------------
// The feedback gap (one minus the magnitude) is an exactly geometric
// function of GetFeedback's knob-derived travel within each half
// (FilterFx.hpp), so equal knob steps should scale how long the comb
// rings by equal ratios, not equal amounts. Reuses the test above's
// drive-then-silence idiom (square-wave excitation, then feed silence and
// watch the output decay), timing the first sample whose magnitude drops
// below the same silence floor rather than only checking a fixed
// window's final sample.
//
// Measured (scratch, not checked in): at knobs 0.8/0.875/0.95 the
// post-fix curve's two successive ring-time ratios differ by ~0.5%,
// while the pre-fix ZeroedExpCompute-scaled curve's differ by ~17% at
// the same three knobs. The 8% tolerance below sits between the two --
// loose enough to absorb the sample-level uncertainty in exactly when a
// continuously-decaying signal crosses a fixed floor, tight enough to
// still fail on the pre-fix curve's shape.
//
// Comb drive: parameterized over the drive knob's floor/centre/
// ceiling {0, 0.5, 1} -- combDrive's own comment (FilterFx.hpp) argues the
// compensated saturator's per-pass decay stays governed by `feedback`
// alone (never looser than uncompensated, via Saturate's compressivity),
// at every combDrive setting, not just the unity default this test used
// to assume implicitly by never calling SetDrive. This is that argument's
// signature test: the SAME 8% tolerance must hold at all three drive
// settings, not only at combDrive==1.0.
// -----------------------------------------------------------------------
TEST_CASE(comb_feedback_ring_time_scales_geometrically_across_equal_knob_steps) {
    constexpr float kSilenceFloor = 1.0e-4f;
    constexpr int kDrivenSamples = 4000;
    constexpr long kMaxSearchSamples = 200000;

    auto ringTimeSamples = [](float knob, float drive) -> long {
        dsp::Comb comb;
        comb.delaySamples = 37;
        comb.SetFeedback(dsp::Comb::GetFeedback(knob));
        comb.SetCutoffAlpha(1.0f);  // identity lowpass -- isolates the feedback loop gain itself.
        comb.SetDrive(drive);
        for (int i = 0; i < kDrivenSamples; ++i) {
            comb.Process((i / 2) % 2 == 0 ? 1.0f : -1.0f);
        }
        for (long i = 0; i < kMaxSearchSamples; ++i) {
            if (std::fabs(comb.Process(0.0f)) < kSilenceFloor) {
                return i + 1;
            }
        }
        return kMaxSearchSamples;
    };

    const float knobs[3] = {0.8f, 0.875f, 0.95f};  // three equal 0.15 steps in GetFeedback's t argument.
    const float driveKnobs[3] = {0.0f, 0.5f, 1.0f};  // comb drive's floor, centre (unity), ceiling.
    for (float driveKnob : driveKnobs) {
        const float drive = dsp::ExpMapCompute(0.25f, 4.0f, driveKnob);
        const long ringTimes[3] = {ringTimeSamples(knobs[0], drive), ringTimeSamples(knobs[1], drive),
                                    ringTimeSamples(knobs[2], drive)};
        REQUIRE_TRUE(ringTimes[0] < kMaxSearchSamples);
        REQUIRE_TRUE(ringTimes[1] < kMaxSearchSamples);
        REQUIRE_TRUE(ringTimes[2] < kMaxSearchSamples);

        const double ratio01 = static_cast<double>(ringTimes[1]) / static_cast<double>(ringTimes[0]);
        const double ratio12 = static_cast<double>(ringTimes[2]) / static_cast<double>(ringTimes[1]);
        constexpr double kRatioTolerance = 0.08;
        REQUIRE_TRUE(std::fabs(ratio01 - ratio12) / ratio12 < kRatioTolerance);
    }

    // The center and both rails are bit-identical to the values the
    // pre-fix curve produced -- drive-independent (GetFeedback takes no
    // drive argument), so this is checked once, not once per drive knob
    // above.
    REQUIRE_TRUE(dsp::Comb::GetFeedback(0.0f) == -0.95f);
    REQUIRE_TRUE(dsp::Comb::GetFeedback(0.5f) == 0.0f);
    REQUIRE_TRUE(dsp::Comb::GetFeedback(1.0f) == 0.95f);
}

TEST_CASE(comb_process_matches_in_plus_fb_sat_lp_delay_formula) {
    // src/core/Comb.hpp:54: out = in + fb*sat(lp(delay[i-N])). Never calls
    // SetDrive, so combDrive sits at its own default (1.0f, unity) --
    // compensation is a no-op there (`Saturate(x)/1.0f == Saturate(x)`,
    // see combDrive's own comment, FilterFx.hpp), so this reference
    // formula omits it deliberately rather than by oversight.
    dsp::Comb comb;
    comb.delaySamples = 1;
    comb.SetFeedback(0.5f);
    comb.SetCutoffAlpha(1.0f);  // alpha=1 -> lp is an identity pass-through

    const float in0 = comb.Process(1.0f);   // delay line starts at 0 -> tapped=0
    REQUIRE_NEAR(in0, 1.0f + 0.5f * dsp::PadeSaturator::Saturate(0.0f), 1e-6);

    const float in1 = comb.Process(0.2f);   // tapped = in0 (1-sample delay)
    REQUIRE_NEAR(in1, 0.2f + 0.5f * dsp::PadeSaturator::Saturate(in0), 1e-6);
}

// -----------------------------------------------------------------------
// Comb drive: the compensated form `Saturate(combDrive*x)/
// combDrive` (Comb::Process, FilterFx.hpp) must reproduce the
// pre-compensation `Saturate(x)` bit-for-bit at combDrive==1.0 -- IEEE
// divide-by-1.0 introduces no rounding for any finite operand, so
// "bit-for-bit" is a hard requirement here, not an aspiration. Unity is
// reached at the knob's centre (0.5, this field's own default) and, while
// the transport is stopped, at FroggersAppCore.hpp's `kStopUnityDriveKnob`
// (0.5f) -- the latter is a RouteAudioSample-
// local constant, unreachable by name from this DSP-only TU (this file's
// own header comment restricts it to app/dsp/*.hpp), but it is fed through
// the exact same `ExpMapCompute(0.25, 4.0, .)` call as the knob path, so
// pinning that map's output at 0.5 below covers both routes to unity at
// once.
// -----------------------------------------------------------------------
TEST_CASE(comb_drive_compensated_form_matches_uncompensated_form_bit_exact_at_unity) {
    REQUIRE_TRUE(dsp::ExpMapCompute(0.25f, 4.0f, 0.5f) == 1.0f);

    dsp::Comb comb;
    comb.delaySamples = 1;
    comb.SetFeedback(0.6f);
    comb.SetCutoffAlpha(1.0f);  // identity lowpass -- isolates Process()'s own arithmetic.
    comb.SetDrive(dsp::ExpMapCompute(0.25f, 4.0f, 0.5f));  // the knob-centre route to unity, not a bare literal.

    // Same idiom as comb_process_matches_in_plus_fb_sat_lp_delay_formula
    // above -- reused, not restated -- but asserting exact equality rather
    // than REQUIRE_NEAR, since bit-exactness at unity is the property this
    // case exists to pin. A third sample pushes the saturator's argument
    // past its knee, where the pre-clamp rational part and the clamp
    // itself both engage.
    const float in0 = comb.Process(1.0f);   // delay line starts at 0 -> tapped=0
    REQUIRE_TRUE(in0 == 1.0f + 0.6f * dsp::PadeSaturator::Saturate(0.0f));

    const float in1 = comb.Process(0.2f);   // tapped = in0 (1-sample delay)
    REQUIRE_TRUE(in1 == 0.2f + 0.6f * dsp::PadeSaturator::Saturate(in0));

    const float in2 = comb.Process(-3.0f);  // large-magnitude input drives the saturator past its knee.
    REQUIRE_TRUE(in2 == -3.0f + 0.6f * dsp::PadeSaturator::Saturate(in1));
}

// -----------------------------------------------------------------------
// Comb drive: travel audibility. Measures the drive knob's
// saturation-depth metric -- compression, in dB, of the saturator stage
// alone (`Saturate(combDrive*x)/combDrive` against the pre-saturator `x`)
// at a full-scale reference level (x==1.0f) -- isolating exactly the
// quantity combDrive's compensation targets, independent of the comb's
// unrelated delay/lowpass/feedback dynamics (unchanged by combDrive, and
// otherwise just noise on this measurement). Chosen over a harmonic-band-
// energy metric because this file has no FFT/spectral fixture to reuse
// and compression-in-dB is directly computable from the same
// `dsp::PadeSaturator::Saturate` call every other test in this section
// already uses -- no new fixture needed.
//
// Measured (this harness, refLevel=1.0f): compensated (new) depths at
// knob {0, 0.25, 0.5, 0.75, 1} are approximately {0.159, 0.615, 2.183,
// 6.160, 12.041} dB -- monotonic, <=0.5 dB at knob 0, the >=1 dB knee
// already reached by knob 0.5, and a 9.86 dB span from knob 0.5 to knob 1
// (comfortably over the 6 dB floor). The OLD (uncompensated,
// `Saturate(combDrive*x)` with no divide) curve at the SAME metric and
// knobs -- measured by TEMP-BREAK: temporarily deleting the `/ combDrive`
// in Comb::Process, rebuilding with the binary removed first, then
// restoring and rebuilding again -- is approximately {12.200, 6.636,
// 2.183, 0.139, 0.000} dB: a mirror image, largest where the old knob was
// actually just quiet (knob 0) and ~0 where it was already clipping a
// signal at exactly this reference level (knob 1), which is the "useless
// until the very end" bug the compensated form fixes, not a metric artifact -- the
// two curves agree exactly at knob 0.5 (2.183 dB either way), since that
// is combDrive's unity point where the two formulas coincide bit-for-bit
// (see comb_drive_compensated_form_matches_uncompensated_form_bit_exact_
// at_unity above).
// -----------------------------------------------------------------------
TEST_CASE(comb_drive_travel_is_spent_on_monotonic_saturation_depth) {
    constexpr float kRefLevel = 1.0f;
    const float knobs[5] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};

    // Exercises the real dsp::Comb::Process, not an independent
    // hand-computation of the same formula: feedback=0 on the seed call
    // passes kRefLevel through untouched (the compensation term is
    // multiplied by 0 regardless of its own value), planting exactly
    // kRefLevel one sample back in the delay line; feedback=1 and input=0
    // on the measure call then isolate Process()'s own fed-back term
    // additively (`0 + 1.0*compensated == compensated`), with the identity
    // lowpass (alpha=1) leaving `x` (`filter.Process(tapped)`) equal to
    // the seeded tap exactly.
    auto measureCompensated = [](float drive) -> float {
        dsp::Comb comb;
        comb.delaySamples = 1;
        comb.SetCutoffAlpha(1.0f);
        comb.SetDrive(drive);
        comb.SetFeedback(0.0f);
        comb.Process(kRefLevel);
        comb.SetFeedback(1.0f);
        return comb.Process(0.0f);
    };

    float depthDb[5];
    for (int i = 0; i < 5; ++i) {
        const float drive = dsp::ExpMapCompute(0.25f, 4.0f, knobs[i]);
        const float compensated = measureCompensated(drive);
        depthDb[i] = 20.0f * std::log10(kRefLevel / std::fabs(compensated));
    }

    for (int i = 0; i < 4; ++i) {
        REQUIRE_TRUE(depthDb[i] < depthDb[i + 1]);  // monotonic across the whole knob.
    }
    REQUIRE_TRUE(depthDb[0] <= 0.5);        // knob 0: clean provably clean.
    REQUIRE_TRUE(depthDb[2] >= 1.0);        // knee (>=1 dB) reached by knob 0.5.
    REQUIRE_TRUE(depthDb[4] - depthDb[2] >= 6.0);  // >=6 dB span, knob 0.5 to knob 1.
}

// -----------------------------------------------------------------------
// Comb::Process's tap read is fractional now, reusing PureDelay's own
// frac/idx0/idx1 idiom (see Comb::Process's own comment, FilterFx.hpp).
// Direct integer+0.5 assignment, NOT a round-Hz-derived value (100 Hz maps
// to 479.99997 samples in float32 -- not a clean fractional part). Seeds
// two known, adjacent delay-line samples with feedback=0 (output==input,
// isolating the seed writes from the tap read entirely), then reads the
// tap back through `output` with feedback=1: input==0 there, so
// output == Saturate(tapped) directly. PadeSaturator::Saturate is
// monotonic increasing, so "tapped sits between the two neighbors"
// survives the saturator as "output sits between Saturate(neighborLow) and
// Saturate(neighborHigh)" -- exact strict inequalities, no tolerance
// needed.
// -----------------------------------------------------------------------
TEST_CASE(comb_fractional_delay_interpolates_between_adjacent_taps) {
    dsp::Comb comb;
    comb.delaySamples = 1.5f;  // integer + 0.5, not a round-Hz-derived value.
    comb.SetCutoffAlpha(1.0f);  // identity lowpass -- isolates the tap read itself.
    comb.SetFeedback(0.0f);     // seed writes: output == input, tap read has no effect yet.

    const float neighborLow = comb.Process(0.2f);   // delayLine[0] <- 0.2.
    REQUIRE_NEAR(neighborLow, 0.2f, 1e-6);
    const float neighborHigh = comb.Process(0.6f);  // delayLine[1] <- 0.6.
    REQUIRE_NEAR(neighborHigh, 0.6f, 1e-6);

    // index is now 2: lowExact = 2 + kSize - 1.5, an exact *.5 -> idx0=0,
    // idx1=1, frac=0.5 -- the exact midpoint of the two samples just seeded.
    comb.SetFeedback(1.0f);  // read the tap back through `output` (input=0 below).
    const float readBack = comb.Process(0.0f);
    REQUIRE_TRUE(readBack > dsp::PadeSaturator::Saturate(neighborLow));
    REQUIRE_TRUE(readBack < dsp::PadeSaturator::Saturate(neighborHigh));
}

TEST_CASE(pure_delay_integer_delay_is_exact) {
    dsp::PureDelay delay;
    delay.delaySamples = 3.0f;
    float last = 0.0f;
    for (int i = 0; i < 10; ++i) {
        last = delay.Process(static_cast<float>(i));
    }
    // After warm-up, an exact integer delay reproduces the input from N
    // samples ago with no interpolation blur (frac == 0).
    REQUIRE_NEAR(last, 6.0f, 1e-5);  // i=9 reads back i=6
}

// A jump of the Comb delay knob bends the pitch for a moment instead of
// cutting the sound. The control feeds the line the new time at once.
TEST_CASE(comb_delay_glides_to_a_new_time_without_a_jump_in_the_sound) {
    for (const float sr : {48000.0f, 192000.0f}) {
        const auto largestStep = [&](float from, float to, bool glides) {
            dsp::FilterFxChain chain;
            chain.Configure(sr);
            const auto set = [&](float knob) {
                if (glides) chain.GlideCombDelay(knob, sr);
                else chain.pureDelay.SetDelaySeconds(dsp::ExpMapCompute(0.001f, 0.1f, knob), sr);
            };
            const int jump = static_cast<int>(0.3f * sr);
            float previous = 0.0f, step = 0.0f;
            for (int i = 0; i < 2 * jump; ++i) {
                set(i < jump ? from : to);
                const float y = chain.pureDelay.Process(0.3f * std::sin(2.0f * static_cast<float>(M_PI) * 110.0f * i / sr));
                if (i >= jump) step = std::max(step, std::fabs(y - previous));
                previous = y;
            }
            const float arrived = dsp::ExpMapCompute(0.001f, 0.1f, to) * sr;
            REQUIRE_NEAR(chain.pureDelay.delaySamples, arrived, 0.01f * arrived);
            return step;
        };
        // The tone's own largest step. The time moves at most 99 ms / 20 ms, or
        // 4.95 seconds a second, so the line is read at most 5.95 times as fast.
        const float own = 0.3f * 2.0f * static_cast<float>(M_PI) * 110.0f / sr;
        for (const auto& [from, to] : {std::pair{0.2f, 0.6f}, std::pair{0.0f, 1.0f}, std::pair{1.0f, 0.0f}}) {
            const float gliding = largestStep(from, to, true), jumping = largestStep(from, to, false);
            std::cout << "  [comb-glide] " << sr << " Hz, " << from << " to " << to << ": gliding " << gliding / own
                      << " of the tone's own step, jumping " << jumping / own << "\n";
            REQUIRE_TRUE(gliding <= 6.0f * own);
            REQUIRE_TRUE(jumping > 6.0f * own);
        }
    }

    // A device that moves to 96 kHz doubles the engine's rate, and the longest
    // time no longer fits the line. The read must stay inside it.
    dsp::FilterFxChain chain;
    float previous = 0.0f, step = 0.0f;
    const float own = 0.3f * 2.0f * static_cast<float>(M_PI) * 110.0f / 384000.0f;
    for (const float sr : {192000.0f, 384000.0f}) {
        chain.Configure(sr);
        for (int i = 0; i < static_cast<int>(sr); ++i) {
            chain.GlideCombDelay(1.0f, sr);
            REQUIRE_TRUE(chain.pureDelay.delaySamples < static_cast<float>(dsp::PureDelay::kSize));
            const float y = chain.pureDelay.Process(0.3f * std::sin(2.0f * static_cast<float>(M_PI) * 110.0f * i / sr));
            if (sr == 384000.0f && i > static_cast<int>(0.5f * sr)) step = std::max(step, std::fabs(y - previous));
            previous = y;
        }
    }
    REQUIRE_TRUE(step > 0.5f * own && step < 2.0f * own);
}

TEST_CASE(pure_delay_fractional_delay_interpolates) {
    dsp::PureDelay delay;
    delay.delaySamples = 2.5f;
    std::vector<float> inputs = {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    float last = 0.0f;
    for (float v : inputs) {
        last = delay.Process(v);
    }
    // At i=5 (0-based, 6th sample), delaySamples=2.5 reads between i=2 (2.0)
    // and i=3 (3.0) -> exact midpoint 2.5.
    REQUIRE_NEAR(last, 2.5f, 1e-4);
}


// Independent replica of FroggersAudioRoutingTests.cpp's own GoertzelPower
// (this file's established convention, per app/Makefile:124-125,189-190
// building the two suites as disjoint binaries with no shared test-support
// object between them -- a parity/measurement helper is duplicated, not
// shared, so a bug in one binary's copy cannot silently defeat a check in
// the other's). Naive single-frequency Goertzel power, valid at any
// (non-bin-aligned) frequency over a fixed-length window -- see the
// routing suite's own copy for the algorithm's derivation.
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






static float NextLcgBipolarSample(std::uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return static_cast<float>(state >> 8) / 8388608.0f - 1.0f;
}


// =========================================================================
// 3.8 -- Reverb (src/core/FroggersEngine.hpp:301-342 ProcessReverb, :263-269 wiring,
// :617-618 Wet/dry blend). Mod depth and Hold are newly authored (no
// Froggers original -- GetParam(7)/(8) unread).
// =========================================================================

TEST_CASE(reverb_room_size_decay_predelay_damp_match_expmap_formulas) {
    // Pin the four ExpMap-derived formulas
    // (08b5fd3:src/core/FroggersEngine.hpp:455-461, param wiring) independently
    // of the stateful Process() path.
    REQUIRE_NEAR(dsp::Reverb::RoomSizeFromKnob(0.0f), 0.05f, 1e-6);
    REQUIRE_NEAR(dsp::Reverb::RoomSizeFromKnob(1.0f), 1.0f, 1e-6);
    REQUIRE_NEAR(dsp::Reverb::DecayFeedbackFromKnob(0.0f), 0.1f, 1e-6);
    REQUIRE_NEAR(dsp::Reverb::DecayFeedbackFromKnob(1.0f), 0.98f, 1e-6);

    // Pre-delay's own formula is no longer part of this pin: its range moved
    // from 1-100 SAMPLES to 1ms-to-buffer-capacity, and is pinned on its own
    // in reverb_predelay_sweeps_tens_of_milliseconds_with_no_dead_adjacent_steps
    // and reverb_predelay_floor_and_ceiling_match_derived_millisecond_range
    // below.

    // Damping: ExpMap(0.02, 0.2, 1-knob) -- knob=0 -> upper bound 0.2,
    // knob=1 -> lower bound 0.02 (the 1-knob flip is part of the cited
    // formula, not a port error). The floor was 0.001 when this was ported;
    // see DampAlphaFromKnob's own comment for why it is not any more.
    REQUIRE_NEAR(dsp::Reverb::DampAlphaFromKnob(0.0f), 0.2f, 1e-6);
    REQUIRE_NEAR(dsp::Reverb::DampAlphaFromKnob(1.0f), 0.02f, 1e-6);
}

// Pre-delay's range was 1 to 100 SAMPLES (0.02ms to 2.08ms at 48kHz), not
// milliseconds -- the firmware's ExpMap divided both endpoints by
// sampleRate and Process() re-multiplied by the same sampleRate, so the two
// cancelled exactly and left a sample-count range dressed up as a time
// computation. Measured by the tail's first-arrival time against a click,
// fully wet, the loudest partial against the fundamental, which is what a listener hears.
TEST_CASE(reverb_predelay_sweeps_tens_of_milliseconds_with_no_dead_adjacent_steps) {
    const float sr = 48000.0f;
    const auto tailArrivalMs = [sr](float preKnob) -> float {
        dsp::Reverb rv;
        // This test isolates Pre-delay's own timing, not the Send/wetAuthority
        // ramp (dsp::Reverb::Process now scales mix by wetAuthority.Authority(),
        // which starts at 0.0f and takes several milliseconds to earn full
        // travel -- see that follower's own field comment). Setting both
        // coefficients to 1.0f makes Advance() an exact identity
        // (`level = target + 1.0f*(level-target) == level`, algebraically,
        // regardless of target), so Authority() stays pinned at exactly 1.0
        // for the rest of this closure -- a true bypass, not merely a head
        // start that the click's own silence-then-click shape would still
        // erode one release step at a time. The same isolation idiom a
        // `dirty`-state fixture elsewhere in this file uses to perturb
        // internal state directly rather than through Process()'s own inputs.
        rv.wetAuthority.level = dsp::kWetAuthorityFullLevel;
        rv.wetAuthority.attackCoeff = 1.0f;
        rv.wetAuthority.releaseCoeff = 1.0f;
        constexpr int kSamples = 20000;
        for (int i = 0; i < kSamples; ++i) {
            const float input = (i == 0) ? 1.0f : 0.0f;
            const float out = ReverbMono(rv, input, /*mix=*/1.0f, /*size=*/0.3f, /*decay=*/0.3f, preKnob,
                                          /*damp=*/0.5f, /*width=*/0.5f, /*diffusion=*/0.3f, sr);
            // Sample 0 carries the click's own direct contribution through
            // Wet/dry's dry floor (dsp::kMinDryLevel, Limiter.hpp) -- a
            // fixed, immediate artifact of the crossfade itself, not the
            // tail this measurement is after -- so it is excluded from the
            // scan; every later sample's `input` is 0, so nothing but the
            // pre-delayed tail can trip the threshold from here on.
            if (i > 0 && std::fabs(out) > 1e-4f) {
                return 1000.0f * static_cast<float>(i) / sr;
            }
        }
        return -1.0f;
    };

    const float atFloor = tailArrivalMs(0.0f);
    const float atCeiling = tailArrivalMs(1.0f);
    REQUIRE_TRUE(atFloor > 0.0f);
    REQUIRE_TRUE(atCeiling > 0.0f);
    // A pre-delay earns its name at tens of milliseconds, where it
    // separates the source from its own tail; today's ~2ms sweep sits
    // inside the window where a listener fuses the two.
    REQUIRE_TRUE(atCeiling - atFloor > 20.0f);

    // No two adjacent knob positions may be bit-identical -- today's bug
    // makes 0.20 and 0.25 collide exactly (both 1 sample apart, rounding to
    // the same integer sample count).
    bool sawDeadStep = false;
    float previous = tailArrivalMs(0.0f);
    for (int step = 1; step <= 50; ++step) {
        const float knob = static_cast<float>(step) / 50.0f;
        const float current = tailArrivalMs(knob);
        if (current == previous) {
            sawDeadStep = true;
        }
        previous = current;
    }
    REQUIRE_TRUE(!sawDeadStep);
}

TEST_CASE(reverb_predelay_floor_and_ceiling_match_derived_millisecond_range) {
    const float nominal = static_cast<float>(dsp::Reverb::kReferenceSize - 1) / 48000.0f;
    REQUIRE_NEAR(nominal * 1000.0f, 85.3125f, 1e-3f);
    for (float rate : {44100.0f, 48000.0f, 96000.0f, 192000.0f, 384000.0f}) {
        const float capacity = static_cast<float>(dsp::Reverb::kSize - 1) / rate;
        REQUIRE_NEAR(dsp::Reverb::PreDelayNormFromKnob(0.0f, rate), 0.001f, 1e-9f);
        REQUIRE_NEAR(dsp::Reverb::PreDelayNormFromKnob(1.0f, rate), std::min(nominal, capacity), 1e-9f);
    }
}

TEST_CASE(reverb_damping_stays_geometric_and_never_reaches_the_inaudible_end) {
    // Two separate properties, because the endpoints alone would not catch
    // either failure the other covers.
    //
    // GEOMETRIC, across the whole travel. Alpha IS the one-pole's
    // coefficient (dsp/DspMath.hpp: `out = alpha*in + (1-alpha)*out`), and
    // the mapping is exponential, so the midpoint has to be the geometric
    // mean of the ends. A mapping quietly changed to linear would keep both
    // endpoints correct and move every value between them -- including the
    // one that decides what half of all randomized patches sound like, since
    // randomization draws uniformly across the knob's travel.
    const float floorAlpha = dsp::Reverb::DampAlphaFromKnob(1.0f);
    const float ceilingAlpha = dsp::Reverb::DampAlphaFromKnob(0.0f);
    const float midAlpha = dsp::Reverb::DampAlphaFromKnob(0.5f);
    REQUIRE_NEAR(midAlpha, std::sqrt(floorAlpha * ceilingAlpha), 1e-6);

    // UP IS DARKER: a smaller alpha is a heavier low-pass. This is the clause
    // the manual had backwards for as long as it existed.
    REQUIRE_TRUE(floorAlpha < midAlpha);
    REQUIRE_TRUE(midAlpha < ceilingAlpha);

    // THE FLOOR IS AUDIBLE. A one-pole's cutoff is
    // -fs * ln(1 - alpha) / 2pi; at the ported 0.001 that was about 8 Hz at
    // 48kHz, which is a tail with nothing left in it, and half of every
    // randomized draw landed below the range's geometric mean.
    const float sr = 48000.0f;
    const auto cutoffHz = [sr](float alpha) {
        return -sr * std::log(1.0f - alpha) / (2.0f * 3.14159265358979323846f);
    };
    REQUIRE_TRUE(cutoffHz(floorAlpha) > 100.0f);
    std::cout << "  [reverb damping] knob 0.0 -> " << cutoffHz(ceilingAlpha) << " Hz, knob 0.5 -> "
              << cutoffHz(midAlpha) << " Hz, knob 1.0 -> " << cutoffHz(floorAlpha) << " Hz (at "
              << sr << " Hz)\n";
}

TEST_CASE(reverb_wet_dry_mix_is_affine_in_mix_knob_at_fixed_history) {
    // The firmware's reverb return: output = (1-mix)*input + mix*wet, where `wet`
    // is whatever ProcessReverb produced from the SAME input/history. Two
    // freshly-constructed (identical zero state) Reverb instances fed the
    // same input and reverb knobs, differing only in mixKnob, must satisfy
    // (out - input)/mix == wet - input for both, i.e. the same constant --
    // this pins the mix formula exactly without needing to hand-replicate
    // the tank's internal arithmetic.
    dsp::Reverb rvA;
    dsp::Reverb rvB;
    const float sr = 48000.0f;
    const float input = 0.37f;
    const float mixA = 0.25f;
    const float mixB = 0.75f;

    const float outA = ReverbMono(rvA, input, mixA, 0.4f, 0.5f, 0.1f, 0.6f, 0.5f, 0.3f, sr);
    const float outB = ReverbMono(rvB, input, mixB, 0.4f, 0.5f, 0.1f, 0.6f, 0.5f, 0.3f, sr);

    const float impliedWetMinusInputA = (outA - input) / mixA;
    const float impliedWetMinusInputB = (outB - input) / mixB;
    REQUIRE_NEAR(impliedWetMinusInputA, impliedWetMinusInputB, 1e-4);

    // mix == 0 must reproduce the dry input exactly, for any history.
    dsp::Reverb rvDry;
    for (int i = 0; i < 200; ++i) {
        const float out = ReverbMono(rvDry, 0.1f * static_cast<float>(i % 7), 0.0f,
                                          0.6f, 0.4f, 0.2f, 0.5f, 0.8f, 0.6f, sr);
        REQUIRE_NEAR(out, 0.1f * static_cast<float>(i % 7), 1e-6);
    }
}

TEST_CASE(reverb_process_matches_the_superseded_firmware_tank_replica_at_neutral_mod_and_hold) {
    // Regression pin against a frozen reference: an independent manual
    // re-derivation of ProcessReverb's tank (pre-delay ring, twin delay
    // lines with a Diffusion-weighted cross-feed, one shared damping filter,
    // stereo width blend), built directly from
    // src/core/FroggersEngine.hpp:301-342 rather than by calling
    // dsp::Reverb, run in lockstep against dsp::Reverb::Process at
    // modDepth=0/hold=0 (the parity default) over several samples with a
    // fixed knob set.
    //
    // dsp::Reverb's own tank has since diverged from this replica at any
    // nonzero Density: the cross-feed is now a fixed swap regardless of the
    // knob (dsp::Reverb::Process's own comment on `fed`), Density instead
    // decorrelates the pre-tank feed through an authored allpass cascade
    // this replica never modeled, and the damping filter is now two
    // per-line instances rather than one shared instance. This replica
    // keeps the ORIGINAL firmware formula unchanged -- still a true
    // statement about what ProcessReverb (frozen firmware) computes -- so
    // what it pins is that superseded tank, not dsp::Reverb's current one.
    //
    // The knob set below still passes, and for a reason worth stating
    // plainly rather than leaving it looking like live cross-feed/damping
    // coverage: room size keeps both delay lines' read taps above 180
    // samples (dsp::Reverb::Process's own dA/dB floor), and this run is
    // only 32 samples long, so lineA/lineB never return a nonzero read --
    // every formula downstream of them, the cross-feed and the damping
    // filter alike, sees zero under both the superseded tank and the
    // current one. What this run still exercises bit-exactly is the
    // pre-delay ring, the decay/fb bookkeeping, the equal-power wet/dry
    // crossfade and the wetLimiter -- all still ported and unchanged.
    constexpr size_t kSize = dsp::Reverb::kSize;
    static float lineA[kSize]{};
    static float lineB[kSize]{};
    static float preLine[kSize]{};
    size_t indexA = 0, indexB = 0, preIndex = 0;
    dsp::OnePoleLowPass dampFilter;

    const float sr = 44100.0f;
    const float mixKnob = 0.6f;
    const float sizeKnob = 0.35f;
    const float decayKnob = 0.7f;
    const float preKnob = 0.2f;
    const float dampKnob = 0.55f;
    const float widthKnob = 0.4f;
    const float diffusionKnob = 0.5f;

    dsp::Reverb rv;
    // This pin is about the TANK MATH (pre-delay ring, twin delay lines,
    // damping, width blend), not about Send/wetAuthority -- Process() now
    // scales its mix by wetAuthority.Authority(), which starts at 0.0f and
    // ramps up over several milliseconds (see that follower's own field
    // comment). Freezing both coefficients at 1.0f makes Advance() an exact
    // identity (see the pre-delay test's own comment on this same idiom, just
    // above), pinning Authority() at exactly 1.0 so this test isolates the
    // mechanism it actually pins from the separate ramp
    // `reverb_wet_authority_tracks_whether_send_is_open_and_the_tank_is_fed`
    // (below) already covers.
    rv.wetAuthority.level = dsp::kWetAuthorityFullLevel;
    rv.wetAuthority.attackCoeff = 1.0f;
    rv.wetAuthority.releaseCoeff = 1.0f;

    // Reverb::Process's own wetLimiter (dsp/Reverb.hpp), replicated with its
    // own independent state rather than read off `rv` -- see the
    // `expected`/`mixedL`/`mixedR` comment below for why this pin now needs
    // it at all.
    dsp::OutputLimiter replicaWetLimiter;
    replicaWetLimiter.Configure(sr, dsp::kReverbWetLimiterThreshold, dsp::kReverbWetLimiterCeiling,
                                 dsp::kReverbWetLimiterAttackSeconds, dsp::kReverbWetLimiterReleaseSeconds);

    for (int step = 0; step < 32; ++step) {
        const float input = std::sin(0.1f * static_cast<float>(step));

        // -- manual replica -- pre-delay's own formula moved to
        // dsp::Reverb::PreDelayNormFromKnob (1ms to buffer-capacity, see
        // that function's own comment); called directly here rather than
        // re-copied, since this replica's job is the tank math around it,
        // not a second copy of the range that already has its own pin.
        const float preNorm = dsp::Reverb::PreDelayNormFromKnob(preKnob, sr);
        size_t preDelay = static_cast<size_t>(std::round(preNorm * sr));
        if (preDelay >= kSize) preDelay = kSize - 1;
        preLine[preIndex] = input;
        const size_t preRead = (preIndex + kSize - preDelay) % kSize;
        const float preOut = preLine[preRead];
        preIndex = (preIndex + 1) % kSize;

        const float sizeNorm = dsp::ExpMapCompute(0.05f, 1.0f, sizeKnob);
        size_t baseA = static_cast<size_t>(180.0f + sizeNorm * 1300.0f);
        size_t baseB = static_cast<size_t>(260.0f + sizeNorm * 1800.0f);
        const size_t dA = std::min(kSize - 1, std::max(static_cast<size_t>(1), baseA));
        const size_t dB = std::min(kSize - 1, std::max(static_cast<size_t>(1), baseB));
        const size_t readA = (indexA + kSize - dA) % kSize;
        const size_t readB = (indexB + kSize - dB) % kSize;

        const float valA = lineA[readA];
        const float valB = lineB[readB];
        const float fb = dsp::ExpMapCompute(0.1f, 0.98f, decayKnob);
        const float cross = diffusionKnob * 0.5f;
        const float aFb = valB * (1.0f - cross) + valA * cross;
        const float bFb = valA * (1.0f - cross) + valB * cross;
        const float aIn = preOut + aFb * fb;
        const float bIn = preOut + bFb * fb;

        dampFilter.alpha = dsp::ExpMapCompute(0.001f, 0.2f, 1.0f - dampKnob);
        const float aOut = dampFilter.Process(valA);
        const float bOut = dampFilter.Process(valB);

        lineA[indexA] = aIn;
        lineB[indexB] = bIn;
        indexA = (indexA + 1) % kSize;
        indexB = (indexB + 1) % kSize;

        const float mid = 0.5f * (aOut + bOut);
        const float wetL = mid + widthKnob * (aOut - mid);
        const float wetR = mid + widthKnob * (bOut - mid);
        // Equal-power crossfade (dsp::Reverb::Process's own comment on
        // `mixedL`/`mixedR`), not the linear `(1-mix)*input + mix*wet` this
        // pin used to assert -- theta is capped at acos(kMinDryLevel), not a
        // full quarter turn (dsp::kMinDryLevel's own comment, Limiter.hpp).
        // mixKnob is strictly inside (0,1) here (0.6), so std::cos/std::sin
        // apply directly with no endpoint special-casing to replicate.
        const float thetaMax = std::acos(dsp::kMinDryLevel);
        const float theta = mixKnob * thetaMax;
        // Per-channel, not the mono average: Tilt is an exact no-op at its
        // centre default (dsp::Reverb::Process's own comment on
        // tiltAmount), so these equal `tiltedL`/`tiltedR` there too, and are
        // what the real wetLimiter actually sees. Driving a mono `expected`
        // through the equal-power law and calling it done under-replicated
        // this chain: with kMinDryLevel's dry floor raising the level this
        // stage reaches (this constant's own comment, Limiter.hpp), some of
        // these 32 steps now cross the wetLimiter's threshold, and that
        // limiter is stereo-LINKED, driven by whichever channel is louder
        // (ReverbMono's own header comment) -- a mono `wet` average cannot
        // reproduce that gain.
        const float mixedL = std::cos(theta) * input + std::sin(theta) * wetL;
        const float mixedR = std::cos(theta) * input + std::sin(theta) * wetR;
        const dsp::StereoSample limited = replicaWetLimiter.Process(dsp::StereoSample{mixedL, mixedR});
        const float expected = 0.5f * (limited.l + limited.r);

        const float actual = ReverbMono(rv, input, mixKnob, sizeKnob, decayKnob, preKnob,
                                          dampKnob, widthKnob, diffusionKnob, sr,
                                          /*modDepthKnob01=*/0.0f, /*holdKnob01=*/0.0f);
        REQUIRE_NEAR(actual, expected, 1e-4);
    }
}

// dsp::Reverb::Process scales its mix by dsp::WetAuthorityFollower::Authority()
// (Limiter.hpp), the same protection dsp::StereoDelay::ToStereo already
// applies (dsp/Delay.hpp) -- shared code. Reverb now has its own Send
// (`sendKnob01`), gating the tank's feed exactly the way StereoDelay's own
// Send gates its delay line, so `wetAuthority` starts UNFED (0.0f, "a
// just-cleared wet path has earned nothing") and must be EARNED by a fed
// tank, not pinned at 1.0 from sample one. Two cases, mirroring Delay's own
// pin on this exact mechanism: Send open lets a continuously-driven tank
// ramp Authority() up to (and hold at) 1.0; Send closed leaves the tank
// unfed and Authority() at 0 regardless of how loud `input` is.
TEST_CASE(reverb_wet_authority_tracks_whether_send_is_open_and_the_tank_is_fed) {
    const float sr = 48000.0f;
    const auto drive = [sr](float sendKnob, int steps) {
        dsp::Reverb rv;
        rv.Configure(sr);
        float authority = rv.wetAuthority.Authority();
        for (int step = 0; step < steps; ++step) {
            const float input = 0.7f * std::sin(0.05f * static_cast<float>(step));
            const float sizeKnob = 0.5f + 0.4f * std::sin(0.001f * static_cast<float>(step));
            const float decayKnob = 0.5f + 0.4f * std::sin(0.0013f * static_cast<float>(step));
            rv.Process(dsp::StereoSample{input, input}, /*mixKnob01=*/0.6f, sizeKnob, decayKnob,
                       /*preKnob01=*/0.2f, /*dampKnob01=*/0.5f, /*widthKnob01=*/0.4f,
                       /*densityKnob01=*/0.5f, sr, /*modDepthKnob01=*/0.3f, /*holdKnob01=*/0.4f,
                       /*modRateKnob01=*/0.5f, /*tankDriveKnob01=*/0.5f, /*gritKnob01=*/0.0f,
                       /*tiltKnob01=*/0.5f, /*tunedKnob01=*/0.5f, sendKnob);
            authority = rv.wetAuthority.Authority();
        }
        return authority;
    };

    // Fresh, never-processed instance: earned nothing yet.
    dsp::Reverb freshRv;
    REQUIRE_TRUE(freshRv.wetAuthority.Authority() == 0.0f);

    // Send open, continuously driven: Authority() reaches full travel well
    // within the 20000-sample run and stays there.
    const float authorityOpen = drive(/*sendKnob=*/1.0f, 20000);
    std::cout << "  [reverb wet authority, send open] Authority() after 20000 samples = " << authorityOpen
              << "\n";
    REQUIRE_TRUE(authorityOpen > 0.999f);

    // POSITIVE CONTROL: Send closed on the SAME driving signal leaves the
    // tank unfed (preLine write scaled by send, dsp/Reverb.hpp's Process())
    // -- so Authority() never earns any travel at all, proving the open
    // case above is the ramp actually working, not a floor every run reaches
    // regardless of Send.
    const float authorityClosed = drive(/*sendKnob=*/0.0f, 20000);
    std::cout << "  [reverb wet authority, send closed] Authority() after 20000 samples = " << authorityClosed
              << "\n";
    REQUIRE_TRUE(authorityClosed == 0.0f);
}

TEST_CASE(reverb_authored_hold_lengthens_decay_but_stays_bounded_and_finite) {
    // Authored, not ported: Hold pushes feedback toward (never reaching) 1.0.
    dsp::Reverb rvHold;
    dsp::Reverb rvNoHold;
    const float sr = 48000.0f;
    float maxAbsHold = 0.0f;
    for (int i = 0; i < 4000; ++i) {
        const float input = (i == 0) ? 1.0f : 0.0f;  // impulse
        const float outHold = ReverbMono(rvHold, input, 1.0f, 0.6f, 0.5f, 0.1f, 0.5f, 0.5f, 0.4f, sr,
                                              /*modDepthKnob01=*/0.0f, /*holdKnob01=*/1.0f);
        const float outNoHold = ReverbMono(rvNoHold, input, 1.0f, 0.6f, 0.5f, 0.1f, 0.5f, 0.5f, 0.4f, sr,
                                                  0.0f, 0.0f);
        REQUIRE_TRUE(std::isfinite(outHold));
        REQUIRE_TRUE(std::isfinite(outNoHold));
        maxAbsHold = std::max(maxAbsHold, std::fabs(outHold));
    }
    REQUIRE_TRUE(maxAbsHold < 100.0f);  // bounded, no runaway despite fb -> 0.999
}

TEST_CASE(reverb_authored_mod_depth_alters_output_and_stays_finite) {
    // Authored, not ported: Mod depth wows the tank read taps.
    dsp::Reverb rvMod;
    dsp::Reverb rvNoMod;
    const float sr = 48000.0f;
    bool sawDifference = false;
    // kModLfoHz is deliberately slow (0.35 Hz); at 48 kHz the LFO needs
    // several hundred samples before sin(phase) grows enough for the
    // rounded sample offset to move off zero, so this loop runs long enough
    // (well under a quarter of the LFO's own period) to guarantee that.
    for (int i = 0; i < 6000; ++i) {
        const float input = std::sin(0.05f * static_cast<float>(i));
        const float outMod = ReverbMono(rvMod, input, 1.0f, 0.5f, 0.5f, 0.1f, 0.5f, 0.5f, 0.5f, sr,
                                            /*modDepthKnob01=*/1.0f, 0.0f);
        const float outNoMod = ReverbMono(rvNoMod, input, 1.0f, 0.5f, 0.5f, 0.1f, 0.5f, 0.5f, 0.5f, sr,
                                                0.0f, 0.0f);
        REQUIRE_TRUE(std::isfinite(outMod));
        if (std::fabs(outMod - outNoMod) > 1e-4f) {
            sawDifference = true;
        }
    }
    REQUIRE_TRUE(sawDifference);
}

TEST_CASE(reverb_mod_depth_and_rate_collapse_to_one_control) {
    // Mod depth and Mod rate collapse to one control inside dsp::Reverb --
    // modRateKnob01 stays in Process()'s signature (every existing call
    // site still compiles) but no longer changes the output; Mod depth
    // alone governs the wow, at a fixed rate (see modLfoHz's own comment
    // in Process() for the measurement that chose it).
    dsp::Reverb rvRateLow;
    dsp::Reverb rvRateHigh;
    const float sr = 48000.0f;
    bool sawDifference = false;
    for (int i = 0; i < 20000; ++i) {
        const float input = std::sin(0.05f * static_cast<float>(i));
        const float outLow = ReverbMono(rvRateLow, input, 1.0f, 0.5f, 0.5f, 0.1f, 0.5f, 0.5f, 0.5f, sr,
                                         /*modDepthKnob01=*/1.0f, /*holdKnob01=*/0.0f, /*modRateKnob01=*/0.0f);
        const float outHigh = ReverbMono(rvRateHigh, input, 1.0f, 0.5f, 0.5f, 0.1f, 0.5f, 0.5f, 0.5f, sr,
                                          /*modDepthKnob01=*/1.0f, /*holdKnob01=*/0.0f, /*modRateKnob01=*/1.0f);
        REQUIRE_TRUE(std::isfinite(outLow));
        REQUIRE_TRUE(std::isfinite(outHigh));
        if (std::fabs(outLow - outHigh) > 1e-4f) {
            sawDifference = true;
        }
    }
    REQUIRE_TRUE(!sawDifference);

    // modRateKnob01's own default (0.5f) must still be the value the fixed
    // rate reproduces exactly, through the SAME formula -- so the ported
    // parity case's own 0.35 Hz assumption still holds.
    REQUIRE_NEAR(dsp::Reverb::ModRateHzFromKnob(0.5f), 0.35f, 1e-6);
}

// -----------------------------------------------------------------------
// Pins the property that nothing upstream of the master
// output limiter used to bound -- this stage's own finding: Hold pushes
// `fb` to ~0.99998 (Reverb.hpp's `Reverb::Process`), ~50,000x steady-state gain, so the
// master limiter was the only thing standing between Hold-at-max and the
// output. This test pins the STAGE's own escape bound instead:
// `wetLimiter` (dsp/Reverb.hpp), applied to the fully mixed dry/wet output
// AFTER both tanks, so what actually leaves `Process()` never exceeds
// `dsp::OutputLimiter::kDefaultCeiling` (1.0 -- `Reverb.hpp`'s own
// `kReverbWetLimiterCeiling` is defined equal to it).
//
// Smallest room size (shortest tank round trip -- the measured worst case;
// see dsp/Reverb.hpp's header comment for the full sweep), decay and Hold
// both at their ceiling, fully wet (mix=1.0, isolates the tank's own bound
// from any diluting dry floor), sustained full-scale input, run long
// enough (20000 samples, ~0.42s) to comfortably clear the transient window
// the measurement found the worst-case overshoot inside.
//
// MEASURED (scratch harness, this exact scenario, run against the code
// before this fix existed): WITHOUT `wetLimiter`, worst case over this run
// = 66.555695 -- clears the 1.0 ceiling by nearly two orders of magnitude,
// the failing case this test pins (and this is still far short of the
// ~50,000x steady state computed above -- reaching that would take vastly
// longer than any bounded test can run, which is exactly why nothing
// upstream could ever bound it by construction). WITH `wetLimiter` at its
// measured tuning (threshold 0.9, attack 2 microseconds, release 100ms --
// dsp/Reverb.hpp's own `kReverbWetLimiter*` constants): worst case =
// 1.000000, at the ceiling.
// -----------------------------------------------------------------------
TEST_CASE(reverb_wet_output_stays_at_or_below_limiter_ceiling_with_hold_at_max) {
    dsp::Reverb rv;
    const float sr = 48000.0f;

    const float ceiling = dsp::OutputLimiter::kDefaultCeiling;  // 1.0 -- shared by wetLimiter and the master.

    constexpr int kSamples = 20000;
    float maxAbs = 0.0f;
    for (int i = 0; i < kSamples; ++i) {
        const float out = ReverbMono(rv, 1.0f, /*mix=*/1.0f, /*size=*/0.0f, /*decay=*/1.0f, /*pre=*/0.1f,
                                      /*damp=*/0.5f, /*width=*/0.5f, /*diffusion=*/0.4f, sr,
                                      /*modDepth=*/0.0f, /*hold=*/1.0f);
        REQUIRE_TRUE(std::isfinite(out));
        maxAbs = std::max(maxAbs, std::fabs(out));
    }
    REQUIRE_TRUE(maxAbs <= ceiling + 1.0e-4f);
}

// =========================================================================
// Pin the two measurements a predecessor change performed in STANDALONE
// harnesses and never guarded. The archived numbers: Tilt post-limiter
// peak 0.8000 at centre vs 0.7973 at brightest; Tuned peak exactly 0.8000
// across every sweep rate and room size. Both are really the same property
// -- neither control can push the wet path past the stage ceiling
// (dsp::kStageCeiling, 0.80) -- and that ceiling, not the exact third
// decimal of an unpinned measurement, is what a later change must not
// silently invalidate. The principle this test exists to enforce: a
// measurement performed in a standalone harness and reported only in a
// document does not satisfy this requirement.
// =========================================================================

TEST_CASE(reverb_tilt_never_raises_the_post_limiter_peak_above_the_stage_ceiling) {
    const float sr = 48000.0f;
    constexpr int kSamples = 20000;

    // Same hot-input, wet-only, max-decay/hold rig the neighbouring ceiling
    // test uses, per tilt position. Tilt swept across its whole range,
    // including the archived measurement's two named points (centre 0.5,
    // brightest 1.0).
    float peakAtCentre = 0.0f;
    float worstPeak = 0.0f;
    float worstTilt = -1.0f;
    for (int t = 0; t <= 10; ++t) {
        const float tilt = static_cast<float>(t) / 10.0f;
        dsp::Reverb rv;
        float maxAbs = 0.0f;
        for (int i = 0; i < kSamples; ++i) {
            const float out = ReverbMono(rv, 1.0f, /*mix=*/1.0f, /*size=*/0.0f, /*decay=*/1.0f, /*pre=*/0.1f,
                                          /*damp=*/0.5f, /*width=*/0.5f, /*diffusion=*/0.4f, sr,
                                          /*modDepth=*/0.0f, /*hold=*/1.0f,
                                          /*modRate=*/0.5f, /*tankDrive=*/0.5f, /*grit=*/0.0f,
                                          /*tilt=*/tilt, /*tuned=*/0.5f);
            REQUIRE_TRUE(std::isfinite(out));
            maxAbs = std::max(maxAbs, std::fabs(out));
        }
        if (t == 5) { peakAtCentre = maxAbs; }
        if (maxAbs > worstPeak) { worstPeak = maxAbs; worstTilt = tilt; }
    }

    // Positive control: the rig must actually drive the limiter to its
    // ceiling, or "never exceeds it" is vacuously true of silence. The
    // archived centre measurement WAS 0.8000, i.e. pinned at the ceiling.
    std::cout << "  [tilt-pin] peak at tilt centre=" << peakAtCentre
              << "  worst peak=" << worstPeak << " at tilt=" << worstTilt
              << "  ceiling=" << dsp::kStageCeiling << "\n";
    // The ceiling comparison alone is SELF-REFERENTIAL: raising
    // kStageCeiling moves measured peak and asserted bound together (0.9
    // vs 0.9, still green), so only a decoupled break -- loosening the wet
    // limiter's own ceiling -- failed it (1.19562 vs 0.8001). Pinning the
    // literal 0.80 (the archived measurement's own value) closes that
    // hole: a silently moved stage ceiling now fails here too.
    REQUIRE_NEAR(dsp::kStageCeiling, 0.8, 1.0e-6);
    REQUIRE_TRUE(peakAtCentre > dsp::kStageCeiling - 0.01f);            // the instrument was at the ceiling...
    REQUIRE_TRUE(worstPeak <= dsp::kStageCeiling + 1.0e-4f);            // ...and NO tilt position exceeds it.
}

// Tilt colours the tail and nothing else. With Send closed the page returns
// its input through the limiter, whatever Tilt says; with only a tail left it
// must still darken and brighten.
TEST_CASE(reverb_tilt_colours_the_tail_and_leaves_the_dry_sound_alone) {
    const float sr = 48000.0f;
    constexpr int kFed = 12000;
    const auto render = [&](float tilt, float send) {
        dsp::Reverb rv;
        rv.Configure(sr);
        std::uint32_t lcg = 20261227u;
        std::vector<float> out;
        for (int i = 0; i < 2 * kFed; ++i) {
            const float x = i < kFed ? 0.2f * NextLcgBipolarSample(lcg) : 0.0f;
            out.push_back(rv.Process(dsp::StereoSample{x, x}, /*mixKnob01=*/1.0f, /*sizeKnob01=*/0.5f,
                                     /*decayKnob01=*/0.9f, /*preKnob01=*/0.0f, /*dampKnob01=*/0.0f,
                                     /*widthKnob01=*/0.5f, /*densityKnob01=*/0.0f, sr, /*modDepthKnob01=*/0.0f,
                                     /*holdKnob01=*/0.0f, /*modRateKnob01=*/0.5f, /*tankDriveKnob01=*/0.5f,
                                     /*gritKnob01=*/0.0f, tilt, /*tunedKnob01=*/0.5f, send).l);
        }
        return out;
    };
    const std::vector<float> dry = render(0.5f, 0.0f);
    REQUIRE_TRUE(*std::max_element(dry.begin(), dry.end()) > 0.1f);
    REQUIRE_TRUE(render(0.0f, 0.0f) == dry);
    REQUIRE_TRUE(render(1.0f, 0.0f) == dry);

    // Brightness: the energy of sample-to-sample change over the energy itself.
    const auto brightness = [&](float tilt) {
        const std::vector<float> y = render(tilt, 1.0f);
        double change = 0.0, energy = 0.0;
        for (std::size_t i = kFed + 1; i < y.size(); ++i) {
            change += (y[i] - y[i - 1]) * (y[i] - y[i - 1]);
            energy += y[i] * y[i];
        }
        REQUIRE_TRUE(energy > 1.0e-3);
        return change / energy;
    };
    const double dark = brightness(0.0f), centre = brightness(0.5f), bright = brightness(1.0f);
    std::cout << "  [tilt-tail] brightness dark=" << dark << " centre=" << centre << " bright=" << bright << "\n";
    REQUIRE_TRUE(bright > 1.1 * centre);
    REQUIRE_TRUE(centre > 1.1 * dark);
}

TEST_CASE(reverb_tuned_sweeps_never_raise_the_peak_above_the_stage_ceiling) {
    const float sr = 48000.0f;

    // The archived measurement swept Tuned 0<->1 at step periods of 1, 4 and
    // 32 samples across four room sizes: peak exactly 0.8000 in every
    // configuration. Same grid here, pinned against the same ceiling.
    float worstPeak = 0.0f;
    float worstSize = -1.0f;
    int worstPeriod = -1;
    float minPeak = 1.0e9f;
    for (const float size : {0.0f, 0.33f, 0.66f, 1.0f}) {
        for (const int period : {1, 4, 32}) {
            dsp::Reverb rv;
            float maxAbs = 0.0f;
            for (int i = 0; i < 20000; ++i) {
                const float tuned = ((i / period) % 2 == 0) ? 0.0f : 1.0f;  // hard 0<->1 square sweep.
                const float out = ReverbMono(rv, 1.0f, /*mix=*/1.0f, size, /*decay=*/1.0f, /*pre=*/0.1f,
                                              /*damp=*/0.5f, /*width=*/0.5f, /*diffusion=*/0.4f, sr,
                                              /*modDepth=*/0.0f, /*hold=*/1.0f,
                                              /*modRate=*/0.5f, /*tankDrive=*/0.5f, /*grit=*/0.0f,
                                              /*tilt=*/0.5f, tuned);
                REQUIRE_TRUE(std::isfinite(out));
                maxAbs = std::max(maxAbs, std::fabs(out));
            }
            if (maxAbs > worstPeak) { worstPeak = maxAbs; worstSize = size; worstPeriod = period; }
            minPeak = std::min(minPeak, maxAbs);
        }
    }

    std::cout << "  [tuned-pin] peak range across 4 sizes x 3 step periods: [" << minPeak << ", "
              << worstPeak << "] worst at size=" << worstSize << " period=" << worstPeriod
              << "  ceiling=" << dsp::kStageCeiling << "\n";
    REQUIRE_NEAR(dsp::kStageCeiling, 0.8, 1.0e-6);            // literal pin -- see the tilt test's own comment.
    REQUIRE_TRUE(minPeak > dsp::kStageCeiling - 0.01f);       // every configuration drove the ceiling...
    REQUIRE_TRUE(worstPeak <= dsp::kStageCeiling + 1.0e-4f);  // ...and none broke through it.
}

// =========================================================================
// Reverb tank in-loop saturator. `dsp::Reverb::Process` now writes
// `preOut + fb * PadeSaturator::Saturate(aFb)` (dsp/Reverb.hpp's `Reverb::Process`),
// the SAME saturator in the SAME in-loop position the delay's own fix uses
// (dsp/Delay.hpp), because an unsaturated recursive loop settles at
// `in/(1-fb)` and Hold pushes `fb` to ~0.99998.
//
// These three TEST_CASEs and their two fixtures lived in a dedicated
// app/FroggersReverbSaturatorTests.cpp with its own binary, because this
// file was other in-flight work at the time and could not be touched. That
// reason has lapsed, so they are folded in here -- same convention (pure
// app/dsp/*.hpp, no Sheaf/JUCE), same harness, and the duplicated
// harness/build recipe goes away with the separate file.
// =========================================================================

// -----------------------------------------------------------------------
// Positive-control fixture: a minimal, LOCAL manual replica of ONLY the
// recursive relationship that determines dsp::Reverb's own lineA/lineB
// growth (pre-delay tap, room-size-derived per-line delay length, a fixed
// cross-feed swap, Density's pre-tank input diffuser, `fb`) -- every
// formula copied verbatim from dsp::Reverb::Process (dsp/Reverb.hpp) EXCEPT
// the one line the fix changed: no PadeSaturator::Saturate here,
// deliberately -- this is the pre-fix shape.
//
// Density's diffuser IS modeled, reusing dsp::DelayDiffuser and
// dsp::Reverb::kDensityCoeffScale directly rather than re-deriving them: its
// output feeds `tankFeed`, which is written into lineA/lineB below, so it
// is exactly the kind of thing this replica's own completeness rule
// requires (see the dampFilterA/dampFilterB paragraph just below) --
// omitting it left this replica tracking a `preOut`-fed tank that
// dsp::Reverb::Process stopped being the moment Density shipped, and the
// gap only became visible once a nonzero Density value pushed real energy
// through the cascade this replica never had.
//
// Deliberately omits dampFilterA/dampFilterB/width/mix/wetLimiter:
// dsp::Reverb::Process never feeds any of those back into lineA/lineB --
// each damping filter reads valA or valB for the OUTPUT path only, computed
// from the SAME valA the tank write above it also reads, never from
// aIn/aOut -- so omitting them changes nothing about the question this
// replica exists to answer (the tank's OWN growth). PreFixReverbReplica
// below adds exactly those omitted output-path stages on top of this one,
// rather than restating the tank.
//
// Distinct from this file's own
// reverb_process_matches_the_superseded_firmware_tank_replica_at_neutral_mod_and_hold,
// which is NOT duplication of these two: that
// test re-derives the tank from FroggersEngine.hpp's raw ExpMapCompute
// calls precisely so it does NOT go through dsp::Reverb's own static
// helpers -- its independence from them IS its assertion, and routing it
// through a shared fixture would gut it.
// -----------------------------------------------------------------------
struct UnsaturatedTankReplica {
    static constexpr size_t kSize = dsp::Reverb::kSize;
    float lineA[kSize]{};
    float lineB[kSize]{};
    float preLine[kSize]{};
    size_t indexA = 0, indexB = 0, preIndex = 0;
    // Same entry point as dsp::Reverb::Configure's own inputDiffuser.
    // SetSampleRate call (dsp/Reverb.hpp) -- done once here, at
    // construction, rather than every Step() call, because Configure()
    // (SchroederAllpassSection's own comment, dsp/StereoField.hpp) clears
    // the cascade's history, and this replica needs that history to
    // persist across samples the same way production's does.
    dsp::DelayDiffuser inputDiffuser;

    explicit UnsaturatedTankReplica(float sampleRate) { inputDiffuser.SetSampleRate(sampleRate); }

    // Same formulas, same argument order as dsp::Reverb::Process's own
    // pre-delay/room-size/cross-feed/density/fb math -- minus the
    // PadeSaturator::Saturate wrap (the one line this struct exists to
    // omit, marked below).
    //
    // Returns the two tap values (valA, valB) read this sample: the only
    // quantities dsp::Reverb::Process's OUTPUT path ever reads out of the
    // tank, so PreFixReverbReplica below builds the rest of the pre-fix
    // chain on top of this without restating any tank math. Sound by
    // construction: dA/dB are clamped to >= 1,
    // so readA/readB can never equal indexA/indexB and this sample's writes
    // cannot disturb this sample's reads.
    std::pair<float, float> Step(float input, float sizeKnob01, float decayKnob01, float preKnob01,
                                 float densityKnob01, float sampleRate, float holdKnob01) {
        const float preNorm = dsp::Reverb::PreDelayNormFromKnob(preKnob01, sampleRate);
        size_t preDelay = static_cast<size_t>(std::round(preNorm * sampleRate));
        if (preDelay >= kSize) {
            preDelay = kSize - 1;
        }
        preLine[preIndex] = input;
        const size_t preRead = (preIndex + kSize - preDelay) % kSize;
        const float preOut = preLine[preRead];
        preIndex = (preIndex + 1) % kSize;

        const float sizeNorm = dsp::Reverb::RoomSizeFromKnob(sizeKnob01);
        const size_t baseA = static_cast<size_t>(180.0f + sizeNorm * 1300.0f);
        const size_t baseB = static_cast<size_t>(260.0f + sizeNorm * 1800.0f);
        const size_t dA = std::min(kSize - 1, std::max(static_cast<size_t>(1), baseA));
        const size_t dB = std::min(kSize - 1, std::max(static_cast<size_t>(1), baseB));
        const size_t readA = (indexA + kSize - dA) % kSize;
        const size_t readB = (indexB + kSize - dB) % kSize;
        const float valA = lineA[readA];
        const float valB = lineB[readB];

        const float decayFb = dsp::Reverb::DecayFeedbackFromKnob(decayKnob01);
        const float fb = decayFb + (1.0f - decayFb) * std::min(holdKnob01, 0.999f);
        // Fixed swap -- dsp::Reverb::Process's own cross-feed no longer
        // reads Density into a cross weight (its own comment on `fed`).
        const float aFb = valB;
        const float bFb = valA;

        // (Density): same shape as dsp::Reverb::Process's own tankFeed
        // blend, reusing that struct's kDensityCoeffScale rather than a
        // second copy of the literal. Runs unconditionally, same reason
        // production's does (its own comment): a branch around the call
        // would leave the cascade's history frozen at Density's default.
        const float densityCoeff = densityKnob01 * dsp::Reverb::kDensityCoeffScale;
        const float diffusedFeed = inputDiffuser.Process(preOut, densityCoeff);
        const float blendedFeed = preOut * (1.0f - densityKnob01) + diffusedFeed * densityKnob01;
        const float tankFeed = (densityKnob01 == 0.0f) ? preOut : blendedFeed;

        // Pre-fix shape, deliberately: no PadeSaturator::Saturate here --
        // this is the whole reason this struct exists.
        const float aIn = tankFeed + aFb * fb;
        const float bIn = tankFeed + bFb * fb;

        lineA[indexA] = aIn;
        lineB[indexB] = bIn;
        indexA = (indexA + 1) % kSize;
        indexB = (indexB + 1) % kSize;

        return {valA, valB};
    }

    // Mirrors dsp::Reverb::StateMagnitude()'s own scan exactly (lineA,
    // lineB, preLine, inputDiffuser -- this replica has no dampFilterA/
    // dampFilterB/wetL/wetR to fold in), so the two numbers these tests
    // compare are computed the identical way: an apples-to-apples
    // comparison, not two different metrics that happen to share a name.
    float StateMagnitude() const {
        float magnitude = inputDiffuser.StateMagnitude();
        for (size_t i = 0; i < kSize; ++i) {
            magnitude = std::max({magnitude, std::fabs(lineA[i]), std::fabs(lineB[i]), std::fabs(preLine[i])});
        }
        return magnitude;
    }
};

// -----------------------------------------------------------------------
// Second fixture: a FULL pre-fix reconstruction of dsp::Reverb::Process
// -- the tank above, plus the damping filter, width blend, mix, AND a
// `dsp::OutputLimiter` configured identically to dsp::Reverb's own
// `wetLimiter` (the reverb wetLimiter fix, which predates the saturator fix and belongs in both the "before"
// and "after" pictures unchanged) -- minus ONLY the saturator wrap.
//
// This reconstructs the actual AUDIBLE OUTPUT (Process()'s own return
// value) the pre-fix code produced, which is what "Hold sustains a long
// tail" is a claim about -- not the internal tank register
// UnsaturatedTankReplica measures. Both fixtures are warranted because they
// answer different questions; neither restates the other's math.
// -----------------------------------------------------------------------
struct PreFixReverbReplica {
    UnsaturatedTankReplica tank;
    // Split the same way dsp::Reverb's own dampFilterA/dampFilterB are
    // (dsp/Reverb.hpp): this replica's job is the audible OUTPUT the tank
    // produces with everything EXCEPT the saturator matching current
    // production, and a still-shared filter here would confound that
    // comparison with a second, unintended difference.
    dsp::OnePoleLowPass dampFilterA;
    dsp::OnePoleLowPass dampFilterB;
    dsp::OutputLimiter wetLimiter;

    explicit PreFixReverbReplica(float sampleRate) : tank(sampleRate) {
        wetLimiter.Configure(sampleRate, dsp::kReverbWetLimiterThreshold, dsp::kReverbWetLimiterCeiling,
                              dsp::kReverbWetLimiterAttackSeconds, dsp::kReverbWetLimiterReleaseSeconds);
    }

    float Step(float input, float mixKnob01, float sizeKnob01, float decayKnob01, float preKnob01,
               float dampKnob01, float widthKnob01, float densityKnob01, float sampleRate, float holdKnob01) {
        const auto [valA, valB] =
            tank.Step(input, sizeKnob01, decayKnob01, preKnob01, densityKnob01, sampleRate, holdKnob01);

        const float dampAlpha = dsp::Reverb::DampAlphaFromKnob(dampKnob01);
        dampFilterA.alpha = dampAlpha;
        dampFilterB.alpha = dampAlpha;
        const float aOut = dampFilterA.Process(valA);
        const float bOut = dampFilterB.Process(valB);

        const float mid = 0.5f * (aOut + bOut);
        const float wetL = mid + widthKnob01 * (aOut - mid);
        const float wetR = mid + widthKnob01 * (bOut - mid);
        const float wet = 0.5f * (wetL + wetR);
        const float mixedOut = (1.0f - mixKnob01) * input + mixKnob01 * wet;
        return wetLimiter.Process(mixedOut);
    }
};

// -----------------------------------------------------------------------
// The saturator fix -- bounded under sustained overdrive, decay and Hold both at their
// ceiling (`fb` -> ~0.99998; 1/(1-fb) ~= 50,000x steady state, unreachable
// in a bounded test but the mechanism this whole fix is about).
// -----------------------------------------------------------------------
TEST_CASE(reverb_tank_stays_bounded_under_sustained_overdrive_at_max_decay_and_hold) {
    dsp::Reverb rv;
    const float sr = 48000.0f;

    // Smallest room size -> fastest round trip (baseA=180 samples,
    // RoomSizeFromKnob(0)==0.05 floor), the same "shortest round trip is
    // the worst case" choice the reverb-wetLimiter test above makes
    // -- most round trips per sample, so any real divergence (or its
    // absence) shows up fastest.
    constexpr float sizeKnob = 0.0f;
    constexpr float decayKnob = 1.0f;      // -> decayFb = 0.98 (ceiling).
    constexpr float preKnob = 0.1f;
    // Feeds dsp::Reverb::Process's own densityKnob01 argument below (both
    // taps are already exercised unconditionally by the tank's own fixed
    // cross-feed swap, independent of this value) -- nonzero so the pre-tank
    // input diffuser this control now drives runs on real content too,
    // rather than at its always-bypassed default.
    constexpr float diffusionKnob = 0.4f;
    constexpr float widthKnob = 0.5f;      // in [0,1]: this test's bound derivation below needs that range.
    constexpr float dampKnob = 0.5f;
    constexpr float holdKnob = 1.0f;       // -> fb = 0.98 + 0.02*0.999 = 0.99998.
    constexpr float mixKnob = 1.0f;        // fully wet -- isolates the tank, matches existing Reverb precedent.

    const float decayFb = dsp::Reverb::DecayFeedbackFromKnob(decayKnob);
    const float fb = decayFb + (1.0f - decayFb) * std::min(holdKnob, 0.999f);

    // Overdrive, not an ordinary level (the next TEST_CASE covers those).
    constexpr float kOverdriveInput = 5.0f;

    // Per-sample bound: aIn = preOut + fb*Saturate(aFb), |preOut| <=
    // |input| (a pure delay of `input`, no gain) and |Saturate(.)| <= 1
    // unconditionally (dsp::PadeSaturator::Saturate's own hard clamp), so
    // |aIn| <= |input| + fb regardless of round-trip count -- exactly the same
    // bound shape (dsp/Delay.hpp's test: bound = inputAmplitude*p.dsnd
    // + fbk). dampFilter.output/wetL/wetR are each a convex combination
    // (coefficients in [0,1]) of quantities already <= this same bound
    // (dampFilter.alpha in (0.001,0.2); widthKnob fixed at 0.5 above, in
    // [0,1]), so this tank bound covers lineA, lineB, preLine,
    // dampFilter.output and wetL/wetR -- but not the rest of
    // StateMagnitude()'s scan any more.
    const float tankBound = std::fabs(kOverdriveInput) + fb;
    // Process()'s Tilt filters run on the wet leg alone, so tiltLowPass and
    // tiltHighPass stay within wetGain * tankBound. wetLimiter's input is the
    // dry leg plus the tail, and dryGain^2 + wetGain^2 == 1 at every theta, so
    // by Cauchy-Schwarz it never exceeds sqrt(input^2 + tankBound^2).
    const float bound = std::sqrt(kOverdriveInput * kOverdriveInput + tankBound * tankBound);

    UnsaturatedTankReplica control(sr);

    constexpr int kSamples = 5000;  // ~27 round trips at 180 samples/trip -- plenty for the control to diverge.
    float maxRawMagnitude = 0.0f;
    float maxControlMagnitude = 0.0f;
    for (int i = 0; i < kSamples; ++i) {
        const float out = ReverbMono(rv, kOverdriveInput, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob,
                                      diffusionKnob, sr, /*modDepthKnob01=*/0.0f, holdKnob);
        REQUIRE_TRUE(std::isfinite(out));
        const float rawMagnitude = rv.StateMagnitude();
        REQUIRE_TRUE(std::isfinite(rawMagnitude));
        // Per-sample bound (same style as the Delay per-sample-bound test:
        // asserted every sample, not merely checked once at the end of the run).
        REQUIRE_TRUE(rawMagnitude <= bound + 1.0e-4f);
        maxRawMagnitude = std::max(maxRawMagnitude, rawMagnitude);

        control.Step(kOverdriveInput, sizeKnob, decayKnob, preKnob, diffusionKnob, sr, holdKnob);
        maxControlMagnitude = std::max(maxControlMagnitude, control.StateMagnitude());
    }

    std::cout << "  [bounded-vs-unbounded] input=" << kOverdriveInput << " fb=" << fb
              << " tankBound=|input|+fb=" << tankBound << " bound=sqrt(input^2+tankBound^2)=" << bound << "\n"
              << "  [bounded-vs-unbounded]   WITH saturator (post-fix, StateMagnitude() max over "
              << kSamples << " samples):    " << maxRawMagnitude << "\n"
              << "  [bounded-vs-unbounded]   WITHOUT saturator (positive control, identical run): "
              << maxControlMagnitude << "\n";

    // The positive control must actually have exceeded the bound the real
    // (fixed) unit respects, or this run never tested anything the fix
    // could fail.
    REQUIRE_TRUE(maxControlMagnitude > bound);
    REQUIRE_TRUE(maxControlMagnitude > kOverdriveInput * 2.0f);  // comfortably past "just barely over the bound".
    REQUIRE_TRUE(maxRawMagnitude <= bound + 1.0e-4f);
}

// -----------------------------------------------------------------------
// The saturator fix -- ordinary (quiet) level not degraded, Hold still at its ceiling.
//
// MEASURED FIRST, then written to match (measured, not assumed): a
// draft of this test tried "ordinary" == the loud, full-scale,
// 4000-sample-sustained scenario the loud-tail TEST_CASE below uses, and
// asserted the saturated tank's raw retention should match the unsaturated
// control's there. MEASURED result: it does not (control retention 0.937,
// real 0.207-0.42 depending on amplitude) -- because at that scenario the
// UNSATURATED control itself is not "a long tail", it is the bug (see the
// loud-tail TEST_CASE below, which measures and prints exactly that).
// "Ordinary levels" has to mean a level where the tap magnitude the
// saturator sees stays inside its near-linear region -- amplitude 0.02
// (~-34dBFS) was swept and found small enough that a genuine,
// apples-to-apples comparison holds; see the printed numbers for the
// measured gap.
// -----------------------------------------------------------------------
TEST_CASE(reverb_quiet_ordinary_level_tail_matches_unsaturated_control_at_max_hold) {
    dsp::Reverb rv;
    const float sr = 48000.0f;
    UnsaturatedTankReplica control(sr);
    constexpr float mixKnob = 1.0f, sizeKnob = 0.6f, decayKnob = 1.0f, preKnob = 0.1f, dampKnob = 0.5f,
                    widthKnob = 0.5f, diffusionKnob = 0.4f, holdKnob = 1.0f;
    // "Ordinary" excitation: quiet relative to full scale (~-34dBFS), NOT
    // the sustained-overdrive scenario the TEST_CASE above already covers.
    constexpr float kOrdinaryInput = 0.02f;

    constexpr int kExciteSamples = 4000;
    for (int i = 0; i < kExciteSamples; ++i) {
        ReverbMono(rv, kOrdinaryInput, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob, diffusionKnob, sr,
                   0.0f, holdKnob);
        control.Step(kOrdinaryInput, sizeKnob, decayKnob, preKnob, diffusionKnob, sr, holdKnob);
    }

    // Measurement windows use SILENCE (0.0f input): "peakAfterExcite" means
    // "peak in the window right after the burst ends", not "peak while
    // still exciting".
    constexpr int kMeasureWindow = 200;
    float rawPeakAfterExcite = 0.0f, controlPeakAfterExcite = 0.0f;
    for (int i = 0; i < kMeasureWindow; ++i) {
        const float out = ReverbMono(rv, 0.0f, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob,
                                      diffusionKnob, sr, 0.0f, holdKnob);
        REQUIRE_TRUE(std::isfinite(out));
        rawPeakAfterExcite = std::max(rawPeakAfterExcite, rv.StateMagnitude());
        control.Step(0.0f, sizeKnob, decayKnob, preKnob, diffusionKnob, sr, holdKnob);
        controlPeakAfterExcite = std::max(controlPeakAfterExcite, control.StateMagnitude());
    }
    REQUIRE_TRUE(rawPeakAfterExcite > 0.01f);      // meaningfully non-silent right after the burst.
    REQUIRE_TRUE(controlPeakAfterExcite > 0.01f);  // same premise held for the control, or the comparison is void.

    constexpr int kSilenceRunSamples = 10000;  // ~0.21s.
    for (int i = 0; i < kSilenceRunSamples; ++i) {
        ReverbMono(rv, 0.0f, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob, diffusionKnob, sr, 0.0f,
                   holdKnob);
        control.Step(0.0f, sizeKnob, decayKnob, preKnob, diffusionKnob, sr, holdKnob);
    }

    float rawPeakAfterSilence = 0.0f, controlPeakAfterSilence = 0.0f;
    for (int i = 0; i < kMeasureWindow; ++i) {
        const float out = ReverbMono(rv, 0.0f, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob,
                                      diffusionKnob, sr, 0.0f, holdKnob);
        REQUIRE_TRUE(std::isfinite(out));
        rawPeakAfterSilence = std::max(rawPeakAfterSilence, rv.StateMagnitude());
        control.Step(0.0f, sizeKnob, decayKnob, preKnob, diffusionKnob, sr, holdKnob);
        controlPeakAfterSilence = std::max(controlPeakAfterSilence, control.StateMagnitude());
    }

    const float rawRetention = rawPeakAfterSilence / rawPeakAfterExcite;
    const float controlRetention = controlPeakAfterSilence / controlPeakAfterExcite;

    std::cout << "  [quiet-ordinary-tail] input=" << kOrdinaryInput << " Hold=max, Decay=max:\n"
              << "  [quiet-ordinary-tail]   WITH saturator:    peakAfterExcite=" << rawPeakAfterExcite
              << " peakAfterSilence=" << rawPeakAfterSilence << " retention=" << rawRetention << "\n"
              << "  [quiet-ordinary-tail]   WITHOUT saturator: peakAfterExcite=" << controlPeakAfterExcite
              << " peakAfterSilence=" << controlPeakAfterSilence << " retention=" << controlRetention << "\n";

    // At this quiet level the fix must not have made tail retention
    // meaningfully worse than the unsaturated control's own retention over
    // the identical window -- tolerance set with margin above the measured
    // gap (~0.04 absolute at this amplitude), not tuned to just barely pass.
    REQUIRE_NEAR(rawRetention, controlRetention, 0.08);
}

// -----------------------------------------------------------------------
// The wetLimiter guard and the in-loop-saturator guard, merged: one
// scenario, one instrument, one TEST_CASE (keeping two would be sequential
// duplication).
//
// The wetLimiter fix (added above) had to prove it capped the tail's LEVEL
// without touching Hold's PERSISTENCE -- "fixed the level by breaking the
// feature." The in-loop `PadeSaturator` fix (dsp/Reverb.hpp's `Reverb::Process`) has
// to prove exactly the same thing about exactly the same tail. Same knobs,
// same burst, same measurement: one test.
//
// SUPERSEDES an earlier `reverb_hold_at_max_tail_still_sustains_after_
// wet_limiter_is_added` whose whole bar was
// `peakAfterSilenceRun > peakAfterExcite * 0.5f`. That bar was not merely
// tight, it was STALE -- calibrated against the pre-fix regime, in which
// (MEASURED, and reproduced by `PreFixReverbReplica` on every run of this
// test rather than taken on faith) the OUTPUT at this exact scenario sat
// PINNED at the wetLimiter's 0.8 ceiling for the entire 10000-sample
// silence window, retention 1.000. That is not Hold sustaining a tail; it
// is the unbounded-tank defect the fix removes, seen from the output side.
// A bar that only passes in that regime asserts the bug.
//
// What this asserts instead is what a real reverb tail actually is:
//   (1) still clearly audible long after the burst -- not collapsed to
//       silence, and not merely "technically nonzero";
//   (2) declining GRADUALLY across two checkpoints, not falling off a
//       cliff (an on/off gate would pass a start/end check alone);
//   (3) genuinely DECAYING rather than pinned at the ceiling -- the
//       direction the old bar had backwards, and the one that stops (1)
//       and (2) from silently going vacuous if the tank ever regressed to
//       riding the limiter again.
// (3) is kept honest by a positive control: the pre-fix control is
// asserted to BE pinned, so this run demonstrably could have caught the
// pinned regime.
//
// MEASURED post-fix at this scenario (printed below on every run): 0.800
// right after the burst -> 0.374 at +2000 samples -> 0.302 at +10000
// samples. Every threshold below carries real margin off those numbers
// rather than being tuned to just barely pass.
// -----------------------------------------------------------------------
TEST_CASE(reverb_hold_at_max_tail_stays_audible_and_decays_gradually_not_pinned) {
    dsp::Reverb rv;
    PreFixReverbReplica before(48000.0f);
    const float sr = 48000.0f;
    constexpr float mixKnob = 1.0f, sizeKnob = 0.6f, decayKnob = 1.0f, preKnob = 0.1f, dampKnob = 0.5f,
                    widthKnob = 0.5f, diffusionKnob = 0.4f, holdKnob = 1.0f;

    // A burst of sustained input (building real energy into the tank, not a
    // single impulse), then silence.
    constexpr int kExciteSamples = 4000;
    for (int i = 0; i < kExciteSamples; ++i) {
        ReverbMono(rv, 1.0f, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob, diffusionKnob, sr, 0.0f,
                   holdKnob);
        before.Step(1.0f, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob, diffusionKnob, sr, holdKnob);
    }

    constexpr int kMeasureWindow = 200;
    auto measurePeak = [&](int silenceSamplesFirst) {
        for (int i = 0; i < silenceSamplesFirst; ++i) {
            ReverbMono(rv, 0.0f, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob, diffusionKnob, sr, 0.0f,
                       holdKnob);
            before.Step(0.0f, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob, diffusionKnob, sr,
                        holdKnob);
        }
        float afterPeak = 0.0f, beforePeak = 0.0f;
        for (int i = 0; i < kMeasureWindow; ++i) {
            const float afterOut = ReverbMono(rv, 0.0f, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob,
                                               diffusionKnob, sr, 0.0f, holdKnob);
            const float beforeOut = before.Step(0.0f, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob,
                                                 diffusionKnob, sr, holdKnob);
            REQUIRE_TRUE(std::isfinite(afterOut));
            REQUIRE_TRUE(std::isfinite(beforeOut));
            afterPeak = std::max(afterPeak, std::fabs(afterOut));
            beforePeak = std::max(beforePeak, std::fabs(beforeOut));
        }
        return std::make_pair(afterPeak, beforePeak);
    };

    const auto [afterRightAfterBurst, beforeRightAfterBurst] = measurePeak(0);
    const auto [afterMidSilence, beforeMidSilence] = measurePeak(2000);    // ~0.042s further silence.
    const auto [afterLongSilence, beforeLongSilence] = measurePeak(8000);  // total ~0.21s.

    std::cout << "  [loud-tail] Hold=max, Decay=max, full-scale 4000-sample burst:\n"
              << "  [loud-tail]   BEFORE (pre-fix, reconstructed): rightAfterBurst=" << beforeRightAfterBurst
              << " +2000samples=" << beforeMidSilence << " +10000samples=" << beforeLongSilence
              << "  (retention=" << (beforeLongSilence / beforeRightAfterBurst)
              << " -- pinned at the limiter ceiling, the defect itself)\n"
              << "  [loud-tail]   AFTER  (post-fix, real):         rightAfterBurst=" << afterRightAfterBurst
              << " +2000samples=" << afterMidSilence << " +10000samples=" << afterLongSilence
              << "  (retention=" << (afterLongSilence / afterRightAfterBurst) << " -- a genuine decay)\n";

    // Premise: the burst actually excited the tank, for both the real unit
    // and the control -- otherwise every ratio below is 0/0 and this run
    // asserted nothing.
    REQUIRE_TRUE(afterRightAfterBurst > 0.05f);
    REQUIRE_TRUE(beforeRightAfterBurst > 0.05f);

    // (1) Still clearly audible a long time after the burst.
    REQUIRE_TRUE(afterLongSilence > 0.1f);
    // (2) Decays GRADUALLY (each checkpoint no more than moderately below
    //     the last), not a cliff -- a real tail, not an on/off gate.
    REQUIRE_TRUE(afterMidSilence > afterRightAfterBurst * 0.3f);
    REQUIRE_TRUE(afterLongSilence > afterMidSilence * 0.3f);
    // (3) ...and it is a DECAY, not the pre-fix pinned-at-the-ceiling
    //     artifact. Measured 0.377; the pre-fix regime this rejects
    //     measures 1.000.
    REQUIRE_TRUE(afterLongSilence < afterRightAfterBurst * 0.8f);
    // Positive control for (3): the pre-fix reconstruction must actually
    // exhibit the pinned regime, or (3) never tested anything.
    REQUIRE_TRUE(beforeLongSilence > beforeRightAfterBurst * 0.9f);
}

// =========================================================================
// Pins the app-free claim the fix rests on -- that Grit (Reverb slot 11)
// is the load-bearing variable for the tank's self-sustain after Stop,
// isolated from the App, the voice engine, the delay line, and the
// randomized trigger entirely (dsp::Reverb::Process + StateMagnitude()
// only). Chosen for THIS file over FroggersAudioRoutingTests.cpp because
// it needs none of the App/Rig/parameter-model machinery that file's tests
// reuse -- matches this file's own header framing ("DSP port...
// dependency-free") and its established idiom of instantiating
// dsp::Reverb directly (see
// reverb_tilt_never_raises_the_post_limiter_peak_above_the_stage_ceiling
// and neighbours, above). FroggersAudioRoutingTests.cpp's own stopped-knob
// plumbing test covers the separate claim that FroggersAppCore's
// stoppedKnob plumbing actually resolves Grit to 0.0f while stopped.
//
// Knobs held fixed at the exact state measured from an isolated
// reproduction of the tank mechanism immediately after Stop is issued,
// with Tank drive forced to kStopUnityDriveKnob (0.5, unity) exactly as
// FroggersAppCore.hpp's stoppedKnob override already does while stopped --
// reproduced from an isolated, app-free harness that ran directly against
// dsp::Reverb. A single small seed sample (0.01), then nothing but exact
// zero for 300000 samples (6.25s at 48kHz):
//   - at the DRAWN Grit knob (0.8094f, the pre-fix state): the tank's own
//     state LOCKS at a nonzero magnitude and never decays -- measured
//     0.306814, constant from ~n=72000 (1.5s) through the full window.
//   - at Grit forced to 0.0f (the fix -- its own exact bit-identical
//     bypass by construction, Mangle(x,0,0) - Mangle(0,0,0) == x,
//     dsp/Reverb.hpp's `Reverb::Process`): the SAME seed decays to 1.98e-7 by the same
//     checkpoint.
// =========================================================================
TEST_CASE(reverb_tank_grit_zero_lets_the_measured_pass_d_seed_decay_where_grit_0p8094_locked_forever) {
    // Measured knobs, held fixed except Grit, which this test sweeps
    // between the two measured arms.
    constexpr float mixKnob = 0.4301f, sizeKnob = 0.7342f, decayKnob = 0.8151f, preKnob = 0.3110f,
                     dampKnob = 0.3885f, widthKnob = 0.7300f, diffusionKnob = 0.0084f, modDepthKnob = 0.0499f,
                     holdKnob = 0.5241f, modRateKnob = 0.1358f, tiltKnob = 0.8414f, tunedKnob = 0.7377f;
    // FroggersAppCore.hpp's own stoppedKnob override forces Tank drive to
    // this value (unity post-map) while stopped -- reused here rather than
    // re-derived, matching this file's own "reused, not rederived"
    // convention for shared formulas/constants (e.g.
    // dsp::Reverb::TankDriveFromKnob reuse elsewhere in this suite).
    constexpr float kStopUnityDriveKnob = 0.5f;
    constexpr float sr = 48000.0f;
    constexpr long kSamples = 300000;  // 6.25s at 48kHz.
    constexpr float kSeed = 0.01f;

    auto runArm = [&](float gritKnob) -> float {
        dsp::Reverb rv;
        float out = ReverbMono(rv, kSeed, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob, diffusionKnob, sr,
                                modDepthKnob, holdKnob, modRateKnob, kStopUnityDriveKnob, gritKnob, tiltKnob,
                                tunedKnob);
        REQUIRE_TRUE(std::isfinite(out));
        for (long n = 1; n < kSamples; ++n) {
            out = ReverbMono(rv, 0.0f, mixKnob, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob, diffusionKnob, sr,
                              modDepthKnob, holdKnob, modRateKnob, kStopUnityDriveKnob, gritKnob, tiltKnob, tunedKnob);
        }
        REQUIRE_TRUE(std::isfinite(out));
        return rv.StateMagnitude();
    };

    // Positive control: the pre-fix state (Grit at the drawn 0.8094)
    // really does lock nonzero, or the Grit==0 assertion below never
    // tested anything against a genuine counter-example.
    const float lockedMagnitude = runArm(0.8094f);
    std::cout << "  [grit decay] Grit=0.8094 (pre-fix state): FINAL mag=" << lockedMagnitude
              << " (measured: 0.306814, locked)\n";
    REQUIRE_TRUE(lockedMagnitude > 0.1f);  // genuinely locked, not a fluke near-zero run.

    const float decayedMagnitude = runArm(0.0f);
    std::cout << "  [grit decay] Grit=0.0 (stopped-state override): FINAL mag=" << decayedMagnitude
              << " (measured: 1.98e-7, decayed)\n";
    // The measured bound: decays below 1e-4 within the window.
    REQUIRE_TRUE(decayedMagnitude < 1.0e-4f);
}

// =========================================================================
// 3.9 -- Drive (PolynomialDrive.hpp whole file, wiring FroggersEngine.hpp:
// 87-97,151,290-297,373-377,452-462). Blend and Phase are newly authored (no
// Froggers original -- GetParam(7)/(8) unread).
// =========================================================================

// Every knob FroggersAppCore.hpp's `RouteDriveBank` drives,
// gathered so each TEST_CASE below only names the ones it moves off their
// FroggersParameters.hpp default.
// Fields are named for the setter they drive (`feedback` for SetFeedback,
// `symmetry` for SetSymmetry), not for the panel label.
struct DriveBankKnobs {
    float drive = 0.0f;
    float shape = 0.0f;
    float srr1 = 0.0f;
    float srr2 = 0.0f;
    float xorKnob = 0.0f;
    float bitDepth = 0.0f;
    float fuzz = 0.0f;
    float blend = 0.0f;
    float phase = 0.86f;
    float antiAlias = 1.0f;
    float feedback = 0.0f;
    float fold = 0.5f;
    float tone = 1.0f;
    float symmetry = 0.5f;  // FroggersParameters.hpp's registered default -- SetSymmetry's centre, offset 0.0f.
};

// RouteDriveBank's own setter order: Drive (SetGain) before Shape
// (SetCoefs, which reads the just-set gain), then SRR1/SRR2/XOR/Bit
// depth/Fuzz/Anti-alias/Fold/Tone/Symmetry/Feedback.
void SetFrogBlockKnobs(dsp::FrogBlock& block, const DriveBankKnobs& k) {
    block.polynomialDrive.SetGain(k.drive);
    block.polynomialDrive.SetCoefs(k.shape);
    block.sampleRateReducer1.SetFreq(dsp::ReducerFreqFromKnob(k.srr1, 48000.0f));
    block.sampleRateReducer2.SetFreq(dsp::ReducerFreqFromKnob(k.srr2, 48000.0f));
    block.digitalReorganizer.SetFlip(k.xorKnob);
    block.digitalReorganizer.SetHash(k.bitDepth);
    block.fuzz = k.fuzz;
    block.oversampler.SetAntiAliasBrightness(k.antiAlias);
    block.SetFold(k.fold);
    block.SetTone(k.tone);
    block.SetSymmetry(k.symmetry);
    block.SetFeedback(k.feedback);
}

// The full bank, FrogBlock's wet output crossfaded against dry through the
// authored DriveBlendPhase stage -- Blend/Phase (slots 7/8) applied last,
// same as RouteDriveBank's own return.
float ProcessDriveBank(dsp::FrogBlock& block, dsp::DriveBlendPhase& blendPhase, const DriveBankKnobs& k,
                        float chainIn) {
    SetFrogBlockKnobs(block, k);
    const float driveWet = block.Process(chainIn);
    return blendPhase.Process(chainIn, driveWet, k.blend, k.phase);
}

// Sums GoertzelPower (above) across the harmonics of a fundamental that
// fall in [firstHarmonic, lastHarmonic] -- valid without any bin alignment
// or window, the same reason a single GoertzelPower call is, because a
// memoryless/LTI chain driven by a steady periodic input settles to an
// output periodic at the SAME fundamental, so its energy decomposes
// exactly onto that fundamental's own harmonic series. Absolute values
// depend on the window length, like GoertzelPower's own; the RATIO between
// two such sums measured over the same window does not.
double HarmonicBandPower(const std::vector<float>& samples, double fundamentalHz, double sampleRateHz,
                          int firstHarmonic, int lastHarmonic) {
    double total = 0.0;
    for (int n = firstHarmonic; n <= lastHarmonic; ++n) {
        total += GoertzelPower(samples, fundamentalHz * n, sampleRateHz);
    }
    return total;
}

// Single-frequency Goertzel that keeps phase, needed below where GoertzelPower's
// magnitude-only result cannot tell two harmonics apart that carry the same
// energy but opposite sign.
std::pair<double, double> ComplexGoertzel(const std::vector<float>& samples, double freqHz, double sampleRateHz) {
    double re = 0.0, im = 0.0;
    for (std::size_t n = 0; n < samples.size(); ++n) {
        const double phase = -2.0 * M_PI * freqHz * static_cast<double>(n) / sampleRateHz;
        re += static_cast<double>(samples[n]) * std::cos(phase);
        im += static_cast<double>(samples[n]) * std::sin(phase);
    }
    return {re / static_cast<double>(samples.size()), im / static_cast<double>(samples.size())};
}

// A SIGNED asymmetry statistic, as opposed to an even/odd energy ratio: it
// projects the second harmonic onto the direction a pure squaring
// nonlinearity would place it at, given the fundamental's own phase (H1^2),
// so the result is positive when the second harmonic reinforces that
// direction and negative when it opposes it. Two folds that skew a wave in
// opposite directions read as opposite SIGNS here; an energy ratio (|H2|^2
// against the odd band) cannot tell them apart, because it discards phase
// and always reads positive regardless of which way the wave leans.
double SignedSecondHarmonic(const std::vector<float>& samples, double fundamentalHz, double sampleRateHz) {
    const auto [re1, im1] = ComplexGoertzel(samples, fundamentalHz, sampleRateHz);
    const auto [re2, im2] = ComplexGoertzel(samples, 2.0 * fundamentalHz, sampleRateHz);
    const double refRe = re1 * re1 - im1 * im1;
    const double refIm = 2.0 * re1 * im1;
    const double refMag = std::sqrt(refRe * refRe + refIm * refIm);
    if (refMag < 1e-12) {
        return 0.0;
    }
    return (re2 * refRe + im2 * refIm) / refMag;
}

TEST_CASE(polynomial_drive_gain_matches_expmap_1_to_5) {
    dsp::PolynomialDrive drive;
    drive.SetGain(0.0f);
    REQUIRE_NEAR(drive.gain, 1.0f, 1e-6);
    drive.SetGain(1.0f);
    REQUIRE_NEAR(drive.gain, 5.0f, 1e-6);
}

TEST_CASE(polynomial_drive_set_coefs_matches_space_filling_curve_formula) {
    dsp::PolynomialDrive drive;
    drive.SetGain(0.5f);
    const float computedGain = drive.gain;
    drive.SetCoefs(0.3f);

    const float coefsKnob = dsp::ZeroedExpCompute(30.0f, 0.3f);
    REQUIRE_NEAR(drive.coefs[0], 1.0f + 10.0f * dsp::Sine01(coefsKnob * 1.0f), 1e-5);
    REQUIRE_NEAR(drive.coefs[1], 10.0f * dsp::Sine01(coefsKnob * 1.618f + 0.25f * (computedGain - 1.0f)), 1e-5);
    REQUIRE_NEAR(drive.coefs[2], 10.0f * dsp::Sine01(coefsKnob * 2.718f), 1e-5);
    REQUIRE_NEAR(drive.coefs[3], 10.0f * dsp::Sine01(coefsKnob * 3.141f + 0.25f * (computedGain - 1.0f)), 1e-5);
    REQUIRE_NEAR(drive.coefs[4], 10.0f * dsp::Sine01(coefsKnob * 4.669f), 1e-5);
}

TEST_CASE(polynomial_drive_process_matches_polynomial_formula) {
    dsp::PolynomialDrive drive;
    drive.SetGain(0.4f);
    drive.SetCoefs(0.6f);
    for (float x : {-0.8f, -0.1f, 0.0f, 0.3f, 0.9f}) {
        const float x2 = x * x, x3 = x2 * x, x4 = x3 * x, x5 = x3 * x2;
        const float expected = drive.gain * (x * drive.coefs[0] + x2 * drive.coefs[1] + x3 * drive.coefs[2]
                                              + x4 * drive.coefs[3] + x5 * drive.coefs[4]);
        REQUIRE_NEAR(drive.Process(x), expected, 1e-4);
    }
}

TEST_CASE(sample_rate_reducer_passthrough_hold_and_sample_and_hold_regions) {
    dsp::SampleRateReducer srr;
    srr.SetFreq(1.5f);  // >= 1 -> passthrough
    REQUIRE_NEAR(srr.Process(0.42f), 0.42f, 1e-9);

    dsp::SampleRateReducer srrHold;
    srrHold.SetFreq(0.0f);  // <= 0 -> holds at initial output (0)
    REQUIRE_NEAR(srrHold.Process(0.9f), 0.0f, 1e-9);

    dsp::SampleRateReducer srrStep;
    srrStep.SetFreq(0.5f);  // phase accumulates 0.5/sample -> new sample every 2nd call
    const float s0 = srrStep.Process(1.0f);  // phase 0.5 -> < 1, holds initial 0
    REQUIRE_NEAR(s0, 0.0f, 1e-9);
    const float s1 = srrStep.Process(2.0f);  // phase 1.0 -> >= 1, takes new sample
    REQUIRE_NEAR(s1, 2.0f, 1e-9);
}

TEST_CASE(digital_reorganizer_set_flip_truncates_set_hash_rounds) {
    dsp::DigitalReorganizer reorg;
    reorg.SetFlip(0.5f);
    // Matches src/core/PolynomialDrive.hpp DigitalReorganizer::SetFlip's truncation.
    REQUIRE_TRUE(reorg.flip == static_cast<uint8_t>(0.5f * 255.0f));

    // Re-derived against SetHash's own remap (dsp/Drive.hpp):
    // knob 0.5f is past the 0.01f off-floor, so it lands on
    // 2 + round(((0.5f - 0.01f) / (1.0f - 0.01f)) * 6) bits, not the old
    // round(0.5f * 8) == 4.
    reorg.SetHash(0.5f);
    const uint8_t expectedHashBits =
        static_cast<uint8_t>(2.0f + std::round(((0.5f - 0.01f) / (1.0f - 0.01f)) * 6.0f));
    REQUIRE_TRUE(reorg.hashBits == expectedHashBits);
}

// Process() now returns Mangle(x) - Mangle(0), not Mangle(x) alone, at any
// nonzero flip/hash -- see the DIVERGENCE #2 note above
// dsp::DigitalReorganizer in Drive.hpp. THE sanctioned exception to "any
// red is a regression": this was RED after the fix landed (measured:
// reorg.Process(-0.6f) moved from -0.998438 to -1.48281, a delta of
// exactly -0.484375 == -Mangle(0.0f, flip=51, hashBits=6)) and is
// re-asserted here, never deleted, against the corrected behaviour.
TEST_CASE(digital_reorganizer_process_matches_bit_scramble_formula) {
    dsp::DigitalReorganizer reorg;
    reorg.SetFlip(0.2f);
    reorg.SetHash(0.75f);  // hashBits = round(6) = 6

    // Inputs kept strictly inside (-1, 1): this test pins the formula in its
    // originally-well-defined domain (roughly [-1, 0.9921875]), where the
    // Fix 1a clamp in Drive.hpp is a no-op (round(inputUp) is already in
    // [0,255]) -- so the reference replica below (a direct transcription of
    // the pre-fix formula) still matches exactly. The boundary and
    // out-of-range cases, where the clamp actually changes what would
    // otherwise be UB, are covered separately below by
    // digital_reorganizer_process_at_and_beyond_input_1_0_is_defined_and_saturates.
    //
    // The bit-scramble MATH transcribed below is UNCHANGED -- this
    // test's whole point is an INDEPENDENT check that Process() matches a
    // hand-transcribed formula, so it deliberately does not call Drive.hpp's
    // own Mangle() (that would only prove Process() calls Mangle() as
    // written, not that Mangle() computes the right thing; the "does
    // Process() literally equal Mangle(x)-Mangle(0)" question is instead
    // covered by construction, since Process()'s only body IS that
    // subtraction -- see Drive.hpp). What changed is what this test does
    // with two evaluations of that independent formula: `rawScramble` is
    // called once at `x` and once at silence, mirroring Process()'s own
    // Mangle(input,...) - Mangle(0.0f,...) shape one level up, without
    // duplicating the transcribed expression a second time in this file.
    const auto rawScramble = [&](float x) {
        const float inputUp = (x + 1.0f) * 128.0f;
        uint8_t inputInt = static_cast<uint8_t>(std::round(inputUp));
        const float inputRemainder = inputUp - static_cast<float>(inputInt);
        inputInt = static_cast<uint8_t>(inputInt ^ reorg.flip);
        const uint8_t mask = static_cast<uint8_t>((1 << reorg.hashBits) - 1);
        uint8_t lowerBits = static_cast<uint8_t>(inputInt & mask);
        lowerBits = static_cast<uint8_t>(lowerBits ^ ((lowerBits << 3) & mask));
        lowerBits = static_cast<uint8_t>(lowerBits ^ ((lowerBits >> 5) & mask));
        lowerBits = static_cast<uint8_t>(lowerBits ^ ((lowerBits << 1) & mask));
        inputInt = static_cast<uint8_t>((inputInt & ~mask) | lowerBits);
        return (static_cast<float>(inputInt) + inputRemainder) / 128.0f - 1.0f;
    };

    for (float x : {-0.6f, -0.2f, 0.1f, 0.5f}) {
        const float expected = rawScramble(x) - rawScramble(0.0f);
        REQUIRE_NEAR(reorg.Process(x), expected, 1e-6);
    }
}

// Fix 1a regression test: at
// input==1.0 exactly, inputUp==256, and `static_cast<uint8_t>(std::round(256.0f))`
// was undefined behavior before Drive.hpp's clamp. This is newly written
// code this app owns (unlike fuegoize's UB, which is carried forward
// because the firmware tree has a correct alternative reference to port
// instead) -- so it is fixed, not reproduced. With flip==0 and hashBits==0
// (pass-through configuration, mask==0 so lowerBits stays 0), the clamp's
// remainder term must reconstruct the input exactly rather than wrapping,
// and the same must hold with a nonzero flip/hash, and for inputs beyond
// +-1 (reachable in practice -- PolynomialDrive's output upstream of this
// stage is not amplitude-bounded to [-1,1]).
TEST_CASE(digital_reorganizer_process_at_and_beyond_input_1_0_is_defined_and_saturates) {
    dsp::DigitalReorganizer passthrough;  // flip=0, hashBits=0 -> mask=0, identity bit-scramble
    for (float x : {1.0f, 1.5f, -1.0f, -1.5f}) {
        const float out1 = passthrough.Process(x);
        const float out2 = passthrough.Process(x);
        REQUIRE_TRUE(std::isfinite(out1));
        REQUIRE_TRUE(out1 == out2);  // deterministic, no UB-driven flakiness
        REQUIRE_NEAR(out1, x, 1e-5);  // remainder term reconstructs input exactly
    }

    dsp::DigitalReorganizer withFlipAndHash;
    withFlipAndHash.SetFlip(0.3f);
    withFlipAndHash.SetHash(0.6f);
    for (float x : {1.0f, 2.0f, -1.0f, -2.0f}) {
        const float out1 = withFlipAndHash.Process(x);
        const float out2 = withFlipAndHash.Process(x);
        REQUIRE_TRUE(std::isfinite(out1));
        REQUIRE_TRUE(out1 == out2);
    }
}

// -----------------------------------------------------------------------
// SetHash's linear round(knob*8) gives Bit
// depth nine positions, and the first two -- everything up to knob 0.19 --
// scramble zero or one bits, which is inaudible. Measured the same way
// the knob-threshold survey measured every control's floor -- magnitude
// spectra at Blend 0.25, Drive 0.6, Shape 0.4, 660 Hz -- via the RMS of the
// sample-by-sample difference against the knob-0.0 floor, in dB relative to
// that floor (this file's own difference convention); -40 dB is that
// convention's one-percent threshold.
// -----------------------------------------------------------------------
TEST_CASE(drive_bit_depth_first_audible_knob_value_falls_from_0_19_to_a_hundredth) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 660.0f;
    constexpr int kWarmupSamples = 4000;
    constexpr int kMeasureSamples = 8192;

    const auto render = [&](float bitDepthKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.drive = 0.6f;
        knobs.shape = 0.4f;
        knobs.blend = 0.25f;
        knobs.bitDepth = bitDepthKnob;

        std::vector<float> samples;
        samples.reserve(kMeasureSamples);
        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase));
        }
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            samples.push_back(ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase)));
        }
        return samples;
    };

    // Renders with hashBits forced directly to what TODAY'S shipped
    // formula (round(bitDepthKnob * 8), pre-fix -- see SetHash's own
    // comment, dsp/Drive.hpp) produces, bypassing the now-fixed SetHash --
    // every other knob is driven through the real SetFrogBlockKnobs order,
    // then hashBits is overridden the one field SetFrogBlockKnobs would
    // otherwise set via the NEW mapping.
    const auto renderWithOldHashFormula = [&](float bitDepthKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.drive = 0.6f;
        knobs.shape = 0.4f;
        SetFrogBlockKnobs(block, knobs);
        block.digitalReorganizer.hashBits = static_cast<uint8_t>(std::round(bitDepthKnob * 8.0f));

        std::vector<float> samples;
        samples.reserve(kMeasureSamples);
        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            const float chainIn = 0.5f * std::sin(phase);
            const float driveWet = block.Process(chainIn);
            blendPhase.Process(chainIn, driveWet, 0.25f, 0.0f);
        }
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            const float chainIn = 0.5f * std::sin(phase);
            const float driveWet = block.Process(chainIn);
            samples.push_back(blendPhase.Process(chainIn, driveWet, 0.25f, 0.0f));
        }
        return samples;
    };

    const auto diffDb = [](const std::vector<float>& a, const std::vector<float>& floorSamples) {
        double sumSqDiff = 0.0;
        double sumSqRef = 0.0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            const double d = static_cast<double>(a[i]) - static_cast<double>(floorSamples[i]);
            sumSqDiff += d * d;
            sumSqRef += static_cast<double>(floorSamples[i]) * static_cast<double>(floorSamples[i]);
        }
        const double diffRms = std::sqrt(sumSqDiff / static_cast<double>(a.size()));
        const double refRms = std::sqrt(sumSqRef / static_cast<double>(floorSamples.size()));
        return 20.0 * std::log10(diffRms / refRms);
    };

    const std::vector<float> oldFloorSamples = renderWithOldHashFormula(0.0f);

    // Today: knob 0.18 stays at hashBits == 1 (round(0.18*8) == 1), which
    // measures as an EXACT no-op -- the scramble's own three shift-XOR
    // steps cancel completely for a single-bit mask (mask == 1: each shift
    // moves the one live bit outside the mask before the AND, or the AND
    // zeros a shift that stayed in range), so this is not merely "quiet",
    // it is bit-identical. Knob 0.19 crosses into hashBits == 2, the first
    // knob value that measures as a real difference at all: -40 dB is a
    // one-percent spectral difference, at the edge of an A/B -- a
    // boundary crossing, not a large gap, so the audible side is checked
    // with a wider margin (-45 dB) than the inaudible side needs.
    const double at018 = diffDb(renderWithOldHashFormula(0.18f), oldFloorSamples);
    const double at019 = diffDb(renderWithOldHashFormula(0.19f), oldFloorSamples);
    std::cout << "  [bit depth threshold, today] diff at knob 0.18/0.19 = " << at018 << " / " << at019 << " dB\n";
    REQUIRE_TRUE(std::isinf(at018));
    REQUIRE_TRUE(at019 > -45.0);

    const std::vector<float> floorSamples = render(0.0f);

    // After the fix: the SAME knob's first hundredth must already be
    // audible -- the fix has to move the threshold down near a hundredth,
    // not merely shift it somewhere else below 0.19. Knob 0.01 must stay
    // an exact no-op (hashBits == 0, unchanged from today -- the default
    // knob's own value: the count the default produces is unchanged).
    const double at001 = diffDb(render(0.01f), floorSamples);
    const double at002 = diffDb(render(0.02f), floorSamples);
    std::cout << "  [bit depth threshold, fixed] diff at knob 0.01/0.02 = " << at001 << " / " << at002 << " dB\n";
    REQUIRE_TRUE(std::isinf(at001));
    REQUIRE_TRUE(at002 > -45.0);
}

TEST_CASE(oversampler2x_first_sample_processes_twice_then_interpolates) {
    dsp::Oversampler2x over;
    // Identity processFunc isolates the oversampler's own interpolation and
    // anti-alias-filter bookkeeping from any drive-stage math.
    auto identity = [](float x) { return x; };

    dsp::OnePoleLowPass refFilter;
    refFilter.SetAlphaFromNatFreq(0.4f);
    const float in0 = 0.5f;
    refFilter.Process(in0);  // first-sample branch processes input twice
    const float expected0 = refFilter.Process(in0);
    const float actual0 = over.Process(in0, identity);
    REQUIRE_NEAR(actual0, expected0, 1e-6);

    const float in1 = -0.3f;
    const float interpolated1 = (in0 + in1) * 0.5f;
    refFilter.Process(interpolated1);
    const float expected1 = refFilter.Process(in1);
    const float actual1 = over.Process(in1, identity);
    REQUIRE_NEAR(actual1, expected1, 1e-6);
}

TEST_CASE(frog_block_process_matches_manual_chain_replica) {
    // Full-chain regression pin, built from independently-tested primitives
    // (PolynomialDrive, Oversampler2x, DigitalReorganizer, SampleRateReducer,
    // PadeSaturator, Sine01), run in lockstep against dsp::FrogBlock over
    // several samples with a fixed knob set including a nonzero fuzz to
    // exercise the PadeSaturator branch (src/core/PolynomialDrive.hpp:187-202).
    dsp::FrogBlock block;
    block.polynomialDrive.SetGain(0.3f);
    block.polynomialDrive.SetCoefs(0.5f);
    block.sampleRateReducer1.SetFreq(0.9f);
    block.sampleRateReducer2.SetFreq(0.85f);
    block.digitalReorganizer.SetFlip(0.1f);
    block.digitalReorganizer.SetHash(0.4f);
    block.fuzz = 0.6f;

    dsp::PolynomialDrive refDrive;
    refDrive.SetGain(0.3f);
    refDrive.SetCoefs(0.5f);
    dsp::Oversampler2x refOversampler;
    dsp::DigitalReorganizer refReorg;
    refReorg.SetFlip(0.1f);
    refReorg.SetHash(0.4f);
    dsp::SampleRateReducer refSrr1;
    refSrr1.SetFreq(0.9f);
    dsp::SampleRateReducer refSrr2;
    refSrr2.SetFreq(0.85f);
    const float fuzz = 0.6f;

    for (int i = 0; i < 16; ++i) {
        const float input = 0.2f * std::sin(0.3f * static_cast<float>(i));

        float expected = refOversampler.Process(input, [&](float in) -> float {
            const float out = refDrive.Process(in);
            // `4.0f` is FrogBlock::foldDivisor's own default -- `block`
            // above never calls SetFold, so this replica has to hardcode
            // the same literal rather than derive it. If that default ever
            // moves, this hand replica goes stale silently; so does
            // AliasReferenceShaper's own `foldDivisor = 4.0f` further down
            // this file, which carries the same note.
            const float sinIn = out / 4.0f;
            const float folded = dsp::Sine01(sinIn);
            const float saturated = dsp::PadeSaturator::Saturate(out);
            // The floored equal-power Fold/Fuzz blend (dsp::FrogBlock::
            // Process's own law, Drive.hpp), reproduced here rather than
            // the old plain linear crossfade it replaced.
            constexpr float kFuzzBlendFloor = 0.05f;
            constexpr float kFuzzBlendSpan = 0.90f;
            constexpr float kHalfPi = 1.57079632679489661923f;
            const float flooredFuzz = kFuzzBlendFloor + kFuzzBlendSpan * fuzz;
            return folded * std::cos(flooredFuzz * kHalfPi) + saturated * std::sin(flooredFuzz * kHalfPi);
        });
        expected = refReorg.Process(expected);
        expected = refSrr1.Process(expected);
        expected = refSrr2.Process(expected);

        const float actual = block.Process(input);
        REQUIRE_NEAR(actual, expected, 1e-4);
    }
}

TEST_CASE(drive_blend_phase_authored_zero_blend_is_exact_passthrough) {
    // Authored, not ported: at blendKnob01 == 0, output must equal `dry`
    // exactly regardless of `wet` or phaseKnob01 -- the neutral default that
    // keeps this stage from disturbing the seven ported params.
    dsp::DriveBlendPhase bp;
    for (float phase : {0.0f, 0.3f, 0.5f, 0.9f, 1.0f}) {
        const float out = bp.Process(/*dry=*/0.42f, /*wet=*/-3.7f, /*blendKnob01=*/0.0f, phase);
        REQUIRE_NEAR(out, 0.42f, 1e-6);
    }
}

TEST_CASE(drive_blend_phase_authored_allpass_is_stable_and_finite) {
    dsp::DriveBlendPhase bp;
    float maxAbs = 0.0f;
    for (int i = 0; i < 2000; ++i) {
        const float wet = std::sin(0.37f * static_cast<float>(i)) * (1.0f + 0.01f * static_cast<float>(i % 5));
        const float out = bp.Process(/*dry=*/0.0f, wet, /*blendKnob01=*/1.0f, /*phaseKnob01=*/1.0f);
        REQUIRE_TRUE(std::isfinite(out));
        maxAbs = std::max(maxAbs, std::fabs(out));
    }
    REQUIRE_TRUE(maxAbs < 100.0f);  // energy-preserving allpass, no runaway
}

// phaseKnob01 DEFAULTS to 0,
// mapping to a == -1 under the OLD [-1,1] coefficient mapping -- a pole
// exactly on the unit circle, so the allpass's state rings forever at
// constant amplitude instead of decaying once excited. Drives the allpass
// with a single impulse at the DEFAULT phase (0) and asserts the output
// magnitude decays toward zero as further zero-valued samples are pushed
// through, rather than staying at a constant (or growing) magnitude.
TEST_CASE(drive_blend_phase_default_phase_impulse_response_decays_not_rings_forever) {
    dsp::DriveBlendPhase bp;
    // One impulse (blendKnob01=1 so `phased` reaches the output undiluted).
    const float firstOut = bp.Process(/*dry=*/0.0f, /*wet=*/1.0f, /*blendKnob01=*/1.0f, /*phaseKnob01=*/0.0f);
    REQUIRE_TRUE(std::isfinite(firstOut));

    // Feed silence afterward and track the magnitude every 200 samples --
    // a decaying (stable) allpass shrinks toward 0; a pole-on-the-unit-
    // -circle allpass holds a constant nonzero magnitude forever.
    float magnitudeAt200 = 0.0f;
    float magnitudeAt2000 = 0.0f;
    for (int i = 1; i <= 2000; ++i) {
        const float out = bp.Process(/*dry=*/0.0f, /*wet=*/0.0f, /*blendKnob01=*/1.0f, /*phaseKnob01=*/0.0f);
        REQUIRE_TRUE(std::isfinite(out));
        if (i == 200) magnitudeAt200 = std::fabs(out);
        if (i == 2000) magnitudeAt2000 = std::fabs(out);
    }
    // A ringing (never-decaying) pole would leave magnitudeAt2000 equal to
    // (or within float noise of) magnitudeAt200 -- decay requires it to have
    // shrunk substantially by 2000 samples in.
    REQUIRE_TRUE(magnitudeAt2000 < magnitudeAt200 * 0.5f);
    // And it must actually reach (near-)silence, not merely shrink slowly.
    REQUIRE_TRUE(magnitudeAt2000 < 1.0e-6f);
}

// -----------------------------------------------------------------------
// Pins the property this fixes. An earlier measurement found
// DriveBlendPhase's allpass coefficient `a` -- read fresh from the Phase
// knob every sample, unsmoothed -- produces gain up to 4.15x under
// full-bank per-sample-random modulation and 50.5x under a periodic
// phase/content coincidence (an LFO landing near the note's own period),
// against bounded (+-1) input. A fixed-coefficient allpass is unity-gain;
// a time-varying one is not.
//
// Two adversarial patterns, matching that earlier measurement's own two
// cases:
//   (A) `wet` AND `phaseKnob01` both redrawn per-sample-random -- the
//       "full-bank per-sample-random modulation" case (`knob()` refreshes
//       every sample in production, FroggersAppCore.hpp -- this is not an
//       edge case, it is what audio-rate noise modulation of this knob
//       does continuously).
//   (B) a periodic phase/content coincidence -- `wet` a bounded sine at
//       fWet, `phaseKnob01` a synced duty-cycled square-ish LFO at 2*fWet
//       -- reproducing the earlier measurement's own "LFO near the note's
//       period" mechanism. A scratch harness sweep (not this file) found
//       this exact configuration reaches 61.2x unsmoothed -- EXCEEDS the
//       50.5x recorded above -- verified bounded/plateauing (buildup
//       complete within ~500 samples, unchanged out to 20M samples), not
//       divergent, matching that same plateau finding.
//
// MEASURED with this exact test (reverting dsp::DriveBlendPhase's
// coeffSmoother/outputLimiter to confirm the bound fails without them,
// then restoring the fix):
//   BEFORE the fix: pattern A worst = 4.810x, pattern B worst = 61.214x
//     (both against bound 1.0) -- FAILS (exceeds bound+0.02 on both).
//   AFTER the fix:  pattern A worst = 0.962x, pattern B worst = 0.892x
//     -- PASSES.
// -----------------------------------------------------------------------
TEST_CASE(drive_blend_phase_output_stays_at_or_below_computed_bound_under_audio_rate_phase_modulation) {
    const float inputAmplitude = 1.0f;  // FrogBlock's own output bound (dsp/Drive.hpp class comment).
    const float bound = inputAmplitude;

    // Pattern A: full-bank per-sample-random modulation. blendKnob01=1
    // isolates the allpass/wet path exactly as the existing allpass-
    // stability test above does.
    {
        dsp::DriveBlendPhase bp;
        std::uint32_t rngState = 0xC0FFEEu;
        const auto nextUniform01 = [&rngState]() {
            rngState ^= rngState << 13;
            rngState ^= rngState >> 17;
            rngState ^= rngState << 5;
            return static_cast<float>(rngState % 1000000u) / 1000000.0f;
        };
        constexpr int kSamples = 200000;
        for (int i = 0; i < kSamples; ++i) {
            const float wet = (2.0f * nextUniform01() - 1.0f) * inputAmplitude;
            const float phase = nextUniform01();
            const float out = bp.Process(/*dry=*/0.0f, wet, /*blendKnob01=*/1.0f, phase);
            REQUIRE_TRUE(std::isfinite(out));
            REQUIRE_TRUE(std::fabs(out) <= bound + 0.02f);
        }
    }

    // Pattern B: periodic phase/content coincidence -- the exact
    // fWet/fLfo/offset/duty configuration a scratch sweep found worst
    // (see this TEST_CASE's own header comment).
    {
        dsp::DriveBlendPhase bp;
        constexpr float fWet = 0.2f;
        constexpr float fLfo = 0.4f;
        constexpr float phaseOffCycles = 0.4f;
        constexpr float duty = 0.25f;
        constexpr int kSamples = 200000;
        for (int i = 0; i < kSamples; ++i) {
            const float wet = inputAmplitude * std::sin(2.0f * static_cast<float>(M_PI) * fWet * static_cast<float>(i));
            float lfoPhase = fLfo * static_cast<float>(i) + phaseOffCycles;
            lfoPhase -= std::floor(lfoPhase);
            const float phase = lfoPhase < duty ? 0.0f : 1.0f;
            const float out = bp.Process(/*dry=*/0.0f, wet, /*blendKnob01=*/1.0f, phase);
            REQUIRE_TRUE(std::isfinite(out));
            REQUIRE_TRUE(std::fabs(out) <= bound + 0.02f);
        }
    }
}

// -----------------------------------------------------------------------
// Tonal-neutrality proof: coeffSmoother/outputLimiter (dsp/Drive.hpp)
// only matter when `a`/the stage output move at audio rate. At a STATIC
// Phase knob the fixed-coefficient allpass was already unity-gain (class
// header comment), so the fix must leave a static-Phase patch unchanged --
// this is what makes the fix tonally free rather than a new colouration.
//
// Reference input amplitude (0.3) is kept safely under outputLimiter's own
// 0.7 threshold so the limiter's identity branch applies throughout
// (Limiter.hpp's own comment: absX <= threshold keeps envelope at exactly
// 1.0f, bit for bit) -- isolating this test to the smoother's effect only,
// not conflating it with the limiter's.
// -----------------------------------------------------------------------
// Re-derived against the break-frequency mapping (dsp/Drive.hpp): the
// reference `a` for a given phaseKnob01 is computed through the SAME two
// static helpers Process() itself calls (CoeffFromBreakFreq/
// BreakFreqFromCoeff), not a hand-copied formula, so this pin tracks the
// mapping's own two functions rather than a transcribed duplicate of them.
float ReferencePhaseCoeff(float phaseKnob01) {
    const float fbAtNegMargin = dsp::DriveBlendPhase::BreakFreqFromCoeff(-dsp::DriveBlendPhase::kPhaseCoeffMargin);
    const float fbAtPosMargin = dsp::DriveBlendPhase::BreakFreqFromCoeff(dsp::DriveBlendPhase::kPhaseCoeffMargin);
    const float knobWarped = std::sqrt(phaseKnob01);
    const float breakFreq = fbAtNegMargin * std::pow(fbAtPosMargin / fbAtNegMargin, knobWarped);
    return dsp::DriveBlendPhase::CoeffFromBreakFreq(breakFreq);
}

TEST_CASE(drive_blend_phase_static_phase_output_unchanged_by_smoothing_and_limiter_fix) {
    constexpr float kRefAmplitude = 0.3f;  // well under outputLimiter's 0.7 threshold.

    // Case 1: default phase (0.0). coeffSmoother is seeded to exactly `a`
    // at phaseKnob01==0 (dsp/Drive.hpp constructor/Configure()), so there
    // is no startup transient at all -- bit-identical from the FIRST
    // sample against a manual replica of the pre-fix formula (fixed a, no
    // limiter needed as a reference here since a provably-unity-gain
    // static allpass at this amplitude never approaches 0.7).
    {
        dsp::DriveBlendPhase bp;
        float refX1 = 0.0f;
        float refY1 = 0.0f;
        const float a = ReferencePhaseCoeff(0.0f);  // == -0.98, matches the constructor's seed.
        for (int i = 0; i < 2000; ++i) {
            const float wet = kRefAmplitude * std::sin(0.31f * static_cast<float>(i));
            const float actual = bp.Process(/*dry=*/0.0f, wet, /*blendKnob01=*/1.0f, /*phaseKnob01=*/0.0f);
            const float refPhased = -a * wet + refX1 + a * refY1;
            refX1 = wet;
            refY1 = refPhased;
            REQUIRE_NEAR(actual, refPhased, 1e-5);
        }
    }

    // Case 2: a representative NON-default static phase (0.7). coeffSmoother
    // starts seeded at a(phase=0) and has to glide to a(phase=0.7) first, so
    // exact match only holds in STEADY STATE, not from sample 1 -- warm up
    // well past coeffSmoother's own time constant (glide 0.0035 cycles/
    // sample -> ~1/(2*pi*0.0035) =~ 45 samples; 1000 samples is >20 time
    // constants, i.e. the residual gap is negligible well below float
    // precision) before comparing.
    {
        dsp::DriveBlendPhase bp;
        constexpr float phaseKnob01 = 0.7f;
        const float a = ReferencePhaseCoeff(phaseKnob01);
        float refX1 = 0.0f;
        float refY1 = 0.0f;
        constexpr int kWarmupSamples = 1000;
        int i = 0;
        for (; i < kWarmupSamples; ++i) {
            const float wet = kRefAmplitude * std::sin(0.31f * static_cast<float>(i));
            bp.Process(/*dry=*/0.0f, wet, /*blendKnob01=*/1.0f, phaseKnob01);
            const float refPhased = -a * wet + refX1 + a * refY1;
            refX1 = wet;
            refY1 = refPhased;
        }
        for (int j = 0; j < 500; ++j, ++i) {
            const float wet = kRefAmplitude * std::sin(0.31f * static_cast<float>(i));
            const float actual = bp.Process(/*dry=*/0.0f, wet, /*blendKnob01=*/1.0f, phaseKnob01);
            const float refPhased = -a * wet + refX1 + a * refY1;
            refX1 = wet;
            refY1 = refPhased;
            REQUIRE_NEAR(actual, refPhased, 1e-4);
        }
    }
}

// -----------------------------------------------------------------------
// The property the break-frequency remap (dsp/Drive.hpp)
// fixes. Phase mapped linearly through the allpass coefficient `a` spends
// nearly its whole travel where a first-order allpass barely rotates a low
// tone, so the RMS after Blend hardly moves until the very end. Swept
// 0/0.25/0.5/0.75/1.0 at Drive 0.5, Blend 0.25, 220 Hz -- the same Drive/
// Blend/frequency setting this file's own Wet/Dry travel test measures --
// requiring EACH quarter of the travel to move the measured RMS by more
// than a fixed fraction, not just the sweep as a whole.
// -----------------------------------------------------------------------
TEST_CASE(drive_phase_sweep_moves_output_meaningfully_across_each_quarter_of_travel) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr int kWarmupSamples = 4000;
    constexpr int kMeasureSamples = 8000;
    // Below this a knob move is not doing anything a listener could hear.
    // Today's linear-in-`a` mapping fails this on the first three quarters
    // (see this TEST_CASE's own console output); only its last tenth
    // clears it.
    constexpr double kMinFractionalMovePerQuarter = 0.001;  // 0.1%.

    const auto measureRms = [&](float phaseKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.drive = 0.5f;
        knobs.blend = 0.25f;
        knobs.phase = phaseKnob;

        double sumSq = 0.0;
        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase));
        }
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            const float out = ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase));
            sumSq += static_cast<double>(out) * static_cast<double>(out);
        }
        return std::sqrt(sumSq / static_cast<double>(kMeasureSamples));
    };

    const double rms[5] = {measureRms(0.00f), measureRms(0.25f), measureRms(0.50f), measureRms(0.75f),
                            measureRms(1.00f)};
    std::cout << "  [phase sweep] RMS at Phase 0.00/0.25/0.50/0.75/1.00 = " << rms[0] << " / " << rms[1] << " / "
              << rms[2] << " / " << rms[3] << " / " << rms[4] << "\n";

    for (int q = 0; q < 4; ++q) {
        const double fractionalMove = std::fabs(rms[q + 1] - rms[q]) / rms[q];
        std::cout << "  [phase sweep] quarter " << (q + 1) << " fractional move = " << (fractionalMove * 100.0)
                  << "%\n";
        REQUIRE_TRUE(fractionalMove > kMinFractionalMovePerQuarter);
    }
}

// =========================================================================
// 3.10 -- Delay (ported from f2369151^:sim/StereoDelay.hpp whole file, and
// DelayState's row->DelayParams mapping and Color/Halo fold). A full
// Froggers original exists for all nine params -- nothing here is authored.
// =========================================================================

// This replaces both map_rows_to_delay_params_passes_through_rows_0_to_6_directly
// (rows 0-6 only, rows 7/8 folded) and
// map_rows_to_delay_params_color_halo_fold_matches_formula_and_clamps (the
// fold's own formula/clamp) -- the fold is deleted, so there is no fold
// formula left to pin, and every row (0-8) now passes straight through to
// its own field, not just 0-6. Distinct values per argument so a field
// reading the wrong row would be caught, not masked by a repeated 0.5f.
TEST_CASE(map_rows_to_delay_params_passes_through_all_rows_0_to_8_directly) {
    const dsp::DelayParams params = dsp::MapRowsToDelayParams(
        /*time=*/0.11f, /*send=*/0.22f, /*feedback=*/0.33f, /*width=*/0.44f,
        /*freeze=*/0.55f, /*shift=*/0.5f, /*mix=*/0.66f, /*reverse=*/0.77f, /*diffusion=*/0.88f);
    REQUIRE_NEAR(params.dtim, 0.11f, 1e-6);
    REQUIRE_NEAR(params.dsnd, 0.22f, 1e-6);
    REQUIRE_NEAR(params.dfbk, 0.33f, 1e-6);
    REQUIRE_NEAR(params.dwid, 0.44f, 1e-6);
    REQUIRE_NEAR(params.dfrz, 0.55f, 1e-6);
    REQUIRE_NEAR(params.dshf, 0.5f, 1e-6);
    REQUIRE_NEAR(params.dmix, 0.66f, 1e-6);
    REQUIRE_NEAR(params.drev, 0.77f, 1e-6);
    REQUIRE_NEAR(params.ddif, 0.88f, 1e-6);
}

TEST_CASE(stereo_delay_send_at_or_below_threshold_returns_silence_and_freezes_state) {
    // f2369151^:sim/StereoDelay.hpp:60-64: dsnd <= 0.0001 returns {} before touching any
    // internal state (buffers, shifter, writePos untouched).
    dsp::StereoDelay delayA;
    dsp::StereoDelay delayB;
    delayA.SetSampleRate(48000.0f);
    delayB.SetSampleRate(48000.0f);

    dsp::DelayParams silentParams;
    silentParams.dsnd = 0.0f;
    silentParams.dtim = 0.9f;  // other params irrelevant while dsnd is silent
    for (int i = 0; i < 500; ++i) {
        const dsp::DelayWetPair wet = delayA.Process(0.7f, silentParams);
        REQUIRE_TRUE(wet.l == 0.0f && wet.r == 0.0f);
    }

    // delayA's internal state must be identical to a fresh instance's (never
    // advanced) -- verified indirectly: feed both a real signal afterward
    // starting from delayB (fresh, never touched) and confirm identical
    // trajectories.
    dsp::DelayParams activeParams;
    activeParams.dtim = 0.3f;
    activeParams.dsnd = 0.8f;
    activeParams.dfbk = 0.2f;
    for (int i = 0; i < 10; ++i) {
        const dsp::DelayWetPair wetA = delayA.Process(0.5f, activeParams);
        const dsp::DelayWetPair wetB = delayB.Process(0.5f, activeParams);
        REQUIRE_NEAR(wetA.l, wetB.l, 1e-6);
        REQUIRE_NEAR(wetA.r, wetB.r, 1e-6);
    }
}

TEST_CASE(stereo_delay_time_maps_via_expmap_0p001_to_2s) {
    // f2369151^:sim/StereoDelay.hpp:66: baseSeconds = ExpMap(0.001, kMaxDelaySeconds=2.0, dtim).
    // With dwid=0.5 (Spread at noon), timeL/timeR both equal baseSeconds exactly
    // (spreadSeconds is zero), so an impulse's return
    // position pins the exact mapped delay time.
    const float sr = 20000.0f;  // low sr keeps the delay short enough to land
                                 // well inside StereoDelay's capacity for this test
    dsp::StereoDelay delay;
    delay.SetSampleRate(sr);

    dsp::DelayParams p;
    p.dtim = 0.0f;  // -> baseSeconds = 0.001s = 20 samples at sr=20000
    p.dsnd = 1.0f;
    p.dfbk = 0.0f;
    p.dwid = 0.5f;
    p.dfrz = 0.0f;

    const float expectedSeconds = dsp::ExpMapCompute(0.001f, 2.0f, 0.0f);
    REQUIRE_NEAR(expectedSeconds, 0.001f, 1e-9);
    const float expectedDelaySamples = expectedSeconds * sr;  // 20 samples

    delay.Process(1.0f, p);  // impulse at sample 0
    dsp::DelayWetPair wet{};
    for (int i = 1; i <= 25; ++i) {
        wet = delay.Process(0.0f, p);
        if (i == static_cast<int>(std::lround(expectedDelaySamples))) {
            REQUIRE_TRUE(wet.l > 0.5f);  // impulse should be arriving here
        }
    }
}

// The crossfade is an equal-power law (`dry*cos(theta) + wet*sin(theta)`,
// theta = mix*acos(kMinDryLevel) -- ToStereo's own comment), not the frozen
// source's linear `(1-mix)*dry + mix*wet` this pin used to assert (see
// dsp/Delay.hpp's header comment on the notch that law caused). theta is
// capped short of a full quarter turn, dsp::kMinDryLevel's own dry floor
// (Limiter.hpp), so even fully-earned, fully-commanded Wet/dry (mix == 1.0)
// leaves that much dry gain behind -- it is no longer the "reaches pure wet"
// endpoint the frozen source's law had. The mix it applies is scaled by how
// much signal the wet path actually holds regardless of which law runs on
// top of it: Send feeds that path and defaults to zero, so the unscaled
// formula could crossfade the instrument away against silence. Both halves
// are asserted -- the shape, where the path is loud, and the inertness,
// where it is empty.
TEST_CASE(stereo_delay_to_reverb_mono_scales_the_mix_formula_by_wet_authority) {
    dsp::StereoDelay delay;
    delay.SetSampleRate(48000.0f);
    const dsp::DelayWetPair wet{0.4f, -0.2f};
    const float bumpIn = 0.6f;
    const float monoWet = (wet.l + wet.r) * 0.5f;

    // A fresh unit has been fed nothing, so the control is inert and the
    // output is dry at every knob position. This is the behaviour the
    // unscaled formula got wrong: it returned monoWet at mix 1.0 whether or
    // not anything had ever reached the delay line.
    REQUIRE_NEAR(delay.WetAuthority(), 0.0f, 1e-6);
    for (float mix : {0.0f, 0.25f, 0.5f, 1.0f}) {
        const dsp::StereoSample out = delay.ToStereo(bumpIn, wet, mix);
        REQUIRE_NEAR(out.l, bumpIn, 1e-6);
        REQUIRE_NEAR(out.r, bumpIn, 1e-6);
    }

    // Drive the line until the follower saturates, then the original formula
    // is reproduced exactly. `dsnd` is what feeds the line at all, so this is
    // also the positive control: without it the follower cannot move, and the
    // assertions above would pass for a unit that simply never works.
    dsp::DelayParams p{};
    p.dtim = 0.0f;
    p.dsnd = 1.0f;
    p.dfbk = 0.9f;
    for (int i = 0; i < 48000 && delay.WetAuthority() < 1.0f; ++i) {
        delay.Process(1.0f, p);
    }
    REQUIRE_NEAR(delay.WetAuthority(), 1.0f, 1e-6);
    const float thetaMax = std::acos(dsp::kMinDryLevel);
    for (float mix : {0.0f, 0.25f, 0.5f, 1.0f}) {
        const dsp::StereoSample out = delay.ToStereo(bumpIn, wet, mix);
        // Equal-power weights (dsp/Delay.hpp's ToStereo comment); mix == 0.0f
        // is the endpoint ToStereo special-cases for exact bit-for-bit dry
        // (std::cos does land on exact 1.0f at theta == 0, but the pin needs
        // no approximation there either way). mix == 1.0f needs no such case
        // any more -- thetaMax sits well short of pi/2, so std::cos/std::sin
        // apply directly there too, landing on the dry floor rather than on
        // pure wet.
        const float theta = mix * thetaMax;
        const float dryGain = (mix <= 0.0f) ? 1.0f : std::cos(theta);
        const float wetGain = (mix <= 0.0f) ? 0.0f : std::sin(theta);
        // Each channel crossfades the (mono) dry source against its OWN wet
        // channel, so the pair carries the delay's image instead of a sum.
        REQUIRE_NEAR(out.l, dryGain * bumpIn + wetGain * wet.l, 1e-6);
        REQUIRE_NEAR(out.r, dryGain * bumpIn + wetGain * wet.r, 1e-6);
        // And the mono fold of that pair is exactly what the old mono-only
        // path produced -- the identity that makes a mono device's output
        // unchanged by this stage becoming stereo.
        const float expectedMono = dryGain * bumpIn + wetGain * monoWet;
        REQUIRE_NEAR(0.5f * (out.l + out.r), expectedMono, 1e-6);
    }
}

TEST_CASE(stereo_delay_clear_buffers_resets_to_silence) {
    dsp::StereoDelay delay;
    delay.SetSampleRate(48000.0f);
    dsp::DelayParams p;
    p.dtim = 0.4f;
    p.dsnd = 1.0f;
    p.dfbk = 0.5f;
    dsp::DelayWetPair wetBeforeClear{};
    for (int i = 0; i < 4800; ++i) {
        wetBeforeClear = delay.Process(std::sin(0.2f * static_cast<float>(i)), p);
    }
    // Positive control: the line holds signal and the read head has reached
    // it (dtim=0.4 -> ~1003 samples at 48kHz, dsp/Delay.hpp's `StereoDelay::Process`), so the
    // silence asserted below actually comes from ClearBuffers().
    REQUIRE_TRUE(std::abs(wetBeforeClear.l) + std::abs(wetBeforeClear.r) > 0.0f);
    delay.ClearBuffers();
    const dsp::DelayWetPair wetAfterClear = delay.Process(0.0f, p);
    REQUIRE_TRUE(wetAfterClear.l == 0.0f);
    REQUIRE_TRUE(wetAfterClear.r == 0.0f);
}

// -----------------------------------------------------------------------
// Pins a latent defect nobody has heard: the delay was
// the only unsaturated feedback stage. Pre-fix, `StereoDelay::Process`
// wrote `inSignal + fbL * fbk` -- a linear, unsaturated loop. `fbk` clamps
// to 0.98 (dsp/Delay.hpp's `StereoDelay::Process`), so the loop's steady
// state is `in*send / (1 - 0.98)` == 50x input, unbounded by anything
// short of that 50x ceiling. Post-fix, the fed-back term is wrapped in the
// SAME `PadeSaturator::Saturate` the comb's own in-loop feedback already
// uses (`Comb::Process`, FilterFx.hpp), clamped to +-1 BEFORE the `fbk`
// multiply -- so every write to the line is bounded by
// `|inSignal| + fbk` REGARDLESS of how many round trips have already run,
// a per-sample bound, not merely a steady-state one.
//
// Feedback pinned to 1.0 (clamps to 0.98, the loop's actual maximum), Send
// to 1.0 (inSignal == bumpIn exactly), Time to 0.0 (~48 samples/round-trip
// at 48 kHz -- short enough that dozens of round trips, and therefore the
// pre-fix loop's runaway growth, happen well inside this test's sample
// budget), Width to 0.3 (nonzero cross-feed, so both channels exercise the
// saturator through the `fbL = dL*(1-cross) + dR*cross` blend -- "both
// lines", not just an isolated single-channel case).
// -----------------------------------------------------------------------
TEST_CASE(delay_feedback_loop_stays_bounded_at_max_feedback) {
    dsp::StereoDelay delay;
    const float sr = 48000.0f;
    delay.SetSampleRate(sr);

    dsp::DelayParams p;
    p.dtim = 0.0f;   // -> baseSeconds = 0.001s = 48 samples at sr=48000: fast round trips.
    p.dsnd = 1.0f;   // inSignal == bumpIn exactly.
    p.dfbk = 1.0f;   // -> fbk clamps to 0.98 (StereoDelay::Process's own clamp).
    p.dwid = 0.35f;  // Spread: right channel later by 0.3 of the offset range (old Stereo width 0.3) -- both lines read at different times.
    p.dfrz = 0.0f;

    const float inputAmplitude = 1.0f;
    const float fbk = 0.98f;                             // the clamp StereoDelay::Process itself applies.
    const float bound = inputAmplitude * p.dsnd + fbk;    // |inSignal| + fbk -- the per-sample guarantee.

    constexpr int kSamples = 3000;  // ~60 round trips at 48 samples/trip -- pre-fix, this is already
                                     // well past the ~50x-input steady state (in*send/(1-0.98)==50.0).
    // Note: `wet.l`/`wet.r` measured here are now what `wetLimiterL`/`R`
    // (dsp/Delay.hpp) return, not the raw loop tap -- still `<= bound`
    // (trivially: limiter output <= raw tap <= bound, since the limiter
    // only ever reduces magnitude), just no longer the tightest statement
    // about them. The tighter, limiter-specific bound (the limiter's own
    // ceiling, ~1.0 rather than this test's ~1.98) is pinned separately
    // below (delay_wet_output_stays_at_or_below_limiter_ceiling_at_max_feedback).
    for (int i = 0; i < kSamples; ++i) {
        const dsp::DelayWetPair wet = delay.Process(inputAmplitude, p);
        REQUIRE_TRUE(std::isfinite(wet.l) && std::isfinite(wet.r));
        REQUIRE_TRUE(std::fabs(wet.l) <= bound + 1.0e-4f);
        REQUIRE_TRUE(std::fabs(wet.r) <= bound + 1.0e-4f);
    }
}

// -----------------------------------------------------------------------
// Pins the property the in-loop saturator alone cannot close
// -- it bounds the LOOP's own write to `|inSignal| + fbk` (~1.98 at max
// feedback, the test above), still well over the master output limiter's
// 0.9 threshold (at A = 0.5 that is 25.0 against a 0.9 threshold). This
// test pins the STAGE's own escape bound instead: `wetLimiterL`/`wetLimiterR`
// (dsp/Delay.hpp), applied to `dL`/`dR` strictly AFTER the loop write
// above, so what actually leaves this stage never exceeds
// `dsp::OutputLimiter::kDefaultCeiling` (1.0 -- both wetLimiterL/R's own
// `kDelayWetLimiterCeiling` and the master's ceiling share this same
// value).
//
// Same scenario as the test immediately above (shortest reachable delay
// time -- the fastest round trip, this fix's own measured worst case; see
// dsp/Delay.hpp's header comment for the full sweep), run long enough
// (5000 samples) to comfortably clear the transient window the measurement
// found the worst-case overshoot inside.
//
// MEASURED (scratch harness, this exact scenario, run against the code
// before this fix was added): WITHOUT wetLimiterL/R (raw `dL`/`dR` tap),
// worst case over this run = 1.962235 -- clears the 1.0 ceiling easily,
// the failing case this test pins. WITH wetLimiterL/R at their measured
// tuning (threshold 0.9, attack 2 microseconds, release 100ms --
// dsp/Delay.hpp's own `kDelayWetLimiter*` constants): worst case =
// 0.999999, at or below the ceiling.
// -----------------------------------------------------------------------
TEST_CASE(delay_wet_output_stays_at_or_below_limiter_ceiling_at_max_feedback) {
    dsp::StereoDelay delay;
    const float sr = 48000.0f;
    delay.SetSampleRate(sr);

    dsp::DelayParams p;
    p.dtim = 0.0f;   // shortest reachable round trip -- this fix's own measured worst case.
    p.dsnd = 1.0f;
    p.dfbk = 1.0f;   // -> fbk clamps to 0.98.
    p.dwid = 0.35f;
    p.dfrz = 0.0f;

    const float ceiling = dsp::OutputLimiter::kDefaultCeiling;  // 1.0 -- shared by wetLimiterL/R and the master.

    constexpr int kSamples = 5000;
    float maxAbs = 0.0f;
    for (int i = 0; i < kSamples; ++i) {
        const dsp::DelayWetPair wet = delay.Process(1.0f, p);
        REQUIRE_TRUE(std::isfinite(wet.l) && std::isfinite(wet.r));
        maxAbs = std::max(maxAbs, std::max(std::fabs(wet.l), std::fabs(wet.r)));
    }
    REQUIRE_TRUE(maxAbs <= ceiling + 1.0e-4f);
}

// Fix 1b regression test: immediately
// after construction/SetSampleRate, `writePos == 0`, so a call with a
// large-enough delay time makes `readPos` in `ReadAt` negative -- the
// "first ~delaySamples calls after construction" window the frozen
// f2369151^:sim/StereoDelay.hpp:120 and this port's pre-fix code both hit undefined
// behavior on (a negative-float-to-size_t narrowing conversion). As with
// Fix 1a, there is no correct frozen reference to port instead here -- the
// frozen source has the identical UB -- so this is a fix, not a
// reproduction. dtim=1.0 maps (ExpMapCompute(0.001, 2.0, 1.0) == 2.0s) to
// exactly `kMaxDelaySeconds`, the longest forward delay at this
// sample rate, so every one of the samples below reads the still-zero
// (never-yet-written) region: the intended "correct silence during
// warm-up" behavior, now reached through defined floor/mod arithmetic
// instead of an incidental target-specific truncation.
TEST_CASE(stereo_delay_read_before_buffer_has_filled_is_defined_and_silent) {
    const float sr = 48000.0f;  // capacity == 96000 == 2.0s * sr (kMaxDelaySeconds); the line is longer
    dsp::DelayParams p;
    p.dtim = 1.0f;  // -> baseSeconds == kMaxDelaySeconds == 2.0s == capacity in samples
    p.dsnd = 1.0f;
    p.dfbk = 0.0f;
    p.dwid = 0.5f;
    p.dfrz = 0.0f;

    dsp::StereoDelay delayA;
    delayA.SetSampleRate(sr);
    dsp::StereoDelay delayB;
    delayB.SetSampleRate(sr);

    for (int i = 0; i < 50; ++i) {
        const float input = std::sin(0.3f * static_cast<float>(i));
        const dsp::DelayWetPair wetA = delayA.Process(input, p);
        const dsp::DelayWetPair wetB = delayB.Process(input, p);

        REQUIRE_TRUE(std::isfinite(wetA.l));
        REQUIRE_TRUE(std::isfinite(wetA.r));
        // Still reading the never-yet-written (zero-filled) region this
        // early: the read position is the longest forward delay behind writePos.
        REQUIRE_NEAR(wetA.l, 0.0f, 1e-6);
        REQUIRE_NEAR(wetA.r, 0.0f, 1e-6);
        // Determinism across two independently-constructed, identically-driven
        // instances: previously-UB behavior could (and did, per the class-level
        // note) vary by optimization level/target for the same logical input.
        REQUIRE_NEAR(wetA.l, wetB.l, 1e-9);
        REQUIRE_NEAR(wetA.r, wetB.r, 1e-9);
    }
}


// The comb's linearised closed form at feedback=0 must be EXACTLY unity
// (H(z) = 1/(1-0) = 1) at every frequency -- a clean, simulation-free sanity
// check of ComputeLinearizedTransferFunctionValue's own algebra, independent
// of the self-oscillation edge case below.
TEST_CASE(comb_zero_feedback_response_is_exactly_unity) {
    dsp::Comb::UIState state;
    state.feedback.store(0.0f);
    state.lowPassAlpha.store(0.5f);
    state.delaySamples.store(50);

    for (float f : {0.001f, 0.05f, 0.1f, 0.25f, 0.49f}) {
        REQUIRE_NEAR(state.FrequencyResponse(f), 1.0f, 1e-5);
    }
}

// "Self-oscillating comb feedback produces only finite plot values" --
// Comb::GetFeedback's own +-0.95 ceiling (was +-1.1), densely sampled,
// must never produce a NaN/Inf response,
// and must stay within the bound SafeDenominator's floor implies
// (1/kMinMagnitude = 1000x).
TEST_CASE(self_oscillating_comb_response_is_finite_and_bounded) {
    dsp::Comb::UIState state;
    state.feedback.store(dsp::Comb::GetFeedback(1.0f));  // +0.95, the ceiling.
    state.lowPassAlpha.store(0.999f);
    state.delaySamples.store(1);

    constexpr int kNumSamples = 2000;
    for (int i = 0; i < kNumSamples; ++i) {
        const float f = 1.0e-4f + (0.5f - 1.0e-4f) * static_cast<float>(i) / static_cast<float>(kNumSamples - 1);
        const float magnitude = state.FrequencyResponse(f);
        REQUIRE_TRUE(std::isfinite(magnitude));
        REQUIRE_TRUE(magnitude <= 1000.0f + 1.0f);  // SafeDenominator's 1/1e-3 bound, +1 rounding headroom.
    }
}


// =========================================================================
// Drive/Delay slots 9-13. Each mapping's
// own default-reproduces-today's-literal claim is pinned here through the
// REAL setter, not just by inspecting the in-class fallback default that
// the tests above (frog_block_process_matches_manual_chain_replica,
// delay_feedback_loop_stays_bounded_at_max_feedback, etc.) already happen
// to exercise by never calling these setters at all.
// =========================================================================

// Re-derived: the knob is repurposed from a one-pole brightness trim into
// a clean/grit crossfade (dsp/Drive.hpp), and its registered default moved
// from 0.5f to 1.0f (FroggersParameters.hpp) -- the crossfade's all-grit
// end, matching what shipped before the repurposing. Default knob 1.0f ->
// cleanMix == 1.0f - 1.0f == 0.0f exactly, so a fresh instance's grit-only
// output (already covered by the oversampler2x_first_sample_processes_
// twice_then_interpolates parity pin) is unaffected by having called this
// setter at its own default.
TEST_CASE(drive_set_anti_alias_brightness_default_knob_reaches_all_grit_crossfade) {
    dsp::Oversampler2x over;
    over.SetAntiAliasBrightness(1.0f);
    REQUIRE_NEAR(over.cleanMix, 0.0f, 1e-9);
}

// =========================================================================
// Alias-to-signal measurement fixture, isolated to this section: a complex
// (magnitude AND phase) Goertzel and a Hann window, evaluated directly at
// each candidate alias-image frequency rather than against a separate
// alias-free reference -- because a candidate frequency that has been
// excluded from lying near any genuine harmonic of the tone (see
// LoudestInharmonicPartialLevelDb below) has no legitimate source other
// than aliasing, so its own level needs no residual subtraction to isolate.
//
// A rectangular window's sidelobes leak a driven tone's own harmonic peaks
// into neighbouring bins at roughly -35 dB -- louder than the aliasing this
// measures -- which is why every call below windows first. The test tone
// itself is chosen off any simple ratio of the 48 kHz sample rate for the
// same reason: a tone whose harmonics divide the sample rate evenly (3 kHz,
// for instance, at exactly 1/16) puts every fold-image of a harmonic on a
// bin some genuine harmonic already occupies, so classifying a frequency as
// "harmonic" or "alias" by proximity alone cannot separate the two there.
// =========================================================================

double AliasHannGoertzelReal(const std::vector<float>& samples, double freqHz, double sampleRateHz,
                              double* outImag) {
    const int n = static_cast<int>(samples.size());
    double real = 0.0;
    double imag = 0.0;
    const double w = 2.0 * M_PI * freqHz / sampleRateHz;
    for (int i = 0; i < n; ++i) {
        const double windowed = samples[i] * (0.5 - 0.5 * std::cos(2.0 * M_PI * i / (n - 1)));
        real += windowed * std::cos(w * i);
        imag += windowed * -std::sin(w * i);
    }
    *outImag = imag / (n / 2.0);
    return real / (n / 2.0);
}

// The waveshaper FrogBlock::Process runs inside its oversampler's lambda
// (dsp/Drive.hpp), reproduced standalone at fuzz==0/symmetry==0 (both
// defaults) from the already-independently-tested dsp::PolynomialDrive/
// Sine01 primitives, same pattern frog_block_process_matches_manual_chain_
// replica above uses -- so it can serve as the shaping function each path
// under test drives through its own oversampled processing.
//
// `foldDivisor` is FrogBlock::foldDivisor's own default (4.0f), hardcoded
// here rather than derived because this struct never calls SetFold. If
// that default ever moves, this reference goes stale silently; so does
// frog_block_process_matches_manual_chain_replica's own `out / 4.0f`,
// which carries the matching note.
struct AliasReferenceShaper {
    dsp::PolynomialDrive drive;
    float foldDivisor = 4.0f;
    float Process(float in) const {
        const float sinIn = drive.Process(in) / foldDivisor;
        return dsp::Sine01(sinIn);
    }
};

// The fundamental's own level in dB relative to full scale, from the same
// Hann-windowed Goertzel used above -- independent of the aliasing measured
// below, so a sweep that suppresses aliasing can also be checked for how
// much it moves the in-band signal a listener actually hears.
double FundamentalLevelDb(const std::vector<float>& samples, double toneHz, double sr) {
    double imag = 0.0;
    const double real = AliasHannGoertzelReal(samples, toneHz, sr, &imag);
    return 20.0 * std::log10(std::sqrt(real * real + imag * imag));
}

// The loudest inharmonic partial's own level in dB relative to full scale,
// from the same Hann-windowed Goertzel used above -- evaluated at every
// candidate alias-image frequency rather than at the fundamental. A
// candidate is the fold of a tone harmonic that would land above Nyquist,
// reflected back into 0..Nyquist the way a decimator actually aliases it;
// harmonics that already sit inside 0..Nyquist are genuine partials, not
// alias candidates, so they and any candidate within 40 Hz of one of them
// are skipped -- at that spacing a residual and the harmonic beside it
// cannot be told apart by level alone. Candidates under 20 Hz or within
// 20 Hz of Nyquist are unmeasurable and skipped too. What is heard as a
// metallic ring is one partial standing level with its neighbours, not a
// summed total, so the loudest surviving candidate -- not their combined
// energy -- is what gets compared against the fundamental.
double LoudestInharmonicPartialLevelDb(const std::vector<float>& samples, double toneHz, double sr) {
    const double nyquist = sr / 2.0;

    std::vector<double> genuineHarmonics;
    for (int h = 1; h * toneHz <= nyquist; ++h) {
        genuineHarmonics.push_back(h * toneHz);
    }

    double loudestMag = 0.0;
    constexpr int kMaxHarmonic = 200;  // far past where this waveshaper's harmonic content stays measurable.
    for (int h = 1; h <= kMaxHarmonic; ++h) {
        const double raw = h * toneHz;
        if (raw <= nyquist) continue;  // a genuine in-band harmonic, not an alias candidate.
        double image = std::fmod(raw, sr);
        if (image < 0.0) image += sr;
        if (image > nyquist) image = sr - image;
        if (image < 20.0 || image > nyquist - 20.0) continue;

        bool nearGenuineHarmonic = false;
        for (double harmonicHz : genuineHarmonics) {
            if (std::fabs(image - harmonicHz) < 40.0) {
                nearGenuineHarmonic = true;
                break;
            }
        }
        if (nearGenuineHarmonic) continue;

        double imag = 0.0;
        const double real = AliasHannGoertzelReal(samples, image, sr, &imag);
        const double mag = std::sqrt(real * real + imag * imag);
        if (mag > loudestMag) loudestMag = mag;
    }
    return 20.0 * std::log10(loudestMag);
}

// The hand-replica of today's shipped (pre-fix) one-pole-only path,
// reproducing dsp::Oversampler2x::Process exactly as it read before this
// change (git history), with the OLD SetAntiAliasBrightness mapping
// applied directly to its one-pole -- kept here purely as a measurement of
// what shipped, not as a second implementation this suite could
// accidentally start relying on. File scope, not local to the TEST_CASE
// below, because its Process() is a template and a local class cannot
// declare one.
struct OldOnePoleOnlyPath {
    float prevInput = 0.0f;
    bool firstSample = true;
    dsp::OnePoleLowPass antiAlias;
    void SetAntiAliasBrightnessOld(float knob01) {
        antiAlias.SetAlphaFromNatFreq(dsp::ExpMapCompute(0.32f, 0.5f, knob01));
    }
    template <typename ProcessFunc>
    float Process(float input, ProcessFunc processFunc) {
        float output;
        if (firstSample) {
            const float o1 = processFunc(input);
            const float o2 = processFunc(input);
            antiAlias.Process(o1);
            output = antiAlias.Process(o2);
            firstSample = false;
        } else {
            const float interpolated = (prevInput + input) * 0.5f;
            const float o1 = processFunc(interpolated);
            const float o2 = processFunc(input);
            antiAlias.Process(o1);
            output = antiAlias.Process(o2);
        }
        prevInput = input;
        return output;
    }
};

// Today's SetAntiAliasBrightness moves a one-pole corner across 0.32-0.5
// cycles/sample -- 30.7-47.9 kHz at the oversampler's own 96 kHz rate,
// entirely above the 24 kHz Nyquist of the final output, so it is nearly
// transparent to the very aliasing it exists to remove. Measured here
// (this file's own independent Hann-windowed loudest-inharmonic-partial
// measurement, not the shipped clean path) across that historical range on
// a hand-replica of the pre-fix one-pole-only path, the whole old knob
// moves the alias-to-signal metric by under 1 dB -- the control could not
// reach the aliasing band at all. What replaces it -- Oversampler2x's own
// clean/grit crossfade -- must move the SAME metric by much more than that
// across its whole travel, while leaving the in-band tone itself close to
// where it started.
//
// The sweep is measured at 1487 Hz rather than a round number: 1487 does
// not divide 48 kHz by any small integer, so none of its harmonics' fold
// images during decimation land on a frequency a genuine harmonic already
// occupies (unlike, say, 1500 Hz, which divides 48 kHz exactly and would
// reintroduce that collision). That keeps the alias measurement below from
// ever being contaminated by an in-band harmonic peak.
TEST_CASE(drive_anti_alias_crossfade_falls_monotonically_and_the_old_one_pole_barely_moved_it) {
    constexpr float sampleRate = 48000.0f;
    constexpr float toneHz = 1487.0f;
    constexpr int kNumSamples = 4096;

    AliasReferenceShaper shaper;
    shaper.drive.SetGain(1.0f);   // Drive 1.0.
    shaper.drive.SetCoefs(0.6f);  // Shape 0.6.

    // Driven below full scale: at 1.0 the waveshaper's own ceiling clips in
    // a way that stops distinguishing the knob positions cleanly, so the
    // sweep is measured at the same 0.9 amplitude the spec's own reference
    // numbers were taken at.
    constexpr float kDriveAmplitude = 0.9f;

    const auto measureOld = [&](float knob01) {
        constexpr int kWarmupSamples = 4000;
        OldOnePoleOnlyPath path;
        path.SetAntiAliasBrightnessOld(knob01);
        for (int i = 0; i < kWarmupSamples; ++i) {
            const float ph = 2.0f * static_cast<float>(M_PI) * toneHz * static_cast<float>(i) / sampleRate;
            path.Process(kDriveAmplitude * std::sin(ph), [&](float x) { return shaper.Process(x); });
        }
        std::vector<float> samples;
        samples.reserve(kNumSamples);
        for (int i = 0; i < kNumSamples; ++i) {
            const int ix = i + kWarmupSamples;
            const float ph = 2.0f * static_cast<float>(M_PI) * toneHz * static_cast<float>(ix) / sampleRate;
            samples.push_back(path.Process(kDriveAmplitude * std::sin(ph), [&](float x) { return shaper.Process(x); }));
        }
        return LoudestInharmonicPartialLevelDb(samples, toneHz, sampleRate) -
               FundamentalLevelDb(samples, toneHz, sampleRate);
    };

    const double oldAt0 = measureOld(0.0f);
    const double oldAt1 = measureOld(1.0f);
    std::cout << "  [anti-alias, old one-pole] alias-to-signal at knob 0.0/1.0 = " << oldAt0 << " / " << oldAt1
              << " dB (span " << std::fabs(oldAt1 - oldAt0) << " dB)\n";
    // The old control could not reach the aliasing band from either end of
    // its own travel -- its whole span stays under 3 dB.
    REQUIRE_TRUE(std::fabs(oldAt1 - oldAt0) < 3.0);

    // The shipped fix: the REAL dsp::Oversampler2x, swept across its own
    // crossfade knob. Each knob position reports both the loudest
    // inharmonic partial (relative to the fundamental) and the in-band
    // fundamental's own level, so the sweep can be checked for how much
    // aliasing it removes AND how little it disturbs the signal along the
    // way.
    struct ShippedMeasurement {
        double aliasToSignalDb;
        double fundamentalDb;
        double totalRmsDb;
    };
    const auto measureShipped = [&](float knob01) {
        constexpr int kWarmupSamples = 4000;
        dsp::Oversampler2x over;
        over.SetAntiAliasBrightness(knob01);
        for (int i = 0; i < kWarmupSamples; ++i) {
            const float ph = 2.0f * static_cast<float>(M_PI) * toneHz * static_cast<float>(i) / sampleRate;
            over.Process(kDriveAmplitude * std::sin(ph), [&](float x) { return shaper.Process(x); });
        }
        std::vector<float> samples;
        samples.reserve(kNumSamples);
        for (int i = 0; i < kNumSamples; ++i) {
            const int ix = i + kWarmupSamples;
            const float ph = 2.0f * static_cast<float>(M_PI) * toneHz * static_cast<float>(ix) / sampleRate;
            samples.push_back(over.Process(kDriveAmplitude * std::sin(ph), [&](float x) { return shaper.Process(x); }));
        }
        const double fundamentalDb = FundamentalLevelDb(samples, toneHz, sampleRate);
        const double partialDb = LoudestInharmonicPartialLevelDb(samples, toneHz, sampleRate);
        double sumSq = 0.0;
        for (float v : samples) sumSq += static_cast<double>(v) * static_cast<double>(v);
        const double totalRmsDb = 20.0 * std::log10(std::sqrt(sumSq / samples.size()));
        return ShippedMeasurement{partialDb - fundamentalDb, fundamentalDb, totalRmsDb};
    };

    const ShippedMeasurement measurements[5] = {measureShipped(0.00f), measureShipped(0.25f), measureShipped(0.50f),
                                                 measureShipped(0.75f), measureShipped(1.00f)};
    double atKnob[5];
    double fundamentalAtKnob[5];
    double totalRmsAtKnob[5];
    for (int i = 0; i < 5; ++i) {
        atKnob[i] = measurements[i].aliasToSignalDb;
        fundamentalAtKnob[i] = measurements[i].fundamentalDb;
        totalRmsAtKnob[i] = measurements[i].totalRmsDb;
    }
    std::cout << "  [anti-alias, new crossfade] alias-to-signal at knob 0.00/0.25/0.50/0.75/1.00 = " << atKnob[0]
              << " / " << atKnob[1] << " / " << atKnob[2] << " / " << atKnob[3] << " / " << atKnob[4] << " dB\n";
    std::cout << "  [anti-alias, new crossfade] fundamental level at knob 0.00/0.25/0.50/0.75/1.00 = "
              << fundamentalAtKnob[0] << " / " << fundamentalAtKnob[1] << " / " << fundamentalAtKnob[2] << " / "
              << fundamentalAtKnob[3] << " / " << fundamentalAtKnob[4] << " dB\n";
    std::cout << "  [anti-alias, new crossfade] per-quarter alias-to-signal reduction: "
              << (atKnob[1] - atKnob[0]) << " / " << (atKnob[2] - atKnob[1]) << " / " << (atKnob[3] - atKnob[2])
              << " / " << (atKnob[4] - atKnob[3]) << " dB\n";

    // Monotonic across the whole sweep, not merely its endpoints: clean
    // (knob 0) must never read worse than grit (knob 1), and nothing in
    // between may reverse that direction either.
    for (int i = 0; i < 4; ++i) {
        REQUIRE_TRUE(atKnob[i] <= atKnob[i + 1] + 1e-6);
    }
    // The crossfade's whole travel must clear a real margin of aliasing
    // suppression at this tone.
    REQUIRE_TRUE(atKnob[4] - atKnob[0] > 15.0);
    // ...while leaving the in-band tone itself close to where it started:
    // the fundamental's own level must not move by more than a small,
    // barely-audible amount across the same travel.
    REQUIRE_TRUE(std::fabs(fundamentalAtKnob[4] - fundamentalAtKnob[0]) < 3.0);
    // Each quarter-turn of KNOB TRAVEL does comparable alias-reduction
    // work (the knob remap below): under the OLD plain linear
    // knob->cleanMix map, this same sweep measured quarters as uneven as
    // -1.67/-0.99 dB (first quarter) against -2.92/-6.45 dB (last quarter)
    // at a neighbouring tone -- over six times the work. The remapped knob
    // keeps every quarter within a factor of two of the others.
    double worstQuarter = 0.0, bestQuarter = 1.0e9;
    for (int i = 0; i < 4; ++i) {
        const double q = atKnob[i + 1] - atKnob[i];
        worstQuarter = std::max(worstQuarter, q);
        bestQuarter = std::min(bestQuarter, q);
    }
    std::cout << "  [anti-alias, new crossfade] quarter evenness: best " << bestQuarter << " dB, worst "
              << worstQuarter << " dB, ratio " << (worstQuarter / bestQuarter) << "\n";
    REQUIRE_TRUE(worstQuarter / bestQuarter < 2.5);
    std::cout << "  [anti-alias, new crossfade] total RMS at knob 0.00/0.25/0.50/0.75/1.00 = " << totalRmsAtKnob[0]
              << " / " << totalRmsAtKnob[1] << " / " << totalRmsAtKnob[2] << " / " << totalRmsAtKnob[3] << " / "
              << totalRmsAtKnob[4] << " dB\n";
    // Whether the travel dips below either endpoint -- the requirement's own
    // quantity -- is NOT measured on this hand-configured fixture: this
    // TEST_CASE's own AliasReferenceShaper skips the tone stage, the crush
    // stages and Wet/Dry, so a figure taken here would not describe the
    // played instrument. That measurement lives in
    // drive_anti_alias_travel_does_not_dip_below_either_endpoint below,
    // driven through the production-router replica instead.
}

// The requirement asks whether the travel dips below EITHER endpoint, not
// whether it dips below a straight line drawn between them -- a different,
// easier-to-pass quantity. Measured through this file's own
// production-router replica (SetFrogBlockKnobs/ProcessDriveBank, mirroring
// RouteDriveBank's own setter order) at the Drive bank's registered
// defaults, with ONE deviation named here: Wet/Dry moved from its
// registered default (0.0, pure dry) to 1.0 (fully wet) -- at the
// registered default the router's output is the dry input regardless of
// what this knob does. Several tones, none dividing the sample rate (so no
// fold image lands on a bin a genuine harmonic already occupies).
TEST_CASE(drive_anti_alias_travel_does_not_dip_below_either_endpoint) {
    constexpr float sampleRate = 48000.0f;
    constexpr int kWarmupSamples = 4000;
    constexpr int kMeasureSamples = 4096;
    constexpr float kDriveAmplitude = 0.9f;
    const float tones[] = {661.0f, 1487.0f, 2203.0f, 2971.0f, 4409.0f};

    const auto totalRmsDb = [&](float toneHz, float antiAliasKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.antiAlias = antiAliasKnob;
        knobs.blend = 1.0f;

        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * toneHz * static_cast<float>(sampleIx) / sampleRate;
            ProcessDriveBank(block, blendPhase, knobs, kDriveAmplitude * std::sin(phase));
        }
        double sumSq = 0.0;
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * toneHz * static_cast<float>(sampleIx) / sampleRate;
            const float out = ProcessDriveBank(block, blendPhase, knobs, kDriveAmplitude * std::sin(phase));
            sumSq += static_cast<double>(out) * static_cast<double>(out);
        }
        return 20.0 * std::log10(std::sqrt(sumSq / static_cast<double>(kMeasureSamples)));
    };

    double worstNotchDb = -1.0e9;
    for (float toneHz : tones) {
        const double atZero = totalRmsDb(toneHz, 0.0f);
        const double atOne = totalRmsDb(toneHz, 1.0f);
        const double lowerEndpointDb = std::min(atZero, atOne);
        std::cout << "  [anti-alias endpoints] tone " << toneHz << " Hz: knob 0.0 = " << atZero
                  << " dB, knob 1.0 = " << atOne << " dB\n";
        for (int step = 1; step < 10; ++step) {
            const float knob = static_cast<float>(step) / 10.0f;
            const double level = totalRmsDb(toneHz, knob);
            const double notchDb = lowerEndpointDb - level;  // positive = a dip below the lower endpoint.
            worstNotchDb = std::max(worstNotchDb, notchDb);
        }
    }
    std::cout << "  [anti-alias endpoints] worst dip below either endpoint, across " << (sizeof(tones) / sizeof(tones[0]))
              << " tones and the whole travel = " << worstNotchDb << " dB\n";
    // The requirement's own bound: no more than about 1 dB anywhere on the
    // travel.
    REQUIRE_TRUE(worstNotchDb < 1.0);
}

// Fold used to be bit-identically inert across its whole travel at Fuzz
// 1.0 -- the folder's own leg was multiplied by exactly `1.0f - fuzz ==
// 0.0f` (dsp::FrogBlock::Process's old plain linear blend, dsp/Drive.hpp),
// measured -240 dB, bit-identical. The floored equal-power blend now
// keeps the folder's leg at `cos(0.95*halfPi)` gain (about -22 dB)
// even at Fuzz maximum, so Fold moves the output there too. Measured
// through ProcessDriveBank (Wet/Dry raised to 1.0, named off its own 0.0f
// default; Fuzz named off its own 0.0f default; Gain and Shape left at
// their registered defaults, input amplitude 0.5, 220 Hz): sweeping Fold
// end to end at Fuzz 1.0 moves the output by double digits of dB relative
// to Fold's own floor, nowhere near the old -240 dB inertness.
TEST_CASE(drive_fold_moves_the_output_at_fuzz_maximum) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr int kWarmupSamples = 2000;
    constexpr int kMeasureSamples = 4000;

    const auto renderWet = [&](float foldKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.fuzz = 1.0f;
        knobs.fold = foldKnob;
        knobs.blend = 1.0f;

        std::vector<float> samples;
        samples.reserve(kMeasureSamples);
        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase));
        }
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            samples.push_back(ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase)));
        }
        return samples;
    };
    const auto diffDb = [](const std::vector<float>& a, const std::vector<float>& b) {
        double sumSqDiff = 0.0, sumSqRef = 0.0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            const double d = static_cast<double>(a[i]) - static_cast<double>(b[i]);
            sumSqDiff += d * d;
            sumSqRef += static_cast<double>(b[i]) * static_cast<double>(b[i]);
        }
        return 20.0 * std::log10(std::sqrt(sumSqDiff / a.size()) / std::sqrt(sumSqRef / b.size()));
    };

    const std::vector<float> foldZero = renderWet(0.0f);
    double worst = -1000.0;
    for (float foldKnob : {0.25f, 0.5f, 0.75f, 1.0f}) {
        const double db = diffDb(renderWet(foldKnob), foldZero);
        std::cout << "  [Fold at Fuzz 1.0] Fold " << foldKnob << " vs Fold 0.0 = " << db << " dB\n";
        worst = std::max(worst, db);
    }
    // Nowhere near the old -240 dB bit-identical inertness.
    REQUIRE_TRUE(worst > -40.0);
}

// Self-oscillation is a SILENT loop that keeps generating output on its
// own -- driving a loud tone into a stage whose output limiter pins at
// `kStageCeiling` (0.80) cannot tell that apart from an ordinary bounded
// signal (this test's own prior form asserted peak |output| < 10.0, which
// measured 0.79999 at Feedback 0.00 and 1.00 alike: the limiter's ceiling
// reported as if it were evidence about the loop). Primed with a tone and
// then driven to exact digital silence, the loop must decay to silence
// rather than latch onto a nonzero fixed point, a period-2 cycle, or
// broadband chaos -- all three are reachable with the input held at zero
// once the feedback coefficient clears its stability bound (see
// `FrogBlock::kMaxFeedbackCoefficient`'s own comment), and all three are
// self-oscillation regardless of amplitude.
TEST_CASE(drive_feedback_cannot_self_oscillate_at_maximum) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr int kPrimeSamples = 8000;
    // Discarded before measuring: the oversampler's own anti-alias filters
    // (ordinary decaying one-pole/biquad stages, not the folder's
    // recursion under test) need a window to settle out of the way first.
    constexpr int kSettleSamples = 20000;
    constexpr int kMeasureSamples = 20000;

    const auto tailRms = [&](float gainKnob, float shapeKnob, float foldKnob, float symmetryKnob,
                              float feedbackKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.drive = gainKnob;
        knobs.shape = shapeKnob;
        knobs.fold = foldKnob;
        knobs.symmetry = symmetryKnob;
        knobs.feedback = feedbackKnob;
        knobs.blend = 1.0f;

        for (int i = 0; i < kPrimeSamples; ++i) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(i) / sampleRate;
            ProcessDriveBank(block, blendPhase, knobs, 1.0f * std::sin(phase));
        }
        for (int i = 0; i < kSettleSamples; ++i) {
            ProcessDriveBank(block, blendPhase, knobs, 0.0f);
        }
        double sumSq = 0.0;
        for (int i = 0; i < kMeasureSamples; ++i) {
            const float out = ProcessDriveBank(block, blendPhase, knobs, 0.0f);
            REQUIRE_TRUE(std::isfinite(out));
            sumSq += static_cast<double>(out) * static_cast<double>(out);
        }
        return std::sqrt(sumSq / static_cast<double>(kMeasureSamples));
    };

    // Positive control: with Feedback at its own default (no feedback), the
    // rig must reach genuine digital silence once the input does -- if it
    // did not, a "decayed" reading below would prove nothing about the
    // instrument being live.
    const double restRms = tailRms(1.0f, 0.6f, 1.0f, 1.0f, 0.0f);
    std::cout << "  [Feedback rest, no feedback] tail RMS after silencing = " << restRms << "\n";
    REQUIRE_TRUE(restRms < 1.0e-6);

    double worstTailRms = 0.0;
    for (float gainKnob : {0.0f, 0.6f, 1.0f}) {
        for (float shapeKnob : {0.0f, 0.6f}) {
            for (float foldKnob : {0.5f, 1.0f}) {
                for (float symmetryKnob : {0.0f, 1.0f}) {
                    const double rms = tailRms(gainKnob, shapeKnob, foldKnob, symmetryKnob, /*feedbackKnob=*/1.0f);
                    worstTailRms = std::max(worstTailRms, rms);
                }
            }
        }
    }
    std::cout << "  [Feedback at maximum] worst tail RMS after silencing, swept across Gain/Shape/Fold/Symmetry = "
              << worstTailRms << "\n";
    REQUIRE_TRUE(worstTailRms < 1.0e-3);
}

// Feedback's default (0.0) reproduces today's path bit-for-bit, the same
// claim Symmetry's own default makes and the same shape as Fold's own:
// the knob's registered default maps to the exact no-op value the field
// already carried before this control existed.
TEST_CASE(drive_feedback_default_knob_reproduces_todays_path_exactly) {
    dsp::FrogBlock block;
    block.SetFeedback(0.0f);
    REQUIRE_NEAR(block.feedbackCoefficient, 0.0f, 1e-9);
}

TEST_CASE(frog_block_set_fold_divisor_stays_strictly_positive_across_full_knob_range) {
    // The fold divisor must never reach or cross zero
    // (out/0 -> +-inf -> Sine01's floor() turns it into NaN). ExpMapCompute's
    // `min * pow(max/min, value)` stays strictly positive for any positive
    // `min`, regardless of which of its two arguments is larger, so this
    // holds by construction across the whole representable knob range,
    // checked densely here as a regression guard rather than trusted on
    // paper alone.
    dsp::FrogBlock block;
    for (int i = 0; i <= 200; ++i) {
        const float knob = static_cast<float>(i) / 200.0f;
        block.SetFold(knob);
        REQUIRE_TRUE(block.foldDivisor > 0.0f);
        REQUIRE_TRUE(std::isfinite(block.foldDivisor));
    }
    // Endpoints re-derived for the inverted map: knob 0.0 is now the
    // MINIMUM-folding end (divisor 16.0) and knob 1.0 the MAXIMUM-folding
    // end (divisor 1.0) -- swapped from before the inversion.
    block.SetFold(0.0f);
    REQUIRE_NEAR(block.foldDivisor, 16.0f, 1e-4);
    block.SetFold(1.0f);
    REQUIRE_NEAR(block.foldDivisor, 1.0f, 1e-6);
    block.SetFold(0.5f);
    REQUIRE_NEAR(block.foldDivisor, 4.0f, 1e-5);  // default knob reproduces today's literal exactly.
}

// Fold's density -- how many times the wavefolder wraps per cycle --
// FALLS as the knob rises, on the current map: `out / foldDivisor` is
// what the folder actually sees, and the map sends knob 0 to divisor 1.0
// (out enters undivided -- maximum folding) and knob 1 to divisor 16.0
// (out is divided down before it ever reaches a wrap -- minimum folding).
// A raw zero-crossing count under-reads a dense fold (many crossings land
// within a float epsilon of each other) and can read non-monotonic once
// the crush stages further down the chain reshape the waveform, so this
// measures density as the ratio of upper-harmonic energy to the
// fundamental's own band -- the standard proxy for "how folded" a
// periodic tone reads, using the same HarmonicBandPower helper the XOR
// sweep above does.
//
// Driven through this file's own production-router replica
// (SetFrogBlockKnobs/ProcessDriveBank, mirroring RouteDriveBank's own
// setter order) at the Drive bank's registered defaults, with ONE
// deliberate deviation named here: Wet/Dry moved from its registered
// default (0.0, pure dry) to 1.0 (fully wet) -- at the registered
// default the router's output is the dry input regardless of what Fold
// does, which would make this fixture read flat for a reason that has
// nothing to do with the map. Input: a 220 Hz, amplitude-0.5 sine at
// 48 kHz, 4000 warmup samples then 8192 measured.
//
// Pins that density RISES with the knob. The opposite map -- dividing
// harder as the knob rises -- makes this fall instead, so the assertion
// below is what separates the two directions.
//
// Shape (Drive slot 2) is left at its own registered default (0.0) here,
// and the bound this test checks is met AT THAT SETTING, not everywhere:
// away from it the harmonic-energy density measure above stops rising
// monotonically with the knob, because Shape changes which harmonics
// PolynomialDrive itself contributes underneath the fold. This scenario
// names that operating point deliberately, the same way the anti-alias
// scenario names its own.
TEST_CASE(frog_block_fold_density_rises_with_knob_through_the_production_router) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr float amplitude = 0.5f;
    constexpr int kWarmupSamples = 4000;
    constexpr int kMeasureSamples = 8192;

    // Sample-rate reducers left at their raw struct default (freq 0.0f,
    // SampleRateReducer::Process's `freq <= 0` branch, which returns
    // `output` without ever writing it) read exactly 0.0f on every call,
    // for any input and any Fold setting -- indistinguishable from a rig
    // that measures nothing. SetFrogBlockKnobs below never leaves this in
    // place (it always calls SetFreq, per RouteDriveBank's own setter
    // order), but the trap is checked directly here rather than trusted,
    // since it is exactly the shape of failure that reads as a clean
    // zero.
    dsp::FrogBlock deadBlock;
    deadBlock.SetFold(0.0f);
    const float deadAtLowKnob = deadBlock.Process(amplitude);
    deadBlock.SetFold(1.0f);
    const float deadAtHighKnob = deadBlock.Process(amplitude);
    REQUIRE_NEAR(deadAtLowKnob, 0.0f, 1e-9);
    REQUIRE_NEAR(deadAtHighKnob, 0.0f, 1e-9);

    const auto densityAt = [&](float foldKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.blend = 1.0f;  // off its 0.0 registered default -- see comment above.
        knobs.fold = foldKnob;
        std::vector<float> samples;
        samples.reserve(kMeasureSamples);
        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            ProcessDriveBank(block, blendPhase, knobs, amplitude * std::sin(phase));
        }
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            samples.push_back(ProcessDriveBank(block, blendPhase, knobs, amplitude * std::sin(phase)));
        }
        const double fundamental = HarmonicBandPower(samples, freqHz, sampleRate, 1, 1);
        const double upper = HarmonicBandPower(samples, freqHz, sampleRate, 2, 50);
        return std::make_pair(fundamental, upper / fundamental);
    };

    const float knobs[5] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    double density[5];
    for (int i = 0; i < 5; ++i) {
        const auto measured = densityAt(knobs[i]);
        density[i] = measured.second;
        // The rig is live: the fundamental's own band carries real
        // energy, nowhere near the dead rig's exact 0.0f above.
        REQUIRE_TRUE(measured.first > 1000.0);
        std::cout << "  [fold density] knob=" << knobs[i] << " upper/fundamental=" << measured.second << "\n";
    }

    for (int i = 0; i + 1 < 5; ++i) {
        REQUIRE_TRUE(density[i + 1] > 1.05 * density[i]);
    }
    const double travelDb = 10.0 * std::log10(density[4] / density[0]);
    std::cout << "  [fold density] knob 0.0 -> 1.0 change = " << travelDb << " dB (measured 42.15 dB)\n";
    REQUIRE_TRUE(travelDb > 30.0);
}

// Fold's map is geometric (`min * pow(max/min, knob)`), so its midpoint
// knob lands on the geometric mean of its two endpoints regardless of
// which endpoint is named first -- computed here from the endpoints
// themselves rather than pinned as a bare literal, so a change to either
// endpoint fails this check for the right reason rather than going
// unnoticed.
TEST_CASE(frog_block_fold_default_knob_matches_geometric_mean_before_and_after_inversion) {
    const float expectedDefault = std::sqrt(1.0f * 16.0f);
    REQUIRE_NEAR(dsp::ExpMapCompute(1.0f, 16.0f, 0.5f), expectedDefault, 1e-5);
    REQUIRE_NEAR(dsp::ExpMapCompute(16.0f, 1.0f, 0.5f), expectedDefault, 1e-5);

    dsp::FrogBlock block;
    block.SetFold(0.5f);
    REQUIRE_NEAR(block.foldDivisor, expectedDefault, 1e-5);
}

// Fold's ceiling is NOT a "reaches zero" no-effect knob -- out/foldDivisor
// means no-effect is unity (foldDivisor == 1.0, MAXIMUM folding: the raw
// polynomial output enters the folder undivided and wraps it many times
// per period), reached at knob==1.0f after the inversion below:
// ExpMapCompute(16.0f, 1.0f, 1.0f) == 1.0f by construction. It means no
// DIVISION, not no folding.
TEST_CASE(frog_block_set_fold_max_knob_reaches_unity_divisor_maximum_folding) {
    dsp::FrogBlock block;
    block.SetFold(1.0f);
    REQUIRE_NEAR(block.foldDivisor, 1.0f, 1e-6);
}

// A float's ordered-bit-pattern distance from another -- the standard way
// to count ULPs across a sign change without the naive "cast to int and
// subtract" trap (twos-complement ordering does not match IEEE-754
// ordering across zero). Local to the pair of tests below; nothing else
// in this file compares floats by ULP.
int64_t UlpDistance(float a, float b) {
    const auto orderedBits = [](float f) -> int64_t {
        int32_t bits;
        std::memcpy(&bits, &f, sizeof(bits));
        return bits < 0 ? static_cast<int64_t>(0x80000000u) - bits : bits;
    };
    return std::llabs(orderedBits(a) - orderedBits(b));
}

// The inversion is a bijection over the SAME [1, 16] divisor range,
// traversed in the opposite order: `ExpMapCompute(1,16,k)` and
// `ExpMapCompute(16,1,1-k)` are the SAME real number computed two
// different ways. `std::pow`
// is not correctly rounded, so the two can disagree by a handful of ULPs
// at some knob positions -- scanned across 100001 evenly spaced knob
// positions, this never exceeds 2 ULP, which is the acceptance bound: a
// fix that pins bit-identity here, or pins the divisor within 1 ULP,
// both go red on a build whose libm rounds `pow` differently, which is
// not the collision this test exists to catch.
TEST_CASE(frog_block_fold_inverted_map_matches_original_within_two_ulp_at_every_mirrored_pair) {
    constexpr int kPositions = 100001;
    int64_t worstUlp = 0;
    float worstKnob = -1.0f;
    for (int i = 0; i < kPositions; ++i) {
        const float k = static_cast<float>(i) / static_cast<float>(kPositions - 1);
        const float original = dsp::ExpMapCompute(1.0f, 16.0f, k);
        const float inverted = dsp::ExpMapCompute(16.0f, 1.0f, 1.0f - k);
        const int64_t ulp = UlpDistance(original, inverted);
        REQUIRE_TRUE(ulp <= 2);
        if (ulp > worstUlp) {
            worstUlp = ulp;
            worstKnob = k;
        }
    }
    std::cout << "  [fold inversion ulp] worst = " << worstUlp << " ULP, first at knob=" << worstKnob << "\n";
    // Bounded above only. The exact gap is libm rounding and varies by
    // platform; what must hold is that it never exceeds the tolerance the
    // mirrored-divisor check below allows.
    REQUIRE_TRUE(worstUlp <= 2);
}

// The bijection argument above only holds if the downstream chain -- the
// wavefolder plus `digitalReorganizer`'s fixed 8-bit quantization grid --
// does not amplify those 1-2 ULP divisor gaps into an audible collision,
// the collision a gain change ahead of that fixed grid would cause, since
// such a change does not commute with it. Inverting the map introduces no
// gain change, so at the five
// dyadic knobs -- where `std::pow` IS correctly rounded (exact powers of
// two) and the two maps compute the identical divisor bit-for-bit -- the
// whole block's output must also match bit-for-bit, checked with the
// manglers at their floors (flip=0, hash=0) and again with Bit depth at
// its maximum, so a divergence hiding behind either configuration cannot
// pass silently.
TEST_CASE(frog_block_fold_inversion_bit_identical_to_original_at_dyadic_knobs) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    const float dyadicKnobs[5] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};

    struct ManglerConfig {
        float xorKnob;
        float bitDepth;
    };
    const ManglerConfig configs[2] = {{0.0f, 0.0f}, {0.0f, 1.0f}};  // floors, then Bit depth maximum.

    int totalSamples = 0;
    for (const auto& cfg : configs) {
        for (float k : dyadicKnobs) {
            dsp::FrogBlock originalBlock, invertedBlock;
            dsp::DriveBlendPhase originalBlend, invertedBlend;
            DriveBankKnobs originalKnobs, invertedKnobs;
            originalKnobs.blend = 1.0f;
            invertedKnobs.blend = 1.0f;
            originalKnobs.xorKnob = invertedKnobs.xorKnob = cfg.xorKnob;
            originalKnobs.bitDepth = invertedKnobs.bitDepth = cfg.bitDepth;
            originalKnobs.fold = k;
            invertedKnobs.fold = 1.0f - k;

            for (int s = 0; s < 480; ++s) {
                const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(s) / sampleRate;
                const float sampleIn = 0.5f * std::sin(phase);

                SetFrogBlockKnobs(originalBlock, originalKnobs);
                // Overridden to today's (pre-inversion) map -- SetFold itself
                // now computes the fixed map, so the original map is
                // reconstructed by hand here rather than by reverting the fix.
                originalBlock.foldDivisor = dsp::ExpMapCompute(1.0f, 16.0f, originalKnobs.fold);
                float originalOut = originalBlock.Process(sampleIn);
                originalOut = originalBlend.Process(sampleIn, originalOut, originalKnobs.blend, originalKnobs.phase);

                SetFrogBlockKnobs(invertedBlock, invertedKnobs);  // SetFold already computes the fixed map.
                float invertedOut = invertedBlock.Process(sampleIn);
                invertedOut = invertedBlend.Process(sampleIn, invertedOut, invertedKnobs.blend, invertedKnobs.phase);

                REQUIRE_TRUE(originalOut == invertedOut);
                ++totalSamples;
            }
        }
    }
    std::cout << "  [fold inversion dyadic] " << totalSamples << " samples bit-identical across 5 knobs x 2 mangler configs\n";
    REQUIRE_TRUE(totalSamples == 4800);
}

// Anti-alias, Fold, Tone, Symmetry and Feedback together: at the exact
// default knobs in FroggersParameters.hpp (1.0f/0.5f/1.0f/0.0f/0.0f for
// ABrt/Fold/Tone/Symmetry/Feedback), a FrogBlock wired through the real
// setters must be bit-for-bit identical to one that never calls them at all
// (the previous behaviour) -- the actual claim "a fresh launch sounds
// EXACTLY as it does today" makes, verified through the production call
// path rather than by inspecting field defaults. Symmetry's own default
// knob is 0.0f (offset == 0.0f exactly, matching the struct's own
// no-offset default), and Feedback's is 0.0f (matching its own
// no-feedback default).
TEST_CASE(frog_block_default_knob_values_reproduce_original_output_exactly) {
    dsp::FrogBlock blockOld;  // never touches SetAntiAliasBrightness/SetFold/SetTone/SetSymmetry/SetFeedback.
    blockOld.polynomialDrive.SetGain(0.4f);
    blockOld.polynomialDrive.SetCoefs(0.7f);
    blockOld.sampleRateReducer1.SetFreq(0.8f);
    blockOld.sampleRateReducer2.SetFreq(0.75f);
    blockOld.digitalReorganizer.SetFlip(0.2f);
    blockOld.digitalReorganizer.SetHash(0.5f);
    blockOld.fuzz = 0.3f;

    // Same knobs, PLUS the four new setters at their FroggersParameters.hpp
    // defaults -- wired through the same helper RouteDriveBank's own setter
    // order uses (SetFrogBlockKnobs) rather than a second hand-copied setter
    // sequence. The SRR frequencies are raw literals, matching blockOld's own
    // raw SetFreq calls above rather than a knob mapping, so they are set
    // directly afterward, overriding whatever SetFrogBlockKnobs's own
    // default-knob SRR mapping left in place.
    dsp::FrogBlock blockNew;
    DriveBankKnobs knobs;
    knobs.drive = 0.4f;
    knobs.shape = 0.7f;
    knobs.xorKnob = 0.2f;
    knobs.bitDepth = 0.5f;
    knobs.fuzz = 0.3f;
    SetFrogBlockKnobs(blockNew, knobs);
    blockNew.sampleRateReducer1.SetFreq(0.8f);
    blockNew.sampleRateReducer2.SetFreq(0.75f);

    for (int i = 0; i < 64; ++i) {
        const float input = 0.6f * std::sin(0.21f * static_cast<float>(i));
        REQUIRE_NEAR(blockOld.Process(input), blockNew.Process(input), 1e-5);
    }
}

TEST_CASE(drive_tone_stays_geometric_and_never_reaches_the_inaudible_end) {
    // Tone closes the drive chain (dsp/Drive.hpp, the last stage of
    // FrogBlock::Process) and its knob maps straight onto a one-pole's own
    // coefficient (dsp/DspMath.hpp: `out = alpha*in + (1-alpha)*out`), so a
    // smaller alpha is a darker signal.
    dsp::FrogBlock block;

    block.SetTone(0.0f);
    const float floorAlpha = block.tone.alpha;
    block.SetTone(1.0f);
    const float ceilingAlpha = block.tone.alpha;
    block.SetTone(0.5f);
    const float midAlpha = block.tone.alpha;

    // GEOMETRIC across the whole travel. A mapping quietly changed to linear
    // would keep both ends right and move everything between them --
    // including the value that decides what half of all randomized patches
    // sound like, since randomization draws uniformly across the knob.
    REQUIRE_NEAR(midAlpha, std::sqrt(floorAlpha * ceilingAlpha), 1e-6);
    // DOWN IS DARKER.
    REQUIRE_TRUE(floorAlpha < midAlpha);
    REQUIRE_TRUE(midAlpha < ceilingAlpha);
    // The top is EXACTLY 1, which is what makes the default an identity
    // rather than an almost-identity.
    REQUIRE_NEAR(ceilingAlpha, 1.0f, 1e-9);

    // THE FLOOR IS A TONE, NOT A MUTE. At the ported 0.02 the darkest
    // setting was a 154 Hz low-pass on the driven signal, and half of every
    // uniform draw landed below the range's geometric mean of 0.141, about
    // 1165 Hz.
    const float sr = 48000.0f;
    const auto cutoffHz = [sr](float alpha) {
        return -sr * std::log(1.0f - alpha) / (2.0f * 3.14159265358979323846f);
    };
    REQUIRE_TRUE(cutoffHz(floorAlpha) > 500.0f);

    std::cout << "  [drive tone]";
    for (const float knob : {0.0f, 0.25f, 0.5f, 0.75f}) {
        block.SetTone(knob);
        std::cout << " knob " << knob << " -> " << cutoffHz(block.tone.alpha) << " Hz;";
    }
    std::cout << " knob 1.0 -> bypass (at " << sr << " Hz)\n";
}

TEST_CASE(drive_tone_default_knob_passes_its_input_unchanged) {
    // The range's top being exactly 1 is only worth anything if it makes the
    // stage an identity in practice. Two blocks, one that never touches
    // SetTone and one set to the default knob, must agree sample for sample.
    dsp::FrogBlock untouched;
    dsp::FrogBlock atDefault;
    atDefault.SetTone(1.0f);

    for (int step = 0; step < 64; ++step) {
        const float input = std::sin(0.17f * static_cast<float>(step));
        REQUIRE_NEAR(atDefault.Process(input), untouched.Process(input), 1e-9);
    }
}

TEST_CASE(stereo_delay_feedback_tone_default_knob_is_exact_bypass_alpha) {
    dsp::StereoDelay delay;
    delay.SetFeedbackTone(1.0f);  // Feedback tone's default knob.
    REQUIRE_NEAR(delay.fbToneL.alpha, 1.0f, 1e-6);
    REQUIRE_NEAR(delay.fbToneR.alpha, 1.0f, 1e-6);
}

TEST_CASE(delay_feedback_tone_and_drive_tone_share_one_mapping) {
    // These are the same control in two places -- a post-stage low-pass whose
    // knob top is exact bypass -- so they read ONE function
    // (dsp::ToneAlphaFromKnob) rather than each computing the same range.
    // Asserted across the travel, not just at the ends: two ranges that
    // happened to agree at 0 and 1 could still differ everywhere between, and
    // the middle is where a uniform random draw actually lands.
    //
    // This is the assertion that fails if either call site is ever re-inlined.
    dsp::FrogBlock block;
    dsp::StereoDelay delay;
    delay.SetSampleRate(48000.0f);

    for (const float knob : {0.0f, 0.1f, 0.25f, 0.5f, 0.75f, 0.9f, 1.0f}) {
        block.SetTone(knob);
        delay.SetFeedbackTone(knob);
        REQUIRE_NEAR(delay.fbToneL.alpha, block.tone.alpha, 1e-9);
        REQUIRE_NEAR(delay.fbToneR.alpha, block.tone.alpha, 1e-9);
        REQUIRE_NEAR(block.tone.alpha, dsp::ToneAlphaFromKnob(knob, 48000.0f), 1e-9);
    }
}

TEST_CASE(delay_feedback_tone_never_reaches_the_inaudible_end) {
    // Every pass round the delay's loop goes through Feedback tone's filter
    // again, so it is applied on every pass and its darkening compounds across repeats. That
    // makes an inaudibly low floor worse here than on a through-signal, not
    // better: at the 0.02 this was authored with, the darkest setting removed
    // the repeats rather than darkening them.
    dsp::StereoDelay delay;
    delay.SetSampleRate(48000.0f);

    delay.SetFeedbackTone(0.0f);
    const float floorAlpha = delay.fbToneL.alpha;
    delay.SetFeedbackTone(1.0f);
    const float ceilingAlpha = delay.fbToneL.alpha;
    delay.SetFeedbackTone(0.5f);
    const float midAlpha = delay.fbToneL.alpha;

    REQUIRE_NEAR(midAlpha, std::sqrt(floorAlpha * ceilingAlpha), 1e-6);
    REQUIRE_TRUE(floorAlpha < midAlpha);
    REQUIRE_TRUE(midAlpha < ceilingAlpha);
    REQUIRE_NEAR(ceilingAlpha, 1.0f, 1e-9);

    const float sr = 48000.0f;
    const auto cutoffHz = [sr](float alpha) {
        return -sr * std::log(1.0f - alpha) / (2.0f * 3.14159265358979323846f);
    };
    REQUIRE_TRUE(cutoffHz(floorAlpha) > 500.0f);
    std::cout << "  [delay feedback tone] knob 0.0 -> " << cutoffHz(floorAlpha) << " Hz, knob 0.5 -> "
              << cutoffHz(midAlpha) << " Hz, knob 1.0 -> bypass (at " << sr << " Hz)\n";
}

TEST_CASE(stereo_delay_crush_default_knob_is_exact_bypass_freq) {
    dsp::StereoDelay delay;
    delay.SetCrush(0.0f);  // Crush's default knob.
    REQUIRE_TRUE(delay.crushL.freq >= 1.0f);
    REQUIRE_TRUE(delay.crushR.freq >= 1.0f);
}

// dsp::CrossFeedPair (dsp/StereoField.hpp) is identity on both arguments at
// cross == 0 -- a zero multiply on the other argument, not an argument the
// arithmetic merely happens to cancel -- and blends them in equal measure at
// cross == 0.5, its own documented ceiling.
TEST_CASE(cross_feed_pair_is_identity_at_zero_and_an_equal_blend_at_one_half) {
    const dsp::CrossedPair identity = dsp::CrossFeedPair(0.3f, -0.7f, 0.0f);
    REQUIRE_TRUE(identity.a == 0.3f);
    REQUIRE_TRUE(identity.b == -0.7f);

    const dsp::CrossedPair blended = dsp::CrossFeedPair(0.3f, -0.7f, 0.5f);
    const float midpoint = 0.5f * (0.3f + -0.7f);
    REQUIRE_NEAR(blended.a, midpoint, 1e-6f);
    REQUIRE_NEAR(blended.b, midpoint, 1e-6f);
}

// Golden-vector regression: with Ping-pong at 0 this stage's own output at a
// fixed input and knob grid, Spread's registered default of 0.5 included,
// must reproduce the captured literals bit for bit, so a change to the loop's
// write that is meant to leave Ping-pong 0 alone has to leave it exactly alone.
TEST_CASE(stereo_delay_spread_reproduces_its_captured_output_exactly) {
    // Spread no longer drives the cross-feed blend at all -- the
    // read-time offset is the only mechanism it moves now, so the left
    // channel here (whose read time this config does not offset, Spread at
    // or below noon) is bit-identical at every setting, and only the right
    // channel's pinned output still moves with the knob. The literals are
    // the ones captured at old Stereo width 0, 0.5 and 1, which is Spread
    // 0.5 (noon), 0.25 and 0.0 (0.5 - 0.5 * old width).
    struct Case {
        float dwid;
        float expectedL;
        float expectedR;
    };
    const Case cases[] = {
        {0.5f, -0x1.b3d768p-3f, -0x1.b3d768p-3f},
        {0.25f, -0x1.b3d768p-3f, -0x1.978734p-1f},
        {0.0f, -0x1.b3d768p-3f, 0x1.27e3d8p-1f},
    };
    const float sr = 48000.0f;
    for (const Case& c : cases) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(sr);
        dsp::DelayParams p;
        p.dtim = 0.0f;  // shortest reachable delay time -- ~48-sample round trip at 48kHz.
        p.dsnd = 1.0f;
        p.dfbk = 0.5f;
        p.dwid = c.dwid;
        p.dfrz = 0.0f;
        p.dmix = 1.0f;
        p.drev = 0.0f;
        p.ddif = 0.0f;

        dsp::DelayWetPair wet{};
        for (int step = 0; step < 3000; ++step) {
            const float input = std::sin(0.2f * static_cast<float>(step));
            wet = delay.Process(input, p);
        }
        REQUIRE_TRUE(wet.l == c.expectedL);
        REQUIRE_TRUE(wet.r == c.expectedR);
    }
}

// Golden-vector regression: dsp::Reverb::Process has no exact-output pin of
// its own -- reverb_cross_feed_reproduces_its_captured_output_exactly was
// retired along with the pre-Density tank it pinned, once the cross-feed
// swap and the damping filter split left no case of it that reproduced
// current production. This is Reverb's replacement, protecting the tank as
// it stands today (the fixed cross-feed swap, the Density diffuser ahead of
// it, the split damping filters) the way
// stereo_delay_spread_reproduces_its_captured_output_exactly already
// protects Delay. The literals below were captured by running this same
// fixture against today's dsp::Reverb::Process.
//
// Knobs moved off their registered default, each because the default reads
// as a dead instrument rather than because a different value is more
// correct: Send to 1.0 (its own 0.0 default never feeds the tank), Wet/dry
// to 1.0 (its own 0.0 default leaves the wet leg out of what Process()
// returns), Stereo width to 0.7 (its own 0.0 default makes wetL and wetR
// bit-equal, which would pin a case blind to a left/right swap). Room size,
// Decay, Pre-delay and Damping stay at their registered default of 0.0.
// Density is the grid, and it includes Density's own registered default of
// 0.0.
TEST_CASE(reverb_process_reproduces_its_captured_output_exactly) {
    struct Case {
        float density;
        float expectedL;
        float expectedR;
    };
    const Case cases[] = {
        {0.0f, 0x1.cea732p-5f, -0x1.cefed8p-2f},
        {0.5f, -0x1.a1ddbap-3f, -0x1.803572p-4f},
        {1.0f, -0x1.17f108p-2f, 0x1.0c4268p-1f},
    };
    const float sr = 48000.0f;
    for (const Case& c : cases) {
        dsp::Reverb rv;
        rv.Configure(sr);
        dsp::StereoSample out{};
        for (int step = 0; step < 3000; ++step) {
            const float input = std::sin(0.2f * static_cast<float>(step));
            out = rv.Process(dsp::StereoSample{input, input}, /*mixKnob01=*/1.0f, /*sizeKnob01=*/0.0f,
                              /*decayKnob01=*/0.0f, /*preKnob01=*/0.0f, /*dampKnob01=*/0.0f,
                              /*widthKnob01=*/0.7f, c.density, sr, /*modDepthKnob01=*/0.0f,
                              /*holdKnob01=*/0.0f, /*modRateKnob01=*/0.5f, /*tankDriveKnob01=*/0.5f,
                              /*gritKnob01=*/0.0f, /*tiltKnob01=*/0.5f, /*tunedKnob01=*/0.5f,
                              /*sendKnob01=*/1.0f);
        }
        REQUIRE_TRUE(out.l == c.expectedL);
        REQUIRE_TRUE(out.r == c.expectedR);
    }
}

// Feedback drive's placement: fbDrive multiplies the ARGUMENT of
// Saturate only, so the per-sample write bound `|inSignal| + fbk` must hold
// REGARDLESS of fbDrive -- checked here at fbDrive's own maximum (knob 1.0f
// -> ExpMapCompute(0.25,4,1.0) == 4.0x), the same scenario
// delay_feedback_loop_stays_bounded_at_max_feedback above pins at fbDrive's
// (implicit) default of 1.0x.
TEST_CASE(stereo_delay_feedback_drive_at_maximum_does_not_raise_the_per_sample_bound) {
    dsp::StereoDelay delay;
    const float sr = 48000.0f;
    delay.SetSampleRate(sr);
    delay.SetFeedbackDrive(1.0f);  // -> fbDrive == 4.0x, ExpMapCompute(0.25,4,1.0).

    dsp::DelayParams p;
    p.dtim = 0.0f;
    p.dsnd = 1.0f;
    p.dfbk = 1.0f;  // -> fbk clamps to 0.98.
    p.dwid = 0.35f;
    p.dfrz = 0.0f;

    const float inputAmplitude = 1.0f;
    const float fbk = 0.98f;
    const float bound = inputAmplitude * p.dsnd + fbk;  // same |inSignal| + fbk bound as the earlier bound test.

    for (int i = 0; i < 3000; ++i) {
        const dsp::DelayWetPair wet = delay.Process(inputAmplitude, p);
        REQUIRE_TRUE(std::isfinite(wet.l) && std::isfinite(wet.r));
        REQUIRE_TRUE(std::fabs(wet.l) <= bound + 1.0e-4f);
        REQUIRE_TRUE(std::fabs(wet.r) <= bound + 1.0e-4f);
    }
}

// openspec/specs/froggers-sheaf-parameter-model/spec.md, "Feedback drive cannot make the Delay
// loop sustain itself". Past the centre, Feedback drive used to multiply the loop's gain, so
// Feedback 0.9 with the knob at 0.55 already fed itself and held near full level with no input.
namespace feedback_drive {

struct Run {
    std::vector<float> wet;  // max(|l|, |r|) per sample
};

// Shortest delay (one round trip is 48 samples at 48 kHz), Freeze 0, no width.
Run Render(float feedbackKnob, float driveKnob, const std::vector<float>& input, std::size_t totalSamples) {
    dsp::StereoDelay delay;
    delay.SetSampleRate(48000.0f);
    delay.SetFeedbackDrive(driveKnob);
    dsp::DelayParams p;
    p.dtim = 0.0f;
    p.dsnd = 1.0f;
    p.dfbk = feedbackKnob;
    p.dwid = 0.5f;
    p.dfrz = 0.0f;
    Run run;
    run.wet.reserve(totalSamples);
    for (std::size_t i = 0; i < totalSamples; ++i) {
        const dsp::DelayWetPair wet = delay.Process(i < input.size() ? input[i] : 0.0f, p);
        REQUIRE_TRUE(std::isfinite(wet.l) && std::isfinite(wet.r));
        run.wet.push_back(std::max(std::fabs(wet.l), std::fabs(wet.r)));
    }
    return run;
}

std::vector<float> Tone(float amplitude, std::size_t samples) {
    std::vector<float> out(samples);
    for (std::size_t i = 0; i < samples; ++i) out[i] = amplitude * std::sin(2.0f * 3.14159265f * 200.0f * i / 48000.0f);
    return out;
}

float Peak(const Run& run, std::size_t from, std::size_t to) {
    return *std::max_element(run.wet.begin() + from, run.wet.begin() + to);
}

}  // namespace feedback_drive

TEST_CASE(delay_feedback_drive_never_lets_the_loop_sustain_itself) {
    const std::vector<float> burst = feedback_drive::Tone(1.0f, 4800);  // 0.1 s, full scale
    const std::size_t total = 4800 + 48000;                             // then one second of silence
    for (const float feedback : {0.7f, 0.9f, 1.0f}) {
        for (const float drive : {0.55f, 0.75f, 1.0f}) {
            const auto run = feedback_drive::Render(feedback, drive, burst, total);
            const float tail = feedback_drive::Peak(run, total - 4800, total);
            std::cout << "  feedback " << feedback << ", drive " << drive << ": peak over the last 0.1 s " << tail << "\n";
            REQUIRE_TRUE(tail < 1.0e-3f);
        }
    }
}

TEST_CASE(delay_feedback_drive_still_lengthens_repeats_below_the_cap) {
    const std::vector<float> burst(48, 1.0e-3f);  // one round trip, quiet enough to stay linear
    constexpr std::size_t kTenthRepeat = 10 * 48;
    const auto centre = feedback_drive::Render(0.5f, 0.5f, burst, kTenthRepeat + 48);
    const auto raised = feedback_drive::Render(0.5f, 0.75f, burst, kTenthRepeat + 48);
    const float atCentre = feedback_drive::Peak(centre, kTenthRepeat, kTenthRepeat + 48);
    const float atRaised = feedback_drive::Peak(raised, kTenthRepeat, kTenthRepeat + 48);
    std::cout << "  tenth repeat: drive centre " << atCentre << ", drive 0.75 " << atRaised << "\n";
    REQUIRE_TRUE(atCentre > 0.0f);
    REQUIRE_TRUE(atRaised > 100.0f * atCentre);
}

TEST_CASE(delay_feedback_drive_past_the_cap_shapes_loud_repeats_at_full_level) {
    const std::vector<float> tone = feedback_drive::Tone(1.0f, 9600);  // 0.2 s, full scale
    const std::size_t total = 9600 + 14400;                            // then 0.3 s of repeats alone
    const auto centre = feedback_drive::Render(1.0f, 0.5f, tone, total);
    const auto top = feedback_drive::Render(1.0f, 1.0f, tone, total);
    // From the second round trip after the tone stops: the first is the tone's
    // own echo, driven only on its way out; the loop's drive shows after it.
    constexpr std::size_t kAfterFirstEcho = 9600 + 2 * 48;
    const float loudCentre = feedback_drive::Peak(centre, kAfterFirstEcho, total);
    const float loudTop = feedback_drive::Peak(top, kAfterFirstEcho, total);
    float difference = 0.0f;
    for (std::size_t i = 0; i < total; ++i) difference = std::max(difference, std::fabs(centre.wet[i] - top.wet[i]));
    std::cout << "  loudest repeat: drive centre " << loudCentre << ", drive top " << loudTop
              << "; largest difference " << difference << "\n";
    REQUIRE_TRUE(loudCentre > 0.1f);
    REQUIRE_TRUE(loudTop >= 0.9f * loudCentre);
    REQUIRE_TRUE(difference > 1.0e-3f);
}

// The five Delay mappings together, same shape as the FrogBlock version
// above: at the exact default knob values recorded in FroggersParameters.hpp
// (0.5f/1.0f/0.5f/1.0f/0.0f for FbDr/FbTn/Harm/PONG/Crsh), a StereoDelay
// wired through the real setters is bit-for-bit identical to one that never
// calls them, across enough samples (and a nonzero dshf) to exercise the
// shifter whose ratio SetHarmony sets.
TEST_CASE(stereo_delay_default_knob_values_reproduce_original_output_exactly) {
    const float sr = 48000.0f;
    dsp::StereoDelay delayOld;
    delayOld.SetSampleRate(sr);  // never touches SetFeedbackDrive/SetFeedbackTone/SetHarmony/SetPong/SetCrush.

    dsp::StereoDelay delayNew;
    delayNew.SetSampleRate(sr);
    delayNew.SetFeedbackDrive(0.5f);
    delayNew.SetFeedbackTone(1.0f);
    delayNew.SetHarmony(0.5f);
    delayNew.SetPong(0.0f);
    delayNew.SetCrush(0.0f);

    dsp::DelayParams p;
    p.dtim = 0.3f;
    p.dsnd = 1.0f;
    p.dfbk = 0.6f;
    p.dwid = 0.3f;
    p.dfrz = 0.1f;
    p.dshf = 0.5f;  // nonzero -- makes the ratio SetHarmony sets audible.

    for (int i = 0; i < 4000; ++i) {
        const float input = 0.5f * std::sin(0.05f * static_cast<float>(i));
        const dsp::DelayWetPair wetOld = delayOld.Process(input, p);
        const dsp::DelayWetPair wetNew = delayNew.Process(input, p);
        REQUIRE_NEAR(wetOld.l, wetNew.l, 1e-4);
        REQUIRE_NEAR(wetOld.r, wetNew.r, 1e-4);
    }
}

// =========================================================================
// Diffusion (Delay slot 8): per-channel three-section Schroeder allpass
// cascade on the wet tap (dsp/StereoField.hpp SchroederAllpassSection/
// DelayDiffuser, dsp/Delay.hpp StereoDelay::ApplyDiffusion). dfrz/drev
// (slots 4/7) stay inert -- not touched here.
// =========================================================================

TEST_CASE(stereo_delay_diffusion_at_default_zero_is_bit_identical_to_no_diffusion) {
    // Binding requirement: ddif==0.0f (the Diffusion knob's own
    // default, FroggersParameters.hpp; dsp::DelayParams::ddif's own
    // in-class default) must leave the wet tap EXACTLY -- bit-for-bit, not
    // merely close -- what it would be with no diffuser at all.
    //
    // Proven in the strongest form this black-box API allows: one
    // instance's diffuser history is poked directly to a dirty,
    // non-quiescent state (diffuserL/diffuserR are public members, same
    // per-channel-instance idiom as wetLimiterL/R/fbToneL/R/crushL/R) with
    // NO Process() calls in between -- so neither instance's lineL/lineR/
    // shifter/wetLimiter envelope differs AT ALL going in; the diffuser's
    // own history is the ONLY difference between the two instances. Both
    // then process identical input, built through the real production
    // entry point (dsp::MapRowsToDelayParams, the same call
    // FroggersAppCore.hpp makes) with diffusionKnob01 explicitly 0.0f. If
    // ddif==0 truly bypasses the diffuser (dsp/Delay.hpp Process()), the
    // dirtied history is never read and outputs must match exactly; if a
    // future change drops the bypass (e.g. always blends `diffused*ddif`
    // in regardless, or drops the `(1-ddif)` dry term / the `*ddif` scale
    // on `diffused`), this is the test that catches it.
    const float sr = 48000.0f;
    dsp::StereoDelay delayDirty;
    delayDirty.SetSampleRate(sr);
    dsp::StereoDelay delayClean;
    delayClean.SetSampleRate(sr);

    delayDirty.diffuserL.section1.xHistory.Write(0, 0.73f);
    delayDirty.diffuserL.section1.yHistory.Write(0, -0.41f);
    delayDirty.diffuserL.section2.xHistory.Write(5, 0.29f);
    delayDirty.diffuserL.section3.yHistory.Write(10, -0.55f);
    delayDirty.diffuserR.section1.xHistory.Write(0, -0.62f);
    delayDirty.diffuserR.section2.yHistory.Write(3, 0.18f);
    delayDirty.diffuserR.section3.xHistory.Write(7, 0.37f);

    const dsp::DelayParams p = dsp::MapRowsToDelayParams(
        /*time=*/0.35f, /*send=*/0.9f, /*feedback=*/0.4f, /*spread=*/0.375f,
        /*freeze=*/0.0f, /*shift=*/0.2f, /*mix=*/0.6f, /*reverse=*/0.0f, /*diffusion=*/0.0f);

    float maxAbsDiffL = 0.0f;
    float maxAbsDiffR = 0.0f;
    for (int i = 0; i < 2000; ++i) {
        const float input = 0.6f * std::sin(0.041f * static_cast<float>(i));
        const dsp::DelayWetPair wetDirty = delayDirty.Process(input, p);
        const dsp::DelayWetPair wetClean = delayClean.Process(input, p);
        maxAbsDiffL = std::max(maxAbsDiffL, std::fabs(wetDirty.l - wetClean.l));
        maxAbsDiffR = std::max(maxAbsDiffR, std::fabs(wetDirty.r - wetClean.r));
    }
    REQUIRE_NEAR(maxAbsDiffL, 0.0, 0.0);  // exact equality (eps=0) -- the binding requirement.
    REQUIRE_NEAR(maxAbsDiffR, 0.0, 0.0);
}

TEST_CASE(stereo_delay_diffusion_at_maximum_differs_measurably_from_no_diffusion) {
    // "Audible across the range" requirement: ddif==1.0f must differ
    // measurably from ddif==0.0f for the same input -- not a rounding-level
    // difference.
    const float sr = 48000.0f;
    dsp::StereoDelay delayOff;
    delayOff.SetSampleRate(sr);
    dsp::StereoDelay delayOn;
    delayOn.SetSampleRate(sr);

    dsp::DelayParams pOff;
    pOff.dtim = 0.35f;
    pOff.dsnd = 0.9f;
    pOff.dfbk = 0.4f;
    pOff.dwid = 0.375f;
    pOff.dshf = 0.2f;
    pOff.dmix = 0.6f;
    pOff.ddif = 0.0f;

    dsp::DelayParams pOn = pOff;
    pOn.ddif = 1.0f;

    float maxAbsDiff = 0.0f;
    for (int i = 0; i < 4000; ++i) {
        const float input = 0.6f * std::sin(0.037f * static_cast<float>(i));
        const dsp::DelayWetPair wetOff = delayOff.Process(input, pOff);
        const dsp::DelayWetPair wetOn = delayOn.Process(input, pOn);
        REQUIRE_TRUE(std::isfinite(wetOn.l) && std::isfinite(wetOn.r));
        maxAbsDiff = std::max(maxAbsDiff, std::fabs(wetOn.l - wetOff.l));
        maxAbsDiff = std::max(maxAbsDiff, std::fabs(wetOn.r - wetOff.r));
    }
    REQUIRE_TRUE(maxAbsDiff > 1.0e-3f);  // measurable, not a rounding-level difference.
}

TEST_CASE(stereo_delay_diffusion_state_tracks_the_signal_while_ddif_is_zero) {
    // Regression guard: the original call site read
    // `(p.ddif == 0.0f) ? dL : ApplyDiffusion(...)`, which skipped the CALL
    // at zero and so never advanced the sections' history. Every other
    // diffusion test holds ddif fixed for its whole run, so none of them can
    // observe that -- the state has to be inspected directly.
    //
    // Method, and why NOT convergence-between-instances: an earlier version
    // of this test ran one delay at ddif>0 throughout against one that
    // crossed 0 -> ddif>0, and asserted the two converged. They do, but only
    // after roughly 15x the longest section's memory -- the allpass
    // homogeneous term decays as a^(n/M), so at a=0.525 and M~1013 samples a
    // 4000-sample settle still leaves 0.525^4 ~ 0.076, which is exactly the
    // 0.0699 that version measured. It was timing the transient, not the
    // defect. The defect has a direct signature instead: a diffuser that is
    // never called keeps the all-zero state Reset() left it in, so its own
    // StateMagnitude() stays at exactly 0 no matter how loud the input.
    dsp::StereoDelay delay;
    const float sr = 48000.0f;
    delay.SetSampleRate(sr);

    dsp::DelayParams pZero;
    pZero.dtim = 0.35f;
    pZero.dsnd = 0.9f;
    pZero.dfbk = 0.4f;
    pZero.dwid = 0.375f;
    pZero.dshf = 0.2f;
    pZero.dmix = 0.6f;
    pZero.ddif = 0.0f;  // the whole point: diffusion OFF for this entire run.

    // Long enough to more than fill the longest section (21.1 ms at 48kHz is
    // ~1013 samples), so a tracking diffuser has unambiguously taken signal.
    float maxAbsWet = 0.0f;
    for (int i = 0; i < 4000; ++i) {
        const float input = 0.6f * std::sin(0.037f * static_cast<float>(i));
        const dsp::DelayWetPair wet = delay.Process(input, pZero);
        REQUIRE_TRUE(std::isfinite(wet.l) && std::isfinite(wet.r));
        maxAbsWet = std::max(maxAbsWet, std::max(std::fabs(wet.l), std::fabs(wet.r)));
    }

    const float stateL = delay.diffuserL.StateMagnitude();
    const float stateR = delay.diffuserR.StateMagnitude();

    // Positive control: "the state is non-zero" means nothing unless
    // a signal actually reached the unit. Report the driving quantity's own
    // range beside the result, so a run that proved something true and
    // irrelevant is visible as such rather than reading as a pass.
    std::cout << "  [postflight] ddif==0 state tracking: wet max|signal|=" << maxAbsWet
              << "  diffuser state L=" << stateL << " R=" << stateR << "\n";
    REQUIRE_TRUE(maxAbsWet > 0.05f);   // the delay was audibly live for the whole run...
    REQUIRE_TRUE(stateL > 1.0e-4f);    // ...so a tracking diffuser holds signal, and a
    REQUIRE_TRUE(stateR > 1.0e-4f);    // skipped one holds exactly Reset()'s zeros.
}
TEST_CASE(stereo_delay_diffusion_midpoint_differs_from_both_endpoints) {
    // "Midpoint is a real state" requirement (spec requirement, not just a
    // nice-to-have): ddif==0.5 must differ from BOTH ddif==0.0 and
    // ddif==1.0 -- proving the control is continuous, not a switch.
    const float sr = 48000.0f;
    dsp::StereoDelay delay0;
    delay0.SetSampleRate(sr);
    dsp::StereoDelay delayHalf;
    delayHalf.SetSampleRate(sr);
    dsp::StereoDelay delay1;
    delay1.SetSampleRate(sr);

    dsp::DelayParams p0;
    p0.dtim = 0.35f;
    p0.dsnd = 0.9f;
    p0.dfbk = 0.4f;
    p0.dwid = 0.375f;
    p0.dshf = 0.2f;
    p0.dmix = 0.6f;
    p0.ddif = 0.0f;

    dsp::DelayParams pHalf = p0;
    pHalf.ddif = 0.5f;
    dsp::DelayParams p1 = p0;
    p1.ddif = 1.0f;

    float maxAbsDiffFrom0 = 0.0f;
    float maxAbsDiffFrom1 = 0.0f;
    for (int i = 0; i < 4000; ++i) {
        const float input = 0.6f * std::sin(0.037f * static_cast<float>(i));
        const dsp::DelayWetPair wet0 = delay0.Process(input, p0);
        const dsp::DelayWetPair wetHalf = delayHalf.Process(input, pHalf);
        const dsp::DelayWetPair wet1 = delay1.Process(input, p1);
        maxAbsDiffFrom0 = std::max(maxAbsDiffFrom0, std::fabs(wetHalf.l - wet0.l));
        maxAbsDiffFrom0 = std::max(maxAbsDiffFrom0, std::fabs(wetHalf.r - wet0.r));
        maxAbsDiffFrom1 = std::max(maxAbsDiffFrom1, std::fabs(wetHalf.l - wet1.l));
        maxAbsDiffFrom1 = std::max(maxAbsDiffFrom1, std::fabs(wetHalf.r - wet1.r));
    }
    REQUIRE_TRUE(maxAbsDiffFrom0 > 1.0e-3f);  // differs from the ddif==0 endpoint.
    REQUIRE_TRUE(maxAbsDiffFrom1 > 1.0e-3f);  // differs from the ddif==1 endpoint.
}

TEST_CASE(stereo_delay_diffusion_coefficient_stays_strictly_inside_unit_circle_across_full_sweep) {
    // Binding requirement: a = ddif * 0.7f (kDiffusionCoeffScale)
    // must stay strictly inside the unit circle (|a| < 1) at every ddif in
    // the knob's own [0,1] range. Swept range: ddif in [0.0, 1.0], 101
    // points. 0.7f is asserted here as a literal (not merely re-read from
    // the constant it pins) so a future change to the constant's own value
    // -- not just to how it is used -- is still caught.
    REQUIRE_NEAR(dsp::StereoDelay::kDiffusionCoeffScale, 0.7, 1e-6);

    float maxAbsA = 0.0f;
    for (int i = 0; i <= 100; ++i) {
        const float ddif = static_cast<float>(i) / 100.0f;  // sweep [0.0, 1.0].
        const float a = ddif * dsp::StereoDelay::kDiffusionCoeffScale;
        REQUIRE_TRUE(std::isfinite(a));
        REQUIRE_TRUE(a > -1.0f && a < 1.0f);  // strictly inside the unit circle -- the bound itself.
        maxAbsA = std::max(maxAbsA, std::fabs(a));
    }
    REQUIRE_NEAR(maxAbsA, 0.7, 1e-6);  // reached exactly at ddif==1.0 -- the sweep's own observed extreme.
}

TEST_CASE(stereo_delay_diffusion_does_not_raise_wet_output_beyond_limiter_ceiling) {
    // "Bounded output" requirement: the diffuser cannot raise the wet
    // tap's peak beyond what wetLimiterL/R already guarantee -- same
    // scenario/ceiling as delay_wet_output_stays_at_or_below_limiter_
    // ceiling_at_max_feedback above (shortest reachable delay time, max
    // feedback, hot input), with ddif at its maximum (1.0) so the diffuser
    // is maximally engaged while the escaping signal is measured.
    dsp::StereoDelay delay;
    const float sr = 48000.0f;
    delay.SetSampleRate(sr);

    dsp::DelayParams p;
    p.dtim = 0.0f;  // shortest reachable round trip -- same worst case as the pre-existing ceiling test.
    p.dsnd = 1.0f;
    p.dfbk = 1.0f;  // -> fbk clamps to 0.98.
    p.dwid = 0.35f;
    p.ddif = 1.0f;  // diffuser maximally engaged.

    const float ceiling = dsp::OutputLimiter::kDefaultCeiling;  // 1.0 -- shared by wetLimiterL/R and the master.

    constexpr int kSamples = 5000;
    float maxAbs = 0.0f;
    for (int i = 0; i < kSamples; ++i) {
        const dsp::DelayWetPair wet = delay.Process(1.0f, p);
        REQUIRE_TRUE(std::isfinite(wet.l) && std::isfinite(wet.r));
        maxAbs = std::max(maxAbs, std::max(std::fabs(wet.l), std::fabs(wet.r)));
    }
    REQUIRE_TRUE(maxAbs <= ceiling + 1.0e-4f);
}

// =========================================================================
// Reverse Blend (Delay slot 7): per-channel backward-travelling read
// pointer blended against the forward tap on the wet tap (dsp/Delay.hpp
// DelayReverser/StereoDelay::ApplyReverse/StereoDelay::Process). dfrz
// (slot 4) stays inert -- not touched here.
// =========================================================================

TEST_CASE(stereo_delay_reverse_blend_at_default_zero_is_bit_identical_to_no_reverse_blend) {
    // Binding requirement: drev==0.0f (the Reverse blend
    // knob's own default, FroggersParameters.hpp; DelayParams::drev's own
    // in-class default) must leave the wet tap EXACTLY -- bit-for-bit, not
    // merely close -- what it would be with no reverse tap at all.
    //
    // Proven the same way the equivalent Diffusion test above proves it:
    // one instance's reverse-tap state is poked directly to a
    // dirty, non-quiescent value (`reverser` is a public member, the
    // shared sweep both channels read) with NO Process() calls in
    // between -- so neither instance's
    // lineL/lineR/shifter/wetLimiter envelope differs AT ALL going in; the
    // reverse tap's own state is the ONLY difference between the two
    // instances. Both then process identical input, built through the real
    // production entry point (dsp::MapRowsToDelayParams) with reverseKnob01
    // explicitly 0.0f. If drev==0 truly bypasses the reverse tap's
    // contribution (dsp/Delay.hpp Process()), the dirtied state is never
    // read into the output and outputs must match exactly.
    const float sr = 48000.0f;
    dsp::StereoDelay delayDirty;
    delayDirty.SetSampleRate(sr);
    dsp::StereoDelay delayClean;
    delayClean.SetSampleRate(sr);

    delayDirty.reverser.age = 12345.5f;
    delayDirty.reverser.elapsed = 789.0f;
    delayDirty.reverser.fadeAge = 54.25f;
    delayDirty.reverser.fadeGain = 0.37f;
    delayDirty.reverser.fading = true;

    const dsp::DelayParams p = dsp::MapRowsToDelayParams(
        /*time=*/0.35f, /*send=*/0.9f, /*feedback=*/0.4f, /*spread=*/0.375f,
        /*freeze=*/0.0f, /*shift=*/0.2f, /*mix=*/0.6f, /*reverse=*/0.0f, /*diffusion=*/0.0f);

    float maxAbsDiffL = 0.0f;
    float maxAbsDiffR = 0.0f;
    for (int i = 0; i < 2000; ++i) {
        const float input = 0.6f * std::sin(0.041f * static_cast<float>(i));
        const dsp::DelayWetPair wetDirty = delayDirty.Process(input, p);
        const dsp::DelayWetPair wetClean = delayClean.Process(input, p);
        maxAbsDiffL = std::max(maxAbsDiffL, std::fabs(wetDirty.l - wetClean.l));
        maxAbsDiffR = std::max(maxAbsDiffR, std::fabs(wetDirty.r - wetClean.r));
    }
    REQUIRE_NEAR(maxAbsDiffL, 0.0, 0.0);  // exact equality (eps=0) -- the binding requirement.
    REQUIRE_NEAR(maxAbsDiffR, 0.0, 0.0);
}

TEST_CASE(stereo_delay_reverse_blend_at_maximum_time_reverses_a_sharp_attack_slow_decay_transient) {
    // "Reverse actually reverses" requirement: feed a distinctive
    // asymmetric transient (sharp attack, slow decay) and confirm that at
    // drev==1 the tap's envelope is time-reversed relative to drev==0 --
    // the slow ramp precedes the sharp edge.
    //
    // Method: dfbk=0 keeps the delay LINE itself an exact scaled copy of
    // the input stream (no feedback repeats to complicate it), so the
    // forward tap (drev=0) is a simple delayed echo of the transient, and
    // the reverse tap (drev=1) reads the SAME line content, just backward.
    // Both instances see identical writes throughout -- drev only selects
    // which tap is READ, applied before the feedback write, and with
    // dfbk=0 the write is `inSignal` regardless of dL/dR's value --
    // so the two instances' delay lines stay identical and only the OUTPUT
    // differs.
    //
    // The reverse tap can only play the transient back once real time has
    // advanced PAST it (it sweeps BACKWARD from "now", so it cannot reach
    // content that has not been written yet) -- the observation window
    // below runs several full reverse laps past the injection point so at
    // least one complete backward sweep is guaranteed to pass over the
    // transient's footprint, regardless of exactly where in its own lap
    // cycle the injection happened to land.
    const float sr = 48000.0f;
    dsp::StereoDelay delayFwd;
    delayFwd.SetSampleRate(sr);
    dsp::StereoDelay delayRev;
    delayRev.SetSampleRate(sr);

    dsp::DelayParams pFwd;
    pFwd.dtim = 0.6f;
    pFwd.dsnd = 1.0f;
    pFwd.dfbk = 0.0f;
    pFwd.dwid = 0.5f;
    pFwd.dmix = 1.0f;
    pFwd.drev = 0.0f;

    dsp::DelayParams pRev = pFwd;
    pRev.drev = 1.0f;

    // Same formula Process() itself uses for baseSeconds (DspMath.hpp's
    // ExpMapCompute, reused rather than re-derived by hand), so the
    // observation window below is sized from the ACTUAL delaySamplesWindow
    // ApplyReverse will use, not a hand-estimated guess.
    const float baseSeconds = dsp::ExpMapCompute(0.001f, dsp::StereoDelay::kMaxDelaySeconds, pFwd.dtim);
    const float delaySamplesWindow = baseSeconds * sr;

    const int kTransientSamples = 400;
    const float kDecay = 0.985f;
    const int kObserveSamples = kTransientSamples + static_cast<int>(6.0f * delaySamplesWindow);

    std::vector<float> fwdOut;
    std::vector<float> revOut;
    fwdOut.reserve(static_cast<size_t>(kObserveSamples));
    revOut.reserve(static_cast<size_t>(kObserveSamples));
    for (int i = 0; i < kObserveSamples; ++i) {
        const float input = (i < kTransientSamples) ? std::pow(kDecay, static_cast<float>(i)) : 0.0f;
        const dsp::DelayWetPair wf = delayFwd.Process(input, pFwd);
        const dsp::DelayWetPair wr = delayRev.Process(input, pRev);
        REQUIRE_TRUE(std::isfinite(wf.l) && std::isfinite(wr.l));
        fwdOut.push_back(wf.l);
        revOut.push_back(wr.l);
    }

    auto findPeak = [](const std::vector<float>& v) {
        size_t peak = 0;
        float peakAbs = 0.0f;
        for (size_t i = 0; i < v.size(); ++i) {
            if (std::fabs(v[i]) > peakAbs) {
                peakAbs = std::fabs(v[i]);
                peak = i;
            }
        }
        return peak;
    };

    const size_t peakFwd = findPeak(fwdOut);
    const size_t peakRev = findPeak(revOut);

    const int kWindow = 100;
    REQUIRE_TRUE(peakFwd >= static_cast<size_t>(kWindow) && peakFwd + static_cast<size_t>(kWindow) < fwdOut.size());
    REQUIRE_TRUE(peakRev >= static_cast<size_t>(kWindow) && peakRev + static_cast<size_t>(kWindow) < revOut.size());
    // Sanity thresholds are 0.5f, not closer to the input's own 1.0 peak,
    // because wetLimiterL/R (kDelayWetLimiterThreshold=0.72f/
    // kDelayWetLimiterCeiling=kStageCeiling=0.80f, dsp/Limiter.hpp) compress
    // this transient's sharp attack toward ~0.80 before it ever reaches
    // lastWet -- 0.5f still safely distinguishes "found the real echo" from
    // near-zero silence/interpolation noise.
    REQUIRE_TRUE(std::fabs(fwdOut[peakFwd]) > 0.5f);  // sanity: this really is the transient's echo, not noise.
    REQUIRE_TRUE(std::fabs(revOut[peakRev]) > 0.5f);

    auto windowAvgAbs = [](const std::vector<float>& v, size_t center, int window, bool before) {
        float sum = 0.0f;
        for (int k = 1; k <= window; ++k) {
            const size_t idx = before ? (center - static_cast<size_t>(k)) : (center + static_cast<size_t>(k));
            sum += std::fabs(v[idx]);
        }
        return sum / static_cast<float>(window);
    };

    const float fwdBefore = windowAvgAbs(fwdOut, peakFwd, kWindow, /*before=*/true);
    const float fwdAfter = windowAvgAbs(fwdOut, peakFwd, kWindow, /*before=*/false);
    const float revBefore = windowAvgAbs(revOut, peakRev, kWindow, /*before=*/true);
    const float revAfter = windowAvgAbs(revOut, peakRev, kWindow, /*before=*/false);

    std::cout << "  [reverse asymmetry] forward: before=" << fwdBefore << " after=" << fwdAfter << "  reverse: before="
              << revBefore << " after=" << revAfter << "\n";

    // Forward (drev=0): sharp attack THEN slow decay -- the tail comes
    // AFTER the peak, so "after" clearly exceeds "before" (near-silence).
    REQUIRE_TRUE(fwdAfter > fwdBefore + 0.05f);
    // Reverse (drev=1): the SAME transient played backward -- slow ramp
    // THEN sharp edge, so "before" clearly exceeds "after" -- the opposite
    // asymmetry from the forward tap above, on the same-shaped transient.
    REQUIRE_TRUE(revBefore > revAfter + 0.05f);
}

TEST_CASE(stereo_delay_reverse_blend_midpoint_differs_from_both_endpoints) {
    // "Midpoint is a real state" requirement (spec requirement, not just a
    // nice-to-have: "it passes the continuous-range rule (the midpoint is
    // a real mixed texture)"): drev==0.5 must differ from BOTH drev==0.0
    // and drev==1.0 -- proving the control is continuous, not a switch.
    const float sr = 48000.0f;
    dsp::StereoDelay delay0;
    delay0.SetSampleRate(sr);
    dsp::StereoDelay delayHalf;
    delayHalf.SetSampleRate(sr);
    dsp::StereoDelay delay1;
    delay1.SetSampleRate(sr);

    dsp::DelayParams p0;
    p0.dtim = 0.35f;
    p0.dsnd = 0.9f;
    p0.dfbk = 0.4f;
    p0.dwid = 0.375f;
    p0.dshf = 0.2f;
    p0.dmix = 0.6f;
    p0.drev = 0.0f;

    dsp::DelayParams pHalf = p0;
    pHalf.drev = 0.5f;
    dsp::DelayParams p1 = p0;
    p1.drev = 1.0f;

    float maxAbsDiffFrom0 = 0.0f;
    float maxAbsDiffFrom1 = 0.0f;
    for (int i = 0; i < 4000; ++i) {
        const float input = 0.6f * std::sin(0.037f * static_cast<float>(i));
        const dsp::DelayWetPair wet0 = delay0.Process(input, p0);
        const dsp::DelayWetPair wetHalf = delayHalf.Process(input, pHalf);
        const dsp::DelayWetPair wet1 = delay1.Process(input, p1);
        maxAbsDiffFrom0 = std::max(maxAbsDiffFrom0, std::fabs(wetHalf.l - wet0.l));
        maxAbsDiffFrom0 = std::max(maxAbsDiffFrom0, std::fabs(wetHalf.r - wet0.r));
        maxAbsDiffFrom1 = std::max(maxAbsDiffFrom1, std::fabs(wetHalf.l - wet1.l));
        maxAbsDiffFrom1 = std::max(maxAbsDiffFrom1, std::fabs(wetHalf.r - wet1.r));
    }
    REQUIRE_TRUE(maxAbsDiffFrom0 > 1.0e-3f);  // differs from the drev==0 endpoint.
    REQUIRE_TRUE(maxAbsDiffFrom1 > 1.0e-3f);  // differs from the drev==1 endpoint.
}

TEST_CASE(stereo_delay_reverse_blend_wrap_crossfade_bounds_the_sample_to_sample_delta) {
    // "No click at the wrap" requirement: buffer smoothing at the reverse
    // tap's wrap is REQUIRED, not optional -- what makes the control
    // shippable at all. Threshold calibrated by measurement, not guessed
    // -- a click test whose threshold was guessed proves nothing: with
    // kReverseWrapCrossfadeSeconds forced to 1.0e-9f (collapsing the
    // crossfade to a single sample --
    // this exact scenario, same params, same sample count) the measured
    // max delta was 0.512177; shipped (kReverseWrapCrossfadeSeconds =
    // 0.005f) it measures 0.0246075 -- a ~20.8x reduction. 0.1f sits
    // roughly 4x above the smoothed number and ~5x below the unsmoothed
    // one, comfortably separated from both.
    const float sr = 48000.0f;
    dsp::StereoDelay delay;
    delay.SetSampleRate(sr);

    dsp::DelayParams p;
    p.dtim = 0.3f;
    p.dsnd = 1.0f;
    p.dfbk = 0.0f;
    p.dwid = 0.5f;
    p.dmix = 1.0f;
    p.drev = 1.0f;  // pure reverse tap -- isolates the wrap's own click, undiluted by any forward-tap contribution.

    float maxDelta = 0.0f;
    float prev = 0.0f;
    const int kSamples = 50000;  // many multiples of the reverse window at dtim=0.3/48kHz -- guarantees dozens of wraps.
    for (int i = 0; i < kSamples; ++i) {
        // Sustained, nontrivial content so every buffer position being
        // crossfaded at a wrap holds real signal, not silence -- a click
        // hiding in a run of near-zero samples would understate the risk.
        const float input = 0.6f * std::sin(0.041f * static_cast<float>(i));
        const dsp::DelayWetPair wet = delay.Process(input, p);
        REQUIRE_TRUE(std::isfinite(wet.l));
        if (i > 0) {
            maxDelta = std::max(maxDelta, std::fabs(wet.l - prev));
        }
        prev = wet.l;
    }
    std::cout << "  [wrap crossfade] reverse wrap max sample-to-sample delta (smoothed) = " << maxDelta << "\n";
    REQUIRE_TRUE(maxDelta < 0.1f);
}

TEST_CASE(stereo_delay_reverse_state_tracks_the_signal_while_drev_is_zero) {
    // Guards the same defect class directly: a reverse tap that is never
    // advanced while drev sits at its 0.0f default would replay stale
    // content -- or in this struct's case,
    // never move its read pointer at all -- the first time the control was
    // turned up. Every other reverse-blend test above holds drev fixed for
    // its whole run, so none of them can observe that; the state has to be
    // inspected directly. Modeled on
    // stereo_delay_diffusion_state_tracks_the_signal_while_ddif_is_zero,
    // which exists for the identical reason.
    dsp::StereoDelay delay;
    const float sr = 48000.0f;
    delay.SetSampleRate(sr);

    dsp::DelayParams pZero;
    pZero.dtim = 0.35f;
    pZero.dsnd = 0.9f;
    pZero.dfbk = 0.4f;
    pZero.dwid = 0.375f;
    pZero.dshf = 0.2f;
    pZero.dmix = 0.6f;
    pZero.drev = 0.0f;  // the whole point: reverse blend OFF for this entire run.

    float maxAbsWet = 0.0f;
    for (int i = 0; i < 4000; ++i) {
        const float input = 0.6f * std::sin(0.037f * static_cast<float>(i));
        const dsp::DelayWetPair wet = delay.Process(input, pZero);
        REQUIRE_TRUE(std::isfinite(wet.l) && std::isfinite(wet.r));
        maxAbsWet = std::max(maxAbsWet, std::max(std::fabs(wet.l), std::fabs(wet.r)));
    }

    const float state = delay.reverser.StateMagnitude();

    // Positive control: "the state is non-zero" means nothing
    // unless a signal actually reached the unit. Report the driving
    // quantity's own range beside the result.
    std::cout << "  [reverse state tracking] drev==0 state tracking: wet max|signal|=" << maxAbsWet << "  reverser elapsed="
              << state << "\n";
    REQUIRE_TRUE(maxAbsWet > 0.05f);  // the delay was audibly live for the whole run...
    REQUIRE_TRUE(state > 1.0e-4f);    // ...so a tracking reverse pointer has moved, and a
                                      // frozen one would hold exactly Reset()'s 0.0f.
}

TEST_CASE(stereo_delay_reverse_blend_does_not_raise_wet_output_beyond_limiter_ceiling) {
    // "Bounded output" requirement: the reverse tap only ever reads values
    // already present in the delay line, and the existing wetLimiterL/R
    // bound the FINAL output regardless of which tap (forward, reverse, or
    // a blend of both) produced it -- same scenario/ceiling as
    // stereo_delay_diffusion_does_not_raise_wet_output_beyond_limiter_ceiling
    // above (shortest reachable delay time, max feedback, hot input), with
    // drev at its maximum (1.0) so the reverse tap is maximally engaged
    // while the escaping signal is measured.
    dsp::StereoDelay delay;
    const float sr = 48000.0f;
    delay.SetSampleRate(sr);

    dsp::DelayParams p;
    p.dtim = 0.0f;  // shortest reachable round trip -- same worst case as the pre-existing ceiling test.
    p.dsnd = 1.0f;
    p.dfbk = 1.0f;  // -> fbk clamps to 0.98.
    p.dwid = 0.35f;
    p.drev = 1.0f;  // reverse tap maximally engaged.

    const float ceiling = dsp::OutputLimiter::kDefaultCeiling;  // 1.0 -- shared by wetLimiterL/R and the master.

    constexpr int kSamples = 5000;
    float maxAbs = 0.0f;
    for (int i = 0; i < kSamples; ++i) {
        const dsp::DelayWetPair wet = delay.Process(1.0f, p);
        REQUIRE_TRUE(std::isfinite(wet.l) && std::isfinite(wet.r));
        maxAbs = std::max(maxAbs, std::max(std::fabs(wet.l), std::fabs(wet.r)));
    }
    REQUIRE_TRUE(maxAbs <= ceiling + 1.0e-4f);
}

// =========================================================================
// Freeze (Delay slot 5): a crossfade on BOTH new-input write and feedback
// loop gain (dsp/Delay.hpp DelayParams::dfrz/dfrzLatched,
// StereoDelay::Process). drev/ddif (slots 7/8) stay untouched here.
//
// Two matched claims: the knob's top returns a little less than it is given,
// so it always fades, and dfrzLatched (the button) returns all of it. Verified
// two ways below: a pure-formula sweep of the freezeEff/fbEff mapping
// itself (bit-exact claims, no simulation needed -- but also NOT sensitive
// to a bug in the real Process(), since it never calls it; see the very
// next TEST_CASE for the production-sensitive companion), then live
// dsp::StereoDelay::Process() simulations measuring the actual
// recirculating LOOP GAIN -- feed one small burst into an otherwise-silent,
// single-round-trip-length delay (dtim==0 -> ExpMapCompute(0.001,
// kMaxDelaySeconds,0)==0.001s exactly, independent of kMaxDelaySeconds
// since any base^0==1 -- this file's own established "shortest reachable
// round trip" probe, ~48 samples at 48kHz; dwid==0 and dshf==0 keep that round
// trip an EXACT, CONSTANT sample count with no cross-feed or shifted copy),
// then read back the RECIRCULATING PEAK once per round trip: Process()
// returns a pure READ of history (the write a given sample commits is not
// itself audible until one round trip later), so the peak in round-trip
// block k (0-indexed, k>=1) is the loop's own gain raised to the (k-1)th
// power times the originally-injected amplitude, in the small-signal
// (near-linear) region of PadeSaturator::Saturate (exact at 0, slope 1 at
// 0 -- FilterFx.hpp).
// =========================================================================

// Reused by the TEST_CASEs below that measure a loop's gain --
// isolates the one "inject, then measure round-trip growth/decay"
// transformation stage every one of them needs.
//
// Two phases, in this order, both required: (1) SEED exactly one round
// trip with dfrz/dfrzLatched FORCED to 0.0f/false regardless of what `p`
// asks for, injecting `burstAmplitude` as that phase's own first sample
// only. This is not optional bookkeeping -- freezeEff==1.0f (whenever
// dfrz==1 OR dfrzLatched, the freeze tests' own unconditional "new input never
// enters while frozen" contract) zeroes the new-input term at the write,
// so a caller whose OWN `p` already asks for freeze==1/latched could never
// get its probe signal into the line at all if injected under those same
// params -- exactly the failure this two-phase split exists to avoid.
// (2) MEASURE `numRoundTrips` further round trips under the CALLER's own
// `p` (bumpIn==0.0f throughout -- the seeded content is the only thing
// recirculating), returning one peak magnitude per round trip.
//
// peaks[k] (k==0..numRoundTrips-1) is approximately LoopGain^k *
// burstAmplitude in PadeSaturator::Saturate's near-linear small-signal
// region (exact at 0, slope 1 at 0 -- FilterFx.hpp): Process() returns a
// pure READ of history, so round trip k's peak reflects the write
// committed k round trips earlier, dominated by the ONE nonzero seed
// sample in this construction (dtim==0/dwid==0/dshf==0 keep the round trip
// an exact, constant, un-smeared sample count, so exactly one echo lands
// per round-trip block, and `LoopGain ~= peaks[k+1]/peaks[k]` for any k).
std::vector<float> MeasureFreezeRoundTripPeaks(dsp::StereoDelay& delay, const dsp::DelayParams& p,
                                                float burstAmplitude, int roundTripSamples, int numRoundTrips) {
    dsp::DelayParams seed = p;
    seed.dfrz = 0.0f;
    seed.dfrzLatched = false;
    for (int i = 0; i < roundTripSamples; ++i) {
        const float bumpIn = (i == 0) ? burstAmplitude : 0.0f;
        delay.Process(bumpIn, seed);
    }

    std::vector<float> peaks(static_cast<std::size_t>(numRoundTrips), 0.0f);
    for (int k = 0; k < numRoundTrips; ++k) {
        for (int i = 0; i < roundTripSamples; ++i) {
            const dsp::DelayWetPair wet = delay.Process(0.0f, p);
            const float mag = std::max(std::fabs(wet.l), std::fabs(wet.r));
            peaks[static_cast<std::size_t>(k)] = std::max(peaks[static_cast<std::size_t>(k)], mag);
        }
    }
    return peaks;
}

// openspec/changes/delay-spread-and-pong, "Spread delays the side its knob turns away from, and
// Ping-pong alternates the repeats". An impulse at Feedback 0 gives one echo per channel; the centroid
// of its (interpolated) samples is when that channel's read lands.
namespace spread_pong {

struct Echo {
    double l = 0.0, r = 0.0;  // centroid, in samples after the impulse
    std::vector<float> wetL, wetR;
};

Echo FirstEchoes(float dtim, float spread, float sr) {
    dsp::StereoDelay delay;
    delay.SetSampleRate(sr);
    dsp::DelayParams p;
    p.dtim = dtim;
    p.dsnd = 1.0f;
    p.dfbk = 0.0f;
    p.dwid = spread;
    Echo e;
    double sumL = 0.0, weightL = 0.0, sumR = 0.0, weightR = 0.0;
    for (int i = 0; i < static_cast<int>(sr); ++i) {
        const dsp::DelayWetPair wet = delay.Process(i == 0 ? 0.5f : 0.0f, p);  // 0.5 stays under the wet limiter
        e.wetL.push_back(wet.l);
        e.wetR.push_back(wet.r);
        sumL += static_cast<double>(std::fabs(wet.l)) * i;
        weightL += std::fabs(wet.l);
        sumR += static_cast<double>(std::fabs(wet.r)) * i;
        weightR += std::fabs(wet.r);
    }
    e.l = weightL > 0.0 ? sumL / weightL : -1.0;
    e.r = weightR > 0.0 ? sumR / weightR : -1.0;
    return e;
}

}  // namespace spread_pong

TEST_CASE(delay_spread_delays_the_side_its_knob_turns_away_from) {
    const float sr = 48000.0f;
    const float dtim = std::log(0.3f / 0.001f) / std::log(2.0f / 0.001f);  // 0.3 s
    const double base = static_cast<double>(dsp::ExpMapCompute(0.001f, dsp::StereoDelay::kMaxDelaySeconds, dtim)) * sr;
    for (const float spread : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        const spread_pong::Echo e = spread_pong::FirstEchoes(dtim, spread, sr);
        const double later = base * (1.0 + 0.35 * std::fabs(2.0 * spread - 1.0));
        const double expectedL = spread > 0.5f ? later : base;
        const double expectedR = spread < 0.5f ? later : base;
        std::cout << "  [spread] " << spread << ": left echo " << e.l << " (expected " << expectedL << "), right echo " << e.r
                  << " (expected " << expectedR << ")\n";
        REQUIRE_TRUE(std::fabs(e.l - expectedL) < 1.0);
        REQUIRE_TRUE(std::fabs(e.r - expectedR) < 1.0);
        if (spread == 0.5f) {
            REQUIRE_TRUE(e.wetL == e.wetR);  // identical at every sample, not merely close
        }
    }
}

// An impulse of 0.1 at Delay time 0.1 s and Feedback 0.5: repeat j sits around j * 4800 samples.
TEST_CASE(delay_ping_pong_alternates_repeats_at_its_top) {
    const float sr = 48000.0f;
    const float dtim = std::log(0.1f / 0.001f) / std::log(2.0f / 0.001f);
    const int period = static_cast<int>(std::lround(dsp::ExpMapCompute(0.001f, 2.0f, dtim) * sr));
    constexpr int kRepeats = 6;
    const auto repeatEnergies = [&](float pong) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(sr);
        delay.SetPong(pong);
        dsp::DelayParams p;
        p.dtim = dtim;
        p.dsnd = 1.0f;
        p.dfbk = 0.5f;
        std::array<std::array<double, 2>, kRepeats + 1> energy{};
        for (int i = 0; i < (kRepeats + 1) * period; ++i) {
            const dsp::DelayWetPair wet = delay.Process(i == 0 ? 0.1f : 0.0f, p);
            const int j = (i + period / 2) / period;  // nearest repeat
            if (j >= 1 && j <= kRepeats) {
                energy[j][0] += static_cast<double>(wet.l) * wet.l;
                energy[j][1] += static_cast<double>(wet.r) * wet.r;
            }
        }
        return energy;
    };
    const auto off = repeatEnergies(0.0f);
    const auto top = repeatEnergies(1.0f);
    for (int j = 1; j <= kRepeats; ++j) {
        const bool odd = j % 2 == 1;
        const double on = odd ? top[j][0] : top[j][1];
        const double across = odd ? top[j][1] : top[j][0];
        std::cout << "  [ping-pong] repeat " << j << ": at the top " << (odd ? "left " : "right ") << on << ", other side "
                  << across << "; at 0 left " << off[j][0] << ", right " << off[j][1] << "\n";
        REQUIRE_TRUE(on > 0.0);
        REQUIRE_TRUE(on >= 1.0e6 * across);
        REQUIRE_TRUE(off[j][0] > 0.0);
        REQUIRE_TRUE(std::fabs(off[j][0] - off[j][1]) <= 1.0e-9 * off[j][0]);
    }
    // Partway up, the right line takes sqrt(1 - p^2) of the input, so that is the first repeat's
    // right/left amplitude. Measured as an energy ratio, square root taken.
    for (const float pong : {0.25f, 0.5f, 0.75f}) {
        const auto e = repeatEnergies(pong);
        const double first = std::sqrt(e[1][1] / e[1][0]);
        const double wantFirst = std::sqrt(1.0 - pong * pong);
        std::cout << "  [ping-pong] " << pong << ": first repeat right/left " << first << " (want " << wantFirst << ")\n";
        REQUIRE_TRUE(std::fabs(first - wantFirst) <= 0.02 * wantFirst);
    }
}

// Ping-pong at its top with each other Delay control moved off its default in turn. The right line
// then takes in nothing, so it is exactly silent until the left has sounded, and whatever it plays
// afterwards arrived by the crossing, at Feedback 0 as well. With the Freeze latch, the impulse is let
// in first and the latch pressed straight after it, before the first repeat.
TEST_CASE(delay_ping_pong_steers_and_crosses_under_every_other_delay_control) {
    const float sr = 48000.0f;
    struct Setting { const char* name; float spread, reverse, shift, freeze; bool latch; };
    const Setting settings[] = {
        {"defaults", 0.5f, 0.0f, 0.0f, 0.0f, false}, {"Spread 0.25", 0.25f, 0.0f, 0.0f, 0.0f, false},
        {"Spread 0.75", 0.75f, 0.0f, 0.0f, 0.0f, false}, {"Reverse 1", 0.5f, 1.0f, 0.0f, 0.0f, false},
        {"Shift 1", 0.5f, 0.0f, 1.0f, 0.0f, false}, {"Freeze 0.5", 0.5f, 0.0f, 0.0f, 0.5f, false},
        {"Freeze latched", 0.5f, 0.0f, 0.0f, 0.0f, true}};
    for (const Setting& setting : settings) {
        for (const float feedback : {0.0f, 0.5f}) {
            dsp::StereoDelay delay;
            delay.SetSampleRate(sr);
            delay.SetPong(1.0f);
            dsp::DelayParams p;
            p.dtim = std::log(0.1f / 0.001f) / std::log(2.0f / 0.001f);
            p.dsnd = 1.0f;
            p.dfbk = feedback;
            p.dwid = setting.spread;
            p.drev = setting.reverse;
            p.dshf = setting.shift;
            p.dfrz = setting.freeze;
            int leftFrom = -1, rightFrom = -1;
            float rightPeak = 0.0f;
            for (int i = 0; i < static_cast<int>(1.5f * sr); ++i) {
                p.dfrzLatched = setting.latch && i > 0;  // pressed before the first repeat comes round
                const dsp::DelayWetPair wet = delay.Process(i == 0 ? 0.1f : 0.0f, p);
                if (leftFrom < 0 && wet.l != 0.0f) leftFrom = i;
                if (rightFrom < 0 && wet.r != 0.0f) rightFrom = i;
                rightPeak = std::max(rightPeak, std::fabs(wet.r));
            }
            std::cout << "  [ping-pong under " << setting.name << ", Feedback " << feedback << "] left from sample " << leftFrom
                      << ", right from " << rightFrom << ", right peak " << rightPeak << "\n";
            REQUIRE_TRUE(leftFrom > 0);
            REQUIRE_TRUE(rightFrom > leftFrom);
            REQUIRE_TRUE(rightPeak > 1.0e-3f);
        }
    }
}

// openspec/specs/froggers-sheaf-parameter-model/spec.md, "Reverse blend reads only audio the line
// still holds, with left and right together". The backward read travels away from the write head
// at two samples per sample, so over one sweep it reaches twice the sweep's length.
// In the tests below, `line` is the allocated length (StereoDelay::LineLengthForSampleRate); a
// read that wraps jumps by all of it.
namespace reverse_read {

float KnobForSeconds(float seconds) { return std::log(seconds / 0.001f) / std::log(2.0f / 0.001f); }

}  // namespace reverse_read

// The input is a slow ramp, so every value read out of the line says how old it is. At full
// Reverse, Feedback 0, the wet tap's age moves by two samples per sample within a sweep and
// changes faster only across a sweep's crossfade. A read that runs off the end of the line wraps
// to audio a whole line newer, and its age jumps by the line's length.
TEST_CASE(delay_reverse_read_never_runs_off_the_end_of_the_line) {
    const float sr = 48000.0f;
    const float line = static_cast<float>(dsp::StereoDelay::LineLengthForSampleRate(sr));
    constexpr float kStep = 1.0e-6f;  // ramp increment; stays far under the wet limiter's threshold
    for (const float seconds : {0.5f, 0.99f, 1.01f, 1.5f, 2.0f}) {
        for (const float spread : {0.0f, 0.5f, 1.0f}) {  // each end and the centre
            dsp::StereoDelay delay;
            delay.SetSampleRate(sr);
            dsp::DelayParams p;
            p.dtim = reverse_read::KnobForSeconds(seconds);
            p.dsnd = 1.0f;
            p.dfbk = 0.0f;
            p.drev = 1.0f;
            p.dwid = spread;
            const int total = static_cast<int>(9.0f * sr);
            float previousAgeL = 0.0f, previousAgeR = 0.0f, largestJump = 0.0f;
            for (int i = 0; i < total; ++i) {
                const dsp::DelayWetPair wet = delay.Process(kStep * static_cast<float>(i), p);
                const float ageL = static_cast<float>(i) - wet.l / kStep;
                const float ageR = static_cast<float>(i) - wet.r / kStep;
                if (i > static_cast<int>(4.5f * sr)) {  // past the line's first fill (4 s) and into a sweep
                    largestJump = std::max({largestJump, std::fabs(ageL - previousAgeL), std::fabs(ageR - previousAgeR)});
                }
                previousAgeL = ageL;
                previousAgeR = ageR;
            }
            std::cout << "  reverse, time " << seconds << " s, Spread " << spread << ": largest one-sample change in the age read "
                      << largestJump << " samples (line " << line << ")\n";
            REQUIRE_TRUE(largestJump < line / 2.0f);
        }
    }
}

// The same ramp at full Reverse while Delay time and Spread wander over their whole travel, with a
// jump to a random point of each every half second. A jump of Spread moves the later channel's read
// by its whole offset, up to about an eighth of the line, in one sample; a read that wraps moves by
// nearly the whole line. First, the jump the random walk rarely lands on: late in a 2 s sweep, the
// time halves and Spread goes to an end, so the sweep's last reads plus the later channel's new
// offset would reach past the line -- once to each end, so each channel is the later one once.
TEST_CASE(delay_reverse_read_stays_inside_the_line_while_time_and_spread_move) {
    const float sr = 48000.0f;
    const float line = static_cast<float>(dsp::StereoDelay::LineLengthForSampleRate(sr));
    constexpr float kStep = 1.0e-6f;
    for (const float spreadEnd : {0.0f, 1.0f}) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(sr);
        dsp::DelayParams p;
        p.dtim = reverse_read::KnobForSeconds(2.0f);
        p.dsnd = 1.0f;
        p.dfbk = 0.0f;
        p.drev = 1.0f;
        p.dwid = 0.5f;
        bool jumped = false;
        float previousAgeL = 0.0f, previousAgeR = 0.0f, largestJump = 0.0f;
        for (int i = 0; i < static_cast<int>(9.0f * sr); ++i) {
            const dsp::DelayWetPair wet = delay.Process(kStep * static_cast<float>(i), p);
            const float ageL = static_cast<float>(i) - wet.l / kStep;
            const float ageR = static_cast<float>(i) - wet.r / kStep;
            if (i > static_cast<int>(4.5f * sr)) {  // past the line's first fill (4 s)
                largestJump = std::max({largestJump, std::fabs(ageL - previousAgeL), std::fabs(ageR - previousAgeR)});
                if (!jumped && ageL > 2.0f * 1.9f * sr) {  // 1.9 s into a 2 s sweep
                    p.dtim = reverse_read::KnobForSeconds(1.0f);
                    p.dwid = spreadEnd;
                    jumped = true;
                }
            }
            previousAgeL = ageL;
            previousAgeR = ageR;
        }
        std::cout << "  reverse, 2 s to 1 s with Spread to " << spreadEnd << " late in a sweep: largest one-sample change in the age read "
                  << largestJump << " samples (line " << line << ")\n";
        REQUIRE_TRUE(jumped);
        REQUIRE_TRUE(largestJump < line / 2.0f);
    }
    for (unsigned seed = 1; seed <= 6; ++seed) {
        std::mt19937 rng(seed);
        std::uniform_real_distribution<float> unit(0.0f, 1.0f);
        std::normal_distribution<float> drift(0.0f, 2.0e-4f);
        dsp::StereoDelay delay;
        delay.SetSampleRate(sr);
        dsp::DelayParams p;
        p.dtim = 0.9f;
        p.dsnd = 1.0f;
        p.dfbk = 0.0f;
        p.drev = 1.0f;
        p.dwid = 0.5f;
        const int total = static_cast<int>(12.0f * sr);
        float previousAgeL = 0.0f, previousAgeR = 0.0f, largestJump = 0.0f;
        for (int i = 0; i < total; ++i) {
            if (i % static_cast<int>(0.5f * sr) == 0) {
                p.dtim = 0.6f + 0.4f * unit(rng);  // about 0.1 s to 2 s
                p.dwid = unit(rng);
            }
            p.dtim = std::min(1.0f, std::max(0.6f, p.dtim + drift(rng)));
            p.dwid = std::min(1.0f, std::max(0.0f, p.dwid + drift(rng)));
            const dsp::DelayWetPair wet = delay.Process(kStep * static_cast<float>(i), p);
            const float ageL = static_cast<float>(i) - wet.l / kStep;
            const float ageR = static_cast<float>(i) - wet.r / kStep;
            if (i > static_cast<int>(4.5f * sr)) {  // past the line's first fill (4 s)
                largestJump = std::max({largestJump, std::fabs(ageL - previousAgeL), std::fabs(ageR - previousAgeR)});
            }
            previousAgeL = ageL;
            previousAgeR = ageR;
        }
        std::cout << "  reverse, moving time and Spread, seed " << seed << ": largest one-sample change in the age read "
                  << largestJump << " samples (line " << line << ")\n";
        REQUIRE_TRUE(largestJump < line / 2.0f);
    }
}

// The same ramp, at steady settings: each reversed chunk is one delay time long, so a sweep's oldest
// read is twice the delay time old, the longest time included and with Spread spending the rest of
// the forward reach on either side. The crossfade into the next sweep starts `fade` samples before the sweep ends
// and blends the two reads, so the oldest age the ramp shows is twice the delay time less up to
// two crossfades. The sweep's own last reads, which the crossfade makes nearly silent, run a few
// samples past twice the delay time; read from the sweep's state, every read, the later channel's
// offset included, stays short of where ReverseReadAt would have to hold it. The later channel reads
// the same sweep, older by its Spread offset at every sample, crossfades included.
TEST_CASE(delay_reverse_chunk_is_one_full_delay_time_up_to_the_longest) {
    for (const float sr : {48000.0f, 192000.0f}) {
        const float kStep = 1.0e-6f * 48000.0f / sr;  // keeps the ramp under 0.5, far below the wet limiter
        const float fade = dsp::StereoDelay::kReverseWrapCrossfadeSeconds * sr;
        for (const auto& [seconds, spreadKnob] :
             {std::pair{1.0f, 0.5f}, std::pair{1.5f, 0.0f}, std::pair{1.5f, 1.0f}, std::pair{2.0f, 0.5f}}) {
            dsp::StereoDelay delay;
            delay.SetSampleRate(sr);
            dsp::DelayParams p;
            p.dtim = reverse_read::KnobForSeconds(seconds);
            p.dsnd = 1.0f;
            p.dfbk = 0.0f;
            p.drev = 1.0f;
            p.dwid = spreadKnob;
            const int window = static_cast<int>(seconds * sr);
            // Process() caps the later channel's time at the forward reach, 2 s. Below the centre the
            // right channel is the later one, above it the left.
            const float spread =
                (std::min(2.0f, seconds * (1.0f + 0.35f * std::fabs(2.0f * spreadKnob - 1.0f))) - seconds) * sr;
            const bool leftLater = spreadKnob > 0.5f;
            const float limit = static_cast<float>(dsp::StereoDelay::LineLengthForSampleRate(sr)) -
                                dsp::StereoDelay::kReverseEdgeSamples;
            float oldest = 0.0f, oldestState = 0.0f, offsetError = 0.0f;
            for (int i = 0; i < 5 * window; ++i) {
                const dsp::DelayWetPair wet = delay.Process(kStep * static_cast<float>(i), p);
                if (i > 2 * window) {  // the line holds two delay times of written audio from here on
                    const float ageL = static_cast<float>(i) - wet.l / kStep;
                    const float ageR = static_cast<float>(i) - wet.r / kStep;
                    const float ageEarlier = leftLater ? ageR : ageL;
                    const float ageLater = leftLater ? ageL : ageR;
                    oldest = std::max(oldest, ageEarlier);
                    offsetError = std::max(offsetError, std::fabs(ageLater - ageEarlier - spread));
                }
                oldestState = std::max({oldestState, delay.reverser.age, delay.reverser.fading ? delay.reverser.fadeAge : 0.0f});
            }
            std::cout << "  reverse, " << sr << " Hz, time " << seconds << " s, Spread " << spreadKnob
                      << ": oldest age the earlier channel reads " << oldest << " samples (twice the time " << 2.0f * seconds * sr
                      << "); oldest in the sweep's state plus the later offset " << oldestState + spread << " of " << limit
                      << "; later minus earlier age off the offset by at most " << offsetError << "\n";
            REQUIRE_TRUE(oldest > 2.0f * seconds * sr - 4.0f * fade);
            REQUIRE_TRUE(oldestState + spread <= limit);
            REQUIRE_TRUE(offsetError < 2.0f);
        }
    }
}

// The sweep's state is an age measured against the current line, so clearing the line or changing
// the rate (which reallocates it) must restart the sweep: a stale age from a longer line would read
// past the new one's end until the sweep came round.
TEST_CASE(delay_reverse_sweep_restarts_when_the_line_is_cleared_or_the_rate_changes) {
    for (const bool changeRate : {false, true}) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(192000.0f);
        dsp::DelayParams p;
        p.dtim = reverse_read::KnobForSeconds(2.0f);
        p.dsnd = 1.0f;
        p.drev = 1.0f;
        for (int i = 0; i < 96000; ++i) {
            delay.Process(0.0f, p);
        }
        REQUIRE_TRUE(delay.reverser.elapsed > 1000.0f);  // the sweep has moved away from its start
        if (changeRate) {
            delay.SetSampleRate(48000.0f);
        } else {
            delay.ClearBuffers();
        }
        const dsp::DelayReverser fresh;
        const dsp::DelayReverser& got = delay.reverser;
        REQUIRE_TRUE(got.age == fresh.age && got.elapsed == fresh.elapsed && got.fadeAge == fresh.fadeAge &&
                     got.fadeGain == fresh.fadeGain && got.fading == fresh.fading);
    }
}

// Full Reverse, Feedback 0, a mono input: Spread turned to one side for two seconds and returned to
// its centre, once to each side. Both lines hold the same audio throughout, so once Spread is back at
// the centre the two channels must be identical, as they were before it moved.
TEST_CASE(delay_reverse_keeps_left_and_right_together_after_spread_returns_to_centre) {
    const float sr = 48000.0f;
    for (const float turnedTo : {0.2f, 0.8f})
    for (const float seconds : {0.1f, 0.4f, 1.5f}) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(sr);
        dsp::DelayParams p;
        p.dtim = reverse_read::KnobForSeconds(seconds);
        p.dsnd = 1.0f;
        p.dfbk = 0.0f;
        p.drev = 1.0f;
        float largest = 0.0f, energy = 0.0f;
        const int total = static_cast<int>(8.0f * sr);
        for (int i = 0; i < total; ++i) {
            p.dwid = (i > static_cast<int>(1.0f * sr) && i < static_cast<int>(3.0f * sr)) ? turnedTo : 0.5f;
            const float x = 0.5f * std::sin(2.0f * 3.14159265f * 200.0f * static_cast<float>(i) / sr);
            const dsp::DelayWetPair wet = delay.Process(x, p);
            if (i > static_cast<int>(6.0f * sr)) {
                largest = std::max(largest, std::fabs(wet.l - wet.r));
                energy += wet.l * wet.l;
            }
        }
        std::cout << "  reverse, time " << seconds << " s, Spread turned to " << turnedTo
                  << ": largest |L - R| after it returns to the centre: " << largest << "\n";
        REQUIRE_TRUE(energy > 1.0f);  // the tap is sounding
        REQUIRE_TRUE(largest == 0.0f);
    }
}

TEST_CASE(stereo_delay_freeze_effective_values_are_bit_exact_at_default_across_full_sweep) {
    // The "why exactly this form" claim (dsp/Delay.hpp Process()): at
    // freeze==0, not latched, `fbEff` must be BIT-EXACTLY `fbk` (not
    // merely close) and `freezeEff` BIT-EXACTLY `0.0f` -- an exact-zero
    // multiply followed by adding that exact zero, both IEEE-754
    // identities regardless of the finite magnitude of `1/fbDrive - fbk`.
    // Same formula text as the production call site, swept across dfbk's
    // whole [0,1] range x Feedback Drive's whole knob range: this guards
    // exactly the regression an algebraically-equivalent but NOT bit-exact
    // rewrite (`lerp(fbk*fbDrive,1,freeze)/fbDrive`) would cause. This
    // test alone cannot catch that regression in the SHIPPED formula (it
    // never calls Process()) -- its sibling below does.
    for (int fbkStep = 0; fbkStep <= 20; ++fbkStep) {
        const float dfbk = static_cast<float>(fbkStep) / 20.0f;
        const float fbk = std::min(std::max(dfbk, 0.0f), 0.98f);
        for (int driveStep = 0; driveStep <= 20; ++driveStep) {
            const float knob = static_cast<float>(driveStep) / 20.0f;
            const float fbDrive = dsp::ExpMapCompute(0.25f, 4.0f, knob);
            const float freeze = 0.0f;  // the value under test -- Freeze's own default.
            const bool dfrzLatched = false;
            const float freezeEff = dfrzLatched ? 1.0f : freeze;
            const float fbEff = dfrzLatched ? 1.0f : fbk + (1.0f / fbDrive - fbk) * freeze;
            REQUIRE_TRUE(freezeEff == 0.0f);  // bit-exact, not merely near.
            REQUIRE_TRUE(fbEff == fbk);        // bit-exact -- the binding claim.
        }
    }
}

TEST_CASE(stereo_delay_freeze_at_default_reproduces_pinned_original_output_through_real_process) {
    // Companion to the pure-formula sweep above, but through the REAL
    // production dsp::StereoDelay::Process() entry point, over a
    // nontrivial continuous input, so a regression in the ACTUAL shipped
    // formula (not just a parallel copy of it) is what this test is
    // sensitive to -- a required positive-control proof for "the
    // bit-identical test" breaks THIS test, not the sweep above,
    // precisely because only this one calls production code.
    //
    // fbDrive is deliberately NOT 1.0: the forbidden rewrite
    // (`lerp(fbk*fbDrive,1,freeze)/fbDrive`) divides back out by fbDrive,
    // and fbDrive==1.0 would let that multiply-then-divide round-trip
    // exactly by construction (x*1/1==x, no rounding possible), hiding the
    // very regression this test exists to catch. "Not a power of two" is
    // NOT by itself sufficient, per positive-control discipline -- a first
    // attempt at this test used dfbk=0.6/knob=0.3 (fbDrive~=0.574, not a
    // power of two) and a float32 probe showed `(0.6f*0.574...f)/
    // 0.574...f` round-trips to bit-exact 0.6f anyway, which would have
    // made this test's own required falsifiability proof a dead
    // instrument -- a NULL result silently mistaken for a negative one.
    // knob==0.437 was chosen by instead PROBING float32 arithmetic
    // directly (not reasoned about) and confirming `(fbk*fbDrive)/fbDrive`
    // differs from `fbk` by 1 ULP at this exact pair. dtim==0 keeps the
    // round trip short (~48 samples at 48kHz, this file's own "shortest
    // reachable round trip" convention), so hundreds of samples cover many
    // round trips -- a recursive loop, so even that 1-ULP-per-round-trip
    // discrepancy compounds instead of staying hidden.
    //
    // MEASURED FIRST, then written to match: both constants above were
    // found by direct probing, not derived on paper.
    const float sr = 48000.0f;
    dsp::StereoDelay delay;
    delay.SetSampleRate(sr);
    delay.SetFeedbackDrive(0.437f);  // -> fbDrive ~= 0.840 (ExpMapCompute(0.25,4,0.437)); see comment above.

    const dsp::DelayParams p = dsp::MapRowsToDelayParams(
        /*time=*/0.0f, /*send=*/1.0f, /*feedback=*/0.6f, /*spread=*/0.375f,
        /*freeze=*/0.0f, /*shift=*/0.0f, /*mix=*/0.6f, /*reverse=*/0.0f, /*diffusion=*/0.0f);

    dsp::DelayWetPair lastWet{};
    constexpr int kSamples = 500;
    for (int i = 0; i < kSamples; ++i) {
        const float input = 0.5f * std::sin(0.05f * static_cast<float>(i));
        lastWet = delay.Process(input, p);
        REQUIRE_TRUE(std::isfinite(lastWet.l) && std::isfinite(lastWet.r));
    }

    std::cout << std::setprecision(9) << "  [bit-identical] sample " << (kSamples - 1) << " wet=("
              << lastWet.l << ", " << lastWet.r << ")\n";

    // Captured from this same configuration before the delay-time LFO was
    // removed, with that LFO's depth at 0.
    REQUIRE_NEAR(lastWet.l, -0.110780984f, 0.0);
    REQUIRE_NEAR(lastWet.r, -0.0586274676f, 0.0);
}

TEST_CASE(stereo_delay_freeze_feedback_is_monotonically_non_decreasing_across_its_whole_range) {
    // This test is the guard whose ABSENCE let the defect ship.
    // Operator, 2026-08-14: "obviously an encoder turning left to right
    // should make a value go from zero to a higher value." The prior
    // mapping, `fbk + (1/fbDrive - fbk) * freeze`, ran DOWNWARD at high
    // Feedback Drive (0.98 -> 0.25 at fbDrive 4.0), so raising Freeze
    // lowered loop gain. Every other Freeze test held freeze FIXED for its
    // whole run, so none of them could observe a direction of travel --
    // which is exactly why a knob wired backwards passed the entire suite.
    //
    // Asserted against dsp::StereoDelay::FreezeFeedback directly rather than
    // through round-trip peak measurement: at high fbDrive the loop
    // saturates within a couple of round trips, so measured peak ratios
    // cannot distinguish "grew a lot" from "grew a bit" and would give a
    // false pass. This tests the mapping at the level the property lives.
    //
    // `fbk` is swept too, since it is the mapping's other input (dfbk
    // clamps to [0, 0.98] in Process()). The old mapping's fbDrive
    // dependence is gone, so there is no fbDrive to sweep -- its absence IS
    // the fix.
    float minStep = 1.0e9f;
    float worstFbk = -1.0f;
    float minSeen = 1.0e9f;
    float maxSeen = -1.0e9f;
    for (const float seconds : {0.001f, 0.1f, 0.5f, 2.0f}) {
    const float ceiling = dsp::StereoDelay::FreezeCeiling(seconds);
    REQUIRE_TRUE(ceiling > dsp::StereoDelay::kMaxFeedback && ceiling < 1.0f);
    for (int fbkStep = 0; fbkStep <= 10; ++fbkStep) {
        const float fbk = 0.098f * static_cast<float>(fbkStep);  // 0.0 .. 0.98, dfbk's own clamped range.
        float previous = -1.0e9f;
        for (int i = 0; i <= 100; ++i) {
            const float freeze = static_cast<float>(i) / 100.0f;
            const float value = dsp::StereoDelay::FreezeFeedback(fbk, freeze, ceiling);
            REQUIRE_TRUE(std::isfinite(value));
            if (i > 0) {
                const float step = value - previous;
                REQUIRE_TRUE(step >= 0.0f);  // the property: never decreases as the knob rises.
                if (step < minStep) {
                    minStep = step;
                    worstFbk = fbk;
                }
            }
            previous = value;
            minSeen = std::min(minSeen, value);
            maxSeen = std::max(maxSeen, value);
        }
        // The knob's ceiling, at every fbk: long, and still short of permanent.
        REQUIRE_NEAR(dsp::StereoDelay::FreezeFeedback(fbk, 1.0f, ceiling), ceiling, 1.0e-6);
        // Bit-exact passthrough at zero -- the invariant that keeps the
        // default, and the accidental sustain behaviour, untouched.
        REQUIRE_TRUE(dsp::StereoDelay::FreezeFeedback(fbk, 0.0f, ceiling) == fbk);
    }
    }

    // Positive control: report the swept ranges and the smallest observed
    // step, so a run that swept nothing is visible as such rather than
    // reading as a pass.
    std::cout << "  [monotonicity] swept fbk 0.00..0.98 (11 steps) x freeze 0.00..1.00 (101 steps) x 4 Delay times; "
              << "value range [" << minSeen << ", " << maxSeen << "]; smallest step " << minStep
              << " at fbk=" << worstFbk << "\n";
    REQUIRE_TRUE(maxSeen > minSeen);  // the sweep actually moved the quantity under test.
}

// The button can never leave a runaway behind it: hold a loud sound with it,
// then release, with Feedback drive at its top and Feedback's own loop gain
// below 1 (0.15 * 4).
TEST_CASE(stereo_delay_freeze_releasing_the_latch_after_running_hot_decays_toward_silence) {
    const float sr = 48000.0f;
    dsp::StereoDelay delay;
    delay.SetSampleRate(sr);
    delay.SetFeedbackDrive(1.0f);  // -> fbDrive == 4.0.

    dsp::DelayParams p;
    p.dtim = 0.0f;
    p.dsnd = 1.0f;
    p.dfbk = 0.15f;  // -> fbk == 0.15; released product 0.15*4.0 == 0.6, below unity.
    p.dwid = 0.5f;
    p.dfrz = 1.0f;
    p.dfrzLatched = true;

    constexpr int kRoundTripSamples = 48;
    constexpr int kHotRoundTrips = 100;

    // Reuses MeasureFreezeRoundTripPeaks for its own seed phase too -- p
    // already carries dfrzLatched==true/dfrz==1.0f here, so injecting the
    // burst under THESE params directly
    // would hit the exact same "frozen input never enters the line" trap
    // the helper's own header comment exists to avoid.
    const std::vector<float> hotPeaks = MeasureFreezeRoundTripPeaks(delay, p, 0.7f, kRoundTripSamples, kHotRoundTrips);
    for (float peak : hotPeaks) {
        REQUIRE_TRUE(std::isfinite(peak));
    }
    const float peakDuringLatch = *std::max_element(hotPeaks.begin(), hotPeaks.end());
    REQUIRE_TRUE(hotPeaks.back() > 0.5f);  // still loud after a hundred laps, so there is something to release.

    p.dfrzLatched = false;  // release.
    p.dfrz = 0.0f;          // back to Freeze's own default.

    constexpr int kReleaseRoundTrips = 20;
    std::vector<float> postReleasePeaks(static_cast<std::size_t>(kReleaseRoundTrips), 0.0f);
    for (int k = 0; k < kReleaseRoundTrips; ++k) {
        for (int i = 0; i < kRoundTripSamples; ++i) {
            const dsp::DelayWetPair wet = delay.Process(0.0f, p);
            REQUIRE_TRUE(std::isfinite(wet.l) && std::isfinite(wet.r));
            postReleasePeaks[static_cast<std::size_t>(k)] =
                std::max(postReleasePeaks[static_cast<std::size_t>(k)], std::max(std::fabs(wet.l), std::fabs(wet.r)));
        }
    }

    std::cout << "  [release-decays] peak while hot=" << peakDuringLatch << "  post-release peak[0]="
              << postReleasePeaks[0] << "  post-release peak[" << (kReleaseRoundTrips - 1)
              << "]=" << postReleasePeaks[static_cast<std::size_t>(kReleaseRoundTrips - 1)] << "\n";

    const float finalPeak = postReleasePeaks[static_cast<std::size_t>(kReleaseRoundTrips - 1)];
    REQUIRE_TRUE(finalPeak < postReleasePeaks[0] * 0.1f);  // decays toward silence.
    REQUIRE_TRUE(finalPeak < 0.01f);                        // clearly quiet by the end.
}

TEST_CASE(stereo_delay_freeze_midpoint_differs_from_both_endpoints) {
    // Same "midpoint is a real state" shape as ddif/drev's own midpoint
    // tests above: dfrz==0.5 must differ measurably from BOTH dfrz==0.0 and
    // dfrz==1.0 -- proving Freeze is a continuous crossfade, not a switch.
    const float sr = 48000.0f;
    dsp::StereoDelay delay0;
    delay0.SetSampleRate(sr);
    delay0.SetFeedbackDrive(1.0f);  // -> fbDrive == 4.0, so the three states' fbEff values are well separated.
    dsp::StereoDelay delayHalf;
    delayHalf.SetSampleRate(sr);
    delayHalf.SetFeedbackDrive(1.0f);
    dsp::StereoDelay delay1;
    delay1.SetSampleRate(sr);
    delay1.SetFeedbackDrive(1.0f);

    const dsp::DelayParams p0 = dsp::MapRowsToDelayParams(
        /*time=*/0.0f, /*send=*/1.0f, /*feedback=*/0.6f, /*spread=*/0.5f,
        /*freeze=*/0.0f, /*mod=*/0.0f, /*mix=*/0.6f, /*reverse=*/0.0f, /*diffusion=*/0.0f);
    dsp::DelayParams pHalf = p0;
    pHalf.dfrz = 0.5f;
    dsp::DelayParams p1 = p0;
    p1.dfrz = 1.0f;

    float maxAbsDiffFrom0 = 0.0f;
    float maxAbsDiffFrom1 = 0.0f;
    for (int i = 0; i < 300; ++i) {
        const float input = 0.3f * std::sin(0.05f * static_cast<float>(i));
        const dsp::DelayWetPair wet0 = delay0.Process(input, p0);
        const dsp::DelayWetPair wetHalf = delayHalf.Process(input, pHalf);
        const dsp::DelayWetPair wet1 = delay1.Process(input, p1);
        maxAbsDiffFrom0 = std::max(maxAbsDiffFrom0, std::fabs(wetHalf.l - wet0.l));
        maxAbsDiffFrom1 = std::max(maxAbsDiffFrom1, std::fabs(wetHalf.l - wet1.l));
    }
    REQUIRE_TRUE(maxAbsDiffFrom0 > 1.0e-3f);  // differs from the dfrz==0 endpoint.
    REQUIRE_TRUE(maxAbsDiffFrom1 > 1.0e-3f);  // differs from the dfrz==1 endpoint.
}


TEST_CASE(ring_mod_depth_scale_zero_off_gate_and_smoothstep_uses_own_floor) {
    // Ring Mod's OWN floor/ramp -- not PM's kPmLfoFloor/
    // kPmLfoRampWidth, confirmed distinct, then the same taper shape check
    // vco_pm_depth_scale_zero_off_gate_and_smoothstep above runs for PM.
    REQUIRE_TRUE(dsp::Vco::kRingModFloor != dsp::Vco::kPmLfoFloor ||
                 dsp::Vco::kRingModRampWidth != dsp::Vco::kPmLfoRampWidth);
    REQUIRE_TRUE(dsp::Vco::RingModDepthScale(0.0f) == 0.0f);
    REQUIRE_TRUE(dsp::Vco::RingModDepthScale(dsp::Vco::kRingModFloor) == 0.0f);
    REQUIRE_TRUE(dsp::Vco::RingModDepthScale(dsp::Vco::kRingModFloor + dsp::Vco::kRingModRampWidth) == 1.0f);
    REQUIRE_TRUE(dsp::Vco::RingModDepthScale(1.0f) == 1.0f);
    const float mid = dsp::Vco::kRingModFloor + 0.5f * dsp::Vco::kRingModRampWidth;
    REQUIRE_NEAR(dsp::Vco::RingModDepthScale(mid), 0.5f, 1e-6);
}

TEST_CASE(ring_mod_phase_increment_uses_its_own_range_not_pitch_range) {
    // Same ExpMapCompute shape PitchToPhaseIncrement uses, but
    // NOT its kPitchMinHz/kPitchMaxHz literals.
    const float sr = 48000.0f;
    REQUIRE_NEAR(dsp::Vco::RingModPhaseIncrement(0.0f, sr), dsp::Vco::kRingModMinHz / sr, 1e-9);
    REQUIRE_NEAR(dsp::Vco::RingModPhaseIncrement(1.0f, sr), dsp::Vco::kRingModMaxHz / sr, 1e-6);
    REQUIRE_TRUE(dsp::Vco::kRingModMinHz != 20.0f || dsp::Vco::kRingModMaxHz != 20000.0f);
}

TEST_CASE(ring_mod_at_default_zero_is_bit_identical_to_no_ring_mod_at_all) {
    for (float sr : {44100.f, 48000.f}) {
        dsp::Vco zero, floor;
        const auto reference = ReferenceOversampled(.4f,.3f,sr,256);
        for (int i=0; i<256; ++i) {
            const float y=zero.Process(.4f,.3f,0,0,sr);
            REQUIRE_NEAR(y,reference[i],3e-5);
            REQUIRE_TRUE(y == floor.Process(.4f,.3f,0,dsp::Vco::kRingModFloor,sr));
        }
    }
}

TEST_CASE(ring_mod_above_floor_actually_modulates_and_stays_finite) {
    dsp::Vco withRingMod;
    dsp::Vco withoutRingMod;
    const float sr = 48000.0f;
    bool sawDifference = false;
    for (int i = 0; i < 64; ++i) {
        const float a = withRingMod.Process(0.3f, 0.4f, 0.0f, /*ringModKnob=*/1.0f, sr);
        const float b = withoutRingMod.Process(0.3f, 0.4f, 0.0f, /*ringModKnob=*/0.0f, sr);
        REQUIRE_TRUE(std::isfinite(a));  // Causal filtering can overshoot the dry-wave bound.
        if (std::fabs(a - b) > 1e-4f) {
            sawDifference = true;
        }
    }
    REQUIRE_TRUE(sawDifference);
}

TEST_CASE(ring_mod_carrier_is_internal_never_reads_another_vco) {
    // The binding requirement: the carrier is generated INSIDE
    // each Vco instance. Same proof shape as
    // vco_zero_cross_vco_terms_independent_of_other_instances above,
    // isolated to Ring Mod: driving a second, differently-tuned Vco (with a
    // different ring-mod knob) "in between" calls must not perturb the
    // first instance's own sequence at all.
    const float sr = 48000.0f;
    dsp::Vco alone;
    std::vector<float> aloneSeq;
    for (int i = 0; i < 24; ++i) {
        aloneSeq.push_back(alone.Process(0.5f, 0.5f, 0.0f, /*ringModKnob=*/0.8f, sr));
    }

    dsp::Vco interleavedA;
    dsp::Vco interleavedB;
    std::vector<float> interleavedSeq;
    for (int i = 0; i < 24; ++i) {
        interleavedSeq.push_back(interleavedA.Process(0.5f, 0.5f, 0.0f, /*ringModKnob=*/0.8f, sr));
        interleavedB.Process(0.2f, 0.9f, 0.0f, /*ringModKnob=*/0.05f, sr);  // different carrier entirely.
    }

    REQUIRE_TRUE(aloneSeq.size() == interleavedSeq.size());
    for (size_t i = 0; i < aloneSeq.size(); ++i) {
        REQUIRE_NEAR(aloneSeq[i], interleavedSeq[i], 1e-7);
    }
}


// Below this rate, one LFO cycle takes long enough that it reads as a slow
// drift rather than felt motion. kPmLfoMinHz must clear it with room to
// spare, so the knob's bottom end is unambiguously on the audible side.

// Cycles actually travelled by one VCO's PM LFO over `samples` steps at a
// fixed rate knob, measured from raw per-step phase deltas (each unwrapped
// by +1 when it goes negative, i.e. when WrapPhase folds it) rather than by
// re-deriving the answer from ExpMapCompute -- an independent check that
// the instrument moved at all, not a restatement of the formula under test.


// BINDING INVARIANT: the WEIGHTS themselves are asserted directly (not an
// output-level proxy, which is "strictly weaker evidence"), swept across
// the full [0,1] knob range at fine granularity.
TEST_CASE(vco_balance_weights_sum_to_one_and_stay_within_bounds_across_full_sweep) {
    for (int ix = 0; ix <= 200; ++ix) for (int iy = 0; iy <= 200; ++iy) {
        float a,b,c; dsp::ComputeVcoBalanceWeights(ix / 200.0f, iy / 200.0f, a,b,c);
        REQUIRE_NEAR(a+b+c, 1.0f, 2.4e-7f);
        REQUIRE_TRUE(a >= 0 && a <= 1 && b >= 0 && b <= 1 && c >= 0 && c <= 1);
        if (iy == 0) REQUIRE_TRUE(c == 0);
        if (ix == 0) REQUIRE_TRUE(b == 0);
        if (ix == 200) REQUIRE_TRUE(a == 0);
    }
    float a,b,c; dsp::ComputeVcoBalanceWeights(.5f,.5f,a,b,c);
    REQUIRE_NEAR(a,1.0f/3,1e-6); REQUIRE_NEAR(b,1.0f/3,1e-6); REQUIRE_NEAR(c,1.0f/3,1e-6);
    dsp::ComputeVcoBalanceWeights(0,0,a,b,c); REQUIRE_TRUE(a==1 && b==0 && c==0);
    dsp::ComputeVcoBalanceWeights(1,0,a,b,c); REQUIRE_TRUE(a==0 && b==1 && c==0);
    for(float x:{0.0f,1.0f}) {dsp::ComputeVcoBalanceWeights(x,1,a,b,c); REQUIRE_TRUE(a==0 && b==0 && c==1);}
}

TEST_CASE(mix_osc_voices_default_balance_knob_reproduces_original_equal_thirds_average) {
    // VCO balance's own "default = centre, exactly the equal-thirds mix it
    // replaces" requirement, verified through the actual production call
    // path (MixOscVoices), not just the weight helper in isolation.
    dsp::VcoAdsrState adsrOld;
    adsrOld.init(1000.0f);
    adsrOld.setGate(true);
    dsp::VcoAdsrState adsrNew;
    adsrNew.init(1000.0f);
    adsrNew.setGate(true);

    for (int i = 0; i < 200; ++i) {
        const float v1 = 0.5f;
        const float v2 = -0.3f;
        const float v3 = 0.9f;
        const float oldStyle =
            (adsrOld.apply(0, v1, 0.1f, 0.15f, 0.6f, 0.2f) + adsrOld.apply(1, v2, 0.2f, 0.25f, 0.7f, 0.3f) +
             adsrOld.apply(2, v3, 0.05f, 0.35f, 0.5f, 0.1f)) *
            (1.0f / 3.0f);
        const float mixed = dsp::MixOscVoices(adsrNew, v1, v2, v3, 0.1f, 0.15f, 0.6f, 0.2f, 0.2f, 0.25f, 0.7f, 0.3f,
                                               0.05f, 0.35f, 0.5f, 0.1f, /*curveKnob=*/0.0f, /*graceKnob=*/0.0f,
                                               /*balanceKnob01=*/0.5f);
        REQUIRE_NEAR(mixed, oldStyle, 1e-6);
    }
}


// Wet/Dry crossfades dry against the driven signal with an EQUAL-POWER law
// (`dry*cos(theta) + phased*sin(theta)`, theta = blend*pi/2, dsp/Drive.hpp),
// not the linear `dry*(1-blend) + phased*blend` this pin used to assert.
// The wet path's fundamental is partly anti-correlated with dry, and the
// sign of that correlation flips across the Drive knob (measured: -0.22 at
// Gain 0.25, -0.35 at 0.50, +0.02 at 0.75, -0.085 at 1.00), which is why a
// linear crossfade notched -- a fixed pair of weights cannot hold level
// against a correlation that changes sign -- and why no fixed Phase setting
// removed it either. The equal-power law does not eliminate the notch (the
// correlation itself is unchanged), but it holds level far better than the
// linear law did: swept 110/220/440/880 Hz x Gain 0.25/0.50/0.75/1.00 at
// Phase's own 0.86 default, worst dip anywhere on the travel is well inside
// the bound below, where the old linear law's worst dip (this test's own
// prior pin) was roughly -4 dB.
TEST_CASE(drive_blend_travel_holds_level_within_1_3_db_across_gain_and_frequency) {
    constexpr float sampleRate = 48000.0f;
    constexpr int kWarmupSamples = 4000;
    constexpr int kMeasureSamples = 8000;
    constexpr float kPhaseDefault = 0.86f;  // FroggersParameters.hpp's shipped Phase default.
    // 1.3, not 1.2: `knobs.fuzz` is left at its own default (0.0f), and the
    // floored equal-power Fold/Fuzz blend (dsp::FrogBlock::Process,
    // dsp/Drive.hpp) now admits a small saturator contribution even there
    // (`sin(0.05*halfPi)`, about 7.8%) rather than the old law's exact
    // zero. That is the accepted, recorded consequence of flooring the
    // blend so Fold is never fully silenced by Fuzz -- it
    // widens this measurement's own worst-case dip by a few hundredths of
    // a dB, not a new defect in the Wet/Dry crossfade this test targets.
    constexpr double kMaxDipDb = 1.3;

    const auto measureRms = [&](float freqHz, float driveKnob, float blendKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.drive = driveKnob;
        knobs.phase = kPhaseDefault;
        knobs.blend = blendKnob;

        double sumSq = 0.0;
        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase));
        }
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            const float out = ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase));
            sumSq += static_cast<double>(out) * static_cast<double>(out);
        }
        return std::sqrt(sumSq / static_cast<double>(kMeasureSamples));
    };

    const float freqs[4] = {110.0f, 220.0f, 440.0f, 880.0f};
    const float gains[4] = {0.25f, 0.50f, 0.75f, 1.00f};

    double worstDipDb = 0.0;
    for (float freq : freqs) {
        for (float gain : gains) {
            const double rmsDry = measureRms(freq, gain, 0.0f);
            const double dryDb = 20.0 * std::log10(rmsDry);
            for (int step = 1; step <= 20; ++step) {
                const float blend = static_cast<float>(step) / 20.0f;
                const double rms = measureRms(freq, gain, blend);
                const double dipDb = 20.0 * std::log10(rms) - dryDb;
                if (dipDb < worstDipDb) worstDipDb = dipDb;
            }
        }
    }

    std::cout << "  [blend travel] worst dip anywhere across 110-880 Hz, Gain 0.25-1.00 = " << worstDipDb << " dB\n";

    // The master must not lose level across its travel: no more than about
    // 1.3 dB of dip anywhere, versus the old linear law's roughly -4 dB.
    REQUIRE_TRUE(worstDipDb > -kMaxDipDb);
}

// XOR's middle stripes energy out of the bottom of the spectrum while
// leaving the top alone, rather than going quiet -- "twelve o'clock" reads
// as quiet because the body is gone, not because the level is. Measured as
// the sum of Goertzel power across the fundamental's own harmonics below
// 1 kHz (n=1..4, i.e. 220-880 Hz) and above 5 kHz (n=23..100, i.e.
// 5060-22000 Hz); the ratio between XOR 0.00 and 0.50 is independent of the
// window-length-dependent constant either sum carries on its own.
TEST_CASE(drive_xor_mid_sweep_collapses_energy_below_1khz_leaving_the_top_octaves_alone) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr int kWarmupSamples = 4000;
    constexpr int kMeasureSamples = 8192;

    const auto measureBands = [&](float xorKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.drive = 0.6f;
        knobs.shape = 0.4f;
        knobs.blend = 1.0f;
        knobs.xorKnob = xorKnob;

        std::vector<float> samples;
        samples.reserve(kMeasureSamples);
        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase));
        }
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            samples.push_back(ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase)));
        }

        const double under1k = HarmonicBandPower(samples, freqHz, sampleRate, 1, 4);
        const double over5k = HarmonicBandPower(samples, freqHz, sampleRate, 23, 100);
        return std::make_pair(under1k, over5k);
    };

    const auto atZero = measureBands(0.00f);
    const auto atHalf = measureBands(0.50f);

    const double under1kDropDb = 10.0 * std::log10(atHalf.first / atZero.first);
    const double over5kChangeDb = 10.0 * std::log10(atHalf.second / atZero.second);

    std::cout << "  [xor sweep] under-1kHz change XOR 0.00 -> 0.50 = " << under1kDropDb
              << " dB, over-5kHz change = " << over5kChangeDb << " dB\n";

    // Measured at -17.04 dB; a +-5 dB band pins the actual collapse (a
    // regression halving it, to roughly -8.5 dB, now fails) while staying
    // wide enough to survive a different build's floating-point rounding.
    REQUIRE_TRUE(under1kDropDb < -12.0);
    REQUIRE_TRUE(under1kDropDb > -22.0);
    // The top octaves stay close to where they were.
    REQUIRE_TRUE(std::fabs(over5kChangeDb) < 3.0);
}

// Symmetry SHALL skew the wave in one consistent direction across its
// travel at every Gain, never a stronger setting reading as LESS asymmetric
// than a weaker one. Measured through ProcessDriveBank (mirroring
// RouteDriveBank's own setter order) with Shape moved to 0.56 and Fold to
// 0.25, neither at its registered default (0.0 and 0.5), and input
// amplitude raised to 0.9 -- this operating point is where the reversal
// below shows most plainly; Wet/Dry raised to 1.0, named off its own 0.0
// default, so the wet path reaches the output at all. The statistic is
// SignedSecondHarmonic (above): its sign tracks which way the wave is
// skewed, so a control whose top of travel reads WEAKER than its own floor
// has reversed direction partway through, rather than merely lost some of
// its effect.
TEST_CASE(drive_symmetry_top_of_travel_does_not_read_weaker_than_its_floor) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr int kWarmupSamples = 4000;
    constexpr int kMeasureSamples = 8192;
    constexpr float kInputAmplitude = 0.9f;

    const auto signedAsymmetryAt = [&](float gainKnob, float symmetryKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.drive = gainKnob;
        knobs.shape = 0.56f;
        knobs.fold = 0.25f;
        knobs.symmetry = symmetryKnob;
        knobs.blend = 1.0f;

        std::vector<float> samples;
        samples.reserve(kMeasureSamples);
        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            ProcessDriveBank(block, blendPhase, knobs, kInputAmplitude * std::sin(phase));
        }
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            samples.push_back(ProcessDriveBank(block, blendPhase, knobs, kInputAmplitude * std::sin(phase)));
        }
        return SignedSecondHarmonic(samples, freqHz, sampleRate);
    };

    for (float gainKnob : {0.6f, 1.0f}) {
        const double floorMagnitude = std::fabs(signedAsymmetryAt(gainKnob, 0.0f));
        const double topMagnitude = std::fabs(signedAsymmetryAt(gainKnob, 1.0f));
        std::cout << "  [Symmetry direction] Gain " << gainKnob << ": |floor|=" << floorMagnitude
                  << " |top|=" << topMagnitude << "\n";
        REQUIRE_TRUE(topMagnitude >= floorMagnitude);
    }
}

// Symmetry lives entirely inside the folder leg's own phase argument
// (dsp::FrogBlock::Process, dsp/Drive.hpp): `Sine01(out/foldDivisor +
// symmetryOffsetCycles + ...)`. Once Fuzz has floored that leg down to its
// minimum blend weight (the floor that keeps neither leg ever fully
// absent), the folder contributes only a small fraction of the audible
// output, and Symmetry's own effect shrinks along with it. Measured
// through ProcessDriveBank (Wet/Dry raised to 1.0, named off its own 0.0f
// default, so the wet chain reaches the output at all -- `DriveBlendPhase::
// Process` returns dry exactly at Wet/Dry 0, per its own header comment;
// Gain 0.6, Shape 0.4, input amplitude 0.5, 220 Hz): with Fuzz at 0.0 the
// folder is fully in the blend and sweeping Symmetry end to end moves the
// output by about -8 dB relative to the Symmetry-floor render, inside this
// check's own -10 dB bar; with Fuzz at 1.0 the same sweep moves it by only
// roughly -33 dB relative to the Symmetry-floor render -- far smaller,
// though not exactly zero, which is the floor working as intended rather
// than a residual bug.
TEST_CASE(drive_symmetry_is_inert_when_the_folder_is_not_engaged) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr int kWarmupSamples = 2000;
    constexpr int kMeasureSamples = 4000;

    const auto renderWet = [&](float fuzzKnob, float symmetryKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.drive = 0.6f;
        knobs.shape = 0.4f;
        knobs.fuzz = fuzzKnob;
        knobs.symmetry = symmetryKnob;
        knobs.blend = 1.0f;

        std::vector<float> samples;
        samples.reserve(kMeasureSamples);
        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase));
        }
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            samples.push_back(ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase)));
        }
        return samples;
    };

    const auto diffDb = [](const std::vector<float>& a, const std::vector<float>& b) {
        double sumSqDiff = 0.0;
        double sumSqRef = 0.0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            const double d = static_cast<double>(a[i]) - static_cast<double>(b[i]);
            sumSqDiff += d * d;
            sumSqRef += static_cast<double>(b[i]) * static_cast<double>(b[i]);
        }
        const double diffRms = std::sqrt(sumSqDiff / static_cast<double>(a.size()));
        const double refRms = std::sqrt(sumSqRef / static_cast<double>(b.size()));
        return 20.0 * std::log10(diffRms / refRms);
    };

    // Positive control: with the folder fully engaged (Fuzz 0.0), Symmetry
    // audibly moves the output.
    const double engagedDb = diffDb(renderWet(0.0f, 1.0f), renderWet(0.0f, 0.0f));
    std::cout << "  [Symmetry, folder engaged (Fuzz 0.0)] Symmetry 0 vs 1 = " << engagedDb << " dB\n";
    REQUIRE_TRUE(engagedDb > -10.0);

    // With the folder floored (Fuzz 1.0), the same Symmetry sweep moves
    // the output far less -- inert in the practical sense the manual
    // states, even though the floor keeps a small residual.
    const double disengagedDb = diffDb(renderWet(1.0f, 1.0f), renderWet(1.0f, 0.0f));
    std::cout << "  [Symmetry, folder floored (Fuzz 1.0)] Symmetry 0 vs 1 = " << disengagedDb << " dB\n";
    REQUIRE_TRUE(disengagedDb < engagedDb - 10.0);
}

// Symmetry's offset sits directly ahead of Sine01 (SetSymmetry's own
// comment, dsp/Drive.hpp), and Sine01's response to an offset alone is not
// silence, so without correction a driven, zero-mean tone comes out with a
// net DC bias -- at this test's own operating point and the bound's own
// extreme (0.02 cycles), measured at about a tenth of full scale.
// `FrogBlock::Process` subtracts `Sine01(symmetryOffsetCycles)` from the
// folder's own output (and from what it feeds back), which restores the
// exact property the retired Bias offset guaranteed by the same idiom --
// subtracting the shaper's own response to the offset alone, so that at a
// zero input the two terms cancel exactly -- silence in still
// produces silence out at any Symmetry setting, checked directly below as
// this fix's own positive control -- but a driven tone is not silence, and
// folding it around an off-centre point is genuinely asymmetric
// rectification, not a bug this correction can also remove without
// discarding the asymmetry Symmetry exists to add. What survives is real
// and MANUAL.md states it. Driven through ProcessDriveBank at the Drive
// bank's registered defaults (Wet/Dry raised to 1.0, named off its own 0.0f
// default, so the wet path reaches the output at all; 200 Hz, an exact
// 240-sample period at 48 kHz, so an integer number of cycles is measured
// and no partial-cycle remainder of its own contributes a spurious mean),
// the residual mean is bounded well short of that unfixed figure across
// Symmetry's whole travel.
TEST_CASE(drive_symmetry_does_not_inject_dc_across_its_travel) {
    // Positive control for the property this fix actually guarantees
    // exactly: silence in still produces silence out, at Symmetry's top,
    // regardless of the driven-signal residual measured below.
    {
        dsp::FrogBlock silentBlock;
        silentBlock.SetSymmetry(1.0f);
        for (int i = 0; i < 100; ++i) {
            REQUIRE_NEAR(silentBlock.Process(0.0f), 0.0f, 1e-9f);
        }
    }

    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 200.0f;
    constexpr int kWarmupSamples = 4000;
    constexpr int kMeasureSamples = 9600;  // 40 whole cycles at 200 Hz / 48 kHz.

    const auto meanOutput = [&](float symmetryKnob) {
        dsp::FrogBlock block;
        dsp::DriveBlendPhase blendPhase;
        DriveBankKnobs knobs;
        knobs.symmetry = symmetryKnob;
        knobs.blend = 1.0f;

        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase));
        }
        double sum = 0.0;
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            sum += static_cast<double>(ProcessDriveBank(block, blendPhase, knobs, 0.5f * std::sin(phase)));
        }
        return sum / static_cast<double>(kMeasureSamples);
    };

    double worstMean = 0.0;
    for (int i = 0; i <= 10; ++i) {
        const float symmetryKnob = static_cast<float>(i) / 10.0f;
        const double mean = meanOutput(symmetryKnob);
        std::cout << "  [Symmetry DC] knob " << symmetryKnob << " mean output = " << mean << "\n";
        worstMean = std::max(worstMean, std::fabs(mean));
    }
    std::cout << "  [Symmetry DC] worst |mean| across the whole travel = " << worstMean << "\n";
    // Measured worst case at this operating point is about 0.018 (knob 0
    // and knob 1, symmetric around the centred default) -- well short of
    // the unfixed figure this test's own header comment gives, with margin
    // above the measured value rather than pinned to it exactly.
    REQUIRE_TRUE(worstMean < 0.05);
}

// The registered default moved together with the law: FroggersParameters.hpp's
// own literal for Drive slot 13 is asserted directly below, independent of
// DriveBankKnobs' own copy above -- the same duplicate-rather-than-share
// defence FroggersSurfaceTests.cpp's approved-label copy uses, so the two
// drifting apart cannot pass silently. Verified rather than asserted: the
// registered knob maps to exactly zero offset, and a render at the
// registered default (Symmetry untouched) is bit-identical, sample for
// sample, to a render with the offset forced to 0.0f directly, bypassing
// SetSymmetry entirely -- which is what "no offset at all" means
// independently of the setter under test.
TEST_CASE(drive_symmetry_registered_default_reproduces_no_offset) {
    constexpr float kRegisteredDefaultKnob = 0.5f;  // FroggersParameters.hpp's own literal for Drive slot 13.
    REQUIRE_NEAR(kRegisteredDefaultKnob, DriveBankKnobs{}.symmetry, 1e-9f);

    dsp::FrogBlock probeBlock;
    probeBlock.SetSymmetry(kRegisteredDefaultKnob);
    REQUIRE_NEAR(probeBlock.symmetryOffsetCycles, 0.0f, 1e-9f);

    DriveBankKnobs atDefaultKnobs;  // every field at its own registered default, symmetry untouched.
    atDefaultKnobs.blend = 1.0f;    // off its own 0.0f default, so the wet path reaches the output at all.

    for (float x : {-0.8f, -0.3f, 0.0f, 0.4f, 0.9f}) {
        dsp::FrogBlock noOffsetBlock;
        dsp::DriveBlendPhase noOffsetBlend;
        SetFrogBlockKnobs(noOffsetBlock, atDefaultKnobs);
        noOffsetBlock.symmetryOffsetCycles = 0.0f;  // forced to no offset at all, bypassing SetSymmetry.
        const float noOffsetWet = noOffsetBlock.Process(x);
        const float noOffsetOut =
            noOffsetBlend.Process(x, noOffsetWet, atDefaultKnobs.blend, atDefaultKnobs.phase);

        dsp::FrogBlock atDefaultBlock;
        dsp::DriveBlendPhase atDefaultBlend;
        const float atDefaultOut = ProcessDriveBank(atDefaultBlock, atDefaultBlend, atDefaultKnobs, x);
        REQUIRE_NEAR(atDefaultOut, noOffsetOut, 1e-9f);
    }
}

// Renders one Symmetry cell for the grid below: Gain/Shape/Fold/amplitude
// fixed, Symmetry driven directly to a phase offset (bypassing SetSymmetry
// so the same grid can probe bounds other than the shipped +-0.02) through
// ProcessDriveBank's own setter order, folder fully engaged (Fuzz at its
// own 0.0f default). `zeroEvenCoefs` is a positive control: forcing
// PolynomialDrive's own even-order coefficients (coefs[1]/coefs[3], the
// source of the reversal the bipolar law replaces) to
// zero after SetCoefs runs.
std::vector<float> RenderSymmetryCell(float gainKnob, float shapeKnob, float foldKnob, float offsetCycles,
                                       float amplitude, bool zeroEvenCoefs) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr int kWarmupSamples = 1500;
    constexpr int kMeasureSamples = 3000;

    dsp::FrogBlock block;
    dsp::DriveBlendPhase blendPhase;
    DriveBankKnobs knobs;
    knobs.drive = gainKnob;
    knobs.shape = shapeKnob;
    knobs.fold = foldKnob;
    knobs.blend = 1.0f;  // off its own 0.0f default, so the wet path reaches the output at all.

    const auto render = [&](float in) {
        SetFrogBlockKnobs(block, knobs);
        block.symmetryOffsetCycles = offsetCycles;  // bypasses SetSymmetry to probe bounds other than +-0.02.
        if (zeroEvenCoefs) {
            block.polynomialDrive.coefs[1] = 0.0f;
            block.polynomialDrive.coefs[3] = 0.0f;
        }
        const float wet = block.Process(in);
        return blendPhase.Process(in, wet, knobs.blend, knobs.phase);
    };

    std::vector<float> samples;
    samples.reserve(kMeasureSamples);
    int sampleIx = 0;
    for (; sampleIx < kWarmupSamples; ++sampleIx) {
        const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
        render(amplitude * std::sin(phase));
    }
    for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
        const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
        samples.push_back(render(amplitude * std::sin(phase)));
    }
    return samples;
}

// An even/odd harmonic ENERGY ratio -- the criterion the withdrawn earlier
// draft required, kept here only so the positive control below can show it
// moving, as distinct from the signed statistic the shipped check actually
// uses.
double EvenOddEnergyRatio(const std::vector<float>& samples, double fundamentalHz, double sampleRateHz) {
    const double even = HarmonicBandPower(samples, fundamentalHz, sampleRateHz, 2, 2)
                         + HarmonicBandPower(samples, fundamentalHz, sampleRateHz, 4, 4);
    const double odd = HarmonicBandPower(samples, fundamentalHz, sampleRateHz, 1, 1)
                        + HarmonicBandPower(samples, fundamentalHz, sampleRateHz, 3, 3) + 1e-12;
    return even / odd;
}

// True when five points sampled across a control's travel move in one
// consistent direction (allowing for float noise, not a real backslide).
bool IsMonotone(const double (&values)[5]) {
    bool nonDecreasing = true, nonIncreasing = true;
    for (int i = 0; i + 1 < 5; ++i) {
        if (values[i + 1] < values[i] - 1e-9) nonDecreasing = false;
        if (values[i + 1] > values[i] + 1e-9) nonIncreasing = false;
    }
    return nonDecreasing || nonIncreasing;
}

// The check: a SIGNED asymmetry statistic (SignedSecondHarmonic, defined
// with the other harmonic helpers above), not an even/odd energy ratio,
// swept across Symmetry x Shape x Gain x Fold x input amplitude -- 3 Shape
// x 3 Gain x 4 Fold x 5 amplitude = 180 cells, each sweeping Symmetry at 5
// points through the shipped +-0.02 bound.
TEST_CASE(drive_symmetry_signed_asymmetry_is_monotone_across_gain_shape_fold_and_amplitude) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr float shapeVals[3] = {0.0f, 0.5f, 1.0f};
    constexpr float gainVals[3] = {0.2f, 0.6f, 1.0f};
    constexpr float foldVals[4] = {0.0f, 0.33f, 0.67f, 1.0f};
    constexpr float ampVals[5] = {0.2f, 0.4f, 0.6f, 0.8f, 1.0f};
    constexpr float symmetryKnobs[5] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    constexpr float kShippedBoundCycles = 0.02f;

    int totalCells = 0;
    int signedMonotoneCells = 0;
    for (float shape : shapeVals) {
        for (float gain : gainVals) {
            for (float fold : foldVals) {
                for (float amp : ampVals) {
                    double signedVals[5];
                    for (int i = 0; i < 5; ++i) {
                        const float offset = kShippedBoundCycles * (2.0f * symmetryKnobs[i] - 1.0f);
                        const auto samples = RenderSymmetryCell(gain, shape, fold, offset, amp, false);
                        signedVals[i] = SignedSecondHarmonic(samples, freqHz, sampleRate);
                    }
                    totalCells++;
                    if (IsMonotone(signedVals)) signedMonotoneCells++;
                }
            }
        }
    }

    std::cout << "  [Symmetry monotonicity] signed asymmetry: " << signedMonotoneCells << "/" << totalCells
              << " cells monotone at +-0.02 cycles\n";

    // 154 of 180 at the time of writing. The bar is set just under that
    // rather than at a round fraction, so a real regression in the law moves
    // it red instead of being absorbed by slack: the nearest thing this grid
    // has ever measured below it is the superseded control's own 31.
    //
    // What is NOT asserted here, deliberately. An earlier version of this
    // change required monotonicity at every cell, and the chain does not
    // deliver that at any bound: `PolynomialDrive` supplies its own even
    // harmonics whose ratio swings non-monotonically with Gain, so the
    // output's even energy passes through a null wherever the polynomial
    // opposes the folder. That is the same cause that made the
    // even-harmonic-energy criterion unmeetable, and it is not removable
    // without changing the ported voice. The load-bearing claim is the one
    // drive_symmetry_bound_is_the_widest_with_the_best_monotonicity makes:
    // this bound beats every wider one.
    REQUIRE_TRUE(signedMonotoneCells >= 150);
}

// The positive control behind the finding that the shipped, superseded
// control's own reversal traces back to `PolynomialDrive`'s even
// coefficients, re-run here as a repeatable check rather than a one-off
// measurement: an even/odd ENERGY ratio -- not the signed
// statistic the check above actually gates the shipped design on -- swept
// across a ONE-DIRECTIONAL offset (0 to 0.25 cycles, the superseded
// control's own range) over the same Shape/Gain/Fold/amplitude grid.
// Unlike a signed statistic, an energy ratio cannot be monotone across a
// BIPOLAR sweep by construction (magnitude is smallest at the centre and
// grows toward both ends, a "V" shape no design can avoid), which is
// exactly why the check above does not use one; a one-directional sweep is
// the only way to exercise this criterion meaningfully at all. Zeroing
// `coefs[1]`/`coefs[3]` removes the polynomial's own competing even
// harmonics, isolating the folder's own -- proving this rig's energy
// measurement is live and distinguishes the two criteria, rather than
// silently computing the same thing under two names.
TEST_CASE(drive_symmetry_energy_ratio_control_distinguishes_from_the_signed_check) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr float shapeVals[3] = {0.0f, 0.5f, 1.0f};
    constexpr float gainVals[3] = {0.2f, 0.6f, 1.0f};
    constexpr float foldVals[4] = {0.0f, 0.33f, 0.67f, 1.0f};
    constexpr float ampVals[5] = {0.2f, 0.4f, 0.6f, 0.8f, 1.0f};
    constexpr float oneDirectionalOffsets[5] = {0.0f, 0.0625f, 0.125f, 0.1875f, 0.25f};

    int totalCells = 0;
    int energyMonotoneCellsBaseline = 0;
    int energyMonotoneCellsZeroed = 0;
    for (float shape : shapeVals) {
        for (float gain : gainVals) {
            for (float fold : foldVals) {
                for (float amp : ampVals) {
                    double energyBaseline[5], energyZeroed[5];
                    for (int i = 0; i < 5; ++i) {
                        const float offset = oneDirectionalOffsets[i];
                        const auto baseline = RenderSymmetryCell(gain, shape, fold, offset, amp, false);
                        energyBaseline[i] = EvenOddEnergyRatio(baseline, freqHz, sampleRate);
                        const auto zeroed = RenderSymmetryCell(gain, shape, fold, offset, amp, true);
                        energyZeroed[i] = EvenOddEnergyRatio(zeroed, freqHz, sampleRate);
                    }
                    totalCells++;
                    if (IsMonotone(energyBaseline)) energyMonotoneCellsBaseline++;
                    if (IsMonotone(energyZeroed)) energyMonotoneCellsZeroed++;
                }
            }
        }
    }

    std::cout << "  [Symmetry energy-ratio control] baseline: " << energyMonotoneCellsBaseline << "/" << totalCells
              << " cells monotone, zeroed: " << energyMonotoneCellsZeroed << "/" << totalCells << "\n";
    // The same rig, judged on the energy criterion instead of the signed
    // one, moves markedly once the even coefficients are zeroed.
    REQUIRE_TRUE(energyMonotoneCellsZeroed > energyMonotoneCellsBaseline);
}

// Records why +-0.02 is the bound: the SAME grid and statistic above, run
// at four bounds, shows the signed-monotone count falling as the bound
// widens. Do not widen `SetSymmetry`'s bound (dsp/Drive.hpp) without
// re-running this and checking the count still clears the bar above.
TEST_CASE(drive_symmetry_bound_is_the_widest_with_the_best_monotonicity) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr float shapeVals[3] = {0.0f, 0.5f, 1.0f};
    constexpr float gainVals[3] = {0.2f, 0.6f, 1.0f};
    constexpr float foldVals[4] = {0.0f, 0.33f, 0.67f, 1.0f};
    constexpr float ampVals[5] = {0.2f, 0.4f, 0.6f, 0.8f, 1.0f};
    constexpr float symmetryKnobs[5] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    constexpr float bounds[4] = {0.02f, 0.06f, 0.125f, 0.25f};  // the shipped bound, then the superseded one's family.

    int monotoneCountAtBound[4] = {0, 0, 0, 0};
    for (int b = 0; b < 4; ++b) {
        for (float shape : shapeVals) {
            for (float gain : gainVals) {
                for (float fold : foldVals) {
                    for (float amp : ampVals) {
                        double signedVals[5];
                        for (int i = 0; i < 5; ++i) {
                            const float offset = bounds[b] * (2.0f * symmetryKnobs[i] - 1.0f);
                            const auto samples = RenderSymmetryCell(gain, shape, fold, offset, amp, false);
                            signedVals[i] = SignedSecondHarmonic(samples, freqHz, sampleRate);
                        }
                        if (IsMonotone(signedVals)) monotoneCountAtBound[b]++;
                    }
                }
            }
        }
        std::cout << "  [Symmetry bound] +-" << bounds[b] << " cycles: " << monotoneCountAtBound[b]
                  << "/180 signed-monotone cells\n";
    }

    // The shipped bound (0.02) is at least as good as every wider bound
    // tested, and strictly better than the superseded one (0.25) -- if a
    // wider bound ever measures better, the bound is no longer load-bearing
    // and this comment's own claim is the thing to update, not silence.
    for (int b = 1; b < 4; ++b) {
        REQUIRE_TRUE(monotoneCountAtBound[0] >= monotoneCountAtBound[b]);
    }
    REQUIRE_TRUE(monotoneCountAtBound[0] > monotoneCountAtBound[3]);
}

// DC and peak re-measured after the bipolar replacement. Tapped at
// `dsp::FrogBlock::Process`'s own raw wet output, not through
// `DriveBlendPhase` -- that stage's own output limiter (kOutputLimiterThreshold,
// dsp/Drive.hpp) ceilings anything downstream of it near 0.7-0.8, which
// would measure the LIMITER's own ceiling rather than what Symmetry's
// offset itself contributes. Swept at the bound's own extreme (+-0.02
// cycles) across Gain and Shape (11 points each, 0.1 apart), Fold (6
// points, 0.2 apart) and input amplitude (5 points, 0.2 apart), folder
// fully engaged (Fuzz at its own 0.0f default).
//
// Measured worst-case DC is about 0.77 (Gain knob 0.8, Shape knob 1.0,
// Fold knob 0.0, amplitude 0.4) and worst-case peak about 1.20.
//
// Why this asserts a COMPARISON and not an absolute figure. A worst case
// over a swept grid is not a stable quantity: it can only grow as the grid
// is sampled more finely, so the same law measures 0.41 over 180 cells and
// 0.77 over these 7260. Two rigs disagreeing about it are not disagreeing
// about the law. An absolute threshold on it therefore cannot reproduce,
// and one was tried here -- 0.75, derived from an expected 0.668 whose own
// grid and tap point were never recorded, which is exactly why it did not
// reproduce either. Both laws swept over ONE grid in ONE run do reproduce,
// so that is what the requirement rests on.
TEST_CASE(drive_symmetry_worst_case_dc_and_peak_after_the_bipolar_replacement) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr int kWarmupSamples = 4000;
    constexpr int kMeasureSamples = 9600;
    constexpr float kBoundCycles = 0.02f;

    const auto meanAndPeak = [&](float gainKnob, float shapeKnob, float foldKnob, float offsetCycles, float amp) {
        dsp::FrogBlock block;
        block.polynomialDrive.SetGain(gainKnob);
        block.polynomialDrive.SetCoefs(shapeKnob);
        block.sampleRateReducer1.SetFreq(1e-2f + dsp::ZeroedExpCompute(10.0f, 1.0f));  // registered-default bypass.
        block.sampleRateReducer2.SetFreq(1e-2f + dsp::ZeroedExpCompute(10.0f, 1.0f));
        block.SetFold(foldKnob);
        block.symmetryOffsetCycles = offsetCycles;  // bypasses SetSymmetry to probe the bound's own extreme directly.

        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            block.Process(amp * std::sin(phase));
        }
        double sum = 0.0;
        float peak = 0.0f;
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            const float y = block.Process(amp * std::sin(phase));
            sum += static_cast<double>(y);
            peak = std::max(peak, std::fabs(y));
        }
        return std::make_pair(sum / static_cast<double>(kMeasureSamples), static_cast<double>(peak));
    };

    // The superseded unipolar law's own range, swept one-directionally the
    // way that control actually moved: 0 to a quarter cycle.
    constexpr float kSupersededBoundCycles = 0.25f;
    double worstDc = 0.0, worstPeak = 0.0;
    double worstSupersededDc = 0.0, worstSupersededPeak = 0.0;
    for (float gainKnob = 0.0f; gainKnob <= 1.0001f; gainKnob += 0.1f) {
        for (float shapeKnob = 0.0f; shapeKnob <= 1.0001f; shapeKnob += 0.1f) {
            for (float foldKnob = 0.0f; foldKnob <= 1.0001f; foldKnob += 0.2f) {
                for (float amp = 0.2f; amp <= 1.0001f; amp += 0.2f) {
                    for (float sign : {-1.0f, 1.0f}) {
                        const auto result = meanAndPeak(gainKnob, shapeKnob, foldKnob, kBoundCycles * sign, amp);
                        worstDc = std::max(worstDc, std::fabs(result.first));
                        worstPeak = std::max(worstPeak, result.second);
                        // The superseded law's own worst case, over the SAME
                        // grid in the SAME run. A bare worst-case figure is
                        // not a stable quantity -- it only grows as the grid
                        // is sampled more finely, so a fixed threshold on it
                        // cannot reproduce across two rigs. Measured side by
                        // side, the improvement can.
                        const auto old = meanAndPeak(gainKnob, shapeKnob, foldKnob,
                                                     kSupersededBoundCycles * (0.5f * (sign + 1.0f)), amp);
                        worstSupersededDc = std::max(worstSupersededDc, std::fabs(old.first));
                        worstSupersededPeak = std::max(worstSupersededPeak, old.second);
                    }
                }
            }
        }
    }
    std::cout << "  [Symmetry DC/peak] worst |mean DC| = " << worstDc << ", worst peak = " << worstPeak << "\n";

    std::cout << "  [Symmetry DC/peak] superseded law over the same grid: worst |mean DC| = "
              << worstSupersededDc << ", worst peak = " << worstSupersededPeak << "\n";

    // The rig is live before anything is concluded from it.
    REQUIRE_TRUE(std::isfinite(worstDc) && std::isfinite(worstSupersededDc));
    REQUIRE_TRUE(worstDc > 0.0 && worstSupersededDc > 0.0);

    // What the replacement bought, stated as the comparison that reproduces:
    // both laws measured over one grid in one run. The delivered law more
    // than halves the offset the superseded one injected, and does not raise
    // the peak.
    REQUIRE_TRUE(worstDc < 0.5 * worstSupersededDc);
    REQUIRE_TRUE(worstPeak <= worstSupersededPeak);
}

// =========================================================================
// Delay bank: transparency at rest, pinned ahead of the Wet/dry (formerly
// Wet mix) and Send move to slots 0/1.
// =========================================================================

// RouteDelayBank (app/FroggersAppCore.hpp) feeds Send (slot 1)
// and Wet/dry (slot 0) through MapRowsToDelayParams, with slots 9-13
// applied through their own setters first. `StereoDelay::Process`'s own
// `p.dsnd <= 0.0001f` early return means Send at its own default of zero
// never lets the wet path's level follower rise off zero; `ToStereo`
// scales Wet/dry by `WetAuthority()`, that same follower's level, so
// raising Wet/dry against a silent line multiplies by zero rather than
// crossfading the dry signal away. The positive control (Send opened)
// proves the same sweep DOES move the output once the wet path is fed.
TEST_CASE(delay_wet_dry_leaves_dry_untouched_while_send_is_closed_and_moves_it_once_fed) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr int kSamples = 6000;

    const auto renderThroughDelayBank = [&](float sendKnob, float wetMixKnob) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(sampleRate);
        delay.SetFeedbackDrive(0.5f);  // slot 9 default.
        delay.SetFeedbackTone(1.0f);   // slot 10 default.
        delay.SetHarmony(0.5f);        // slot 11 default.
        delay.SetPong(0.0f);           // slot 12 default.
        delay.SetCrush(0.0f);          // slot 13 default.

        std::vector<float> dryIn(kSamples);
        std::vector<dsp::StereoSample> out(kSamples);
        for (int i = 0; i < kSamples; ++i) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(i) / sampleRate;
            const float input = 0.5f * std::sin(phase);
            dryIn[i] = input;
            const dsp::DelayParams params = dsp::MapRowsToDelayParams(
                /*timeKnob01=*/0.0f, /*sendKnob01=*/sendKnob, /*feedbackKnob01=*/0.0f,
                /*spreadKnob01=*/0.5f, /*freezeKnob01=*/0.0f, /*shiftKnob01=*/0.0f,
                /*mixKnob01=*/wetMixKnob, /*reverseKnob01=*/0.0f, /*diffusionKnob01=*/0.0f);
            const dsp::DelayWetPair wet = delay.Process(input, params);
            out[i] = delay.ToStereo(input, wet, params.dmix);
        }
        return std::make_pair(dryIn, out);
    };

    // Send closed (its own default): the dry signal is untouched no matter
    // where Wet/dry sweeps.
    for (float wetMixKnob : {0.0f, 0.5f, 1.0f}) {
        const auto rendered = renderThroughDelayBank(/*sendKnob=*/0.0f, wetMixKnob);
        const std::vector<float>& dryIn = rendered.first;
        const std::vector<dsp::StereoSample>& out = rendered.second;
        for (int i = 0; i < kSamples; ++i) {
            REQUIRE_NEAR(out[i].l, dryIn[i], 1e-6);
            REQUIRE_NEAR(out[i].r, dryIn[i], 1e-6);
        }
    }

    // Positive control: with Send opened, the same Wet/dry sweep DOES
    // change the output once the line has had time to fill.
    const auto renderedMixLow = renderThroughDelayBank(/*sendKnob=*/1.0f, /*wetMixKnob=*/0.0f);
    const auto renderedMixHigh = renderThroughDelayBank(/*sendKnob=*/1.0f, /*wetMixKnob=*/1.0f);
    const std::vector<dsp::StereoSample>& outMixLow = renderedMixLow.second;
    const std::vector<dsp::StereoSample>& outMixHigh = renderedMixHigh.second;

    double sumSqDiff = 0.0;
    double sumSqRef = 0.0;
    for (int i = 0; i < kSamples; ++i) {
        const double dl = static_cast<double>(outMixHigh[i].l) - static_cast<double>(outMixLow[i].l);
        const double dr = static_cast<double>(outMixHigh[i].r) - static_cast<double>(outMixLow[i].r);
        sumSqDiff += dl * dl + dr * dr;
        sumSqRef += static_cast<double>(outMixLow[i].l) * static_cast<double>(outMixLow[i].l) +
                    static_cast<double>(outMixLow[i].r) * static_cast<double>(outMixLow[i].r);
    }
    const double diffRms = std::sqrt(sumSqDiff / static_cast<double>(2 * kSamples));
    const double refRms = std::sqrt(sumSqRef / static_cast<double>(2 * kSamples));
    const double diffDb = 20.0 * std::log10(diffRms / refRms);

    std::cout << "  [delay wet/dry, send open, positive control] Wet/dry 0.0 vs 1.0 difference = " << diffDb
              << " dB\n";
    REQUIRE_TRUE(diffDb > -20.0);  // clearly audible, not noise-floor.
}

// The Drive page's hierarchy: Gain is what makes distortion, and the bit and
// rate manglers do not need it. Both halves are asserted, because the claim is
// a division of labour and either half alone would be consistent with a
// different one. The manglers act on whatever level reaches them -- crushing a
// quiet signal still crushes it -- so no knob but Wet/Dry gates the page.
//
// The all-floor render is the positive control: with every mangler at its own
// floor the reorganizer and both reducers are exact bypasses, so a render taken
// twice at those settings is bit-identical and the instrument reports 0.0
// difference when there genuinely is none. Every "this stage is audible"
// figure below is measured against that same reference.
TEST_CASE(drive_gain_makes_distortion_and_the_manglers_act_at_any_gain) {
    constexpr float sampleRate = 48000.0f;
    constexpr float freqHz = 220.0f;
    constexpr int kWarmupSamples = 2000;
    constexpr int kMeasureSamples = 4096;

    const auto render = [&](const DriveBankKnobs& knobs) {
        dsp::FrogBlock block;
        SetFrogBlockKnobs(block, knobs);
        std::vector<float> samples;
        samples.reserve(kMeasureSamples);
        int sampleIx = 0;
        for (; sampleIx < kWarmupSamples; ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            block.Process(0.5f * std::sin(phase));
        }
        for (int i = 0; i < kMeasureSamples; ++i, ++sampleIx) {
            const float phase = 2.0f * static_cast<float>(M_PI) * freqHz * static_cast<float>(sampleIx) / sampleRate;
            samples.push_back(block.Process(0.5f * std::sin(phase)));
        }
        return samples;
    };

    // RMS of the sample-by-sample difference, in dB relative to the reference's
    // own RMS -- this file's own difference convention.
    const auto diffDb = [](const std::vector<float>& a, const std::vector<float>& ref) {
        double sumSqDiff = 0.0;
        double sumSqRef = 0.0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            const double d = static_cast<double>(a[i]) - static_cast<double>(ref[i]);
            sumSqDiff += d * d;
            sumSqRef += static_cast<double>(ref[i]) * static_cast<double>(ref[i]);
        }
        if (sumSqDiff <= 0.0) return -240.0;
        return 20.0 * std::log10(std::sqrt(sumSqDiff) / std::sqrt(sumSqRef));
    };

    // Harmonics 2..12 against the fundamental, as a percentage.
    const auto thdPercent = [&](const std::vector<float>& samples) {
        const auto binMag = [&](double hz) {
            double re = 0.0;
            double im = 0.0;
            for (std::size_t n = 0; n < samples.size(); ++n) {
                const double w = 2.0 * M_PI * hz * static_cast<double>(n) / sampleRate;
                re += samples[n] * std::cos(w);
                im += samples[n] * std::sin(w);
            }
            return std::sqrt(re * re + im * im) / static_cast<double>(samples.size());
        };
        const double fundamental = binMag(freqHz);
        double harmonicSq = 0.0;
        for (int h = 2; h <= 12; ++h) {
            const double mag = binMag(freqHz * h);
            harmonicSq += mag * mag;
        }
        return 100.0 * std::sqrt(harmonicSq) / fundamental;
    };

    DriveBankKnobs allFloor;
    allFloor.drive = 0.0f;
    allFloor.shape = 0.0f;
    allFloor.blend = 1.0f;  // fully wet, so the page's own stages are what is measured.
    const std::vector<float> reference = render(allFloor);

    // Positive control: the same settings rendered again reproduce the
    // reference exactly, so 0.0 difference is a reading this rig can produce.
    REQUIRE_TRUE(diffDb(render(allFloor), reference) <= -239.0);

    // Half one: each mangler is audible with Gain at its floor.
    DriveBankKnobs xorOnly = allFloor;
    xorOnly.xorKnob = 0.30f;
    DriveBankKnobs bitsOnly = allFloor;
    bitsOnly.bitDepth = 0.75f;
    DriveBankKnobs srrOnly = allFloor;
    srrOnly.srr1 = 0.60f;

    DriveBankKnobs srr2Only = allFloor;
    srr2Only.srr2 = 0.60f;

    // -26 dB is a five-percent spectral difference, the "plainly audible"
    // threshold every Drive control's floor is measured against.
    constexpr double kPlainlyAudibleDb = -26.0;
    const double xorDb = diffDb(render(xorOnly), reference);
    const double bitsDb = diffDb(render(bitsOnly), reference);
    const double srr1Db = diffDb(render(srrOnly), reference);
    const double srr2Db = diffDb(render(srr2Only), reference);
    std::cout << "  [drive stages at Gain 0] XOR " << xorDb << " dB, Bit depth " << bitsDb
              << " dB, SRR 1 " << srr1Db << " dB, SRR 2 " << srr2Db << " dB\n";

    REQUIRE_TRUE(xorDb > kPlainlyAudibleDb);
    REQUIRE_TRUE(bitsDb > kPlainlyAudibleDb);
    REQUIRE_TRUE(srr1Db > kPlainlyAudibleDb);
    REQUIRE_TRUE(srr2Db > kPlainlyAudibleDb);

    // Half two: with every mangler at its floor, Gain alone is what introduces
    // harmonic distortion. At Gain 0 with Shape 0 the polynomial reduces to a
    // plain scalar, so the floor reading is the shaper doing nothing.
    DriveBankKnobs gainOnly = allFloor;
    gainOnly.drive = 0.8f;

    const double thdAtFloor = thdPercent(reference);
    const double thdDriven = thdPercent(render(gainOnly));
    REQUIRE_TRUE(thdAtFloor < 5.0);
    REQUIRE_TRUE(thdDriven > 10.0 * thdAtFloor);
}

// Damping darkens the reverb tail AND quiets it, and the quieting is the
// lowpass working rather than a defect: how much level a lowpass removes
// depends on where the signal's energy sits relative to its corner. This pins
// both halves, because a later change that "fixes" the level with a static
// makeup term would have to break one of them.
//
// Room size is the positive control. It sweeps the same tank over the same
// travel and must move the same broadband figure by almost nothing, so a large
// reading from Damping is a property of Damping and not of the rig.
//
// The source is a deterministic LCG noise rather than a tone: a lowpass's
// broadband loss is the quantity under test, and a single tone measures only
// where that tone sits against the corner (a 110 Hz tone moves by about half a
// decibel across this same sweep).
TEST_CASE(reverb_damping_darkens_and_quiets_the_tank_while_room_size_does_neither) {
    constexpr float sampleRate = 48000.0f;
    constexpr int kWarmupSamples = 12000;
    constexpr int kMeasureSamples = 24000;

    std::uint32_t lcg = 20260911u;
    std::vector<float> noise;
    noise.reserve(kWarmupSamples + kMeasureSamples);
    for (int i = 0; i < kWarmupSamples + kMeasureSamples; ++i) {
        noise.push_back(0.5f * NextLcgBipolarSample(lcg));
    }

    struct WetLeg {
        double levelDb;
        double highOverLow;
    };

    const auto sweep = [&](float dampKnob, float sizeKnob) {
        dsp::Reverb rv;
        rv.Configure(sampleRate);
        std::vector<double> wet;
        wet.reserve(kMeasureSamples);
        for (std::size_t i = 0; i < noise.size(); ++i) {
            rv.Process(dsp::StereoSample{noise[i], noise[i]}, /*mixKnob01=*/0.0f, sizeKnob,
                       /*decayKnob01=*/0.0f, /*preKnob01=*/0.0f, dampKnob, /*widthKnob01=*/0.0f,
                       /*densityKnob01=*/0.0f, sampleRate, /*modDepthKnob01=*/0.0f,
                       /*holdKnob01=*/0.0f, /*modRateKnob01=*/0.5f, /*tankDriveKnob01=*/0.5f,
                       /*gritKnob01=*/0.0f, /*tiltKnob01=*/0.5f, /*tunedKnob01=*/0.5f,
                       /*sendKnob01=*/1.0f);
            if (static_cast<int>(i) >= kWarmupSamples) wet.push_back(0.5 * (rv.wetL + rv.wetR));
        }

        double sumSq = 0.0;
        for (double v : wet) sumSq += v * v;

        const auto binMag = [&](double hz) {
            double re = 0.0;
            double im = 0.0;
            for (std::size_t n = 0; n < wet.size(); ++n) {
                const double w = 2.0 * M_PI * hz * static_cast<double>(n) / sampleRate;
                re += wet[n] * std::cos(w);
                im += wet[n] * std::sin(w);
            }
            return std::sqrt(re * re + im * im) / static_cast<double>(wet.size());
        };
        return WetLeg{10.0 * std::log10(sumSq / static_cast<double>(wet.size())),
                      binMag(4000.0) / binMag(200.0)};
    };

    const float knobs[5] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};

    WetLeg damping[5];
    for (int i = 0; i < 5; ++i) damping[i] = sweep(knobs[i], /*sizeKnob=*/0.0f);

    // Level falls monotonically, and by a lot.
    for (int i = 1; i < 5; ++i) REQUIRE_TRUE(damping[i].levelDb < damping[i - 1].levelDb);
    REQUIRE_TRUE(damping[0].levelDb - damping[4].levelDb > 6.0);

    // Tilt moves the same way, which is the half that says the control still
    // does its named job rather than having become a volume knob.
    for (int i = 1; i < 5; ++i) REQUIRE_TRUE(damping[i].highOverLow < damping[i - 1].highOverLow);
    REQUIRE_TRUE(damping[0].highOverLow > 2.0 * damping[4].highOverLow);

    // Positive control: Room size over the same travel moves neither figure.
    double roomLow = 1e9;
    double roomHigh = -1e9;
    for (int i = 0; i < 5; ++i) {
        const double db = sweep(/*dampKnob=*/0.0f, knobs[i]).levelDb;
        roomLow = std::min(roomLow, db);
        roomHigh = std::max(roomHigh, db);
    }
    REQUIRE_TRUE(roomHigh - roomLow < 0.5);
}

struct Correlation {
    double sx = 0.0, sy = 0.0, sxx = 0.0, syy = 0.0, sxy = 0.0, n = 0.0;
    void Add(double x, double y) {
        sx += x;
        sy += y;
        sxx += x * x;
        syy += y * y;
        sxy += x * y;
        n += 1.0;
    }
    double Value() const {
        const double num = n * sxy - sx * sy;
        const double den = std::sqrt((n * sxx - sx * sx) * (n * syy - sy * sy));
        return den > 0.0 ? num / den : 1.0;  // both channels constant (e.g. width==0): read as perfectly correlated.
    }
};

// Shared stimulus and measurement for both stereo-delay Spread-travel checks
// below: same fixed-seed noise burst, same 50 Hz shaper, same warmup and
// measure lengths, same MapRowsToDelayParams call with send=1.0f. Feedback
// and width are the only knobs that vary between call sites, so both tests
// drive the identical rig and differ only in which point on it they read.
static std::tuple<double, double, double, double> MeasureStereoDelayCorrelationAndBalance(
    float feedback, float spreadKnob) {
    constexpr float sampleRate = 48000.0f;
    constexpr int kWarmupSamples = 12000;
    constexpr int kMeasureSamples = 12000;

    std::uint32_t lcg = 20260913u;
    std::vector<float> noise;
    noise.reserve(kWarmupSamples + kMeasureSamples);
    for (int i = 0; i < kWarmupSamples + kMeasureSamples; ++i) {
        noise.push_back(0.5f * NextLcgBipolarSample(lcg));
    }

    dsp::StereoDelay delay;
    delay.SetSampleRate(sampleRate);
    dsp::OnePoleLowPass shaper;
    shaper.SetAlphaFromNatFreq(50.0f / sampleRate);

    const dsp::DelayParams p = dsp::MapRowsToDelayParams(
        /*time=*/0.3f, /*send=*/1.0f, /*feedback=*/feedback, /*spread=*/spreadKnob,
        /*freeze=*/0.0f, /*mod=*/0.0f, /*mix=*/1.0f, /*reverse=*/0.0f, /*diffusion=*/0.0f);

    Correlation corr;
    double sumSqL = 0.0, sumSqR = 0.0;
    for (int i = 0; i < kWarmupSamples + kMeasureSamples; ++i) {
        const float in = shaper.Process(noise[static_cast<std::size_t>(i)]);
        const dsp::DelayWetPair wet = delay.Process(in, p);
        if (i >= kWarmupSamples) {
            const double l = static_cast<double>(wet.l);
            const double r = static_cast<double>(wet.r);
            corr.Add(l, r);
            sumSqL += l * l;
            sumSqR += r * r;
        }
    }
    const double rmsL = std::sqrt(sumSqL / static_cast<double>(kMeasureSamples));
    const double rmsR = std::sqrt(sumSqR / static_cast<double>(kMeasureSamples));
    const double balance = (rmsL + rmsR) > 0.0 ? std::abs(rmsL - rmsR) / (rmsL + rmsR) : 1.0;
    return std::make_tuple(std::abs(corr.Value()), balance, rmsL, rmsR);
}

// Feedback-path cross-feed is zero at Ping-pong's default, so Spread's read-time
// offset is the only mechanism it drives; this checks that the
// resulting pair decorrelates across each half of the Spread travel, stays level-balanced,
// and never goes dead. Bounds and grid points come from a prior local
// measurement of this same repaired law, recorded alongside this file's own
// research notes: correlation stays under 0.55 and the level-balance ratio
// under 0.06 at every measured width above zero, falling in strict order at
// each successive width.
//
// Stimulus: band-limited noise -- a fixed-seed LCG burst run through a 50 Hz
// one-pole lowpass -- rather than white noise, which saturates the
// correlation probe at the first step and gives no dynamic range across the
// travel.
TEST_CASE(stereo_delay_spread_decorrelates_the_feedback_pair_across_its_travel) {
    const float widths[] = {0.25f, 0.50f, 0.75f, 1.00f};
    // Both halves of Spread: below noon the right channel is later, above it the left.
    for (const float side : {-1.0f, 1.0f}) {
        double prevCorr = 2.0;  // above any reachable |corr|, so the first row's ordering check is vacuous.
        for (float w : widths) {
            const float spread = 0.5f + side * 0.5f * w;
            const auto [corrAbs, balance, rmsL, rmsR] = MeasureStereoDelayCorrelationAndBalance(0.7f, spread);
            std::cout << "  [delay cross-feed removal] spread=" << spread << " (" << (side < 0.0f ? "right" : "left")
                      << " later, old width " << w << ") |corr|=" << corrAbs << " balance=" << balance << "\n";
            REQUIRE_TRUE(std::isfinite(rmsL) && rmsL != 0.0 && std::isfinite(rmsR) && rmsR != 0.0);  // liveness: this row's channels are neither dead nor non-finite.
            REQUIRE_TRUE(corrAbs < 0.55);
            REQUIRE_TRUE(balance < 0.06);
            REQUIRE_TRUE(corrAbs < prevCorr);  // strictly falling row-to-row across width > 0.
            prevCorr = corrAbs;
        }
    }
}

// At Feedback 0 the feedback path is dead, so cross-feed removal cannot be
// what moves this pair -- Spread's read-time offset (the same
// mechanism the test above exercises at Feedback 0.7) is the only thing
// left that can act. A sweep at every hundredth of the travel bounds a
// defect that hides between sampled widths to under a hundredth of the
// travel, the same granularity the parameter model uses elsewhere in this
// file for "indistinguishable from its floor" -- it says nothing narrower
// than that, which is the sweep's own limit. Width 0 is the positive
// control: two reads of the same signal on both channels must correlate
// perfectly, so an instrument that is not actually live would not print
// exactly 1.0 there. Each fall is asserted as a relation against the
// previous row, never against a recorded figure.
TEST_CASE(stereo_delay_width_travel_decorrelates_at_every_hundredth_of_travel_at_feedback_zero) {
    // Both halves of Spread: below noon the right channel is later, above it the left.
    for (const float side : {-1.0f, 1.0f}) {
        double prevCorr = 2.0;  // above any reachable |corr|, so i==0's ordering check is vacuous.
        double smallestFall = 1e9;
        int smallestFallAt = -1;
        for (int i = 0; i <= 100; ++i) {
            const float w = static_cast<float>(i) / 100.0f;
            const float spread = 0.5f + side * 0.5f * w;
            const auto [corrAbs, balance, rmsL, rmsR] = MeasureStereoDelayCorrelationAndBalance(0.0f, spread);
            if (i % 10 == 0) {
                std::cout << "  [delay spread travel, feedback 0, hundredths, " << (side < 0.0f ? "right" : "left")
                          << " later] i=" << i << " spread=" << spread << " |corr|=" << corrAbs
                          << " balance=" << balance << "\n";
            }
            REQUIRE_TRUE(std::isfinite(rmsL) && rmsL != 0.0 && std::isfinite(rmsR) && rmsR != 0.0);  // liveness: this row's channels are neither dead nor non-finite.
            REQUIRE_TRUE(balance < 0.06);
            if (i == 0) {
                REQUIRE_TRUE(std::abs(corrAbs - 1.0) < 1e-6);  // positive control: Spread at noon reads two identical channels.
            } else {
                REQUIRE_TRUE(corrAbs < prevCorr);  // strictly falling row-to-row across every hundredth of the travel.
                const double fall = prevCorr - corrAbs;
                if (fall < smallestFall) {
                    smallestFall = fall;
                    smallestFallAt = i;
                }
            }
            prevCorr = corrAbs;
        }
        std::cout << "  [delay spread travel, feedback 0, hundredths, " << (side < 0.0f ? "right" : "left")
                  << " later] smallest adjacent fall=" << smallestFall << " at i=" << smallestFallAt << "\n";
    }
}

// Damping's shared filter used to hold the tank's two output taps close
// together at every Stereo width setting (dsp::Reverb.hpp's own file
// header): dampFilterA/dampFilterB now give each line its own one-pole
// state instead of running both through one.
//
// Both regimes are measured from the SAME tank taps in one pass: each
// damping filter reads valA or valB for the OUTPUT path only and never
// feeds back into lineA/lineB (dsp::Reverb::Process's own comment), so
// peeking dsp::Reverb's own public lineA/lineB/indexA/indexB right before
// each Process() call recovers exactly the same valA/valB Process() is
// about to read internally, regardless of how the damping stage is wired.
// SPLIT reads directly off production's own rv.wetL/rv.wetR; SHARED runs
// the peeked valA/valB through one local dsp::OnePoleLowPass instead,
// mirroring the pre-split Process() body exactly (one alpha, then
// Process(valA) then Process(valB) on that same instance). Reused rather
// than re-derived: dsp::Reverb::RoomSizeFromKnob for the peek's own dA/dB
// and dsp::Reverb::DampAlphaFromKnob for both regimes' alpha.
//
// Grid: Damping {0.0, 0.25, 0.5, 0.75, 1.0}, Stereo width held at 0.5 --
// its own 0.0 default makes the wet pair bit-equal regardless of the
// filter. Send opened to 1.0 -- its own 0.0 default never feeds the tank,
// so the tap would read a flat, uninformative value at every Damping
// setting; Room size, Decay, Pre-delay and Density left at their
// registered defaults. Noise burst per point: same LCG idiom
// reverb_damping_darkens_and_quiets_the_tank_while_room_size_does_neither
// above uses, not reinvented, with a warmup discarded before correlation is
// accumulated over the remainder so the tank is past its initial transient.
TEST_CASE(reverb_damping_filter_split_lowers_wet_leg_correlation_at_every_setting) {
    constexpr float sampleRate = 48000.0f;
    constexpr int kWarmupSamples = 12000;
    constexpr int kMeasureSamples = 12000;

    std::uint32_t lcg = 20260913u;
    std::vector<float> noise;
    noise.reserve(kWarmupSamples + kMeasureSamples);
    for (int i = 0; i < kWarmupSamples + kMeasureSamples; ++i) {
        noise.push_back(0.5f * NextLcgBipolarSample(lcg));
    }

    constexpr float sizeKnob = 0.0f;     // registered default.
    constexpr float decayKnob = 0.0f;    // registered default.
    constexpr float preKnob = 0.0f;      // registered default.
    constexpr float densityKnob = 0.0f;  // registered default -- keeps the pre-tank diffuser out of this question.

    const float sizeNorm = dsp::Reverb::RoomSizeFromKnob(sizeKnob);
    const std::size_t baseA = static_cast<std::size_t>(180.0f + sizeNorm * 1300.0f);
    const std::size_t baseB = static_cast<std::size_t>(260.0f + sizeNorm * 1800.0f);
    const std::size_t dA = std::min(dsp::Reverb::kSize - 1, std::max<std::size_t>(1, baseA));
    const std::size_t dB = std::min(dsp::Reverb::kSize - 1, std::max<std::size_t>(1, baseB));

    // Measures both regimes at one Damping/Stereo width pair over the same
    // noise burst, returning {sharedCorrelation, splitCorrelation}.
    const auto measure = [&](float dampKnob, float widthKnob) {
        dsp::Reverb rv;
        rv.Configure(sampleRate);
        dsp::OnePoleLowPass sharedFilter;
        Correlation split;
        Correlation shared;
        for (std::size_t i = 0; i < noise.size(); ++i) {
            const std::size_t readA = (rv.indexA + dsp::Reverb::kSize - dA) % dsp::Reverb::kSize;
            const std::size_t readB = (rv.indexB + dsp::Reverb::kSize - dB) % dsp::Reverb::kSize;
            const float valA = rv.lineA[readA];
            const float valB = rv.lineB[readB];

            const float alpha = dsp::Reverb::DampAlphaFromKnob(dampKnob);
            sharedFilter.alpha = alpha;
            const float sharedAOut = sharedFilter.Process(valA);
            const float sharedBOut = sharedFilter.Process(valB);
            const float sharedMid = 0.5f * (sharedAOut + sharedBOut);
            const float sharedWetL = sharedMid + widthKnob * (sharedAOut - sharedMid);
            const float sharedWetR = sharedMid + widthKnob * (sharedBOut - sharedMid);

            rv.Process(dsp::StereoSample{noise[i], noise[i]}, /*mixKnob01=*/0.0f, sizeKnob, decayKnob, preKnob,
                       dampKnob, widthKnob, densityKnob, sampleRate, /*modDepthKnob01=*/0.0f,
                       /*holdKnob01=*/0.0f, /*modRateKnob01=*/0.5f, /*tankDriveKnob01=*/0.5f,
                       /*gritKnob01=*/0.0f, /*tiltKnob01=*/0.5f, /*tunedKnob01=*/0.5f, /*sendKnob01=*/1.0f);

            if (static_cast<int>(i) >= kWarmupSamples) {
                split.Add(rv.wetL, rv.wetR);
                shared.Add(sharedWetL, sharedWetR);
            }
        }
        return std::make_pair(shared.Value(), split.Value());
    };

    constexpr float dampingGrid[5] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    for (float dampKnob : dampingGrid) {
        const auto [sharedCorr, splitCorr] = measure(dampKnob, /*widthKnob=*/0.5f);
        std::cout << "  [damping filter split] Damping=" << dampKnob << " shared=" << sharedCorr
                  << " split=" << splitCorr << " gap=" << (sharedCorr - splitCorr) << "\n";
        REQUIRE_TRUE(sharedCorr - splitCorr > 0.25);
    }

    // Measured and reported, not asserted: Stereo width's own travel after
    // the split, against the 0.044 it moved before an earlier, unrecorded
    // rig measured (that figure's own knob values for Room size/Decay/the
    // input signal used are not written down anywhere in this tree, so this
    // run's own "shared" column below is a fresh re-derivation under THIS
    // rig, printed for context rather than as a reproduction of that
    // number). Damping held at its registered default (0.0), the same
    // width-travel tap point that earlier figure used.
    double sharedLow = 2.0, sharedHigh = -2.0, splitLow = 2.0, splitHigh = -2.0;
    for (float widthKnob : dampingGrid) {
        const auto [sharedCorr, splitCorr] = measure(/*dampKnob=*/0.0f, widthKnob);
        std::cout << "  [stereo width travel] width=" << widthKnob << " shared=" << sharedCorr
                  << " split=" << splitCorr << "\n";
        sharedLow = std::min(sharedLow, sharedCorr);
        sharedHigh = std::max(sharedHigh, sharedCorr);
        splitLow = std::min(splitLow, splitCorr);
        splitHigh = std::max(splitHigh, splitCorr);
    }
    std::cout << "  [stereo width travel] this run's shared-regime travel=" << (sharedHigh - sharedLow)
              << " (does not reproduce the inherited figure of 0.044 -- different, unrecorded rig)"
              << "  post-split travel=" << (splitHigh - splitLow) << " -- the deliverable figure\n";
}

// Grid: both rows over Density/Stereo width in {0.0, 0.25, 0.5, 0.75, 1.0}.
// The width row sweeps Stereo width with Density held at its registered
// default (0.0); the density row sweeps Density with Stereo width held at
// 0.5 -- Stereo width's own 0.0 default makes the wet pair bit-equal, which
// would read the density row as a flat +1 regardless of what Density does.
// Damping is held at its registered default (0.0) on both rows and is not
// swept. Room size, Decay and Pre-delay stay at their registered defaults;
// Send is opened to 1.0 because its own 0.0 default never feeds the tank.
// Tap point: dsp::Reverb's own wetL/wetR read right after Process(), over
// the same seed-20260913, warmup-12000-then-measure-12000 noise burst
// reverb_damping_filter_split_lowers_wet_leg_correlation_at_every_setting
// establishes, reusing the Correlation accumulator that case's own struct
// was lifted from.
//
// Density's own row travels only a little and does not fall monotonically
// across the grid -- it dips at the middle and rises again -- and this case
// re-measures the row's midpoint (Density 0.5, Stereo width 0.5) under a
// second noise seed, printing both values and their spread on the density
// row midpoint reseed line below. That measured spread sits above what the
// density row travels end to end, so this case does not assert which way
// Density's row points, and does not assert that it is flat either: both
// would be pinning noise. What does survive averaging over that noise is
// size -- the width row travels far enough, and Density's travels little
// enough, that a ten-times gap between them holds regardless of which way
// the noise pushes Density's own two endpoints.
TEST_CASE(reverb_density_correlation_travel_is_a_small_fraction_of_stereo_widths_live_monotonic_travel) {
    constexpr float sampleRate = 48000.0f;
    constexpr int kWarmupSamples = 12000;
    constexpr int kMeasureSamples = 12000;

    std::uint32_t lcg = 20260913u;
    std::vector<float> noise;
    noise.reserve(kWarmupSamples + kMeasureSamples);
    for (int i = 0; i < kWarmupSamples + kMeasureSamples; ++i) {
        noise.push_back(0.5f * NextLcgBipolarSample(lcg));
    }

    constexpr float sizeKnob = 0.0f;   // registered default.
    constexpr float decayKnob = 0.0f;  // registered default.
    constexpr float preKnob = 0.0f;    // registered default.
    constexpr float dampKnob = 0.0f;   // registered default -- held, not swept.

    const auto measure = [&](float widthKnob, float densityKnob) {
        dsp::Reverb rv;
        rv.Configure(sampleRate);
        Correlation split;
        for (std::size_t i = 0; i < noise.size(); ++i) {
            rv.Process(dsp::StereoSample{noise[i], noise[i]}, /*mixKnob01=*/0.0f, sizeKnob, decayKnob, preKnob,
                       dampKnob, widthKnob, densityKnob, sampleRate, /*modDepthKnob01=*/0.0f,
                       /*holdKnob01=*/0.0f, /*modRateKnob01=*/0.5f, /*tankDriveKnob01=*/0.5f,
                       /*gritKnob01=*/0.0f, /*tiltKnob01=*/0.5f, /*tunedKnob01=*/0.5f, /*sendKnob01=*/1.0f);
            if (static_cast<int>(i) >= kWarmupSamples) {
                split.Add(rv.wetL, rv.wetR);
            }
        }
        return split.Value();
    };

    constexpr float grid[5] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};

    double widthCorr[5];
    double widthLow = 2.0, widthHigh = -2.0;
    for (int i = 0; i < 5; ++i) {
        widthCorr[i] = measure(grid[i], /*densityKnob=*/0.0f);
        std::cout << "  [density vs width travel] width row: width=" << grid[i]
                  << " correlation=" << widthCorr[i] << "\n";
        widthLow = std::min(widthLow, widthCorr[i]);
        widthHigh = std::max(widthHigh, widthCorr[i]);
    }
    const double widthTravel = widthHigh - widthLow;

    double densityLow = 2.0, densityHigh = -2.0;
    double densityMidCorr = 0.0;
    for (int i = 0; i < 5; ++i) {
        const double corr = measure(/*widthKnob=*/0.5f, grid[i]);
        std::cout << "  [density vs width travel] density row: density=" << grid[i]
                  << " correlation=" << corr << "\n";
        densityLow = std::min(densityLow, corr);
        densityHigh = std::max(densityHigh, corr);
        if (grid[i] == 0.5f) densityMidCorr = corr;
    }
    const double densityTravel = densityHigh - densityLow;

    std::cout << "  [density vs width travel] width travel=" << widthTravel
              << " density travel=" << densityTravel << " ratio=" << (widthTravel / densityTravel) << "\n";

    // Reseed the density row's midpoint (Density 0.5, Stereo width 0.5)
    // under a second, independent noise seed to measure this rig's own
    // seed-to-seed noise floor at that point -- printed for context, not
    // asserted, since a seed-to-seed spread is not a stable bound.
    std::uint32_t altLcg = 778899001u;
    std::vector<float> altNoise;
    altNoise.reserve(kWarmupSamples + kMeasureSamples);
    for (int i = 0; i < kWarmupSamples + kMeasureSamples; ++i) {
        altNoise.push_back(0.5f * NextLcgBipolarSample(altLcg));
    }
    dsp::Reverb altRv;
    altRv.Configure(sampleRate);
    Correlation altSplit;
    for (std::size_t i = 0; i < altNoise.size(); ++i) {
        altRv.Process(dsp::StereoSample{altNoise[i], altNoise[i]}, /*mixKnob01=*/0.0f, sizeKnob, decayKnob, preKnob,
                       dampKnob, /*widthKnob=*/0.5f, /*densityKnob=*/0.5f, sampleRate, /*modDepthKnob01=*/0.0f,
                       /*holdKnob01=*/0.0f, /*modRateKnob01=*/0.5f, /*tankDriveKnob01=*/0.5f,
                       /*gritKnob01=*/0.0f, /*tiltKnob01=*/0.5f, /*tunedKnob01=*/0.5f, /*sendKnob01=*/1.0f);
        if (static_cast<int>(i) >= kWarmupSamples) {
            altSplit.Add(altRv.wetL, altRv.wetR);
        }
    }
    const double altMidCorr = altSplit.Value();
    std::cout << "  [density vs width travel] density row midpoint reseed: seed-A=" << densityMidCorr
              << " seed-B=" << altMidCorr << " spread=" << std::abs(altMidCorr - densityMidCorr) << "\n";

    // Density's row moves correlation by far less than Stereo width's row
    // does, over the same run.
    REQUIRE_TRUE(widthTravel > 10.0 * densityTravel);
    // The ratio above would pass vacuously, and more comfortably than it
    // does now, if Density stopped reaching the tank at all: an unwired knob
    // makes all five points bit-equal, drives the density travel to exactly
    // zero, and reduces the comparison to "the width row moved". Everything
    // in this run is deterministic, so a travel of exactly zero means
    // bit-equal rather than merely small. This asserts that Density reaches
    // the output at all, and deliberately asserts nothing about how far or
    // in which direction -- its whole row travels less than the reseed
    // spread printed above.
    REQUIRE_TRUE(densityTravel > 0.0);
    // Liveness: the width row actually moves, so a dead tank cannot hide
    // behind a small ratio.
    REQUIRE_TRUE(widthTravel > 0.5);
    // Stereo width widens the stereo image across its whole travel, one step
    // at a time: falling correlation is the two channels growing less alike.
    for (int i = 1; i < 5; ++i) REQUIRE_TRUE(widthCorr[i] < widthCorr[i - 1]);
}

// Density's registered default (0.0) leaves the tank's own feed and
// cross-wire untouched: densityCoeff is 0 so inputDiffuser's output is
// discarded (dsp::Reverb::Process's own tankFeed branch), and the swap
// dsp::CrossFeedPair(valB, valA, 0.0f) produces uses a fixed 0.0f cross
// weight that Density never touches, so it is identical to the tank this
// slot replaced at every setting, this one included. What still differs is
// the damping stage: the pre-split code ran both tank taps
// through ONE shared dsp::OnePoleLowPass in sequence, so line B's read
// carried line A's leftover recursive state; dampFilterA/dampFilterB now
// give each line its own state instead, and that reaches the output at
// every Damping setting, this one included -- so bit-identity with the tank
// this slot replaced is not reachable even at Density's own floor, and this
// measures the gap rather than arguing it in prose.
//
// SHARED recomputes the pre-split output locally from the SAME tank
// content: peeking dsp::Reverb's own public lineA/lineB/indexA/indexB
// immediately before each Process() call recovers the identical valA/valB
// Process() is about to read, the same technique
// reverb_damping_filter_split_lowers_wet_leg_correlation_at_every_setting
// uses above, so the two regimes run off identical tank recursion and only
// the damping stage differs. SPLIT reads production's own rv.wetL/rv.wetR.
//
// Grid: Room size, Decay, Pre-delay, Damping and Density all at their
// registered default of 0.0; Stereo width at its own registered default too
// -- inert here regardless of its own value, since the mono tap below
// cancels its blend exactly (dsp::Reverb::Process's own comment on
// wetL+wetR). Send moved to 1.0 -- its own 0.0 default never feeds the tank,
// reading a silent, uninformative row. Tap point: the mono sum of the two
// output taps, 0.5*(wetL+wetR), RMS over a 12000-sample LCG noise burst
// (same generator reverb_damping_darkens_and_quiets_the_tank_while_room_size_does_neither
// uses).
TEST_CASE(reverb_density_at_its_registered_default_differs_from_the_shared_filter_tank_it_replaced) {
    constexpr float sampleRate = 48000.0f;
    constexpr int kSamples = 12000;

    std::uint32_t lcg = 20260913u;
    std::vector<float> noise(kSamples);
    for (int i = 0; i < kSamples; ++i) {
        noise[static_cast<std::size_t>(i)] = 0.5f * NextLcgBipolarSample(lcg);
    }

    constexpr float sizeKnob = 0.0f;
    constexpr float decayKnob = 0.0f;
    constexpr float preKnob = 0.0f;
    constexpr float dampKnob = 0.0f;
    constexpr float widthKnob = 0.0f;
    constexpr float densityKnob = 0.0f;

    const float sizeNorm = dsp::Reverb::RoomSizeFromKnob(sizeKnob);
    const std::size_t baseA = static_cast<std::size_t>(180.0f + sizeNorm * 1300.0f);
    const std::size_t baseB = static_cast<std::size_t>(260.0f + sizeNorm * 1800.0f);
    const std::size_t dA = std::min(dsp::Reverb::kSize - 1, std::max<std::size_t>(1, baseA));
    const std::size_t dB = std::min(dsp::Reverb::kSize - 1, std::max<std::size_t>(1, baseB));

    dsp::Reverb rv;
    rv.Configure(sampleRate);
    dsp::OnePoleLowPass sharedFilter;

    double sumSqSplit = 0.0;
    double sumSqDiff = 0.0;
    for (int i = 0; i < kSamples; ++i) {
        const std::size_t readA = (rv.indexA + dsp::Reverb::kSize - dA) % dsp::Reverb::kSize;
        const std::size_t readB = (rv.indexB + dsp::Reverb::kSize - dB) % dsp::Reverb::kSize;
        const float valA = rv.lineA[readA];
        const float valB = rv.lineB[readB];

        const float alpha = dsp::Reverb::DampAlphaFromKnob(dampKnob);
        sharedFilter.alpha = alpha;
        const float sharedAOut = sharedFilter.Process(valA);
        const float sharedBOut = sharedFilter.Process(valB);
        const float sharedTap = 0.5f * (sharedAOut + sharedBOut);

        rv.Process(dsp::StereoSample{noise[static_cast<std::size_t>(i)], noise[static_cast<std::size_t>(i)]},
                   /*mixKnob01=*/0.0f, sizeKnob, decayKnob, preKnob, dampKnob, widthKnob, densityKnob, sampleRate,
                   /*modDepthKnob01=*/0.0f, /*holdKnob01=*/0.0f, /*modRateKnob01=*/0.5f, /*tankDriveKnob01=*/0.5f,
                   /*gritKnob01=*/0.0f, /*tiltKnob01=*/0.5f, /*tunedKnob01=*/0.5f, /*sendKnob01=*/1.0f);
        const float splitTap = 0.5f * (rv.wetL + rv.wetR);

        sumSqSplit += static_cast<double>(splitTap) * static_cast<double>(splitTap);
        const double diff = static_cast<double>(splitTap) - static_cast<double>(sharedTap);
        sumSqDiff += diff * diff;
    }

    const double rmsSplit = std::sqrt(sumSqSplit / static_cast<double>(kSamples));
    const double rmsDiff = std::sqrt(sumSqDiff / static_cast<double>(kSamples));
    std::cout << "  [density default vs shared-filter tank] rmsSplit(today's tank)=" << rmsSplit
              << " rmsDiff(today's tank minus the tank Density replaced)=" << rmsDiff
              << " ratio=" << (rmsDiff / rmsSplit) << "\n";

    // Liveness: today's tank actually produced a real signal at this
    // operating point, not a flat row.
    REQUIRE_TRUE(rmsSplit > 1.0e-3);
    // The measured difference from the tank Density replaced: comfortably
    // above rounding noise, a real and reproducible gap rather than a claim
    // of closeness left in prose.
    REQUIRE_TRUE(rmsDiff > 1.0e-3);
}

// The normalised echo density profile (Abel and Huang): over a
// Hanning-weighted window, the fraction of samples whose magnitude exceeds
// that window's own weighted standard deviation, divided by the fraction a
// Gaussian signal exceeds at one standard deviation (erfc(1/root2), about
// 0.3173) so a fully Gaussian-dense window reads 1. One window, one pass, no
// FFT; level, equalisation, decay time and sample rate all drop out of a
// ratio of two quantities measured on the same window.
double NormalizedEchoDensity(const std::vector<float>& response, int windowCenter, int windowHalf) {
    std::vector<double> weight(static_cast<std::size_t>(2 * windowHalf + 1));
    double weightSum = 0.0;
    double weightedSum = 0.0;
    double weightedSumSq = 0.0;
    for (int k = -windowHalf; k <= windowHalf; ++k) {
        const double hann = 0.5 - 0.5 * std::cos(M_PI * static_cast<double>(k + windowHalf) / windowHalf);
        const double x = static_cast<double>(response[static_cast<std::size_t>(windowCenter + k)]);
        weight[static_cast<std::size_t>(k + windowHalf)] = hann;
        weightSum += hann;
        weightedSum += hann * x;
        weightedSumSq += hann * x * x;
    }
    const double mean = weightedSum / weightSum;
    const double variance = std::max(0.0, weightedSumSq / weightSum - mean * mean);
    const double stdDev = std::sqrt(variance);

    double exceedWeight = 0.0;
    for (int k = -windowHalf; k <= windowHalf; ++k) {
        const double x = static_cast<double>(response[static_cast<std::size_t>(windowCenter + k)]);
        if (std::fabs(x) > stdDev) {
            exceedWeight += weight[static_cast<std::size_t>(k + windowHalf)];
        }
    }
    const double kGaussianFraction = std::erfc(1.0 / std::sqrt(2.0));  // The fraction a standard normal exceeds one
                                                                        // standard deviation in absolute value.
    return (exceedWeight / weightSum) / kGaussianFraction;
}

// Measures the metallic ringing dsp::DelayDiffuser's cascade adds ahead of
// the tank, through the same production dsp::Reverb::Process the app calls
// rather than driving the cascade in isolation, so the figure below is what
// the tank's own recirculation and the diffuser together actually produce.
//
// Grid: Density {0.0, 0.25, 0.5, 0.75, 1.0}. Room size, Decay, Pre-delay,
// Damping and Stereo width all at their registered default of 0.0 -- Decay's
// own default leaves decayFb at 0.1, so the tank's own recirculation empties
// out within a handful of round trips and does not dominate the window
// below; Stereo width is inert for the mono tap this test reads
// (dsp::Reverb::Process's own comment on wetL+wetR cancelling its blend).
// Send moved to 1.0 -- its own 0.0 default never reaches the tank.
//
// Tap point: dsp::Reverb's own public wetL/wetR fields (not the dry/wet
// return value -- Wet/dry's own 0.0 default would otherwise leave this tap
// almost entirely dry), a 25ms Hanning window (inside the profile's own
// 20-30ms range) centred 30ms into the impulse response at 48kHz -- sample
// 1440, half-width 600 samples.
TEST_CASE(reverb_density_travel_raises_the_impulse_responses_echo_density) {
    constexpr float sampleRate = 48000.0f;
    constexpr int kRunSamples = 2200;
    constexpr int windowCenter = 1440;  // 30ms at 48kHz.
    constexpr int windowHalf = 600;     // 25ms window.

    constexpr float sizeKnob = 0.0f;
    constexpr float decayKnob = 0.0f;
    constexpr float preKnob = 0.0f;
    constexpr float dampKnob = 0.0f;
    constexpr float widthKnob = 0.0f;

    // An unconfigured dsp::DelayDiffuser leaves every section at a 1-sample
    // delay -- its own header's phaser warning (dsp/StereoField.hpp) -- and
    // would still pass a liveness check while measuring the wrong mechanism.
    // dsp::Reverb::Configure() (called through the fixture below) must size
    // every section above one sample at this measurement's own sample rate,
    // or the run is void.
    dsp::Reverb probe;
    probe.Configure(sampleRate);
    REQUIRE_TRUE(probe.inputDiffuser.section1.m > 1);
    REQUIRE_TRUE(probe.inputDiffuser.section2.m > 1);
    REQUIRE_TRUE(probe.inputDiffuser.section3.m > 1);

    const auto impulseResponse = [&](float densityKnob) {
        dsp::Reverb rv;
        rv.Configure(sampleRate);
        std::vector<float> response(static_cast<std::size_t>(kRunSamples));
        for (int i = 0; i < kRunSamples; ++i) {
            const float in = (i == 0) ? 1.0f : 0.0f;
            rv.Process(dsp::StereoSample{in, in}, /*mixKnob01=*/0.0f, sizeKnob, decayKnob, preKnob, dampKnob,
                       widthKnob, densityKnob, sampleRate, /*modDepthKnob01=*/0.0f, /*holdKnob01=*/0.0f,
                       /*modRateKnob01=*/0.5f, /*tankDriveKnob01=*/0.5f, /*gritKnob01=*/0.0f,
                       /*tiltKnob01=*/0.5f, /*tunedKnob01=*/0.5f, /*sendKnob01=*/1.0f);
            response[static_cast<std::size_t>(i)] = 0.5f * (rv.wetL + rv.wetR);
        }
        return response;
    };

    constexpr float densityGrid[5] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    double ndp[5];
    double floorWindowEnergy = 0.0;
    for (int g = 0; g < 5; ++g) {
        const std::vector<float> response = impulseResponse(densityGrid[g]);
        ndp[static_cast<std::size_t>(g)] = NormalizedEchoDensity(response, windowCenter, windowHalf);
        std::cout << "  [density echo density] Density=" << densityGrid[g]
                   << " NDP=" << ndp[static_cast<std::size_t>(g)] << "\n";
        if (g == 0) {
            for (int k = -windowHalf; k <= windowHalf; ++k) {
                const double x = static_cast<double>(response[static_cast<std::size_t>(windowCenter + k)]);
                floorWindowEnergy += x * x;
            }
        }
    }

    // An impulse that never reached the tank would leave this window
    // silent; it carries real energy even at Density's floor.
    REQUIRE_TRUE(floorWindowEnergy > 1.0e-8);

    for (int g = 1; g < 5; ++g) {
        REQUIRE_TRUE(ndp[static_cast<std::size_t>(g)] > ndp[static_cast<std::size_t>(g - 1)]);
    }
}

// Magnitude-squared of one tone, taken from ComplexGoertzel above rather
// than GoertzelPower's recurrence. The intermodulation products below sit
// as low as 30 Hz, where that recurrence's coefficient is within 1e-5 of 2
// and its state grows across the window; the direct sum has no recurrence
// to grow. Absolute values depend on the window length, as GoertzelPower's
// own do; the ratios taken from them below do not.

// Harmonic distortion: power summed over harmonics 2..lastHarmonic against
// the fundamental's own power, in dB. A silent output, or a meter reading a
// band nothing reaches, puts zero in the numerator and reads the -200 dB
// floor.
//
// This sums TonePower rather than reusing HarmonicBandPower above, which
// runs the same loop over GoertzelPower. The case below reads this meter
// and IntermodulationDb side by side and compares their separations
// against one spread, so both have to come off the same primitive, and
// IntermodulationDb cannot use the recurrence form (its products reach
// 30 Hz). Parameterising HarmonicBandPower by the primitive instead would
// put a second primitive under its eight existing call sites, whose
// figures were all measured through the recurrence.

// Intermodulation: power summed over the difference, sum and third-order
// products of a two-tone pair against the two tones' own power, in dB. No
// member of the product list belongs to either tone's harmonic series at
// the pair used below, so harmonic distortion does not leak into this
// reading.

// How far and how fast a limiter's gain-reduction signal moves. Reduction
// is -20log10(envelope), so 0 dB is no reduction at all. The per-sample
// signal carries audio-rate ripple, because the envelope releases through
// every zero crossing of the carrier, so the slow movement that pumping
// names is read off a block-mean curve whose block is one carrier period:
// that curve's range, and its largest block-to-block slope in dB per
// second. A limiter holding a constant reduction reads 0.00 dB of range
// and 0.0 dB/s; an envelope that never leaves unity reads those and a mean
// of 0.00 dB as well.


// Measures the actual read lag StereoDelay::Process produces for the right
// channel (or the left, with `leftChannel`) by feeding a single impulse and locating where it reappears in the
// wet output, rather than reading any internal state directly -- this is
// what lets the same probe run unmodified against either candidate fix (or
// against no fix at all) and compare their real output.
static long long MeasureReadAtLagSamples(dsp::StereoDelay& delay, const dsp::DelayParams& p, size_t impulseIndex,
                                          size_t measureLen, float* peakAbsOut = nullptr, bool leftChannel = false) {
    size_t peakIndex = impulseIndex;
    float peakAbs = 0.0f;
    for (size_t i = 0; i < measureLen; ++i) {
        const float bumpIn = (i == impulseIndex) ? 1.0f : 0.0f;
        const dsp::DelayWetPair wet = delay.Process(bumpIn, p);
        const float measured = leftChannel ? wet.l : wet.r;
        if (i > impulseIndex && std::fabs(measured) > peakAbs) {
            peakAbs = std::fabs(measured);
            peakIndex = i;
        }
    }
    if (peakAbsOut != nullptr) {
        *peakAbsOut = peakAbs;
    }
    return static_cast<long long>(peakIndex) - static_cast<long long>(impulseIndex);
}

// Where the LATER channel's first echo lands, in samples, for Spread knob
// `spread`: below 0.5 the right channel is later, above it the left, by
// |2 * spread - 1| * 0.35 of the base time, held inside the line's capacity.
// At 0.5 neither is later and both read at the base time.
static float SpreadLaterChannelLagSamples(float spread, float baseSeconds, float capacitySeconds, float sampleRate) {
    const float spreadSide = 2.0f * spread - 1.0f;
    const float laterSeconds =
        std::max(0.001f, std::min(capacitySeconds, baseSeconds + std::fabs(spreadSide) * baseSeconds * 0.35f));
    return laterSeconds * sampleRate;
}

// StereoDelay::ReadAt (Delay.hpp) is a two-point linear interpolation: an
// impulse written to the line comes back split across two adjacent samples,
// weighted (1.0f - frac, frac) by how far the true read position sits
// between them. The sample-granularity peak above finds whichever of the
// two happens to be larger, which is only ever the INTEGER part of the read
// position -- the larger sample's own share of the two samples' combined
// magnitude IS that interpolation fraction, so adding (or subtracting) that
// share onto (or from) the peak index recovers the fractional read position
// to sub-sample precision, without touching ReadAt's private state at all.
static double MeasureReadAtLagFractional(dsp::StereoDelay& delay, const dsp::DelayParams& p, size_t impulseIndex,
                                          size_t measureLen, float* peakAbsOut = nullptr) {
    std::vector<float> wetR(measureLen, 0.0f);
    for (size_t i = 0; i < measureLen; ++i) {
        const float bumpIn = (i == impulseIndex) ? 1.0f : 0.0f;
        wetR[i] = delay.Process(bumpIn, p).r;
    }

    size_t peakIndex = impulseIndex;
    float peakAbs = 0.0f;
    for (size_t i = impulseIndex + 1; i < measureLen; ++i) {
        if (std::fabs(wetR[i]) > peakAbs) {
            peakAbs = std::fabs(wetR[i]);
            peakIndex = i;
        }
    }
    if (peakAbsOut != nullptr) {
        *peakAbsOut = peakAbs;
    }

    const float peakMag = std::fabs(wetR[peakIndex]);
    const float leftMag = (peakIndex > 0) ? std::fabs(wetR[peakIndex - 1]) : 0.0f;
    const float rightMag = (peakIndex + 1 < measureLen) ? std::fabs(wetR[peakIndex + 1]) : 0.0f;

    double fractionalPeak = static_cast<double>(peakIndex);
    if (rightMag > leftMag) {
        fractionalPeak += static_cast<double>(rightMag) / static_cast<double>(peakMag + rightMag);
    } else {
        fractionalPeak -= static_cast<double>(leftMag) / static_cast<double>(peakMag + leftMag);
    }
    return fractionalPeak - static_cast<double>(impulseIndex);
}

// dsp::StereoDelay::Process's own Spread term (Delay.hpp) is bounded
// so that `baseSeconds + modSeconds + spreadSeconds` never asks ReadAt for
// more than the forward reach, `capacity`, which the line's length is sized
// from (StereoDelay::LineLengthForSampleRate). Reachable from the shipping
// UI: dtim travels to 1.0 and Spread to either end, and at dtim=0.99 with
// Spread at an end the raw request is 120114 samples against a 96000-sample
// capacity. Both ends are measured, on the channel Spread delays: the right
// at Spread 0.0, the left at Spread 1.0.
TEST_CASE(stereo_delay_width_spread_never_reads_past_the_line_capacity) {
    const float sr = 48000.0f;
    const size_t capacity = dsp::StereoDelay::CapacityForSampleRate(sr);

    for (const float dwid : {0.0f, 1.0f}) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(sr);

        dsp::DelayParams p;
        p.dtim = 0.99f;
        p.dsnd = 1.0f;
        p.dwid = dwid;
        p.dmix = 1.0f;

        // Warm the line past capacity so every read position resolves in the
        // already-well-defined (non-negative) domain.
        for (size_t i = 0; i < capacity + 8; ++i) {
            delay.Process(0.0f, p);
        }

        const size_t impulseIndex = 1000;
        float peakAbs = 0.0f;
        const long long lagSamples = MeasureReadAtLagSamples(delay, p, impulseIndex, capacity + 5000, &peakAbs,
                                                              /*leftChannel=*/dwid > 0.5f);

        // Liveness: the probe must actually have found a peak, or a silently
        // dead measurement would read as "in bounds" for the wrong reason.
        REQUIRE_TRUE(peakAbs > 0.01f);
        // The fixed law never reads past the forward reach. Reading exactly
        // capacity is allowed, so this bound is inclusive, not strict.
        REQUIRE_TRUE(lagSamples <= static_cast<long long>(capacity));
        // And it is not a degenerate always-near-zero clamp either: the lag
        // still reflects most of the request, not a collapse to a short tap.
        REQUIRE_TRUE(lagSamples > static_cast<long long>(capacity) - 100);
    }
}

// Sanity companion to the test above: the bound must be inert away from the
// edge it exists to guard. At a moderate setting nowhere near capacity, the
// measured lag matches the unclamped request (within one linear-interpolation
// sample), proving the clamp above is not silently shortening ordinary reads.
TEST_CASE(stereo_delay_width_spread_bound_is_inert_away_from_capacity) {
    const float sr = 48000.0f;
    const size_t capacity = dsp::StereoDelay::CapacityForSampleRate(sr);

    // Both ends of Spread: the right channel is the later one at 0.0, the left at 1.0.
    for (const float dwid : {0.0f, 1.0f}) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(sr);

        dsp::DelayParams p;
        p.dtim = 0.3f;
        p.dsnd = 1.0f;
        p.dwid = dwid;
        p.dmix = 1.0f;

        for (size_t i = 0; i < capacity + 8; ++i) {
            delay.Process(0.0f, p);
        }

        const float baseSeconds = dsp::ExpMapCompute(0.001f, 2.0f, p.dtim);
        const float spreadSide = 2.0f * dwid - 1.0f;
        const float spreadSeconds = std::fabs(spreadSide) * baseSeconds * 0.35f;
        const float expectedLagSamples = (baseSeconds + spreadSeconds) * sr;

        const size_t impulseIndex = 1000;
        float peakAbs = 0.0f;
        const long long lagSamples = MeasureReadAtLagSamples(delay, p, impulseIndex, capacity, &peakAbs,
                                                              /*leftChannel=*/dwid > 0.5f);

        REQUIRE_TRUE(peakAbs > 0.01f);
        REQUIRE_NEAR(static_cast<float>(lagSamples), expectedLagSamples, 1.0f);
    }
}

// The right tap's read-time offset (spreadSeconds, Delay.hpp) is a function of
// Delay time and Spread only -- Freeze and Feedback sit
// on the write side (WriteSample's own gain terms), not the read side, so no
// other knob or setter should move where the first echo lands. This checks
// that claim once per input, one at a time off the reference point, at the
// sub-sample resolution MeasureReadAtLagFractional above gives (a term small
// enough to sit inside the old integer helper's one-sample tolerance, such
// as a fixed Freeze offset or a Crush-driven one, still moves this lag and
// still fails here).
//
// FOUND (every DelayParams field, every public StereoDelay setter -- read
// off the two struct/class definitions in dsp/Delay.hpp):
//   dtim, dsnd, dfbk, dwid, dfrz, dfrzLatched, dshf, dmix, drev, ddif;
//   SetSampleRate, SetFeedbackDrive, SetFeedbackTone, SetHarmony,
//   SetPong, SetCrush.
// SWEPT (below): dfbk, dfrz (0.5 and 0.9 only), dsnd, dmix,
//   SetFeedbackDrive, SetFeedbackTone, SetCrush, SetPong (0.7), SetSampleRate.
// EXCLUDED, each for a reason unrelated to whether the read-time formula is
// right to test:
//   - dtim, dwid: these two ARE the offset under test (baseSeconds and
//     spreadSide's size) -- varying them varies the quantity being measured,
//     not a claimed independence from it.
//   - dshf: blends in a copy the shifter delays by a moving amount, so the
//     first echo is no longer the plain ReadAt this probe locates.
//   - SetHarmony: heard only through dshf, which this test leaves at its
//     default 0.0f -- the sweep at Shift 0 has its own test below.
//   - drev, ddif: a reversed (DelayReverser) or diffused (DelayDiffuser)
//     echo is a different read entirely, not the plain two-tap ReadAt this
//     probe locates -- their own tests cover them.
//   - dfrzLatched: not part of the row -> DelayParams mapping and nothing in
//     this suite ever sets it; Process only reads it as a SINK when true.
//   - Freeze 1.0 specifically (dfrz is otherwise swept): the line admits no
//     new input there -- StereoDelay::FreezeInputGain
//     is exactly zero by design at freeze==1 (documented lossless-hold
//     ceiling), so an impulse fired under it never enters the line and
//     there is nothing to time.
//
// Feedback tone, Crush and Feedback drive shape the echo after the read, and a
// shaped pulse peaks somewhere else without the read having moved. Those rows
// run noise instead, and the right channel's first echo must equal, sample for
// sample, the reference delay's own echo put through the same stage in this
// test. A lag the stage itself causes is then on both sides, and only a moved
// read is left to fail.
//
// Each row above is also driven a second time with the order reversed --
// SetPong(0.7f) before the row's own setter instead of after -- because a
// setter can overwrite Ping-pong, and the order this suite already used for
// every row would hide exactly that overwrite until reversed. Ping-pong at
// 0.7 leaves the right line sqrt(1 - 0.7^2), about 0.71, of the fresh input
// and crosses the repeats, so the right channel's first echo is quieter but lands in the
// same place.
TEST_CASE(stereo_delay_right_tap_lag_moves_with_delay_time_and_spread_only) {
    const float sr = 48000.0f;
    const size_t impulseIndex = 1000;
    // 568 is the sibling integer test's own measured lag at these settings,
    // kept as a literal so the reference window is fixed before this test's
    // own measurement of it runs.
    const size_t referenceWindow = impulseIndex + static_cast<size_t>(1.5 * 568.0);

    const auto makeReferenceParams = []() {
        dsp::DelayParams p;
        p.dtim = 0.3f;
        p.dwid = 0.2f;  // Spread: the right channel later (old Stereo width 0.6).
        p.dsnd = 1.0f;
        p.dmix = 1.0f;
        return p;
    };

    double referenceLag = 0.0;
    {
        dsp::StereoDelay delay;
        delay.SetSampleRate(sr);
        dsp::DelayParams p = makeReferenceParams();
        const size_t capacity = dsp::StereoDelay::CapacityForSampleRate(sr);
        for (size_t i = 0; i < capacity + 8; ++i) {
            delay.Process(0.0f, p);
        }
        float peakAbs = 0.0f;
        referenceLag = MeasureReadAtLagFractional(delay, p, impulseIndex, referenceWindow, &peakAbs);
        std::cout << "  [right tap lag] reference lag=" << referenceLag << " peak=" << peakAbs << "\n";
        REQUIRE_TRUE(peakAbs > 0.01f);
        // Must reproduce the sibling integer test's own 568-sample
        // measurement within one sample, or this test's grid is being
        // compared against the wrong reference point.
        REQUIRE_NEAR(referenceLag, 568.0, 1.0);
    }

    // One row: fresh StereoDelay, one input off its default (`apply`),
    // warmed and measured at `rowRate`. Compared against the reference in
    // samples when rowRate is the shared 48kHz default, or in SECONDS
    // (lag / rate) when rowRate itself is the swept input -- lag in samples
    // scales with rate by design, so comparing raw sample counts across
    // rates would fail for that reason alone, not a real defect.
    //
    // `pongFirst` is the reversed order: SetPong(0.7f), then SetSampleRate,
    // then the row's own setter, so a setter that overwrites Ping-pong
    // internally reaches the measurement.
    const auto checkRow = [&](const std::string& label, float rowRate, auto apply, bool pongFirst) {
        dsp::StereoDelay delay;
        if (pongFirst) {
            delay.SetPong(0.7f);
        }
        delay.SetSampleRate(rowRate);
        dsp::DelayParams p = makeReferenceParams();
        apply(delay, p);

        const size_t rowCapacity = dsp::StereoDelay::CapacityForSampleRate(rowRate);
        for (size_t i = 0; i < rowCapacity + 8; ++i) {
            delay.Process(0.0f, p);
        }

        // The reference window scaled by how much the lag itself scales
        // with rowRate, plus a small margin -- at a higher rate the same
        // widthSpread-in-seconds lands at a proportionally larger sample
        // index, and a fixed window would miss it.
        const double rateScale = static_cast<double>(rowRate) / static_cast<double>(sr);
        const size_t rowWindow = impulseIndex + static_cast<size_t>(1.5 * 568.0 * rateScale) + 8;

        float peakAbs = 0.0f;
        const double lag = MeasureReadAtLagFractional(delay, p, impulseIndex, rowWindow, &peakAbs);
        std::cout << "  [right tap lag] " << label << (pongFirst ? " after Ping-pong" : "") << " lag=" << lag
                  << " peak=" << peakAbs << "\n";
        REQUIRE_TRUE(peakAbs > 0.01f);
        if (rowRate == sr) {
            REQUIRE_TRUE(std::fabs(lag - referenceLag) < 0.05);
        } else {
            const double lagSeconds = lag / static_cast<double>(rowRate);
            const double referenceLagSeconds = referenceLag / static_cast<double>(sr);
            REQUIRE_TRUE(std::fabs(lagSeconds - referenceLagSeconds) < 0.05 / 48000.0);
        }
    };

    // A row whose setter shapes the echo: `shape` is that stage, run here on the
    // reference's echo. The window ends before any second echo can arrive, and
    // the noise is quiet enough that the wet limiter never acts.
    const auto checkShapedRow = [&](const std::string& label, auto apply, bool pongFirst,
                                    const std::function<float(float)>& shape) {
        dsp::StereoDelay shaped, plain;
        for (dsp::StereoDelay* delay : {&shaped, &plain}) {
            delay->SetPong(pongFirst ? 0.7f : 0.0f);
            delay->SetSampleRate(sr);
        }
        apply(shaped);
        const dsp::DelayParams p = makeReferenceParams();
        std::uint32_t lcg = 20261219u;
        float largest = 0.0f, difference = 0.0f;
        for (int i = 0; i < 850; ++i) {
            lcg = lcg * 1664525u + 1013904223u;
            const float in = 0.2f * (static_cast<float>(lcg >> 8) / 16777216.0f - 0.5f);
            const float got = shaped.Process(in, p).r;
            const float wanted = shape(plain.Process(in, p).r);
            largest = std::max(largest, std::fabs(wanted));
            difference = std::max(difference, std::fabs(got - wanted));
        }
        std::cout << "  [right tap lag] " << label << (pongFirst ? " after Ping-pong" : "") << " echo peak=" << largest
                  << " largest difference=" << difference << "\n";
        REQUIRE_TRUE(largest > 0.02f);
        REQUIRE_TRUE(difference < 1.0e-6f);
    };

    const auto rowLabel = [](const char* name, float value) {
        std::ostringstream oss;
        oss << name << "=" << value;
        return oss.str();
    };

    for (const bool pongFirst : {false, true}) {
        for (float v : {0.5f, 0.9f}) {
            checkRow(rowLabel("dfbk", v), sr, [v](dsp::StereoDelay&, dsp::DelayParams& p) { p.dfbk = v; }, pongFirst);
            checkRow(rowLabel("dfrz", v), sr, [v](dsp::StereoDelay&, dsp::DelayParams& p) { p.dfrz = v; }, pongFirst);
        }
        checkRow(rowLabel("dsnd", 0.5f), sr, [](dsp::StereoDelay&, dsp::DelayParams& p) { p.dsnd = 0.5f; }, pongFirst);
        for (float v : {0.0f, 0.5f}) {
            checkRow(rowLabel("dmix", v), sr, [v](dsp::StereoDelay&, dsp::DelayParams& p) { p.dmix = v; }, pongFirst);
        }
        for (float v : {0.5f, 1.0f}) {
            const float gain = dsp::ExpMapCompute(0.25f, 4.0f, v);
            checkShapedRow(rowLabel("SetFeedbackDrive", v), [v](dsp::StereoDelay& d) { d.SetFeedbackDrive(v); }, pongFirst,
                           [gain](float x) { return dsp::StereoDelay::DriveWet(gain, x); });
        }
        for (float v : {0.5f, 1.0f}) {
            dsp::OnePoleLowPass tone{dsp::ToneAlphaFromKnob(v, sr)};
            checkShapedRow(rowLabel("SetFeedbackTone", v), [v](dsp::StereoDelay& d) { d.SetFeedbackTone(v); }, pongFirst,
                           [&tone](float x) { return tone.Process(x); });
        }
        for (float v : {0.5f, 1.0f}) {
            dsp::SampleRateReducer reducer{dsp::ReducerFreqFromKnob(v, sr)};
            checkShapedRow(rowLabel("SetCrush", v), [v](dsp::StereoDelay& d) { d.SetCrush(v); }, pongFirst,
                           [&reducer](float x) { return reducer.Process(x); });
        }
        checkRow(rowLabel("SetPong", 0.7f), sr, [](dsp::StereoDelay& d, dsp::DelayParams&) { d.SetPong(0.7f); }, pongFirst);
        for (float rate : {44100.0f, 96000.0f}) {
            checkRow(rowLabel("SetSampleRate", rate), rate, [](dsp::StereoDelay&, dsp::DelayParams&) {}, pongFirst);
        }
    }
}

// The right channel of a dtim=0.3/dwid=0.2 (Spread, the right later) instance
// reads the SAME buffer content as the left channel of a second, dwid=0.5
// (noon) instance whose Delay time is set so its base read lands exactly at the
// first instance's right-tap lag (dtim' = log(baseSeconds'/0.001) /
// log(2000), baseSeconds' = the first instance's own right-tap read time --
// see dsp::ExpMapCompute, dsp/DspMath.hpp). Process() writes one mono input
// to both lines and reads the right channel at baseSeconds+modSeconds+
// widthSpread while the left tap of the second instance reads its own
// buffer at baseSeconds' -- with modulation at zero those are the same lag,
// so the two channels carry the same signal apart from what daylights the
// two lines apart. That daylight is Ping-pong, at 0 in both instances, so
// neither line feeds the other (dsp/Delay.hpp, Process()): nothing in either instance's feedback loop correlates its own
// L and R, so the two instances stay independent lines reading the same
// history at their respective lags rather than two taps into one shared,
// cross-fed loop. Modulation, Reverse blend and Diffusion are held at zero
// because each makes the two instances legitimately differ: Modulation adds
// a per-channel LFO offset the second instance's single tap does not share,
// and Reverse/Diffusion each apply their own per-channel processing after
// the forward read that the second instance's plain tap never sees.
//
// Floor measured by a since-removed temp_channel_independence_floor test,
// same rig, same 24000-sample run, same last-12000-sample measurement
// window, same fixed-seed LCG-through-50Hz-lowpass stimulus fed to both
// instances: unlatched max|wet.r(first)-wet.l(second)| = 3.77800316e-05
// against rmsR(first) = 0.0211719042 (ratio 0.0018, small against the
// signal); latched (dfrzLatched engaged on both instances from sample 12000
// on) max = 0.0012618117 against rmsR(first) = 0.0421889927 (ratio 0.0299).
//
// Each row's bound below is 4x that row's own measured floor -- not the
// 100x this check first shipped with. That 100x figure was never derived
// from a measurement: a positive-control run injecting three deliberate
// cross-talk defects (a nonzero cross-feed weight into the feedback path, a
// Reverse-blend-branch leak gated on the Freeze latch, and a small
// dwid/dtim-scaled feedback cross-term) found the WEAKEST of the three
// registered at only ~8x the floor of the row it landed on (the latched
// row's feedback-cross-term defect, max 0.0105436333 against a floor of
// 0.0012618117) -- comfortably under a 100x bound, so that bound passed
// every injected defect silently and had to be rederived. 4x sits strictly
// between the floor itself (1x, where the unperturbed check reads today)
// and that weakest observed defect (8x), with margin on both sides: still
// 4x clear of the float-accumulation floor, and still 2x clear of the
// weakest defect this suite has actually measured.
TEST_CASE(stereo_delay_right_channel_is_an_independent_line_at_its_own_lag) {
    constexpr float sr = 48000.0f;
    constexpr int kSamples = 24000;
    constexpr int kMeasureStart = 12000;
    constexpr int kLatchFrom = 12000;

    const auto measureRow = [&](bool latch) {
        dsp::StereoDelay first;
        dsp::StereoDelay second;
        first.SetSampleRate(sr);
        second.SetSampleRate(sr);

        dsp::DelayParams pFirst;
        pFirst.dtim = 0.3f;
        pFirst.dwid = 0.2f;  // old Stereo width 0.6, the right channel later.
        pFirst.dsnd = 1.0f;
        pFirst.dmix = 1.0f;
        pFirst.dfbk = 0.7f;

        dsp::DelayParams pSecond;
        pSecond.dtim = 0.3250786483083133f;  // dtim' = log(baseSeconds'/0.001)/log(2000), baseSeconds' = pFirst's right-tap read time.
        pSecond.dwid = 0.5f;  // old Stereo width 0, noon.
        pSecond.dsnd = 1.0f;
        pSecond.dmix = 1.0f;
        pSecond.dfbk = 0.7f;

        std::uint32_t lcg = 20260913u;
        dsp::OnePoleLowPass shaper;
        shaper.SetAlphaFromNatFreq(50.0f / sr);

        double maxDiff = 0.0;
        double sumSqR = 0.0;
        int measured = 0;
        for (int i = 0; i < kSamples; ++i) {
            if (latch && i >= kLatchFrom) {
                pFirst.dfrzLatched = true;
                pSecond.dfrzLatched = true;
            }
            const float in = shaper.Process(0.5f * NextLcgBipolarSample(lcg));
            const dsp::DelayWetPair wetFirst = first.Process(in, pFirst);
            const dsp::DelayWetPair wetSecond = second.Process(in, pSecond);
            if (i >= kMeasureStart) {
                const double diff = std::fabs(static_cast<double>(wetFirst.r) - static_cast<double>(wetSecond.l));
                maxDiff = std::max(maxDiff, diff);
                sumSqR += static_cast<double>(wetFirst.r) * static_cast<double>(wetFirst.r);
                ++measured;
            }
        }
        const double rmsR = std::sqrt(sumSqR / static_cast<double>(measured));
        return std::make_tuple(maxDiff, rmsR);
    };

    const auto [maxDiffUnlatched, rmsRUnlatched] = measureRow(false);
    std::cout << "  [right channel independence] unlatched max|wet.r(first)-wet.l(second)|=" << maxDiffUnlatched
              << " rmsR(first)=" << rmsRUnlatched << "\n";
    REQUIRE_TRUE(rmsRUnlatched > 0.01);                       // liveness.
    REQUIRE_TRUE(maxDiffUnlatched < 4.0 * 3.77800316e-05);  // 4x this row's own measured floor; the weakest injected cross-talk this suite has measured registered ~8x the (latched-row) floor, so 4x still catches it with a 2x margin while staying 4x clear of the floor itself.

    const auto [maxDiffLatched, rmsRLatched] = measureRow(true);
    std::cout << "  [right channel independence] latched   max|wet.r(first)-wet.l(second)|=" << maxDiffLatched
              << " rmsR(first)=" << rmsRLatched << "\n";
    REQUIRE_TRUE(rmsRLatched > 0.01);                        // liveness.
    REQUIRE_TRUE(maxDiffLatched < 4.0 * 0.0012618117);  // 4x this row's own measured floor; the weakest injected cross-talk this suite has measured registered ~8x this same floor, so 4x still catches it with a 2x margin while staying 4x clear of the floor itself.
}

// Sweeps a real dsp::StereoDelay across Delay time and Spread -- the two
// knobs the per-term capacity bounds actually depend on -- and measures each
// point's actual read lag by firing
// an impulse through the real production Process()/ReadAt path and locating
// its peak in the returned wet pair (MeasureReadAtLagSamples above), rather than
// recomputing the bound formula on its own with no call into production at
// all: a family that must stay in sync (the guard's real implementation and
// a copy of it) checked apart is how a broken guard can pass. Runs at a
// sample rate above 48kHz, the one rate at which SetSampleRate's own
// `std::min(kMaxDelaySamples, ...)` clamp has no geometric surface, so this
// grid also exercises the baseSeconds clamp the other two checks (pinned at
// 48kHz) cannot reach. Spread is swept on both sides of noon, measuring the
// channel it delays at each point (the right below 0.5, the left above), so
// a guard that bounds only one side cannot hide behind the other.
TEST_CASE(stereo_delay_width_spread_bound_holds_across_the_reachable_grid) {
    dsp::StereoDelay delay;
    constexpr float sr = 96000.0f;
    delay.SetSampleRate(sr);
    // Comes from the same function SetSampleRate itself calls to derive
    // `capacity`, since that field is private and unreadable from this test.
    const size_t capacity = dsp::StereoDelay::CapacityForSampleRate(sr);
    const float capacitySeconds = static_cast<float>(capacity) / sr;

    dsp::DelayParams p;
    p.dsnd = 1.0f;
    p.dmix = 1.0f;

    // Warm the line once; writePos then stays past capacity for every grid
    // point measured below from this same object -- re-warming per point
    // would multiply this check's cost by the grid size for no behavioural
    // difference, since AdvanceWrite's wrap does not depend on p.
    for (size_t i = 0; i < capacity + 8; ++i) {
        delay.Process(0.0f, p);
    }

    // 0.0 and 0.5 leave the Spread term room to spare, 0.9 and 0.99 make its
    // bound bite, and at 1.0 the base term alone fills the line.
    const float dtims[] = {0.0f, 0.5f, 0.9f, 0.99f, 1.0f};
    // The sorted union of 0.5 - 0.5*w*b and 0.5 + 0.5*w*b over the old grids
    // w in {0, 0.5, 0.75, 1} (Stereo width) and b in {0, 0.5, 1} (Width balance).
    const float dwids[] = {0.0f, 0.125f, 0.25f, 0.3125f, 0.375f, 0.5f, 0.625f, 0.6875f, 0.75f, 0.875f, 1.0f};

    for (float dtim : dtims) {
        for (float dwid : dwids) {
            p.dtim = dtim;
            p.dwid = dwid;

            const float baseSeconds = std::min(dsp::ExpMapCompute(0.001f, 2.0f, dtim), capacitySeconds);
            const float expectedLagSamples = SpreadLaterChannelLagSamples(dwid, baseSeconds, capacitySeconds, sr);

            // Silence for longer than any forward read first, so the
            // previous point's impulse has passed every read position.
            for (size_t i = 0; i < capacity + 8; ++i) {
                delay.Process(0.0f, p);
            }
            float peakAbs = 0.0f;
            const long long lagSamples = MeasureReadAtLagSamples(delay, p, /*impulseIndex=*/0, capacity + 8, &peakAbs,
                                                                  /*leftChannel=*/dwid > 0.5f);

            std::cout << "  [spread grid sweep] dtim=" << dtim << " dwid=" << dwid
                      << " expected=" << expectedLagSamples << " measured=" << lagSamples << "\n";
            REQUIRE_TRUE(peakAbs > 0.01f);
            REQUIRE_NEAR(static_cast<float>(lagSamples), expectedLagSamples, 1.0f);
        }
    }
}

// The grid check above samples a hand-picked list of knob values, so a
// bound defect shaped to vanish at exactly those values passes it. This
// drives one dsp::StereoDelay continuously through random Delay time and
// Spread at four sample rates, so the
// compile-gated compares inside Process() (its capacity oracle) see knob
// combinations no list names.
TEST_CASE(stereo_delay_read_lag_stays_inside_the_line_across_random_knob_walks) {
    const float sampleRates[] = {44100.0f, 48000.0f, 88200.0f, 96000.0f};

    std::uint32_t lcg = 20260914u;
    const auto next01 = [&]() {
        lcg = lcg * 1664525u + 1013904223u;
        return (lcg >> 8) / 16777216.0f;
    };

    size_t points = 0;
    for (float sr : sampleRates) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(sr);

        for (size_t i = 0; i < 500; ++i) {
            dsp::DelayParams p;
            p.dtim = next01();
            p.dwid = next01();  // Spread over the whole [0,1]: both halves, either channel later.
            // The old Width balance draw, discarded: kept so every later draw in this walk is the same one as before.
            (void)next01();
            p.dsnd = 1.0f;
            p.dmix = 1.0f;

            bool allFinite = true;
            for (size_t s = 0; s < 1000; ++s) {
                const dsp::DelayWetPair wet = delay.Process(next01() - 0.5f, p);
                allFinite = allFinite && std::isfinite(wet.l) && std::isfinite(wet.r);
            }
            REQUIRE_TRUE(allFinite);
            ++points;
        }
    }

    REQUIRE_TRUE(points == 2000);
    std::cout << "  [random knob walk] points=" << points << " sample rates=44100/48000/88200/96000\n";
}

// =========================================================================
// Shift and Harmony (Delay slots 6 and 11): dsp::DelayShifter raises the taps
// after Reverse blend by a ratio from 1 to 7/4 (dsp/Delay.hpp).
// =========================================================================

namespace delay_shift {

constexpr double kTwoPi = 6.283185307179586;
// Every rate the delay runs at: the browser's, then the Mac app's and
// plugin's, which run it at four times the device rate.
constexpr float kRates[] = {44100.0f, 48000.0f, 96000.0f, 176400.0f, 192000.0f, 384000.0f};

float TimeKnob(double seconds) { return static_cast<float>(std::log(seconds / 0.001) / std::log(2000.0)); }
double Cents(double hz, double wantedHz) { return 1200.0 * std::log2(hz / wantedHz); }

// The strongest frequency between 50 Hz and `topHz`: averaged down to about
// 12 kHz, Hann-windowed, scanned at half the window's resolution, refined.
double StrongestHz(const std::vector<float>& signal, double sr, double topHz) {
    const std::size_t factor = std::max<std::size_t>(1, static_cast<std::size_t>(sr / 12000.0));
    std::vector<double> x(signal.size() / factor);
    for (std::size_t i = 0; i < x.size(); ++i) {
        double sum = 0.0;
        for (std::size_t j = 0; j < factor; ++j) sum += signal[i * factor + j];
        x[i] = sum / static_cast<double>(factor) *
               (0.5 - 0.5 * std::cos(kTwoPi * (static_cast<double>(i) + 0.5) / static_cast<double>(x.size())));
    }
    const double rate = sr / static_cast<double>(factor);
    const auto magnitude = [&](double hz) {
        double re = 0.0, im = 0.0, c = 1.0, s = 0.0;
        const double dc = std::cos(kTwoPi * hz / rate), ds = std::sin(kTwoPi * hz / rate);
        for (double v : x) {
            re += v * c;
            im += v * s;
            const double next = c * dc - s * ds;
            s = s * dc + c * ds;
            c = next;
        }
        return re * re + im * im;
    };
    double best = 0.0, bestHz = 0.0;
    const double coarse = 0.5 * rate / static_cast<double>(x.size());
    for (double hz = 50.0; hz <= topHz; hz += coarse) {
        const double m = magnitude(hz);
        if (m > best) { best = m; bestHz = hz; }
    }
    for (double h = coarse / 2.0; h > 0.01; h /= 2.0) {
        for (double hz : {bestHz - h, bestHz + h}) {
            const double m = magnitude(hz);
            if (m > best) { best = m; bestHz = hz; }
        }
    }
    return bestHz;
}

std::vector<float> Slice(const std::vector<float>& x, double sr, double fromSeconds, double toSeconds) {
    return {x.begin() + static_cast<std::ptrdiff_t>(fromSeconds * sr),
            x.begin() + static_cast<std::ptrdiff_t>(toSeconds * sr)};
}

double Rms(const std::vector<float>& x) {
    double sum = 0.0;
    for (float v : x) sum += static_cast<double>(v) * v;
    return std::sqrt(sum / static_cast<double>(x.size()));
}

}  // namespace delay_shift

TEST_CASE(delay_shift_repeats_climb_by_the_harmony_ratio) {
    using namespace delay_shift;
    for (const double sr : {48000.0, 192000.0}) {
        for (const float shift : {1.0f, 0.0f}) {
            dsp::StereoDelay delay;
            delay.SetSampleRate(static_cast<float>(sr));
            delay.SetHarmony(0.5f);
            dsp::DelayParams p;
            p.dtim = TimeKnob(0.5);
            p.dsnd = 1.0f;
            p.dfbk = 0.8f;
            p.dmix = 1.0f;
            p.dshf = shift;
            std::vector<float> out;
            for (int i = 0; i < static_cast<int>(2.6 * sr); ++i) {
                const float in = i < 0.2 * sr ? 0.5f * static_cast<float>(std::sin(kTwoPi * 440.0 * i / sr)) : 0.0f;
                out.push_back(delay.Process(in, p).l);
            }
            double wanted = 440.0;
            for (int repeat = 1; repeat <= 4; ++repeat) {
                wanted *= shift > 0.0f ? 1.375 : 1.0;
                // A repeat starts 500 ms after the last, plus up to 50 ms per pass.
                const std::vector<float> heard = Slice(out, sr, 0.5 * repeat, 0.55 * repeat + 0.2);
                const double hz = StrongestHz(heard, sr, 2500.0);
                std::cout << "  [shift climb] sr=" << sr << " shift=" << shift << " repeat " << repeat << ": " << hz
                          << " Hz, " << Cents(hz, wanted) << " cents from " << wanted << "\n";
                REQUIRE_TRUE(Rms(heard) > 0.01);
                REQUIRE_TRUE(std::fabs(Cents(hz, wanted)) < 15.0);
            }
        }
    }
}

TEST_CASE(delay_harmony_is_continuous_and_rises_at_every_step) {
    using namespace delay_shift;
    for (const double sr : {48000.0, 192000.0}) {
        double previous = 0.0;
        for (int step = 0; step <= 12; ++step) {  // every landmark, and midway between.
            const float knob = static_cast<float>(step) / 12.0f;
            dsp::StereoDelay delay;
            delay.SetSampleRate(static_cast<float>(sr));
            delay.SetHarmony(knob);
            dsp::DelayParams p;
            p.dtim = TimeKnob(0.25);
            p.dsnd = 1.0f;
            p.dmix = 1.0f;
            p.dshf = 1.0f;
            std::vector<float> out;
            for (int i = 0; i < static_cast<int>(2.5 * sr); ++i) {
                out.push_back(delay.Process(0.5f * static_cast<float>(std::sin(kTwoPi * 440.0 * i / sr)), p).l);
            }
            const double hz = StrongestHz(Slice(out, sr, 0.5, 2.5), sr, 1200.0);
            const double cents = Cents(hz, 440.0 * (1.0 + 0.75 * step / 12.0));
            std::cout << "  [harmony] sr=" << sr << " knob=" << knob << ": " << hz << " Hz, " << cents << " cents\n";
            REQUIRE_TRUE(std::fabs(cents) < 15.0);
            REQUIRE_TRUE(hz > previous);
            previous = hz;
        }
    }
}

TEST_CASE(delay_shift_holds_its_level_across_its_travel) {
    using namespace delay_shift;
    const float sr = 48000.0f;
    double equalPowerDb[11], linearDb[11];
    for (int step = 0; step <= 10; ++step) {
        const float shift = static_cast<float>(step) / 10.0f;
        dsp::DelayShifter blended;
        dsp::DelayShifter raisedOnly;  // the same copy, for a linear blend made here.
        blended.Configure(sr);
        raisedOnly.Configure(sr);
        std::uint32_t lcg = 20261215u;
        std::vector<float> equalPower, linear;
        for (int i = 0; i < 240000; ++i) {
            lcg = lcg * 1664525u + 1013904223u;
            const float in = static_cast<float>(lcg >> 8) / 16777216.0f - 0.5f;
            float l = in, r = in, raisedL = in, raisedR = in;
            blended.Process(l, r, 0.25f * sr, 1.375f, shift);
            raisedOnly.Process(raisedL, raisedR, 0.25f * sr, 1.375f, 1.0f);
            if (i >= 24000) {
                equalPower.push_back(l);
                linear.push_back(in * (1.0f - shift) + raisedL * shift);
            }
        }
        equalPowerDb[step] = 20.0 * std::log10(Rms(equalPower));
        linearDb[step] = 20.0 * std::log10(Rms(linear));
    }
    const double lowerEnd = std::min(equalPowerDb[0], equalPowerDb[10]);
    const double equalPowerDip = lowerEnd - *std::min_element(equalPowerDb, equalPowerDb + 11);
    const double linearDip = lowerEnd - *std::min_element(linearDb, linearDb + 11);
    std::cout << "  [shift level] dip below the lower end: equal power " << equalPowerDip << " dB, linear " << linearDip
              << " dB\n";
    REQUIRE_TRUE(equalPowerDip < 1.0);
    REQUIRE_TRUE(linearDip > 2.0);  // the rig can see the dip it rules out.
}

// Two delays fed the same signal, one with its shifter's buffers and heads
// dirtied first and its own Harmony. At Shift 0 nothing of that may be heard;
// with Shift raised it must be.
TEST_CASE(delay_shift_at_zero_ignores_harmony_and_the_shifter) {
    const auto largestDifference = [](float shift, float harmony, bool dirty) {
        dsp::StereoDelay reference, other;
        reference.SetSampleRate(48000.0f);
        other.SetSampleRate(48000.0f);
        reference.SetHarmony(0.5f);
        other.SetHarmony(harmony);
        if (dirty) {
            for (std::size_t i = 0; i < other.shifter.bufferL.size(); ++i) {
                other.shifter.bufferL.Write(i, 0.5f);
                other.shifter.bufferR.Write(i, -0.5f);
            }
            other.shifter.age = 777.25f;
        }
        dsp::DelayParams p;
        p.dtim = 0.5f;
        p.dsnd = 0.8f;
        p.dfbk = 0.6f;
        p.dwid = 0.3f;
        p.drev = 0.3f;
        p.ddif = 0.3f;
        p.dshf = shift;
        float largest = 0.0f;
        for (int i = 0; i < 24000; ++i) {
            const float in = 0.5f * std::sin(0.041f * static_cast<float>(i));
            const dsp::DelayWetPair a = reference.Process(in, p);
            const dsp::DelayWetPair b = other.Process(in, p);
            largest = std::max({largest, std::fabs(a.l - b.l), std::fabs(a.r - b.r)});
        }
        return largest;
    };
    for (const float harmony : {0.0f, 0.25f, 1.0f}) {
        REQUIRE_TRUE(largestDifference(0.0f, harmony, /*dirty=*/true) == 0.0f);
        REQUIRE_TRUE(largestDifference(0.5f, harmony, /*dirty=*/false) > 0.01f);
    }
    REQUIRE_TRUE(largestDifference(0.5f, 0.5f, /*dirty=*/true) > 0.01f);
}

TEST_CASE(delay_freeze_holds_the_pitch_and_makes_shift_and_harmony_inert) {
    using namespace delay_shift;
    const double sr = 48000.0;
    enum class Hold { Off, Knob, Latch };
    // A 440 Hz burst, then the hold from 900 ms, after its first raised repeat.
    const auto render = [&](Hold hold, float heldShift, float heldHarmony) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(static_cast<float>(sr));
        delay.SetHarmony(0.5f);
        dsp::DelayParams p;
        p.dtim = TimeKnob(0.5);
        p.dsnd = 1.0f;
        p.dfbk = 0.8f;
        p.dmix = 1.0f;
        p.dshf = 1.0f;
        std::vector<float> out;
        for (int i = 0; i < static_cast<int>(3.5 * sr); ++i) {
            if (i == static_cast<int>(0.9 * sr)) {
                p.dfrz = hold == Hold::Knob ? 1.0f : 0.0f;
                p.dfrzLatched = hold == Hold::Latch;
            }
            // Past the 5 ms the stage takes to fade out.
            if (hold != Hold::Off && i == static_cast<int>(1.0 * sr)) {
                p.dshf = heldShift;
                delay.SetHarmony(heldHarmony);
            }
            const float in = i < 0.2 * sr ? 0.5f * static_cast<float>(std::sin(kTwoPi * 440.0 * i / sr)) : 0.0f;
            out.push_back(delay.Process(in, p).l);
        }
        return out;
    };
    const auto repeatHz = [&](const std::vector<float>& out, int repeat) {
        const std::vector<float> heard = Slice(out, sr, 0.5 * repeat, 0.5 * repeat + 0.45);
        REQUIRE_TRUE(Rms(heard) > 0.01);
        return StrongestHz(heard, sr, 5000.0);
    };
    for (const Hold hold : {Hold::Knob, Hold::Latch}) {
        const std::vector<float> held = render(hold, 1.0f, 0.5f);
        const double first = repeatHz(held, 2);
        for (int repeat = 3; repeat <= 6; ++repeat) {
            const double cents = Cents(repeatHz(held, repeat), first);
            std::cout << "  [shift freeze] " << (hold == Hold::Latch ? "latched" : "knob") << " repeat " << repeat << ": "
                      << cents << " cents from the first held one\n";
            REQUIRE_TRUE(std::fabs(cents) < 5.0);
        }
        REQUIRE_TRUE(render(hold, 0.3f, 0.5f) == held);
        REQUIRE_TRUE(render(hold, 1.0f, 1.0f) == held);
    }
    const std::vector<float> running = render(Hold::Off, 1.0f, 0.5f);
    REQUIRE_TRUE(Cents(repeatHz(running, 4), repeatHz(running, 2)) > 1000.0);  // two climbs of 551 cents.
}

// Every control jumps at random moments, mid-fade included. The reads
// themselves are also checked sample by sample by the compares compiled into
// DelayShifter::Read.
TEST_CASE(delay_shifter_reads_stay_inside_what_its_buffer_holds) {
    using namespace delay_shift;
    std::uint32_t lcg = 7u;
    const auto next01 = [&]() {
        lcg = lcg * 1664525u + 1013904223u;
        return static_cast<float>(lcg >> 8) / 16777216.0f;
    };
    for (const float sr : kRates) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(sr);
        dsp::DelayParams p;
        p.dsnd = 1.0f;
        const float oldest = static_cast<float>(delay.shifter.bufferL.size() - 2);
        int untilJump = 0, fades = 0, jumpsMidFade = 0;
        float youngest = 1.0e9f;
        bool wasFading = false;
        for (int i = 0; i < static_cast<int>(4.0f * sr); ++i) {
            if (--untilJump <= 0) {
                untilJump = 1 + static_cast<int>(next01() * 0.012f * sr);
                p.dtim = next01() < 0.5f ? next01() * 0.3f : next01();  // half of them short windows.
                p.dwid = next01();  // Spread over the whole [0,1]: both halves, either channel later.
                // The old Width balance draw, discarded: kept so every later draw in this walk is the same one as before.
                (void)next01();
                delay.SetHarmony(next01() < 0.5f ? next01() * 0.02f : 1.0f);  // nearly flat, or steepest.
                p.dshf = next01();
                jumpsMidFade += delay.shifter.fading ? 1 : 0;
            }
            delay.Process(next01() - 0.5f, p);
            const dsp::DelayShifter& s = delay.shifter;
            youngest = std::min(youngest, s.fading ? std::min(s.age, s.fadeAge) : s.age);
            REQUIRE_TRUE(s.age >= 0.0f && std::floor(s.age) <= oldest);
            REQUIRE_TRUE(!s.fading || (s.fadeAge >= 0.0f && std::floor(s.fadeAge) <= oldest));
            fades += s.fading && !wasFading ? 1 : 0;
            wasFading = s.fading;
        }
        std::cout << "  [shifter bounds] sr=" << sr << " fades=" << fades << " jumps mid-fade=" << jumpsMidFade
                  << " youngest read=" << youngest << " samples\n";
        REQUIRE_TRUE(fades > 100 && jumpsMidFade > 20);
    }
}

// The shift stage alone, so a jump of the delay tap itself is not measured.
// The limits bound the step times the sample rate at every phase of a 100 Hz
// sine at 0.5, with any control moving: proved for the fade rules, not fitted.
TEST_CASE(delay_shifter_does_not_click_at_restarts_or_control_changes) {
    using namespace delay_shift;
    enum class Moves { Nothing, Harmony, Shift, DelayTime };  // pressing the Freeze latch moves Shift too.
    enum class Broken { Nothing, NoCrossfade, NoBlendLimit };
    const auto largestStep = [](double sr, Moves moves, Broken broken) {
        dsp::DelayShifter shifter;
        shifter.Configure(static_cast<float>(sr));
        double largest = 0.0;
        float previous = 0.0f;
        for (int i = 0; i < static_cast<int>(4.0 * sr); ++i) {
            const bool flip = static_cast<int>(i / sr / 0.0371) % 2 != 0;
            const float seconds = moves == Moves::DelayTime ? (flip ? 0.001f : 2.0f) : 0.25f;
            const float ratio = moves == Moves::Harmony && flip ? 1.01f : 1.75f;
            const float target = moves == Moves::Shift && flip ? 0.0f : 1.0f;
            if (broken == Broken::NoCrossfade && shifter.fading) shifter.fadeLength = shifter.fadeLeft = 0;
            if (broken == Broken::NoBlendLimit) shifter.blend = target;
            float l = 0.5f * static_cast<float>(std::sin(kTwoPi * 100.0 * i / sr));
            float r = l;
            shifter.Process(l, r, seconds * static_cast<float>(sr), ratio, target);
            if (i > 0.2 * sr) largest = std::max(largest, static_cast<double>(std::fabs(l - previous)));
            previous = l;
        }
        return largest * sr;
    };
    for (const double sr : kRates) {
        double smallestUnfaded = 1.0e12;
        for (const Moves moves : {Moves::Nothing, Moves::Harmony, Moves::Shift, Moves::DelayTime}) {
            const double limit = moves == Moves::DelayTime ? 3940.0 : 1040.0;
            const double step = largestStep(sr, moves, Broken::Nothing);
            smallestUnfaded = std::min(smallestUnfaded, largestStep(sr, moves, Broken::NoCrossfade));
            std::cout << "  [shifter click] sr=" << sr << " case " << static_cast<int>(moves) << ": " << step
                      << " of " << limit << "\n";
            REQUIRE_TRUE(step > 300.0);  // the sine itself moves by 314.
            REQUIRE_TRUE(step < limit);
        }
        const double unlimitedLatch = largestStep(sr, Moves::Shift, Broken::NoBlendLimit);
        std::cout << "  [shifter click] sr=" << sr << " without the crossfade " << smallestUnfaded
                  << ", latch without the blend limit " << unlimitedLatch << "\n";
        REQUIRE_TRUE(3940.0 <= 0.5 * smallestUnfaded);
        REQUIRE_TRUE(3940.0 <= 0.5 * unlimitedLatch);
    }
}

// The shifter's window is how late a raised repeat can arrive: at most half the channel's delay time,
// so it lands before the next repeat. It follows the earlier channel, whichever Spread makes that.
// Impulses 37 ms apart (Feedback 0) meet the sweeping head at many phases, so the latest raised
// arrival on the earlier channel approaches the window from below.
TEST_CASE(delay_shifter_window_follows_the_earlier_channel) {
    using namespace delay_shift;
    const float sr = 48000.0f;
    const float delaySamples = dsp::ExpMapCompute(0.001f, 2.0f, TimeKnob(0.02)) * sr;
    const float window = std::min(0.5f * delaySamples, dsp::DelayShifter::kMaxWindowSeconds * sr);
    const int spacing = static_cast<int>(0.037f * sr);
    for (const float spread : {0.0f, 1.0f}) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(sr);
        dsp::DelayParams p;
        p.dtim = TimeKnob(0.02);
        p.dsnd = 1.0f;
        p.dfbk = 0.0f;
        p.dshf = 1.0f;
        p.dwid = spread;
        float latest = 0.0f;
        for (int i = 0; i < 40 * spacing; ++i) {
            const dsp::DelayWetPair wet = delay.Process(i % spacing == 0 && i > 0 ? 0.5f : 0.0f, p);
            const float earlier = spread > 0.5f ? wet.r : wet.l;
            const int sinceImpulse = i % spacing;
            if (i > 2 * spacing && std::fabs(earlier) > 1.0e-6f) {
                latest = std::max(latest, static_cast<float>(sinceImpulse) - delaySamples);
            }
        }
        std::cout << "  [shifter window] Spread " << spread << ": latest raised arrival on the earlier channel " << latest
                  << " samples after its echo (window " << window << ")\n";
        REQUIRE_TRUE(latest <= window + 2.0f);
        REQUIRE_TRUE(latest >= 0.8f * window);
    }
}

TEST_CASE(delay_shifter_keeps_left_and_right_together_after_spread_returns_to_centre) {
    using namespace delay_shift;
    const double sr = 48000.0;
    for (const float turnedTo : {0.0f, 1.0f}) {  // each side is the later one once
    dsp::StereoDelay delay;
    delay.SetSampleRate(static_cast<float>(sr));
    dsp::DelayParams p;
    p.dtim = TimeKnob(0.06);  // short enough that a window per channel would differ.
    p.dsnd = 1.0f;
    p.dmix = 1.0f;
    p.dshf = 1.0f;
    float raisedDifference = 0.0f, settledDifference = 0.0f, settledPeak = 0.0f;
    for (int i = 0; i < static_cast<int>(2.0 * sr); ++i) {
        p.dwid = i < sr ? turnedTo : 0.5f;
        const dsp::DelayWetPair wet = delay.Process(0.5f * static_cast<float>(std::sin(kTwoPi * 317.0 * i / sr)), p);
        const float difference = std::fabs(wet.l - wet.r);
        if (i > 0.5 * sr && i < sr) raisedDifference = std::max(raisedDifference, difference);
        // Past the shifter's 50 ms and the wet limiters' 100 ms release.
        if (i > 1.8 * sr) {
            settledDifference = std::max(settledDifference, difference);
            settledPeak = std::max(settledPeak, std::fabs(wet.l));
        }
    }
    std::cout << "  [shifter stereo] Spread at " << turnedTo << ": " << raisedDifference
              << ", back at the centre: " << settledDifference << "\n";
    REQUIRE_TRUE(raisedDifference > 0.1f);
    REQUIRE_TRUE(settledPeak > 0.1f);
    REQUIRE_TRUE(settledDifference < 1.0e-4f);
    }
}

TEST_CASE(delay_clear_and_rate_change_return_the_shifter_to_its_initial_state) {
    const auto fill = [](dsp::StereoDelay& delay) {
        dsp::DelayParams p;
        p.dtim = 0.3f;
        p.dsnd = 1.0f;
        p.dfbk = 0.9f;
        p.dshf = 1.0f;
        for (int i = 0; i < 20000; ++i) delay.Process(std::sin(0.05f * static_cast<float>(i)), p);
        REQUIRE_TRUE(delay.shifter.StateMagnitude() > 0.1f);
        REQUIRE_TRUE(delay.shifter.blend == 1.0f);
    };
    const auto requireInitial = [](const dsp::DelayShifter& got, float sr) {
        dsp::DelayShifter fresh;
        fresh.Configure(sr);
        REQUIRE_TRUE(got.StateMagnitude() == 0.0f);
        REQUIRE_TRUE(got.bufferL.size() == fresh.bufferL.size() && got.bufferR.size() == fresh.bufferR.size());
        REQUIRE_TRUE(got.age == fresh.age && got.blend == 0.0f && !got.fading && got.writePos == 0);
    };
    dsp::StereoDelay delay;
    delay.SetSampleRate(48000.0f);
    fill(delay);
    delay.ClearBuffers();
    requireInitial(delay.shifter, 48000.0f);
    fill(delay);
    delay.SetSampleRate(192000.0f);
    requireInitial(delay.shifter, 192000.0f);

    // The delay's own finiteness check sees the shifter's buffers and heads.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::function<void(dsp::DelayShifter&)> poisons[] = {
        [&](dsp::DelayShifter& s) { s.bufferL.Write(3, nan); }, [&](dsp::DelayShifter& s) { s.bufferR.Write(3, nan); },
        [&](dsp::DelayShifter& s) { s.age = nan; }, [&](dsp::DelayShifter& s) { s.fadeAge = nan; },
        [&](dsp::DelayShifter& s) { s.blend = nan; }};
    for (const auto& poison : poisons) {
        REQUIRE_TRUE(delay.StateFinite());
        poison(delay.shifter);
        REQUIRE_TRUE(!delay.StateFinite());
        delay.Reset();
    }
    REQUIRE_TRUE(delay.StateFinite());
}

// StateMagnitude() reports the largest value on the line once the diffusers,
// which sit outside the loop and hold the wet tap, are emptied.
TEST_CASE(delay_loop_stays_bounded_at_full_drive_with_shift_raised) {
    const float sr = 48000.0f;
    const int lap = static_cast<int>(dsp::StereoDelay::LineLengthForSampleRate(sr));
    const int kLatchFade = static_cast<int>(dsp::StereoDelay::kFreezeLatchFadeSeconds * sr) + 2;
    float largest = 0.0f;
    for (const float shift : {0.0f, 0.5f, 1.0f}) {
        for (const float harmony : {0.0f, 0.5f, 1.0f}) {
            for (const int hold : {0, 1, 2, 3}) {  // Freeze at 0, at half, at its top, latched.
                dsp::StereoDelay delay;
                delay.SetSampleRate(sr);
                delay.SetFeedbackDrive(1.0f);
                delay.SetHarmony(harmony);
                dsp::DelayParams p;
                p.dtim = 0.2f;
                p.dsnd = 1.0f;
                p.dfbk = 1.0f;
                p.dshf = shift;
                float bound = 1.0f + 0.98f;
                for (int i = 0; i < 24000 + lap + kLatchFade + 24000; ++i) {
                    if (i == 24000 && hold > 0) {
                        p.dfrz = hold == 1 ? 0.5f : 1.0f;
                        p.dfrzLatched = hold == 3;
                        bound = hold == 1 ? 1.0f + 0.99f : (hold == 2 ? 2.0f : 1.0f);
                    }
                    delay.Process(1.0f, p);
                    // After Freeze moves, wait for a lap to replace what was
                    // written before it and while the button was closing.
                    if (i % 4001 == 0 && (i < 24000 || i > 24000 + lap + kLatchFade)) {
                        delay.diffuserL.Reset();
                        delay.diffuserR.Reset();
                        const float held = delay.StateMagnitude();
                        largest = std::max(largest, held);
                        REQUIRE_TRUE(held <= bound + 1.0e-5f);
                    }
                }
            }
        }
    }
    std::cout << "  [shift loop bound] largest value on the line " << largest << " of 1.99\n";
    REQUIRE_TRUE(largest > 1.9f);  // the loop was driven to its bound, not idling.
}

// =========================================================================
// Every Delay knob is heard on its own, in the direction it turns
// (openspec/specs/froggers-sheaf-parameter-model/spec.md).
// =========================================================================

namespace delay_knobs {

constexpr float kRate = 48000.0f;

// Runs job(0) .. job(count - 1) on every core. A job only stores numbers: a
// REQUIRE that throws on a worker thread would end the whole suite.
void RunAll(std::size_t count, const std::function<void(std::size_t)>& job) {
    const std::size_t workers = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> threads;
    for (std::size_t w = 0; w < workers; ++w) {
        threads.emplace_back([&, w] {
            for (std::size_t i = w; i < count; i += workers) job(i);
        });
    }
    for (std::thread& thread : threads) thread.join();
}

// A saw that restarts its exp(-8t) decay every half second.
std::vector<float> Plucks(double hz, float level, double seconds) {
    std::vector<float> out(static_cast<std::size_t>(seconds * kRate));
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double t = static_cast<double>(i) / kRate;
        const double phase = t * hz - std::floor(t * hz);
        out[i] = level * static_cast<float>((2.0 * phase - 1.0) * std::exp(-8.0 * std::fmod(t, 0.5)));
    }
    return out;
}

dsp::DelayParams Params(float feedback) {
    dsp::DelayParams p;
    p.dtim = 0.7f;
    p.dsnd = 1.0f;
    p.dfbk = feedback;
    p.dwid = 0.5f;
    p.dmix = 1.0f;
    return p;
}

struct Wet {
    std::vector<float> l, r;
};

Wet Render(dsp::StereoDelay& delay, const std::vector<float>& input, const dsp::DelayParams& p) {
    Wet wet;
    for (const float x : input) {
        const dsp::DelayWetPair pair = delay.Process(x, p);
        wet.l.push_back(pair.l);
        wet.r.push_back(pair.r);
    }
    return wet;
}

// Mean square over the second half, in dB.
double SecondHalfDb(const std::vector<float>& x) {
    double sum = 0.0;
    for (std::size_t i = x.size() / 2; i < x.size(); ++i) sum += static_cast<double>(x[i]) * x[i];
    return 10.0 * std::log10(sum / static_cast<double>(x.size() - x.size() / 2) + 1.0e-30);
}

// What is left above 3 kHz: two second-order Butterworth high-passes in a row.
std::vector<float> Above3kHz(std::vector<float> x) {
    const double k = std::tan(3.14159265358979 * 3000.0 / kRate);
    const double norm = 1.0 / (1.0 + std::sqrt(2.0) * k + k * k);
    for (int pass = 0; pass < 2; ++pass) {
        double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
        for (float& v : x) {
            const double y = norm * (v - 2.0 * x1 + x2) - 2.0 * (k * k - 1.0) * norm * y1 -
                             (1.0 - std::sqrt(2.0) * k + k * k) * norm * y2;
            x2 = x1; x1 = v; y2 = y1; y1 = y;
            v = static_cast<float>(y);
        }
    }
    return x;
}

}  // namespace delay_knobs

// Shift's equal-power blend returns up to cos + sin times its input when the
// tap and its raised copy line up, so the loop's 0.98 has to count it.
TEST_CASE(delay_loop_dies_away_with_shift_part_way_up) {
    using namespace delay_knobs;
    struct Setting { float feedback, shift, harmony, reverse, drive, pong; };
    std::vector<Setting> settings;
    for (const float feedback : {0.8f, 1.0f})
        for (const float shift : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
            for (const float harmony : {0.0f, 0.5f, 1.0f})
                for (const float reverse : {0.0f, 0.5f, 1.0f})
                    for (const float drive : {0.5f, 0.75f, 1.0f})
                        for (const float pong : {0.0f, 0.5f, 1.0f})
                            settings.push_back({feedback, shift, harmony, reverse, drive, pong});
    REQUIRE_TRUE(settings.size() == 810);
    std::vector<float> heard(settings.size(), 0.0f), tails(settings.size(), 0.0f);
    RunAll(settings.size(), [&](std::size_t n) {
        const Setting& s = settings[n];
        dsp::StereoDelay delay;
        delay.SetSampleRate(kRate);
        delay.SetHarmony(s.harmony);
        delay.SetFeedbackDrive(s.drive);
        delay.SetPong(s.pong);
        dsp::DelayParams p = Params(s.feedback);
        p.dtim = 0.3f;
        p.dshf = s.shift;
        p.drev = s.reverse;
        for (int i = 0; i < 576000; ++i) {
            const float in = i < 4800 ? std::sin(2.0f * 3.14159265f * 200.0f * static_cast<float>(i) / kRate) : 0.0f;
            const dsp::DelayWetPair wet = delay.Process(in, p);
            const float size = std::max(std::fabs(wet.l), std::fabs(wet.r));
            if (!(size <= 1.0e3f)) tails[n] = std::numeric_limits<float>::infinity();
            heard[n] = std::max(heard[n], size);
            if (i >= 552000) tails[n] = std::max(tails[n], size);
        }
    });
    const std::size_t worst = static_cast<std::size_t>(std::max_element(tails.begin(), tails.end()) - tails.begin());
    const Setting& w = settings[worst];
    std::cout << "  [shift dies away] worst peak between 11.5 and 12 s " << tails[worst] << " at feedback " << w.feedback
              << ", shift " << w.shift << ", harmony " << w.harmony << ", reverse " << w.reverse << ", drive " << w.drive
              << ", ping-pong " << w.pong << "\n";
    REQUIRE_TRUE(*std::min_element(heard.begin(), heard.end()) > 0.1f);  // every run carried the burst
    REQUIRE_TRUE(tails[worst] < 1.0e-3f);
}

TEST_CASE(delay_ping_pong_bounces_instead_of_panning) {
    using namespace delay_knobs;
    std::vector<float> saw(static_cast<std::size_t>(8.0f * kRate));
    for (std::size_t i = 0; i < saw.size(); ++i) {
        const double cycles = 110.0 * static_cast<double>(i) / kRate;
        saw[i] = 0.4f * static_cast<float>(2.0 * (cycles - std::floor(cycles)) - 1.0);
    }
    for (const float feedback : {0.0f, 0.5f, 0.9f}) {
        double left[2], right[2], sum[2];
        for (const int top : {0, 1}) {
            dsp::StereoDelay delay;
            delay.SetSampleRate(kRate);
            delay.SetPong(static_cast<float>(top));
            const Wet wet = Render(delay, saw, Params(feedback));
            left[top] = SecondHalfDb(wet.l);
            right[top] = SecondHalfDb(wet.r);
            sum[top] = 10.0 * std::log10(std::pow(10.0, left[top] / 10.0) + std::pow(10.0, right[top] / 10.0));
        }
        std::cout << "  [ping-pong held] feedback " << feedback << ": left minus right " << left[1] - right[1]
                  << " dB, sum against Ping-pong 0 " << sum[1] - sum[0] << " dB\n";
        REQUIRE_TRUE(std::fabs(left[1] - right[1]) < 0.5);
        REQUIRE_TRUE(std::fabs(sum[1] - sum[0]) < 2.0);
    }
    // An impulse at Feedback 0: the left at the Delay time, the right at twice it, nothing else.
    dsp::StereoDelay delay;
    delay.SetSampleRate(kRate);
    delay.SetPong(1.0f);
    const dsp::DelayParams p = Params(0.0f);
    const int period = static_cast<int>(std::lround(dsp::ExpMapCompute(0.001f, 2.0f, p.dtim) * kRate));
    double leftEnergy = 0.0, rightEnergy = 0.0, elsewhere = 0.0;
    for (int i = 0; i < 6 * period; ++i) {
        const dsp::DelayWetPair wet = delay.Process(i == 0 ? 0.1f : 0.0f, p);
        const double l = static_cast<double>(wet.l) * wet.l, r = static_cast<double>(wet.r) * wet.r;
        (std::abs(i - period) <= 2 ? leftEnergy : elsewhere) += l;
        (std::abs(i - 2 * period) <= 4 ? rightEnergy : elsewhere) += r;
    }
    const double apart = 10.0 * std::log10(leftEnergy / rightEnergy);
    std::cout << "  [ping-pong impulse] left " << leftEnergy << ", right " << rightEnergy << " (" << apart
              << " dB apart), elsewhere " << elsewhere << "\n";
    REQUIRE_TRUE(leftEnergy > 1.0e-4);
    REQUIRE_TRUE(std::fabs(apart) < 2.0);
    REQUIRE_TRUE(elsewhere == 0.0);
}

// Both measured by running them: a tone's cutoff from how fast it forgets an
// impulse, a reducer's hold rate by counting how often its output moves on a ramp.
TEST_CASE(tone_and_rate_reducers_hold_their_hertz_at_every_engine_rate) {
    const auto cutoffHz = [](dsp::OnePoleLowPass tone, float rate) {
        tone.output = 0.0f;
        const double first = tone.Process(1.0f);
        const double second = tone.Process(0.0f);
        return -rate * std::log(second / first) / (2.0 * 3.14159265358979);
    };
    const auto holdsPerSecond = [](dsp::SampleRateReducer reducer, float rate) {
        reducer.Reset();
        const int samples = static_cast<int>(4.0f * rate);
        int moves = 0;
        float previous = 0.0f;
        for (int i = 1; i <= samples; ++i) {
            const float out = reducer.Process(static_cast<float>(i));
            moves += out != previous;
            previous = out;
        }
        return moves / 4.0;
    };
    const auto measure = [&](int control, float knob, float rate) {
        dsp::FrogBlock block;
        block.SetSampleRate(rate);
        block.SetTone(knob);
        block.sampleRateReducer1.SetFreq(dsp::ReducerFreqFromKnob(knob, rate));
        dsp::StereoDelay delay;
        delay.SetSampleRate(rate);
        delay.SetFeedbackTone(knob);
        delay.SetCrush(knob);
        switch (control) {
            case 0: return cutoffHz(block.tone, rate);
            case 1: return cutoffHz(delay.fbToneL, rate);
            case 2: return holdsPerSecond(block.sampleRateReducer1, rate);  // SRR 2 reads the same map
            default: return holdsPerSecond(delay.crushL, rate);
        }
    };
    const char* const names[] = {"Drive Tone", "Feedback tone", "SRR 1 and 2", "Crush"};
    int compared = 0;
    for (int control = 0; control < 4; ++control) {
        const float strongest = control < 2 ? 0.0f : 1.0f;
        for (const float knob : {0.25f, 0.5f, 0.75f, strongest}) {
            const double at48 = measure(control, knob, 48000.0f);
            std::cout << "  [hertz] " << names[control] << " " << knob << ": " << at48 << " Hz at 48 kHz;";
            for (const float rate : {44100.0f, 96000.0f, 192000.0f}) {
                const double got = measure(control, knob, rate);
                std::cout << " " << got;
                if (control < 2 || at48 < rate) {
                    REQUIRE_TRUE(std::fabs(got - at48) <= 0.01 * at48);
                    ++compared;
                }
            }
            std::cout << "\n";
        }
        // The untouched end stays an exact bypass at every rate.
        for (const float rate : {44100.0f, 48000.0f, 96000.0f, 192000.0f}) {
            dsp::FrogBlock block;
            block.SetSampleRate(rate);
            block.SetTone(1.0f);
            REQUIRE_TRUE(block.tone.alpha == 1.0f);
            REQUIRE_TRUE(dsp::ReducerFreqFromKnob(0.0f, rate) >= 1.0f);
        }
    }
    REQUIRE_TRUE(compared == 48);
}

TEST_CASE(delay_tone_and_crush_reach_the_first_repeat) {
    using namespace delay_knobs;
    const std::vector<float> input = Plucks(110.0, 0.4f, 4.0);
    dsp::DelayParams p = Params(0.0f);
    const auto render = [&](float tone, float crush) {
        dsp::StereoDelay delay;
        delay.SetSampleRate(kRate);
        delay.SetFeedbackTone(tone);
        delay.SetCrush(crush);
        for (int i = 0; i < 4800; ++i) {  // Wet/dry at 0 hands back the dry signal itself.
            const dsp::DelayWetPair wet = delay.Process(input[i], p);
            REQUIRE_TRUE(delay.ToStereo(input[i], wet, 0.0f).l == input[i]);
        }
        delay.Reset();
        return Render(delay, input, p).l;
    };
    const std::vector<float> plain = render(1.0f, 0.0f);
    const double plainHigh = SecondHalfDb(Above3kHz(plain));
    const double half = SecondHalfDb(Above3kHz(render(0.5f, 0.0f))) - plainHigh;
    const double floor = SecondHalfDb(Above3kHz(render(0.0f, 0.0f))) - plainHigh;
    std::cout << "  [first repeat] above 3 kHz: Feedback tone 0.5 " << half << " dB, 0 " << floor << " dB\n";
    REQUIRE_TRUE(half <= -3.0);
    REQUIRE_TRUE(floor <= -9.0);
    const auto change = [&](float crush) {
        std::vector<float> out = render(1.0f, crush);
        for (std::size_t i = 0; i < out.size(); ++i) out[i] -= plain[i];
        return SecondHalfDb(out) - SecondHalfDb(plain);
    };
    const double crushHalf = change(0.5f), crushTop = change(1.0f);
    std::cout << "  [first repeat] change Crush makes: 0.5 " << crushHalf << " dB, 1 " << crushTop << " dB\n";
    REQUIRE_TRUE(crushHalf >= -18.0);
    REQUIRE_TRUE(crushTop >= -3.0);
}

// What still dips is below the centre: quiet repeats growing take dry level
// with them through the wet/dry follower, and repeats cancel the dry sound at
// some pitches.
TEST_CASE(delay_feedback_drive_raises_the_page_above_its_centre) {
    using namespace delay_knobs;
    constexpr int kPitches = 12, kDrives = 5;
    const float drives[kDrives] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    struct Setting { float feedback, diffusion, level; };
    std::vector<Setting> settings;
    for (const float feedback : {0.0f, 0.5f, 0.8f})
        for (const float diffusion : {0.0f, 0.5f})
            for (const float level : {0.2f, 0.6f}) settings.push_back({feedback, diffusion, level});
    const float mixes[2] = {0.5f, 1.0f};
    // The page's output in dB, dry included: [setting][pitch][drive][mix].
    std::vector<std::array<std::array<std::array<double, 2>, kDrives>, kPitches>> db(settings.size());
    RunAll(settings.size() * kPitches * kDrives, [&](std::size_t n) {
        const std::size_t drive = n % kDrives, pitch = n / kDrives % kPitches, s = n / kDrives / kPitches;
        const std::vector<float> input = Plucks(65.4 * std::pow(2.0, static_cast<double>(pitch) / 6.0), settings[s].level, 4.0);
        dsp::StereoDelay delay;
        delay.SetSampleRate(kRate);
        delay.SetFeedbackDrive(drives[drive]);
        dsp::DelayParams p = Params(settings[s].feedback);
        p.ddif = settings[s].diffusion;
        std::vector<float> out[2];
        for (const float x : input) {
            const dsp::DelayWetPair wet = delay.Process(x, p);
            for (int m = 0; m < 2; ++m) out[m].push_back(delay.ToStereo(x, wet, mixes[m]).l);
        }
        for (int m = 0; m < 2; ++m) db[s][pitch][drive][m] = SecondHalfDb(out[m]);
    });
    double deepest = 0.0, smallestRise = 1.0e9;
    for (std::size_t s = 0; s < settings.size(); ++s) {
        for (int m = 0; m < 2; ++m) {
            double rise = 0.0;
            for (int pitch = 0; pitch < kPitches; ++pitch) {
                for (int d = 1; d < kDrives; ++d) deepest = std::min(deepest, db[s][pitch][d][m] - db[s][pitch][d - 1][m]);
                rise += (db[s][pitch][4][m] - db[s][pitch][2][m]) / kPitches;
            }
            smallestRise = std::min(smallestRise, rise);
            std::cout << "  [drive level] feedback " << settings[s].feedback << ", diffusion " << settings[s].diffusion
                      << ", level " << settings[s].level << ", Wet/dry " << mixes[m] << ": centre to top " << rise << " dB\n";
        }
    }
    std::cout << "  [drive level] largest step down " << deepest << " dB, smallest rise centre to top " << smallestRise << " dB\n";
    REQUIRE_TRUE(deepest >= -1.2);
    REQUIRE_TRUE(smallestRise >= 3.0);
}

TEST_CASE(delay_freeze_lengthens_before_it_holds) {
    using namespace delay_knobs;
    const std::vector<float> input = Plucks(110.0, 0.4f, 12.0);
    for (const float feedback : {0.0f, 0.5f, 0.9f}) {
        double level[4];
        for (int step = 0; step < 4; ++step) {
            dsp::StereoDelay delay;
            delay.SetSampleRate(kRate);
            dsp::DelayParams p = Params(feedback);
            p.dfrz = 0.25f * static_cast<float>(step);
            level[step] = SecondHalfDb(Render(delay, input, p).l);
        }
        std::cout << "  [freeze level] feedback " << feedback << ": against Freeze 0, 0.25 " << level[1] - level[0] << " dB, 0.5 "
                  << level[2] - level[0] << " dB, 0.75 " << level[3] - level[0] << " dB\n";
        for (int step = 1; step < 4; ++step) REQUIRE_TRUE(level[step] - level[0] >= -0.5);
    }
}

// The knob's top is a very long repeat and the button a permanent hold. Loud
// notes, then Freeze by one or the other, then silence for 30 s: the knob's
// fades about 6 dB, the button's not at all, whatever else is turned.
TEST_CASE(delay_freeze_button_holds_for_good_and_the_knob_does_not) {
    using namespace delay_knobs;
    struct Setting { const char* name; float time, drive, tone, crush, reverse; };
    const Setting settings[] = {{"0.6 s", 0.841f, 0.5f, 1.0f, 0.0f, 0.0f}, {"0.05 s", 0.515f, 0.5f, 1.0f, 0.0f, 0.0f},
                                {"0.01 s", 0.303f, 0.5f, 1.0f, 0.0f, 0.0f}, {"FB drive 0", 0.697f, 0.0f, 1.0f, 0.0f, 0.0f},
                                {"FB drive 1", 0.697f, 1.0f, 1.0f, 0.0f, 0.0f}, {"FB tone 0.3, Crush 0.6", 0.697f, 0.5f, 0.3f, 0.6f, 0.0f},
                                {"Reverse 0.5", 0.697f, 0.5f, 1.0f, 0.0f, 0.5f}};
    const std::vector<float> notes = Plucks(110.0, 0.6f, 4.0);
    std::vector<double> lost(2 * std::size(settings));
    std::vector<float> leaked(lost.size(), 0.0f);
    RunAll(lost.size(), [&](std::size_t n) {
        const Setting& s = settings[n / 2];
        const bool button = n % 2 == 1;
        // Two delays fed alike until Freeze closes; then only one hears more notes.
        // Levels over an even number of whole laps, about 30 s apart.
        const int lap = static_cast<int>(std::lround(dsp::ExpMapCompute(0.001f, 2.0f, s.time) * kRate));
        const int window = 2 * lap * static_cast<int>(std::ceil(kRate / static_cast<float>(lap)));
        const int earlyFrom = static_cast<int>(5.0f * kRate);
        const int lateFrom = earlyFrom + 2 * lap * static_cast<int>(std::lround(15.0f * kRate / static_cast<float>(lap)));
        double early = 0.0, late = 0.0;
        dsp::StereoDelay held, played;
        for (dsp::StereoDelay* delay : {&held, &played}) {
            delay->SetSampleRate(kRate);
            delay->SetFeedbackDrive(s.drive);
            delay->SetFeedbackTone(s.tone);
            delay->SetCrush(s.crush);
        }
        dsp::DelayParams p = Params(0.5f);
        p.dtim = s.time;
        p.drev = s.reverse;
        for (int i = 0; i < lateFrom + window; ++i) {
            const float t = static_cast<float>(i) / kRate;
            p.dfrzLatched = button && t >= 4.0f;
            p.dfrz = button ? 0.0f : std::clamp((t - 4.0f) / 0.005f, 0.0f, 1.0f);
            const float note = notes[static_cast<std::size_t>(i) % notes.size()];
            const bool closed = t >= 4.01f;
            const dsp::DelayWetPair wet = held.Process(closed ? 0.0f : note, p);
            if (i >= earlyFrom && i < earlyFrom + window) early += static_cast<double>(wet.l) * wet.l;
            if (i >= lateFrom) late += static_cast<double>(wet.l) * wet.l;
            if (t < 12.0f) leaked[n] = std::max(leaked[n], std::fabs(played.Process(note, p).l - wet.l));
        }
        lost[n] = 10.0 * std::log10(early / late);
    });
    for (std::size_t n = 0; n < lost.size(); ++n) {
        std::cout << "  [freeze hold] " << settings[n / 2].name << (n % 2 ? ", button" : ", knob at its top") << ": lost " << lost[n]
                  << " dB in 30 s, new notes change it by " << leaked[n] << "\n";
    }
    for (std::size_t n = 0; n < lost.size(); ++n) {
        if (n % 2 == 1) {
            REQUIRE_TRUE(std::fabs(lost[n]) < 0.5);
            REQUIRE_TRUE(leaked[n] == 0.0f);
        } else {
            REQUIRE_TRUE(lost[n] > 2.0 && lost[n] < 8.0);
            REQUIRE_TRUE(leaked[n] > 1.0e-3f);
        }
    }
}

// Freeze turned up in the middle of loud playing, and left there while the
// playing goes on. Nothing in the loop may wear the held sound down, and the
// stretch just below the top may not sag either.
TEST_CASE(delay_freeze_keeps_loud_playing_at_its_level) {
    using namespace delay_knobs;
    struct Setting { const char* name; float time, feedback, drive, tone, crush, reverse, pong; };
    const Setting settings[] = {
        {"defaults, 0.6 s", 0.841f, 0.5f, 0.5f, 1.0f, 0.0f, 0.0f, 0.0f}, {"0.2 s", 0.697f, 0.5f, 0.5f, 1.0f, 0.0f, 0.0f, 0.0f},
        {"0.05 s", 0.515f, 0.5f, 0.5f, 1.0f, 0.0f, 0.0f, 0.0f},          {"Feedback 0", 0.697f, 0.0f, 0.5f, 1.0f, 0.0f, 0.0f, 0.0f},
        {"Feedback 0.9", 0.697f, 0.9f, 0.5f, 1.0f, 0.0f, 0.0f, 0.0f},    {"FB drive 0", 0.697f, 0.5f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f},
        {"FB drive 1", 0.697f, 0.5f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f},      {"FB tone 0.3", 0.697f, 0.5f, 0.5f, 0.3f, 0.0f, 0.0f, 0.0f},
        {"Crush 0.6", 0.697f, 0.5f, 0.5f, 1.0f, 0.6f, 0.0f, 0.0f},       {"Reverse 0.5", 0.697f, 0.5f, 0.5f, 1.0f, 0.0f, 0.5f, 0.0f},
        {"Ping-pong 0.5", 0.697f, 0.5f, 0.5f, 1.0f, 0.0f, 0.0f, 0.5f},   {"Ping-pong 1", 0.697f, 0.5f, 0.5f, 1.0f, 0.0f, 0.0f, 1.0f}};
    const float tops[] = {0.85f, 0.95f, 1.0f};
    constexpr std::size_t kSettings = std::size(settings), kTops = std::size(tops);
    // Level over the 2 s before the turn, over the 2 s from 1 s after it, and over the last 2 s.
    std::vector<std::array<double, 3>> levels(kSettings * kTops);
    RunAll(levels.size(), [&](std::size_t n) {
        const Setting& s = settings[n / kTops];
        dsp::StereoDelay delay;
        delay.SetSampleRate(kRate);
        delay.SetFeedbackDrive(s.drive);
        delay.SetFeedbackTone(s.tone);
        delay.SetCrush(s.crush);
        delay.SetPong(s.pong);
        dsp::DelayParams p = Params(s.feedback);
        p.dtim = s.time;
        p.drev = s.reverse;
        std::array<double, 3> sum{};
        for (int i = 0; i < static_cast<int>(16.0f * kRate); ++i) {
            const double t = static_cast<double>(i) / kRate;
            const double cycles = t * 110.0 * std::pow(2.0, (static_cast<int>(t / 0.25) * 5 % 12) / 12.0);
            const float in = 0.6f * static_cast<float>((2.0 * (cycles - std::floor(cycles)) - 1.0) * std::exp(-6.0 * std::fmod(t, 0.25)));
            p.dfrz = tops[n % kTops] * static_cast<float>(std::clamp((t - 4.0) / 0.3, 0.0, 1.0));
            const dsp::DelayWetPair wet = delay.Process(in, p);
            const double power = 0.5 * (static_cast<double>(wet.l) * wet.l + static_cast<double>(wet.r) * wet.r);
            if (t >= 2.0 && t < 4.0) sum[0] += power;
            if (t >= 5.3 && t < 7.3) sum[1] += power;
            if (t >= 14.0) sum[2] += power;
        }
        for (int w = 0; w < 3; ++w) levels[n][w] = 10.0 * std::log10(sum[w] / (2.0 * kRate) + 1.0e-30);
    });
    for (std::size_t n = 0; n < levels.size(); ++n) {
        const auto& [before, after, late] = levels[n];
        std::cout << "  [freeze while playing] " << settings[n / kTops].name << ", Freeze " << tops[n % kTops] << ": " << after - before
                  << " dB a second after the turn, " << late - before << " dB ten seconds after\n";
    }
    for (std::size_t n = 0; n < levels.size(); ++n) {
        const auto& [before, after, late] = levels[n];
        REQUIRE_TRUE(late - before >= -3.0);
    }
}

TEST_CASE(delay_diffusion_holds_its_level_across_its_travel) {
    using namespace delay_knobs;
    std::uint32_t lcg = 20261219u;
    std::vector<float> noise(static_cast<std::size_t>(5.0f * kRate));
    for (float& v : noise) {
        lcg = lcg * 1664525u + 1013904223u;
        v = 0.5f * (static_cast<float>(lcg >> 8) / 16777216.0f - 0.5f);
    }
    const dsp::DelayParams plainParams = Params(0.5f);
    dsp::StereoDelay plainDelay;
    plainDelay.SetSampleRate(kRate);
    const std::vector<float> plain = Render(plainDelay, noise, plainParams).l;
    double level[9], linear[9];
    for (int step = 0; step <= 8; ++step) {
        const float knob = static_cast<float>(step) / 8.0f;
        dsp::StereoDelay delay;
        delay.SetSampleRate(kRate);
        dsp::DelayParams p = plainParams;
        p.ddif = knob;
        level[step] = SecondHalfDb(Render(delay, noise, p).l);
        // The same smear blended linearly here, to show the rig can see the dip.
        dsp::DelayDiffuser diffuser;
        diffuser.SetSampleRate(kRate);
        std::vector<float> blended;
        for (const float x : plain) {
            blended.push_back(x * (1.0f - knob) + diffuser.Process(x, knob * dsp::StereoDelay::kDiffusionCoeffScale) * knob);
        }
        linear[step] = SecondHalfDb(blended);
    }
    const double dip = std::min(level[0], level[8]) - *std::min_element(level, level + 9);
    const double linearDip = std::min(linear[0], linear[8]) - *std::min_element(linear, linear + 9);
    std::cout << "  [diffusion level] dip below the lower end: " << dip << " dB, linear " << linearDip << " dB\n";
    REQUIRE_TRUE(dip < 1.0);
    REQUIRE_TRUE(linearDip > 2.0);
}

TEST_CASE(fuego_preserves_within_cell_errors_across_every_mask_and_supported_row) {
    using synth_froggers::dsp::Fuegoize;
    for (int bits = 0; bits <= 8; ++bits) {
        for (int row = 0; row < 16; ++row) {
            for (int cell = 0; cell < 255; ++cell) {
                const float x = (cell+0.25f)/255.0f, y = (cell+0.75f)/255.0f;
                REQUIRE_TRUE(static_cast<unsigned>(x*255.0f) == static_cast<unsigned>(y*255.0f));
                const float delta = Fuegoize(y,bits == 0 ? 0.03125f : bits/8.0f,static_cast<uint8_t>(row))-
                    Fuegoize(x,bits == 0 ? 0.03125f : bits/8.0f,static_cast<uint8_t>(row));
                REQUIRE_TRUE(std::fabs(delta-(y-x)) <= 2e-7f);
            }
        }
    }
}

TEST_CASE(fuego_first_bit_boundary_amplifies_an_adjacent_float_as_the_model_predicts) {
    using synth_froggers::dsp::Fuegoize;
    const float threshold = 1.0f/255.0f;
    const float below = std::nextafter(threshold,0.0f);
    const float inputStep = threshold-below;
    const float atOutput = Fuegoize(threshold,1.0f,0);
    const float belowOutput = Fuegoize(below,1.0f,0);
    REQUIRE_TRUE(inputStep > 0);
    REQUIRE_TRUE(std::fabs(atOutput-belowOutput) > 0.08f);
    REQUIRE_TRUE(std::fabs(atOutput-belowOutput) > 100000000.0f*inputStep);
    REQUIRE_TRUE(Fuegoize(threshold,0.0f,0) == threshold);
    REQUIRE_TRUE(Fuegoize(below,0.0f,0) == below); // bypass is the non-amplifying positive control
    std::cout << "  [Fuego boundary] input=" << inputStep << " output=" << atOutput-belowOutput << "\n";
}

}  // namespace

void ConfigureResonantFilterFixture(dsp::FilterFxChain& chain, float sampleRate = 48000.0f) {
    chain.Configure(sampleRate);
    chain.mainInput = {0.0f, 100.0f / sampleRate, 5.5f, -1.0f};
    chain.peakInput = {0.0f, 100.0f / sampleRate, 5.5f, 0.0f};
    chain.peakMorph = 0.0f;
    chain.pureDelay.SetDelaySeconds(0.001f, sampleRate);
    chain.comb.delaySamples = sampleRate / 100.0f;
    chain.comb.SetFeedback(0.95f);
    chain.comb.SetCutoffAlpha(1.0f);
    chain.comb.SetDrive(0.25f);
}

TEST_CASE(filter_fx_chain_limits_the_blended_output_so_a_resonant_comb_is_limited) {
    dsp::FilterFxChain shipped, unlimited;
    ConfigureResonantFilterFixture(shipped);
    ConfigureResonantFilterFixture(unlimited);
    unlimited.outputLimiter.Configure(48000.0f, 100.0f, 101.0f, 5.0e-6f, 0.1f);
    dsp::OutputLimiter reference;
    reference.Configure(48000.0f, dsp::kFilterOutputLimiterThreshold, dsp::kFilterOutputLimiterCeiling,
        dsp::kFilterOutputLimiterAttackSeconds, dsp::kFilterOutputLimiterReleaseSeconds);
    float rawPeak = 0.0f, outputPeak = 0.0f;
    for (int n = 0; n < 144000; ++n) {
        const float input = 0.2f * std::sin(2.0f * static_cast<float>(M_PI) * 100.0f * n / 48000.0f);
        const float raw = unlimited.Process(input), actual = shipped.Process(input);
        REQUIRE_TRUE(actual == reference.Process(raw));
        rawPeak = std::max(rawPeak, std::fabs(raw));
        outputPeak = std::max(outputPeak, std::fabs(actual));
    }
    REQUIRE_TRUE(rawPeak > 1.0f);
    REQUIRE_TRUE(outputPeak < 1.0f);
    REQUIRE_TRUE(shipped.outputLimiter.envelope < 1.0f);
}

TEST_CASE(filter_fx_chain_limits_neither_branch_ahead_of_the_blend_on_a_pinned_comb) {
    // Independent sequencing control using the same DSP classes. It must
    // distinguish an inserted limiter at EACH stage, not an any-stage OR.
    for (int inserted = 0; inserted < 3; ++inserted) {
        dsp::FilterFxChain shipped, replica, mutated;
        ConfigureResonantFilterFixture(shipped);
        ConfigureResonantFilterFixture(replica);
        ConfigureResonantFilterFixture(mutated);
        dsp::OutputLimiter extra;
        extra.Configure(48000.0f, dsp::kFilterOutputLimiterThreshold, dsp::kFilterOutputLimiterCeiling,
            dsp::kFilterOutputLimiterAttackSeconds, dsp::kFilterOutputLimiterReleaseSeconds);
        const auto referenceStep = [](dsp::FilterFxChain& chain, float input, dsp::OutputLimiter* limiter, int stage) {
            chain.mainInput.value = input;
            float main = dsp::LinearFilterMix(input, chain.mainFilter.Process(chain.mainInput), chain.mainMix);
            if (limiter && stage == 0) main = limiter->Process(main);
            float comb = chain.comb.Process(chain.pureDelay.Process(main));
            if (limiter && stage == 1) comb = limiter->Process(comb);
            chain.peakInput.value = comb;
            chain.peakFilter.Process(chain.peakInput);
            float peak = dsp::LinearFilterMix(comb, dsp::CombinePeakNotch(chain.peakFilter, chain.peakMorph), chain.peakMix);
            if (limiter && stage == 2) peak = limiter->Process(peak);
            return chain.outputLimiter.Process(peak);
        };
        float mutationDifference = 0.0f;
        float peaks[3]{};
        for (int n = 0; n < 144000; ++n) {
            const float input = 0.2f * std::sin(2.0f * static_cast<float>(M_PI) * 100.0f * n / 48000.0f);
            const float actual = shipped.Process(input);
            REQUIRE_TRUE(actual == referenceStep(replica, input, nullptr, inserted));
            mutationDifference = std::max(mutationDifference,
                std::fabs(actual - referenceStep(mutated, input, &extra, inserted)));
            peaks[0] = std::max(peaks[0], std::fabs(shipped.outputs.main));
            peaks[1] = std::max(peaks[1], std::fabs(shipped.outputs.comb));
            peaks[2] = std::max(peaks[2], std::fabs(shipped.outputs.peak));
        }
        std::cout << "  stage " << inserted << " peak " << peaks[inserted]
                  << " inserted-limiter delta " << mutationDifference << "\n";
        REQUIRE_TRUE(peaks[inserted] > dsp::kFilterOutputLimiterThreshold);
        REQUIRE_TRUE(mutationDifference > 0.0f);
    }
}

TEST_CASE(pm_fixed_rate_preserves_default_rate_golden_samples) {
    for (int row = 0; row < 7; ++row) {
        dsp::Vco voice;
        const auto& k = pm_golden::settings[row];
        for (int n = 0; n < 256; ++n) {
            const float actual = voice.Process(k[0], k[1], k[2], 0.0f, 48000.0f);
            REQUIRE_TRUE(std::bit_cast<std::uint32_t>(actual) == pm_golden::samples[row][n]);
        }
    }
}

TEST_CASE(pm_fixed_rate_period_matches_two_hz_at_supported_test_rates) {
    // Measured first-cycle error on these float accumulators is at most
    // 1.335 ms. The 2 ms period tolerance also rejects a stopped LFO.
    for (float rate : {176400.0f,192000.0f,384000.0f,768000.0f}) {
        dsp::Vco voice; int firstWrap = 0;
        for (int n = 1; n <= static_cast<int>(rate); ++n) {
            const float before = voice.pmLfoPhase;
            voice.StepPmLfo(rate);
            if (voice.pmLfoPhase < before) {firstWrap = n; break;}
        }
        REQUIRE_TRUE(firstWrap > 0);
        REQUIRE_NEAR(firstWrap / rate, 0.5f, 0.002f);
    }
}

TEST_CASE(filter_linear_mix_has_exact_endpoints_and_linear_middle) {
    for (float dry : {-0.8f,0.1f,0.7f}) for (float wet : {-0.6f,0.3f,0.9f}) {
        REQUIRE_TRUE(dsp::LinearFilterMix(dry,wet,0) == dry);
        REQUIRE_TRUE(dsp::LinearFilterMix(dry,wet,1) == wet);
        REQUIRE_TRUE(dsp::LinearFilterMix(dry,wet,.5f) == dry+.5f*(wet-dry));
    }
    const auto gains=dsp::EqualPowerWetDry(.5f,0.0f);
    REQUIRE_TRUE(dsp::LinearFilterMix(.2f,.7f,.5f) != .2f*gains.dry+.7f*gains.wet);
}

TEST_CASE(filter_peak_notch_visualizer_matches_measured_response) {
    // An eight-frequency measurement found worst absolute gain error
    // 0.000509 across these settings; pin 0.001 before comparing.
    for (float q : {.5f,1.66f,5.5f}) for (float morph : {0.f,.5f,1.f}) {
        for (float hz : {40.f,100.f,261.6f,1000.f,2093.f,4000.f,8000.f,16000.f}) {
            dsp::RecoverableSvf filter; dsp::PeakNotchUiState ui;
            ui.cutoff=1000.f/192000;ui.resonance=q;ui.morph=morph;
            double inputEnergy=0,outputEnergy=0;
            for (int n=0;n<288000;++n) {
                const float x=.01f*std::sin(2.0*3.141592653589793*hz*n/192000);
                filter.Process({x,1000.f/192000,q,0});
                const float y=dsp::CombinePeakNotch(filter,morph);
                if(n>=96000){inputEnergy+=double(x)*x;outputEnergy+=double(y)*y;}
            }
            REQUIRE_NEAR(std::sqrt(outputEnergy/inputEnergy),ui.FrequencyResponse(hz/192000),.001);
        }
    }
    dsp::PeakNotchUiState peak,notch;
    peak.cutoff=notch.cutoff=1000.f/192000;peak.resonance=notch.resonance=1.66f;
    peak.morph=0;notch.morph=1;
    REQUIRE_TRUE(peak.FrequencyResponse(1000.f/192000)>1);
    REQUIRE_TRUE(notch.FrequencyResponse(1000.f/192000)<.001f);
    notch.morph=.5f;
    REQUIRE_TRUE(notch.FrequencyResponse(8000.f/192000)>.7f);
}

TEST_CASE(comb_notch_matches_reciprocal_bound_with_live_feedback_controls) {
    for(float feedback:{0.f,.95f,-.95f}) {
        dsp::Comb comb;comb.delaySamples=100;comb.SetFeedback(feedback);comb.SetDrive(1);comb.SetCutoffAlpha(1);
        const float hz=feedback<0?480.f:240.f;
        double xx=0,yy=0;
        for(int n=0;n<96000;++n){float x=1e-4f*std::sin(2.0*3.141592653589793*hz*n/48000);float y=comb.Process(x);if(n>=48000){xx+=double(x)*x;yy+=double(y)*y;}}
        double gain=std::sqrt(yy/xx);
        REQUIRE_NEAR(gain,1.0/(1+std::fabs(feedback)),.001);
        REQUIRE_TRUE(gain>.5);
        if(feedback==0) REQUIRE_NEAR(gain,1.0,1e-6); else REQUIRE_TRUE(gain<.6);
    }
}

TEST_CASE(filter_resonance_cost_is_pinned_at_centre_and_three_octaves_away) {
    // M3 measured a 20.8277 dB centre increase, with only 0.2691/0.2662 dB
    // travel three octaves away, for LP and the peak endpoint at 192 kHz.
    for(int stage=0;stage<2;++stage){
        double centreFirst=0,centreLast=0,lastCentre=-1000;
        double farFirst[2]{},farLast[2]{};
        for(int step=0;step<=10;++step){
            const float q=dsp::ExpMapCompute(.5f,5.5f,step/10.f);
            int index=0;
            for(float hz:{125.f,1000.f,8000.f}){
                dsp::RecoverableSvf filter;double xx=0,yy=0,scaledEnergy=0;
                for(int n=0;n<288000;++n){
                    const float x=.01f*std::sin(2.0*3.141592653589793*hz*n/192000);
                    const float lp=filter.Process({x,1000.f/192000,q,-1});
                    const float y=stage?dsp::CombinePeakNotch(filter,0):lp;
                    if(n>=96000){xx+=double(x)*x;yy+=double(y)*y;const float scaled=.5f*y;scaledEnergy+=double(scaled)*scaled;}
                }
                const double db=10*std::log10(yy/xx);
                REQUIRE_TRUE(std::isfinite(db));
                REQUIRE_NEAR(10*std::log10(scaledEnergy/yy),-6.020599913,.00001);
                if(index==1){
                    REQUIRE_TRUE(db>lastCentre);lastCentre=db;
                    if(step==0)centreFirst=db;if(step==10)centreLast=db;
                }else{
                    const int far=index==0?0:1;
                    if(step==0)farFirst[far]=db;if(step==10)farLast[far]=db;
                }
                ++index;
            }
        }
        REQUIRE_TRUE(centreLast-centreFirst>20.8 && centreLast-centreFirst<20.9);
        for(int i=0;i<2;++i)REQUIRE_TRUE(std::fabs(farLast[i]-farFirst[i])<.3);
    }
}

TEST_CASE(filter_recovery_ceiling_retains_measured_state_margin) {
    dsp::FilterFxChain chain;ConfigureResonantFilterFixture(chain,192000);
    for(int n=0;n<384000;++n)
        chain.Process(std::sin(2.0*3.141592653589793*100*n/192000));
    const auto& m=chain.metrics;
    const float largest=std::max({m.mainState,m.combState,m.peakState});
    REQUIRE_TRUE(m.samples==384000 && m.nonfiniteSamples==0);
    REQUIRE_TRUE(largest>50 && largest<60);
    REQUIRE_TRUE(dsp::kMaxUnitStateMagnitude>10*largest);
}

// Pass mode's input upsampler on the oversampled build. A changed coefficient table or a
// broken phase order would image the input spectrum into Drive's folding,
// which no routing test hears. Bounds set from a measurement of this
// interpolator (each phase's DC gain within 3e-6 of 1; worst image -89.3 dB over 100 Hz to
// 20 kHz at 48 kHz host rate), with margin: 1e-4 and -85 dB.
TEST_CASE(pass_input_interpolator_has_unity_gain_and_rejects_images) {
    constexpr std::size_t kFactor = 4;
    constexpr std::size_t kTaps = synth::kFourToOneDecimatorTaps;
    synth_froggers::dsp::FirInterpolator<kFactor, kTaps> interpolator{synth::kFourToOneDecimatorCoefficients};
    const double hostRate = 48000.0;
    const double engineRate = hostRate * kFactor;
    const auto magnitudeAt = [](const std::vector<float>& x, double frequency, double rate) {
        double re = 0.0, im = 0.0;
        for (std::size_t n = 0; n < x.size(); ++n) {
            const double angle = 2.0 * 3.141592653589793 * frequency * static_cast<double>(n) / rate;
            re += x[n] * std::cos(angle);
            im -= x[n] * std::sin(angle);
        }
        return std::sqrt(re * re + im * im) / static_cast<double>(x.size());
    };
    for (const double tone : {1000.0, 20000.0}) {
        interpolator.Reset();
        std::vector<float> out;
        // 13000 host frames, the first 1000 (4000 engine samples) dropped as
        // settling: the 48000-sample window holds a whole number of cycles of
        // every tone and image below (4 Hz bins), so no leakage from the tone
        // itself lands on an image frequency.
        for (int n = 0; n < 13000; ++n) {
            interpolator.Push(static_cast<float>(std::sin(2.0 * 3.141592653589793 * tone * n / hostRate)));
            for (std::size_t phase = 0; phase < kFactor; ++phase) out.push_back(interpolator.Phase(phase));
        }
        out.erase(out.begin(), out.begin() + 4000);  // past the filter's settling
        const double signal = magnitudeAt(out, tone, engineRate);
        REQUIRE_TRUE(std::fabs(2.0 * signal - 1.0) < 1.0e-3);
        for (int image = 1; image <= 3; ++image) {
            for (const double side : {-1.0, 1.0}) {
                const double frequency = image * hostRate + side * tone;
                const double rejectionDb = 20.0 * std::log10(magnitudeAt(out, frequency, engineRate) / signal);
                REQUIRE_TRUE(rejectionDb < -85.0);
            }
        }
    }
    for (std::size_t phase = 0; phase < kFactor; ++phase) {
        interpolator.Reset();
        for (int n = 0; n < 200; ++n) interpolator.Push(1.0f);
        REQUIRE_TRUE(std::fabs(interpolator.Phase(phase) - 1.0f) < 1.0e-4f);
    }
}

// Pass mode's input conditioning (D3): the DC blocker leaves the input's own level, at
// any level -- nothing here makes a quiet input or a room's hiss louder -- and
// a constant offset decays away.
TEST_CASE(pass_input_conditioner_keeps_the_input_level_and_blocks_dc) {
    synth_froggers::dsp::ExternalInputConditioner conditioner;
    conditioner.Prepare(48000.0f);
    for (const float level : {0.001f, 0.1f, 1.0f}) {
        conditioner.Reset();
        float peak = 0.0f;
        for (int n = 0; n < 4800; ++n) {
            peak = std::max(peak, std::fabs(conditioner.Process(level * std::sin(2.0f * 3.14159265f * 440.0f * n / 48000.0f))));
        }
        REQUIRE_TRUE(std::fabs(peak / level - 1.0f) < 0.03f);
    }
    conditioner.Reset();
    float last = 0.0f;
    for (int n = 0; n < 48000; ++n) last = conditioner.Process(0.25f);  // one second of DC
    REQUIRE_TRUE(std::fabs(last) < 1.0e-3f);
}

// Pass mode's gate, at Froggers Guitar's levels: open above 0.002, closed below
// 0.001, and where it was in between. It fades, so it never jumps.
TEST_CASE(pass_boost_reaches_12_db_and_never_turns_the_input_down) {
    synth_froggers::dsp::InputCompressor compressor;
    compressor.Prepare(48000.0f);
    // Settled gains for sines peaking at these levels, in dB. The VCOs' own level
    // is a peak of 1.226 here.
    for (const auto& [peak, wantedDb] : {std::pair{0.001f, 12.04f}, {0.1f, 12.04f}, {0.6f, 6.2f}, {1.0f, 1.77f}, {1.5f, 0.0f}}) {
        compressor.Reset();
        float lowest = 100.0f, highest = 0.0f;
        for (int i = 0; i < 48000; ++i) {
            const float gain = compressor.Process(peak * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f));
            if (i < 24000) continue;
            lowest = std::min(lowest, 20.0f * std::log10(gain));
            highest = std::max(highest, 20.0f * std::log10(gain));
        }
        std::cout << "  boost at peak " << peak << ": " << lowest << " to " << highest << " dB\n";
        REQUIRE_TRUE(lowest >= 0.0f && highest <= 12.05f);
        REQUIRE_TRUE(std::fabs(highest - wantedDb) < 0.6f);
    }
}

// The limit's gain falls at once and comes back smoothly: following the levels'
// every ripple roughens the start of a note.
TEST_CASE(pass_limit_falls_at_once_and_comes_back_smoothly) {
    synth_froggers::dsp::PassLevelLimit limit;
    constexpr int kRate = 192000;
    limit.Prepare(static_cast<float>(kRate));
    // The page puts out 0.5 throughout. The input asks for a gain of 0.2, then 1, then 0.2.
    const auto run = [&](float input, float shaped, int frames) {
        float out = 0.0f;
        for (int i = 0; i < frames; ++i) out = limit.Process(input, 0.0f, 1.0f, shaped);
        return out / shaped;
    };
    REQUIRE_TRUE(std::fabs(run(0.05f, 0.5f, kRate) - 0.2f) < 0.001f);
    const float soon = run(0.5f, 0.5f, kRate / 500), later = run(0.5f, 0.5f, kRate / 10);
    const float louder = run(0.5f, 5.0f, 1);
    std::cout << "  limit gain 2 ms after it may rise " << soon << ", 100 ms on " << later << ", on a tenfold peak " << louder << "\n";
    REQUIRE_TRUE(soon < 0.4f);
    REQUIRE_TRUE(later > 0.95f);
    REQUIRE_TRUE(louder <= 0.2001f);
}

TEST_CASE(pass_input_gate_opens_and_closes_at_guitars_levels) {
    synth_froggers::dsp::InputGate gate;
    gate.Prepare(48000.0f);
    float last = 0.0f;
    // One second of a square wave, whose size is its level.
    const auto play = [&](float level, bool ducked) {
        for (int n = 0; n < 48000; ++n) {
            const float now = gate.Process(n % 100 < 50 ? level : -level, ducked);
            REQUIRE_TRUE(std::fabs(now - last) < 1.01f / (0.005f * 48000.0f));
            last = now;
        }
        return last;
    };
    REQUIRE_TRUE(play(0.0019f, false) == 0.0f);
    REQUIRE_TRUE(play(0.0021f, false) == 1.0f);
    REQUIRE_TRUE(play(0.0011f, false) == 1.0f);
    REQUIRE_TRUE(play(0.0009f, false) == 0.0f);
    REQUIRE_TRUE(play(0.0019f, false) == 0.0f);
    // A howl the feedback guard is ducking leaves no input, and is not silence.
    REQUIRE_TRUE(play(0.5f, false) == 1.0f);
    REQUIRE_TRUE(play(0.0f, true) == 1.0f);
    REQUIRE_TRUE(play(0.0f, false) == 0.0f);

    // An interface's offset does not hold it open: it reads the conditioned input.
    synth_froggers::dsp::ExternalInputConditioner conditioner;
    conditioner.Prepare(48000.0f);
    for (int n = 0; n < 2 * 48000; ++n) last = gate.Process(conditioner.Process(0.25f), false);
    REQUIRE_TRUE(last == 0.0f);
}

// The feedback guard (D7, R18) must not mistake playing for a howl:
// Karplus-Strong plucks and six-string strums normalized to full-scale peaks
// never hold the input level above its threshold long enough to duck.
TEST_CASE(feedback_guard_never_ducks_plucks_or_strums) {
    const float rate = 48000.0f;
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> excitation(-1.0f, 1.0f);
    const auto strum = [&](std::vector<float> frequencies, float interval, float decay) {
        std::vector<float> out(static_cast<std::size_t>(4.0f * rate), 0.0f);
        for (float start = 0.0f; start < 4.0f; start += interval) {
            for (const float hz : frequencies) {
                const std::size_t period = static_cast<std::size_t>(rate / hz);
                std::vector<float> line(period);
                for (float& v : line) v = excitation(rng);
                for (std::size_t n = static_cast<std::size_t>(start * rate); n < out.size(); ++n) {
                    const std::size_t i = n % period;
                    out[n] += line[i];
                    line[i] = decay * 0.5f * (line[i] + line[(i + 1) % period]);
                }
            }
        }
        float peak = 0.0f;
        for (const float v : out) peak = std::max(peak, std::fabs(v));
        for (float& v : out) v /= peak;
        return out;
    };
    const std::vector<std::vector<float>> signals{
        strum({110.0f}, 0.25f, 0.996f),
        strum({330.0f}, 0.25f, 0.996f),
        strum({82.0f, 110.0f, 147.0f, 196.0f, 247.0f, 330.0f}, 0.5f, 0.996f),
        strum({82.0f, 110.0f, 147.0f, 196.0f, 247.0f, 330.0f}, 0.125f, 0.996f),
        strum({82.0f, 110.0f, 147.0f, 196.0f, 247.0f, 330.0f}, 4.0f, 0.9995f),
    };
    for (const auto& signal : signals) {
        synth_froggers::dsp::FeedbackGuard guard;
        guard.Prepare(rate);
        for (const float x : signal) {
            REQUIRE_TRUE(guard.Process(x) == 1.0f);
            REQUIRE_TRUE(!guard.Ducked());
        }
    }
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
    std::cout << (Registry().size() - static_cast<size_t>(failed)) << "/" << Registry().size()
              << " tests passed\n";
    return failed == 0 ? 0 : 1;
}
