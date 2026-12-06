#pragma once

// Knob-to-value mappings for the Guitar Delay page (design.md section 2). Every
// function takes the normalized value x after mod and fuego, clamps it to
// [0, 1], and is a pure function of it. They use std::pow/exp2/sinh, so call
// them at block rate or at grain spawn, never per sample.

#include <algorithm>
#include <cmath>

namespace DelayMappings
{
// sinh(2.5), the PTCH normalizer. Precomputed so the shape is one sinh per call.
constexpr float kPtchK = 2.5f;
constexpr float kSinhK = 6.0502044810397875f;

inline float Clamp01(float x)
{
    return std::min(1.0f, std::max(0.0f, x));
}

// TIME: 1 ms * 5000^x, in seconds.
inline float TimeSeconds(float x)
{
    return 0.001f * std::pow(5000.0f, Clamp01(x));
}

// FDBK: 1.10 * (1 - (1 - x)^2); unity gain at x = 0.698489.
inline float FeedbackGain(float x)
{
    float inv = 1.0f - Clamp01(x);
    return 1.10f * (1.0f - inv * inv);
}

// DIFF: all-pass coefficient, 0.75 * x.
inline float DiffusionCoefficient(float x)
{
    return 0.75f * Clamp01(x);
}

// GRAN: morph between the conventional and granular readers, x itself.
inline float Morph(float x)
{
    return Clamp01(x);
}

// SIZE (granular): grain duration 5 ms * 100^x, in seconds. The conventional
// all-pass length fraction L_ap / (TIME - G) is x itself and needs no mapping.
inline float GrainSeconds(float x)
{
    return 0.005f * std::pow(100.0f, Clamp01(x));
}

// PTCH: bipolar shape b = sinh(2.5 (2x - 1)) / sinh(2.5), in [-1, 1], b(0.5) = 0.
inline float PtchBipolar(float x)
{
    return std::sinh(kPtchK * (2.0f * Clamp01(x) - 1.0f)) / kSinhK;
}

// PTCH LFO depth on the conventional reader's tap ages: 5 ms * b, in milliseconds.
inline float PtchLfoDepthMs(float x)
{
    return 5.0f * PtchBipolar(x);
}

// PTCH transposition: 24 st * b.
inline float PtchSemitones(float x)
{
    return 24.0f * PtchBipolar(x);
}

// PTCH granular playback increment r = 2^(st / 12): 0.25 .. 4.0, exactly 1 at the centre.
inline float PtchIncrement(float x)
{
    return std::exp2(PtchSemitones(x) / 12.0f);
}

// Inverse of PtchBipolar: the knob value x that gives bipolar value b (clamped to [-1, 1]).
inline float PtchInverse(float b)
{
    b = std::min(1.0f, std::max(-1.0f, b));
    return 0.5f * (1.0f + std::asinh(b * kSinhK) / kPtchK);
}
}
