#pragma once

// The Guitar Delay page's engine (design.md sections 1, 3, 4, 6), conventional reader only.
// Header-only, no daisy headers, no allocation: the caller lends 2^19 floats of history
// storage and four all-pass buffers (SDRAM on hardware). Task 3.2 builds the history buffer, the
// three-tap conventional reader with the PTCH LFO, the feedback protector and the wet-output
// saturator. Task 3.3 adds the four-stage Schroeder diffuser (design 1, C1, C2). Task 3.4 adds the
// eight-voice granular reader with the closed-form read guard and pool policy (design 5), and the
// linear GRAN morph wet = (1 - g) conv + g gran, so both endpoints are bit-exact.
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
    // Diffuser (design 1, C2): stage lengths M_i = round(f_i * L_ap), f_i = Dattorro 142:107:379:277.
    static constexpr int kStages = 4;
    static constexpr uint32_t kApSize[kStages] = {65536, 32768, 131072, 131072};   // power-of-two buffers
    static constexpr double kApRatio[kStages] = {142.0 / 905.0, 107.0 / 905.0, 379.0 / 905.0, 277.0 / 905.0};
    static constexpr float kApCoeffMax = 0.75f;          // g = 0.75 * DIFF
    static constexpr float kDcBlockR = 0.998691f;        // 10 Hz at 48 kHz
    static constexpr float kSatKnee = 0.5f;              // identity up to here
    static constexpr float kSatCeiling = 0.95f;          // asymptote of the knee; below 1.0
    // Granular reader (design 5).
    static constexpr int kVoices = 8;
    static constexpr int kHannSize = 1024;
    static constexpr double kGrainOverlap = 4.0;         // spawn interval d / 4
    static constexpr float kGrainGain = 0.5f;            // Hann at hop d/4 sums to 2
    static constexpr uint32_t kRngSeed = 2463534242u;    // fixed xorshift32 seed, reseeded by Clear()
    static constexpr double kMorphSnap = 1e-6;           // GRAN snaps to its target within this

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

    // `storage` must hold kCapacity floats and `ap[i]` kApSize[i] floats; the engine never owns
    // or grows them.
    void Init(float* storage, float* const ap[kStages], float sampleRate)
    {
        m_buf = storage;
        for (int i = 0; i < kStages; ++i)
        {
            m_ap[i] = ap[i];
        }
        m_fs = sampleRate;
        m_lfoInc = kLfoHz / static_cast<double>(m_fs);
        for (int i = 0; i < kHannSize; ++i)
        {
            m_hann[i] = 0.5f * (1.0f - std::cos(6.28318530717958647692f * static_cast<float>(i) / static_cast<float>(kHannSize - 1)));
        }
        Clear();
    }

    // Zeroes the history and every state, and makes the next SetParams snap its smoothers.
    void Clear()
    {
        std::fill(m_buf, m_buf + kCapacity, 0.0f);
        for (int i = 0; i < kStages; ++i)
        {
            std::fill(m_ap[i], m_ap[i] + kApSize[i], 0.0f);
            m_apM[i] = 0;
        }
        m_apW = 0;
        m_apSum = 0;
        m_apTurn = 0;
        m_wp = 0;
        m_written = 0;
        m_dcX1 = 0.0f;
        m_dcY1 = 0.0f;
        m_phase = 0.0;
        m_primed = false;
        m_rng = kRngSeed;
        m_spawnCountdown = 0.0;
        for (Grain& g : m_grain)
        {
            g = Grain();
        }
        m_active = 0;
#ifdef FROGGERS_TEST_INSTRUMENTATION
        m_readCount = 0;
        m_ageViolations = 0;
        m_grainReads = 0;
        m_grainViolations = 0;
        m_spawned = 0;
        m_completed = 0;
        m_busySkips = 0;
        m_noRoomSkips = 0;
        m_maxActive = 0;
#endif
    }

    // Normalized x values after mod and fuego. SIZE sets the all-pass length and the grain
    // duration, PTCH the LFO depth and the grain increment, GRAN the morph target.
    void SetParams(float time, float fdbk, float diff, float gran, float size, float ptch, float sprd)
    {
#ifdef FROGGERS_TEST_INSTRUMENTATION
        ++m_setParamsCount;
#endif
        m_apGTarget = kApCoeffMax * DelayMappings::Clamp01(diff);
        double timeSamples = static_cast<double>(DelayMappings::TimeSeconds(time)) * m_fs;
        m_timeTarget = timeSamples;
        m_lapTarget = static_cast<double>(DelayMappings::Clamp01(size)) * (timeSamples - kGuard);
        m_sprdTarget = DelayMappings::Clamp01(sprd);
        m_depthTarget = static_cast<double>(DelayMappings::PtchLfoDepthMs(ptch)) * 0.001 * m_fs;
        m_fbGain = DelayMappings::FeedbackGain(fdbk);
        m_morphTarget = static_cast<double>(DelayMappings::Morph(gran));
        m_grainN = static_cast<uint32_t>(std::max(1L, std::lround(static_cast<double>(DelayMappings::GrainSeconds(size)) * m_fs)));
        m_grainR = static_cast<double>(DelayMappings::PtchIncrement(ptch));
        if (!m_primed)
        {
            m_morph = m_morphTarget;
            m_time = m_timeTarget;
            m_lap = m_lapTarget;
            m_sprd = m_sprdTarget;
            m_depth = m_depthTarget;
            m_apG = m_apGTarget;
            m_apSum = 0;
            for (int i = 0; i < kStages; ++i)
            {
                m_apM[i] = StageLengthFor(i);
                m_apSum += m_apM[i];
            }
            m_primed = true;
        }
    }

    // One sample in, the wet signal out (bounded by kSatCeiling).
    float Process(float input)
    {
#ifdef FROGGERS_TEST_INSTRUMENTATION
        ++m_processCount;
#endif
        if (!std::isfinite(input))
        {
            input = 0.0f;
        }

        m_time += kAgeSmooth * (m_timeTarget - m_time);
        m_lap += kAgeSmooth * (m_lapTarget - m_lap);
        m_sprd += kAgeSmooth * (m_sprdTarget - m_sprd);
        m_depth += kAgeSmooth * (m_depthTarget - m_depth);
        m_apG += kAgeSmooth * (m_apGTarget - m_apG);
        {
            const double dm = m_morphTarget - m_morph;
            m_morph = std::fabs(dm) < kMorphSnap ? m_morphTarget : m_morph + kAgeSmooth * dm;
        }

        // Integer stage lengths from the smoothed L_ap, one stage per sample in round-robin, so ΣM_i
        // moves by at most one sample per sample (design C2). The straight read subtracts the actual
        // current sum, so timing stays exact whichever stage has caught up.
        {
            const int i = static_cast<int>(m_apTurn);
            m_apTurn = (m_apTurn + 1) & (kStages - 1);
            const uint32_t m = StageLengthFor(i);
            m_apSum += m - m_apM[i];
            m_apM[i] = m;
        }

        double lfo = m_depth * SDDSine::Evaluate(static_cast<float>(m_phase));
        m_phase += m_lfoInc;
        m_phase -= std::floor(m_phase);

        // Tap ratios 1, 1 + 0.25 s, 1 + 0.75 s; weights 1 - 2s/3, s/3, s/3 (sum 1).
        const double ratio[3] = {1.0, 1.0 + 0.25 * m_sprd, 1.0 + 0.75 * m_sprd};
        const double third = m_sprd * (1.0 / 3.0);
        const double weight[3] = {1.0 - 2.0 * third, third, third};
        float conv = 0.0f;
        for (int k = 0; k < 3; ++k)
        {
            double age = ClampAge(m_time * ratio[k] - static_cast<double>(m_apSum) + lfo);
#ifdef FROGGERS_TEST_INSTRUMENTATION
            m_tapAge[k] = age;
#endif
            conv += static_cast<float>(weight[k]) * ReadTap(age);
        }

        float gran = ReadGrains();
#ifdef FROGGERS_TEST_INSTRUMENTATION
        m_lastConv = conv;
        m_lastGran = gran;
        if (m_forceConvZero)
        {
            conv = 0.0f;
        }
        if (m_forceGranZero)
        {
            gran = 0.0f;
        }
#endif
        const float g = static_cast<float>(m_morph);
        float morphed = (1.0f - g) * conv + g * gran;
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
        m_morphed = morphed;
        m_diffused = wet;
        m_lastFeedback = fb;
#endif
        return out;
    }

    uint32_t Written() const { return m_written; }

    // Closed-form safe range of a grain's start age (design 5): the age A + (1 - r)n stays inside
    // [G, written - G] for every n in [0, N]. The spawn is skipped when aMin > aMax.
    struct GrainBounds { double aMin, aMax; };
    static GrainBounds GrainStartBounds(double written, double r, double N)
    {
        return {kGuard + std::max(0.0, (r - 1.0) * N), written - kGuard - std::max(0.0, (1.0 - r) * N)};
    }

#ifdef FROGGERS_TEST_INSTRUMENTATION
    // One grain read and one grain spawn, handed to the test's own hooks.
    struct GrainReadRecord { double A, r, age; uint32_t n, N, w; };
    struct GrainSpawnRecord { double aReq, a, aMin, aMax, time, apSum, sprd, u, r; uint32_t N, w; };
    using GrainReadHook = void (*)(const GrainReadRecord&);
    using GrainSpawnHook = void (*)(const GrainSpawnRecord&);
    void SetGrainReadHook(GrainReadHook h) { m_readHook = h; }
    void SetGrainSpawnHook(GrainSpawnHook h) { m_spawnHook = h; }
    void ForceReaderZero(bool conv, bool gran) { m_forceConvZero = conv; m_forceGranZero = gran; }
    float LastConv() const { return m_lastConv; }
    float LastGran() const { return m_lastGran; }
    float LastMorphed() const { return m_morphed; }
    double MorphValue() const { return m_morph; }
    int ActiveVoices() const { return m_active; }
    uint64_t GrainReads() const { return m_grainReads; }
    uint64_t GrainViolations() const { return m_grainViolations; }
    uint64_t Spawned() const { return m_spawned; }
    uint64_t Completed() const { return m_completed; }
    // Reads the running grains still owe: each grain owes N + 1 (n = 0..N, the envelope's whole table).
    uint64_t PendingReads() const
    {
        uint64_t p = 0;
        for (const Grain& g : m_grain)
        {
            p += g.active ? static_cast<uint64_t>(g.N) + 1 - g.n : 0;
        }
        return p;
    }
    uint64_t BusySkips() const { return m_busySkips; }
    uint64_t NoRoomSkips() const { return m_noRoomSkips; }
    int MaxActive() const { return m_maxActive; }
    float LastWet() const { return m_wet; }
    float LastDiffused() const { return m_diffused; }
    uint32_t StageLength(int i) const { return m_apM[i]; }
    uint32_t StageSum() const { return m_apSum; }
    float LastFeedback() const { return m_lastFeedback; }
    double TapAge(int k) const { return m_tapAge[k]; }
    uint64_t ReadCount() const { return m_readCount; }
    uint64_t AgeViolations() const { return m_ageViolations; }
    const float* History() const { return m_buf; }
    uint64_t SetParamsCount() const { return m_setParamsCount; }
    uint64_t ProcessCount() const { return m_processCount; }
#endif

private:
    struct Grain
    {
        bool active = false;
        uint32_t n = 0;          // samples read so far
        uint32_t N = 0;          // latched duration d in samples; the grain reads n = 0..N
        double r = 1.0;          // latched increment
        double A = 0.0;          // latched start age
        double envStep = 0.0;    // (kHannSize - 1) / N, set at spawn so the envelope position is a multiply
    };

    uint32_t NextRandom()
    {
        m_rng ^= m_rng << 13;
        m_rng ^= m_rng >> 17;
        m_rng ^= m_rng << 5;
        return m_rng;
    }

    // Spawns at most one grain (design 5). Clamp A_req to the closed-form safe range for the whole
    // life of the grain; skip when the range is empty or all eight voices are busy.
    void TrySpawn()
    {
        const double u = 2.0 * (static_cast<double>(NextRandom()) / 4294967296.0) - 1.0;
        Grain* slot = nullptr;
        for (Grain& g : m_grain)
        {
            if (!g.active)
            {
                slot = &g;
                break;
            }
        }
        if (slot == nullptr)
        {
#ifdef FROGGERS_TEST_INSTRUMENTATION
            ++m_busySkips;
#endif
            return;
        }
        const double N = static_cast<double>(m_grainN);
        const double r = m_grainR;
        const double D = m_sprd * (m_time * 0.5 + N);
        const double aReq = m_time - static_cast<double>(m_apSum) + u * D;
        const double w = static_cast<double>(std::min(m_written, kCapacity));
        const GrainBounds bounds = GrainStartBounds(w, r, N);
        const double aMin = bounds.aMin;
        const double aMax = bounds.aMax;
        if (aMin > aMax)                                                           // GUARD-SKIP
        {
#ifdef FROGGERS_TEST_INSTRUMENTATION
            ++m_noRoomSkips;
#endif
            return;
        }
        const double a = std::min(std::max(aReq, aMin), aMax);                     // GUARD-CLAMP
#ifdef FROGGERS_TEST_INSTRUMENTATION
        if (m_spawnHook)
        {
            m_spawnHook({aReq, a, aMin, aMax, m_time, static_cast<double>(m_apSum), m_sprd, u, r, m_grainN, m_written});
        }
        ++m_spawned;
#endif
        slot->active = true;
        slot->n = 0;
        slot->N = m_grainN;
        slot->r = r;
        slot->A = a;
        slot->envStep = static_cast<double>(kHannSize - 1) / static_cast<double>(m_grainN);
        ++m_active;
#ifdef FROGGERS_TEST_INSTRUMENTATION
        m_maxActive = std::max(m_maxActive, m_active);
#endif
    }

    // Spawns on schedule, then sums every active voice's Hann-weighted read (design 5).
    float ReadGrains()
    {
        m_spawnCountdown -= 1.0;
        if (m_spawnCountdown <= 0.0)
        {
            m_spawnCountdown += static_cast<double>(m_grainN) / kGrainOverlap;
            TrySpawn();
        }
        float sum = 0.0f;
        for (Grain& g : m_grain)
        {
            if (!g.active)
            {
                continue;
            }
            const double age = g.A + (1.0 - g.r) * static_cast<double>(g.n);       // closed form, design 5
#ifdef FROGGERS_TEST_INSTRUMENTATION
            ++m_grainReads;
            const double w = static_cast<double>(std::min(m_written, kCapacity));
            if (age < kGuard || age > w - kGuard)
            {
                ++m_grainViolations;
            }
            if (m_readHook)
            {
                m_readHook({g.A, g.r, age, g.n, g.N, m_written});
            }
#endif
            const double pos = static_cast<double>(g.n) * g.envStep;
            const int i0 = std::min(static_cast<int>(pos), kHannSize - 2);
            const float f = static_cast<float>(pos - static_cast<double>(i0));
            const float env = m_hann[i0] + f * (m_hann[i0 + 1] - m_hann[i0]);
            sum += env * Read(age);
            if (g.n == g.N)                                                        // envelope reached its last entry
            {
                g.active = false;
                --m_active;
#ifdef FROGGERS_TEST_INSTRUMENTATION
                ++m_completed;
#endif
            }
            else
            {
                ++g.n;
            }
        }
        return kGrainGain * sum;
    }

    uint32_t StageLengthFor(int i) const { return static_cast<uint32_t>(std::lround(kApRatio[i] * m_lap)); }

    static double ClampAge(double age)
    {
        return std::min(std::max(age, kGuard), static_cast<double>(kCapacity) - kGuard);
    }

    // A conventional-reader tap read; the test build counts these and their age range (grain reads
    // are counted separately, in ReadGrains).
    float ReadTap(double age) const
    {
#ifdef FROGGERS_TEST_INSTRUMENTATION
        ++m_readCount;
        if (age < kGuard || age > static_cast<double>(kCapacity) - kGuard)
        {
            ++m_ageViolations;
        }
#endif
        return Read(age);
    }

    // Linear-interpolated read `age` samples behind the write head (age 1 = the last written sample).
    float Read(double age) const
    {
        uint32_t whole = static_cast<uint32_t>(age);
        float frac = static_cast<float>(age - static_cast<double>(whole));
        float a = m_buf[(m_wp - whole) & kMask];
        float b = m_buf[(m_wp - whole - 1) & kMask];
        return a + frac * (b - a);
    }

    // Four Schroeder all-pass stages in series on the morphed wet signal (design 1, C1, C2):
    //   v[n] = x[n] + g v[n-M];  y[n] = -g v[n] + v[n-M]   (integer reads, no interpolation).
    // At g = 0 each stage is the exact M-sample delay that the straight read subtracted. A stage
    // with M = 0 passes x through (its recursion would be algebraic) but still records it, so a
    // stage that later grows reads real history.
    float Diffuse(float x)
    {
        const float g = static_cast<float>(m_apG);
        for (int i = 0; i < kStages; ++i)
        {
            const uint32_t mask = kApSize[i] - 1;
            const uint32_t m = m_apM[i];
            float v = x;
            if (m != 0)
            {
                const float delayed = m_ap[i][(m_apW - m) & mask];
                v = x + g * delayed;
                x = -g * v + delayed;
            }
            m_ap[i][m_apW & mask] = v;
        }
        ++m_apW;
        return x;
    }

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
    float* m_ap[kStages] = {nullptr, nullptr, nullptr, nullptr};
    uint32_t m_apM[kStages] = {0, 0, 0, 0};
    uint32_t m_apSum = 0;
    uint32_t m_apW = 0;
    uint32_t m_apTurn = 0;
    double m_apG = 0.0, m_apGTarget = 0.0;
    float m_fs = 48000.0f;
    uint32_t m_wp = 0;
    uint32_t m_written = 0;

    double m_time = 0.0, m_timeTarget = 0.0;             // TIME in samples
    double m_lap = 0.0, m_lapTarget = 0.0;               // L_ap in samples
    double m_sprd = 0.0, m_sprdTarget = 0.0;
    double m_depth = 0.0, m_depthTarget = 0.0;           // LFO depth in samples
    double m_phase = 0.0;
    double m_lfoInc = kLfoHz / 48000.0;                 // LFO phase step, set in Init
    float m_fbGain = 0.0f;
    double m_morph = 0.0, m_morphTarget = 0.0;           // smoothed GRAN, snaps to target
    bool m_primed = false;

    Grain m_grain[kVoices];
    float m_hann[kHannSize] = {};
    uint32_t m_rng = kRngSeed;
    double m_spawnCountdown = 0.0;
    uint32_t m_grainN = 240;                             // d in samples, latched per grain at spawn
    double m_grainR = 1.0;                               // PTCH increment, latched per grain at spawn
    int m_active = 0;

    float m_dcX1 = 0.0f;
    float m_dcY1 = 0.0f;

#ifdef FROGGERS_TEST_INSTRUMENTATION
    float m_wet = 0.0f;
    float m_morphed = 0.0f;
    float m_lastConv = 0.0f;
    float m_lastGran = 0.0f;
    bool m_forceConvZero = false, m_forceGranZero = false;
    GrainReadHook m_readHook = nullptr;
    GrainSpawnHook m_spawnHook = nullptr;
    uint64_t m_grainReads = 0, m_grainViolations = 0, m_spawned = 0, m_completed = 0;
    uint64_t m_busySkips = 0, m_noRoomSkips = 0;
    int m_maxActive = 0;
    float m_diffused = 0.0f;
    float m_lastFeedback = 0.0f;
    double m_tapAge[3] = {0.0, 0.0, 0.0};
    mutable uint64_t m_readCount = 0;
    mutable uint64_t m_ageViolations = 0;
    uint64_t m_setParamsCount = 0;
    uint64_t m_processCount = 0;
#endif
};
