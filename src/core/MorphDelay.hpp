#pragma once

// The Guitar Delay page's engine (design.md sections 1, 3, 4, 6), conventional reader only.
// Header-only, no daisy headers, no allocation: the caller lends 2^19 floats of history
// storage (SDRAM on hardware). Task 3.2 builds the history buffer, the three-tap conventional
// reader with the PTCH LFO, the feedback protector and the wet-output saturator. The diffuser
// (task 3.3) and the granular reader (task 3.4) have named stages below that are identities for now.
//
// Per sample: read -> wet -> feedback protector -> write(input + feedback).
// SetParams runs once per block; Process runs per sample.

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "DelayMappings.hpp"
#include "SDDSine.hpp"

class MorphDelay
{
public:
    static constexpr uint32_t kCapacity = 1u << 19;      // 524,288 floats, 10.92 s at 48 kHz
    static constexpr uint32_t kMask = kCapacity - 1;
    static constexpr double kGuard = 2.0;                // G: interpolation reads floor and floor+1
    static constexpr double kAgeSmooth = 0.00007;        // per-sample one-pole on age (design 4), tau ~ 0.298 s
    static constexpr double kLfoHz = 0.5;
    static constexpr float kDcBlockR = 0.998691f;        // 10 Hz at 48 kHz
    static constexpr float kSatKnee = 0.5f;              // identity up to here
    static constexpr float kSatCeiling = 0.95f;          // asymptote of the knee; below 1.0

    // Soft saturator, used on the feedback path and the wet output. TanhSaturator's
    // small-signal gain is 0.9818 at 0.25 FS (1.8 % low, measured in the test), so it is
    // not used: identity for |x| <= 0.5, then a tanh knee with matching slope that
    // approaches 0.95 and never reaches it.
    static float SoftSaturate(float x)
    {
        float a = std::fabs(x);
        if (a <= kSatKnee)
        {
            return x;
        }
        constexpr float range = kSatCeiling - kSatKnee;
        float y = kSatKnee + range * std::tanh((a - kSatKnee) / range);
        return std::copysign(y, x);
    }

    // Storage must hold kCapacity floats; the engine never owns or grows it.
    void Init(float* storage, float sampleRate)
    {
        m_buf = storage;
        m_fs = sampleRate;
        Clear();
    }

    // Zeroes the history and every state, and makes the next SetParams snap its smoothers.
    void Clear()
    {
        std::fill(m_buf, m_buf + kCapacity, 0.0f);
        m_wp = 0;
        m_written = 0;
        m_dcX1 = 0.0f;
        m_dcY1 = 0.0f;
        m_phase = 0.0;
        m_primed = false;
#ifdef FROGGERS_TEST_INSTRUMENTATION
        m_readCount = 0;
        m_ageViolations = 0;
#endif
    }

    // Normalized x values after mod and fuego. DIFF (task 3.3), SIZE's grain meaning,
    // GRAN's grain side and PTCH's increment (task 3.4) are not used yet.
    void SetParams(float time, float fdbk, float diff, float gran, float size, float ptch, float sprd)
    {
        (void)diff;
        double timeSamples = static_cast<double>(DelayMappings::TimeSeconds(time)) * m_fs;
        m_timeTarget = timeSamples;
        m_lapTarget = static_cast<double>(DelayMappings::Clamp01(size)) * (timeSamples - kGuard);
        m_sprdTarget = DelayMappings::Clamp01(sprd);
        m_depthTarget = static_cast<double>(DelayMappings::PtchLfoDepthMs(ptch)) * 0.001 * m_fs;
        m_fbGain = DelayMappings::FeedbackGain(fdbk);
        m_morph = DelayMappings::Morph(gran);
        if (!m_primed)
        {
            m_time = m_timeTarget;
            m_lap = m_lapTarget;
            m_sprd = m_sprdTarget;
            m_depth = m_depthTarget;
            m_primed = true;
        }
    }

    // One sample in, the wet signal out (bounded by kSatCeiling).
    float Process(float input)
    {
        if (!std::isfinite(input))
        {
            input = 0.0f;
        }

        m_time += kAgeSmooth * (m_timeTarget - m_time);
        m_lap += kAgeSmooth * (m_lapTarget - m_lap);
        m_sprd += kAgeSmooth * (m_sprdTarget - m_sprd);
        m_depth += kAgeSmooth * (m_depthTarget - m_depth);

        double lfo = m_depth * SDDSine::Evaluate(static_cast<float>(m_phase));
        m_phase += kLfoHz / m_fs;
        m_phase -= std::floor(m_phase);

        // Tap ratios 1, 1 + 0.25 s, 1 + 0.75 s; weights 1 - 2s/3, s/3, s/3 (sum 1).
        const double ratio[3] = {1.0, 1.0 + 0.25 * m_sprd, 1.0 + 0.75 * m_sprd};
        const double weight[3] = {1.0 - 2.0 * m_sprd / 3.0, m_sprd / 3.0, m_sprd / 3.0};
        float conv = 0.0f;
        for (int k = 0; k < 3; ++k)
        {
            double age = ClampAge(m_time * ratio[k] - m_lap + lfo);
#ifdef FROGGERS_TEST_INSTRUMENTATION
            m_tapAge[k] = age;
#endif
            conv += static_cast<float>(weight[k]) * Read(age);
        }

        float gran = 0.0f;                               // task 3.4 fills the granular reader
        float morphed = conv + m_morph * (gran - conv);
        float wet = Diffuse(morphed);

        float fb = Protect(m_fbGain * wet);
        float out = SoftSaturate(wet);

        m_buf[m_wp] = input + fb;
        m_wp = (m_wp + 1) & kMask;
        if (m_written < kCapacity)
        {
            ++m_written;
        }
#ifdef FROGGERS_TEST_INSTRUMENTATION
        m_wet = out;
        m_lastFeedback = fb;
#endif
        return out;
    }

    uint32_t Written() const { return m_written; }

#ifdef FROGGERS_TEST_INSTRUMENTATION
    float LastWet() const { return m_wet; }
    float LastFeedback() const { return m_lastFeedback; }
    double TapAge(int k) const { return m_tapAge[k]; }
    uint64_t ReadCount() const { return m_readCount; }
    uint64_t AgeViolations() const { return m_ageViolations; }
    const float* History() const { return m_buf; }
#endif

private:
    static double ClampAge(double age)
    {
        return std::min(std::max(age, kGuard), static_cast<double>(kCapacity) - kGuard);
    }

    // Linear-interpolated read `age` samples behind the write head (age 1 = the last written sample).
    float Read(double age) const
    {
#ifdef FROGGERS_TEST_INSTRUMENTATION
        ++m_readCount;
        if (age < kGuard || age > static_cast<double>(kCapacity) - kGuard)
        {
            ++m_ageViolations;
        }
#endif
        uint32_t whole = static_cast<uint32_t>(age);
        float frac = static_cast<float>(age - static_cast<double>(whole));
        float a = m_buf[(m_wp - whole) & kMask];
        float b = m_buf[(m_wp - whole - 1) & kMask];
        return a + frac * (b - a);
    }

    // Task 3.3: four all-pass stages, applied to the morphed wet signal (design 1, C1).
    // Identity here, so with SIZE > 0 the echo arrives L_ap early until the diffuser lands.
    float Diffuse(float x) { return x; }

    // DC blocker, soft saturator, finite guard (design 6). A non-finite sample becomes 0 and
    // resets the blocker so it cannot poison later samples.
    float Protect(float x)
    {
        if (!std::isfinite(x))
        {
            m_dcX1 = 0.0f;
            m_dcY1 = 0.0f;
            return 0.0f;
        }
        float y = x - m_dcX1 + kDcBlockR * m_dcY1;
        m_dcX1 = x;
        m_dcY1 = y;
        return SoftSaturate(y);
    }

    float* m_buf = nullptr;
    float m_fs = 48000.0f;
    uint32_t m_wp = 0;
    uint32_t m_written = 0;

    double m_time = 0.0, m_timeTarget = 0.0;             // TIME in samples
    double m_lap = 0.0, m_lapTarget = 0.0;               // L_ap in samples
    double m_sprd = 0.0, m_sprdTarget = 0.0;
    double m_depth = 0.0, m_depthTarget = 0.0;           // LFO depth in samples
    double m_phase = 0.0;
    float m_fbGain = 0.0f;
    float m_morph = 0.0f;
    bool m_primed = false;

    float m_dcX1 = 0.0f;
    float m_dcY1 = 0.0f;

#ifdef FROGGERS_TEST_INSTRUMENTATION
    float m_wet = 0.0f;
    float m_lastFeedback = 0.0f;
    double m_tapAge[3] = {0.0, 0.0, 0.0};
    mutable uint64_t m_readCount = 0;
    mutable uint64_t m_ageViolations = 0;
#endif
};
