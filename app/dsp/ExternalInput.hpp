#pragma once

// The external input's path into the chain in Pass mode
// (openspec/specs/froggers-external-pass-through/spec.md, D3 and D4).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "EnvelopeFollowers.hpp"  // dsp::SingleEnvelopeFollower, the feedback guard's level.

namespace synth_froggers::dsp {

// D3, R21: a DC blocker and nothing else, so the input keeps the level its
// interface gave it: a one-pole high-pass at kDcCutoffHz, so an interface's
// offset does not push the chain's nonlinear stages off centre. Runs once per
// host frame.
struct ExternalInputConditioner {
    static constexpr float kDcCutoffHz = 10.0f;

    void Prepare(float hostSampleRate) {
        dcPole_ = std::exp(-2.0f * 3.14159265358979f * kDcCutoffHz / hostSampleRate);
        Reset();
    }

    void Reset() {
        previousInput_ = 0.0f;
        previousOutput_ = 0.0f;
    }

    float Process(float input) {
        const float dcBlocked = input - previousInput_ + dcPole_ * previousOutput_;
        previousInput_ = input;
        previousOutput_ = dcBlocked;
        return dcBlocked;
    }

private:
    float dcPole_ = 0.0f;
    float previousInput_ = 0.0f;
    float previousOutput_ = 0.0f;
};

// D4: raises the host-rate input to the oversampled engine rate. A polyphase
// FIR built from the same coefficients the output decimator uses
// (synth::kFourToOneDecimatorCoefficients), so input and output share one
// low-pass; the coefficients are scaled by Factor because zero-stuffing
// divides the passband gain by Factor. Push() once per host frame, then
// Phase(p) for p = 0 .. Factor-1, one per engine frame.
template <std::size_t Factor, std::size_t Taps>
class FirInterpolator {
    static constexpr std::size_t kHistory = (Taps + Factor - 1) / Factor;

public:
    explicit FirInterpolator(const std::array<double, Taps>& coefficients) {
        for (std::size_t i = 0; i < Taps; ++i) {
            coefficients_[i] = static_cast<float>(coefficients[i] * static_cast<double>(Factor));
        }
    }

    void Reset() {
        history_.fill(0.0f);
        newest_ = 0;
    }

    void Push(float hostSample) {
        newest_ = newest_ == 0 ? kHistory - 1 : newest_ - 1;
        history_[newest_] = hostSample;
    }

    float Phase(std::size_t phase) const {
        float sum = 0.0f;
        std::size_t index = newest_;
        for (std::size_t tap = phase; tap < Taps; tap += Factor) {
            sum += coefficients_[tap] * history_[index];
            index = index + 1 == kHistory ? 0 : index + 1;
        }
        return sum;
    }

private:
    std::array<float, Taps> coefficients_{};
    std::array<float, kHistory> history_{};
    std::size_t newest_ = 0;
};

// D7: stops a mic -> speaker -> mic loop. A howl holds the raw input's level
// high without a break; plucked and strummed strings, even peaking at full
// scale, do not (measured: a howl keeps SingleEnvelopeFollower at 0.68 or more,
// strums never hold it above 0.5 at all). Level above kThreshold for
// kHoldSeconds ducks the input to silence; it comes back once the level has
// stayed below kThreshold for the release time. A loop that is still there
// rebuilds on every release, so each trip doubles the release time, from
// kReleaseSeconds up to kMaxReleaseSeconds (R19); Reset(), when Pass turns on,
// starts it over. A sustained loud note may be
// ducked too, which the owner accepted (R18). Runs once per host frame.
class FeedbackGuard {
public:
    static constexpr float kThreshold = 0.5f;
    static constexpr float kHoldSeconds = 0.05f;
    static constexpr float kReleaseSeconds = 1.0f;
    static constexpr float kMaxReleaseSeconds = 32.0f;
    static constexpr float kDuckRampSeconds = 0.01f;
    static constexpr float kRestoreRampSeconds = 0.5f;

    void Prepare(float hostSampleRate) {
        follower_.SetSampleRate(hostSampleRate);
        holdFrames_ = static_cast<std::size_t>(kHoldSeconds * hostSampleRate);
        firstReleaseFrames_ = static_cast<std::size_t>(kReleaseSeconds * hostSampleRate);
        maxReleaseFrames_ = static_cast<std::size_t>(kMaxReleaseSeconds * hostSampleRate);
        duckStep_ = 1.0f / (kDuckRampSeconds * hostSampleRate);
        restoreStep_ = 1.0f / (kRestoreRampSeconds * hostSampleRate);
        Reset();
    }

    void Reset() {
        follower_.level = 0.0f;
        framesAbove_ = framesBelow_ = 0;
        releaseFrames_ = firstReleaseFrames_;
        ducked_ = tripped_ = false;
        gain_ = 1.0f;
    }

    // `rawInput` is the routed input before conditioning; returns the gain to
    // apply to the conditioned input for this frame.
    float Process(float rawInput) {
        const bool loud = follower_.Process(rawInput) > kThreshold;
        framesAbove_ = loud ? framesAbove_ + 1 : 0;
        framesBelow_ = loud ? 0 : framesBelow_ + 1;
        if (framesAbove_ >= holdFrames_) {
            if (!ducked_ && tripped_) releaseFrames_ = std::min(2 * releaseFrames_, maxReleaseFrames_);
            ducked_ = tripped_ = true;
        } else if (framesBelow_ >= releaseFrames_) {
            ducked_ = false;
        }
        gain_ = ducked_ ? std::max(0.0f, gain_ - duckStep_) : std::min(1.0f, gain_ + restoreStep_);
        return gain_;
    }

    bool Ducked() const { return ducked_; }

private:
    SingleEnvelopeFollower follower_;
    std::size_t holdFrames_ = 0, firstReleaseFrames_ = 0, maxReleaseFrames_ = 0, releaseFrames_ = 0;
    std::size_t framesAbove_ = 0, framesBelow_ = 0;
    float duckStep_ = 0.0f, restoreStep_ = 0.0f, gain_ = 1.0f;
    bool ducked_ = false, tripped_ = false;
};

// Froggers Guitar's input gate (src/core/FroggersEngine.hpp, m_extGate): while
// nothing is coming in, Pass plays the plain VCO mix. Runs once per host frame
// on the conditioned input, before the feedback guard's gain.
class InputGate {
public:
    static constexpr float kOpenLevel = 0.002f;
    static constexpr float kCloseLevel = 0.001f;
    static constexpr float kLevelHz = 5.0f;
    static constexpr float kFadeSeconds = 0.005f;

    void Prepare(float hostSampleRate) {
        levelCoeff_ = 1.0f - std::exp(-2.0f * 3.14159265358979f * kLevelHz / hostSampleRate);
        fadeStep_ = 1.0f / (kFadeSeconds * hostSampleRate);
        Reset();
    }

    void Reset() {
        level_ = openness_ = 0.0f;
        open_ = false;
    }

    // How much of the input's mix to use in place of the VCO mix, 0 to 1. A
    // ducked howl is not silence: closing on it would bring the VCOs in, the
    // microphone would hear them, and the two would take turns.
    float Process(float conditionedInput, bool guardDucked) {
        level_ += (std::fabs(conditionedInput) - level_) * levelCoeff_;
        if (level_ > kOpenLevel) {
            open_ = true;
        } else if (level_ < kCloseLevel && !guardDucked) {
            open_ = false;
        }
        openness_ = open_ ? std::min(1.0f, openness_ + fadeStep_) : std::max(0.0f, openness_ - fadeStep_);
        return openness_;
    }

private:
    float levelCoeff_ = 1.0f, fadeStep_ = 1.0f, level_ = 0.0f, openness_ = 0.0f;
    bool open_ = false;
};

// D8, R22: in Pass, the Drive and Filter pages shape the input without turning
// it up. The VCOs reach those pages already loud, so their gain mostly meets a
// ceiling; the same gain lifts a quiet input, a room's hiss or a microphone by
// tens of dB. Follows the level of the input's share of the chain and of the
// Filter page's output, and scales that output down so it stays within kMaxGain
// of the input; it never turns anything up. Both followers share their times, so
// a page that leaves the level alone is left alone. Runs once per engine frame.
//
// The plain VCOs are not limited, but Drive and the Filter page go on holding
// what they made of the input after the gate shuts. So the limit takes hold with
// the gate and lets go only as the VCOs sound: with none sounding it stays, and
// what those pages still hold dies away unheard.
struct PassLevelLimit {
    static constexpr float kMaxGain = 2.0f;  // +6 dB
    static constexpr float kAttackSeconds = 0.002f;
    static constexpr float kReleaseSeconds = 0.1f;
    static constexpr float kLetGoSeconds = 0.02f;  // of VCOs at full scale

    void Prepare(float engineSampleRate) {
        letGoStep_ = 1.0f / (kLetGoSeconds * engineSampleRate);
        attackCoeff_ = 1.0f - std::exp(-1.0f / (kAttackSeconds * engineSampleRate));
        releaseCoeff_ = 1.0f - std::exp(-1.0f / (kReleaseSeconds * engineSampleRate));
        Reset();
    }

    void Reset() { inputLevel_ = outputLevel_ = hold_ = 0.0f; }

    // `inputShare` is what the input puts into the chain, and `openness` how far
    // the gate is open.
    float Process(float inputShare, float vcoMix, float openness, float shaped) {
        Follow(inputLevel_, inputShare);
        Follow(outputLevel_, shaped);
        hold_ = std::max(openness, hold_ - std::fabs(vcoMix) * letGoStep_);
        if (!std::isfinite(inputLevel_) || !std::isfinite(outputLevel_)) {
            inputLevel_ = outputLevel_ = 0.0f;
            return 0.0f;
        }
        const float allowed = kMaxGain * inputLevel_;
        const float limited = outputLevel_ > allowed ? shaped * (allowed / outputLevel_) : shaped;
        return shaped + hold_ * (limited - shaped);
    }

private:
    void Follow(float& level, float x) const {
        const float target = std::fabs(x);
        level += (target - level) * (target > level ? attackCoeff_ : releaseCoeff_);
    }

    float attackCoeff_ = 1.0f, releaseCoeff_ = 1.0f, letGoStep_ = 1.0f;
    float inputLevel_ = 0.0f, outputLevel_ = 0.0f, hold_ = 0.0f;
};

// D2: Pass mode's chain input, as Froggers Guitar mixes it
// (src/core/FroggersEngine.hpp, MixExternalAndOsc): the conditioned input
// dry at 7/12 plus 5/12 of the input ringed against the VCO mix. Here the VCO
// mix is the enveloped, balanced one (dsp::MixOscVoices via
// RouteEnvelopeBank), so the Envelope page shapes the ring term (R11 keeps
// the Ringmod knobs as they are).
inline float PassChainInput(float conditionedInput, float envelopedVcoMix) {
    constexpr float kDryWeight = 7.0f / 12.0f;
    constexpr float kRingWeight = 5.0f / 12.0f;
    return kDryWeight * conditionedInput + kRingWeight * conditionedInput * envelopedVcoMix;
}

}  // namespace synth_froggers::dsp
