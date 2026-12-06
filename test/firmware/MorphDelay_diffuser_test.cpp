// The Guitar Delay page's diffuser (design.md section 1, C1, C2; spec requirement "Diffusion is
// transparent at zero and smears above"). A guitarist turning DIFF hears echoes smear into a
// reverb-like wash; at DIFF 0 hears echoes exactly as without the diffuser, at any SIZE. Also
// asserts that moving SIZE does not click beyond what the stage-length steps allow, that a
// maximum-length, maximum-smear network stays stable, and that every stage length fits its buffer.

#include "MorphDelay.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "Check.hpp"
#include "MorphDelay_rig.hpp"

using namespace DelayMappings;

namespace
{
// Shortest contiguous window holding at least 90 % of the energy, in samples.
long Width90(const std::vector<float>& y)
{
    double total = 0.0;
    for (float v : y)
    {
        total += static_cast<double>(v) * v;
    }
    long best = static_cast<long>(y.size());
    double window = 0.0;
    size_t lo = 0;
    for (size_t hi = 0; hi < y.size(); ++hi)
    {
        window += static_cast<double>(y[hi]) * y[hi];
        while (window - static_cast<double>(y[lo]) * y[lo] >= 0.9 * total)
        {
            window -= static_cast<double>(y[lo]) * y[lo];
            ++lo;
        }
        if (window >= 0.9 * total)
        {
            best = std::min(best, static_cast<long>(hi - lo + 1));
        }
    }
    return best;
}

double Energy(const std::vector<float>& y)
{
    double e = 0.0;
    for (float v : y)
    {
        e += static_cast<double>(v) * v;
    }
    return e;
}

// Scenario: DIFF zero is transparent at any SIZE. Impulse 0.5 at n = 0, FDBK 0, TIME 100 ms (4800).
// A knob-derived TIME is not an exact integer, so linear interpolation puts a few parts in 10^4 of
// the echo on the neighbouring sample; "no other non-zero samples" is read as: none outside the
// echo's peak +-1 sample. The SIZE 0 run (no network) is the reference "as without the diffuser":
// the SIZE 0.5 and 1 outputs must match it sample for sample.
void TestTransparent()
{
    std::vector<float> reference;
    for (float size : {0.0f, 0.5f, 1.0f})
    {
        Rig r;
        r.p.size = size;
        r.p.diff = 0.0f;
        auto y = r.Run(3 * 4800, Impulse(0.5f, 0));
        long at = 0;
        float pk = PeakIn(y, 0, static_cast<long>(y.size()) - 1, &at);
        long others = 0;
        for (long i = 0; i < static_cast<long>(y.size()); ++i)
        {
            others += (std::abs(i - at) > 1 && y[i] != 0.0f);
        }
        double diff = 0.0;
        if (size == 0.0f)
        {
            reference = y;
        }
        for (size_t i = 0; i < y.size(); ++i)
        {
            diff = std::max(diff, static_cast<double>(std::fabs(y[i] - reference[i])));
        }
        std::printf("  DIFF 0 SIZE %.1f: echo at %ld (want 4800 +-1), peak %.6f (want 0.5 +-0.005), non-zero samples beyond peak +-1: %ld, max |difference| from SIZE 0 run %.3g, sum of stage lengths %u\n",
            size, at, pk, others, diff, r.d.StageSum());
        char msg[96];
        std::snprintf(msg, sizeof msg, "DIFF 0 SIZE %.1f: first echo lands at TIME +-1 sample", size);
        Check(std::abs(at - 4800) <= 1, msg);
        std::snprintf(msg, sizeof msg, "DIFF 0 SIZE %.1f: echo peak is 0.5 +-0.005", size);
        Check(std::fabs(pk - 0.5f) <= 0.005f, msg);
        std::snprintf(msg, sizeof msg, "DIFF 0 SIZE %.1f: no non-zero samples beyond the echo peak +-1", size);
        Check(others == 0, msg);
        std::snprintf(msg, sizeof msg, "DIFF 0 SIZE %.1f: output equals the SIZE 0 (no diffuser) output within 1e-6", size);
        Check(diff <= 1e-6, msg);
        if (size == 1.0f)
        {
            Check(r.d.StageSum() > 4000, "SIZE 1: the network is really in the path (stage lengths sum > 4000)");
        }
    }
}

// Scenario: DIFF spreads energy in time. DIFF 1, SIZE 0.5, TIME 200 ms, FDBK 0.
void TestSpreads()
{
    long width[2];
    double energy[2];
    for (int k = 0; k < 2; ++k)
    {
        Rig r;
        r.p.time = XForTime(0.2f);
        r.p.size = 0.5f;
        r.p.diff = k == 0 ? 0.0f : 1.0f;
        auto y = r.Run(3 * 48000, Impulse(0.5f, 0));
        width[k] = Width90(y);
        energy[k] = Energy(y);
    }
    std::printf("  DIFF spread: 90 %% width %ld samples at DIFF 0, %ld at DIFF 1 (ratio %.1f, want >= 10); energy %.6f at DIFF 1 (want 0.25 +-5 %%)\n",
        width[0], width[1], static_cast<double>(width[1]) / static_cast<double>(width[0]), energy[1]);
    Check(width[1] >= 10 * width[0], "DIFF 1: 90 %-energy width is at least 10x the DIFF 0 width");
    Check(std::fabs(energy[1] - 0.25) <= 0.0125, "DIFF 1: total echo energy is 0.25 +-5 %");
}

struct SweepResult
{
    double maxStep = 0.0;
    int maxSumDelta = 0;          // max |change of sum of stage lengths| in one sample
    int maxStagesChanged = 0;     // most stages that changed length in one sample
};

// 440 Hz sine at 0.5, DIFF 0, FDBK 0, TIME 350 ms: SIZE held at `from` for 2 s, then swept to `to` over 1 s
// (stepped each 48-sample block), then held 1 s; the step is measured over the last 2 s.
SweepResult SizeSweep(float from, float to)
{
    Rig r;
    r.p.time = XForTime(0.35f);
    r.p.size = from;
    auto sine = [](long n) { return 0.5f * std::sin(6.28318530718f * 440.0f * static_cast<float>(n % 48000) / kFs); };
    auto warm = r.Run(2 * 48000, sine);
    SweepResult res;
    double prev = warm.back();
    uint32_t prevSum = r.d.StageSum(), prevM[MorphDelay::kStages];
    for (int i = 0; i < MorphDelay::kStages; ++i)
    {
        prevM[i] = r.d.StageLength(i);
    }
    for (long block = 0; block < 1000 + 1000; ++block)
    {
        r.p.size = block < 1000 ? from + (to - from) * static_cast<float>(block + 1) / 1000.0f : to;
        for (int i = 0; i < 48; ++i, ++r.n)
        {
            if (i == 0)
            {
                r.d.SetParams(r.p.time, r.p.fdbk, r.p.diff, r.p.gran, r.p.size, r.p.ptch, r.p.sprd);
            }
            double y = r.d.Process(sine(r.n));
            res.maxStep = std::max(res.maxStep, std::fabs(y - prev));
            prev = y;
            res.maxSumDelta = std::max(res.maxSumDelta, std::abs(static_cast<int>(r.d.StageSum()) - static_cast<int>(prevSum)));
            prevSum = r.d.StageSum();
            int changed = 0;
            for (int k = 0; k < MorphDelay::kStages; ++k)
            {
                changed += (r.d.StageLength(k) != prevM[k]);
                prevM[k] = r.d.StageLength(k);
            }
            res.maxStagesChanged = std::max(res.maxStagesChanged, changed);
        }
    }
    return res;
}

void TestSizeSweep()
{
    SweepResult held = SizeSweep(0.0f, 0.0f);
    SweepResult sweep = SizeSweep(0.0f, 1.0f);
    double S = held.maxStep;
    std::printf("  SIZE sweep: S (SIZE held 0) = %.6f, sweep 0->1 max step %.6f = %.3f S (limit 3 S); max |dSum M| per sample %d, most stages changed in one sample %d\n",
        S, sweep.maxStep, sweep.maxStep / S, sweep.maxSumDelta, sweep.maxStagesChanged);
    Check(S > 0.02 && S < 0.035, "SIZE sweep: held-SIZE max step is a clean 440 Hz sine step (0.02..0.035)");
    Check(sweep.maxSumDelta <= 1, "SIZE sweep: the sum of stage lengths moves by at most 1 sample per sample");
    Check(sweep.maxStagesChanged <= 1, "SIZE sweep: at most one stage changes length per sample");
    Check(sweep.maxSumDelta >= 1, "SIZE sweep: the lengths did move (the sweep exercised the stage steps)");
    Check(sweep.maxStep <= 3.0 * S, "SIZE sweep 0->1 at DIFF 0: max sample step <= 3 S");
}

// DIFF 1, SIZE 1, TIME 5 s, FDBK 0, white noise 0.25 for 30 s.
void TestStability()
{
    Rig r;
    r.p.time = 1.0f;
    r.p.size = 1.0f;
    r.p.diff = 1.0f;
    uint32_t seed = 987654321u;
    auto noise = [&](long) {
        seed = seed * 1664525u + 1013904223u;
        return 0.5f * (static_cast<float>(seed >> 8) / 16777216.0f - 0.5f);     // uniform in +-0.25
    };
    bool finite = true;
    float peakOut = 0.0f, peakDiffused = 0.0f;
    for (long i = 0; i < 30 * 48000; ++i, ++r.n)
    {
        if (r.n % 48 == 0)
        {
            r.d.SetParams(r.p.time, r.p.fdbk, r.p.diff, r.p.gran, r.p.size, r.p.ptch, r.p.sprd);
        }
        float y = r.d.Process(noise(r.n));
        finite = finite && std::isfinite(y) && std::isfinite(r.d.LastDiffused());
        peakOut = std::max(peakOut, std::fabs(y));
        peakDiffused = std::max(peakDiffused, std::fabs(r.d.LastDiffused()));
    }
    std::printf("  stability: finite=%d, peak wet out %.6f (ceiling %.2f), peak diffuser out %.6f, reads %llu, age violations %llu\n",
        finite, peakOut, MorphDelay::kSatCeiling, peakDiffused,
        static_cast<unsigned long long>(r.d.ReadCount()), static_cast<unsigned long long>(r.d.AgeViolations()));
    Check(finite, "DIFF 1 SIZE 1 TIME 5 s: output and diffuser output finite for 30 s");
    Check(peakOut < MorphDelay::kSatCeiling, "DIFF 1 SIZE 1 TIME 5 s: peak is below the wet saturator ceiling");
    Check(r.d.AgeViolations() == 0 && r.d.ReadCount() == 3ull * 30 * 48000, "DIFF 1 SIZE 1 TIME 5 s: all history reads counted, 0 age violations");
}

// Storage check (design 3): each stage's largest length (SIZE 1, TIME 5 s) fits strictly inside its buffer,
// and Clear really zeroes every buffer.
void TestStorage()
{
    Rig r;
    r.p.time = 1.0f;
    r.p.size = 1.0f;
    r.p.diff = 1.0f;
    r.Run(3 * 48000, [](long n) { return 0.001f * static_cast<float>(n % 7); });
    for (int i = 0; i < MorphDelay::kStages; ++i)
    {
        uint32_t m = r.d.StageLength(i);
        std::printf("  stage %d: length %u, buffer %u floats\n", i, m, MorphDelay::kApSize[i]);
        char msg[96];
        std::snprintf(msg, sizeof msg, "stage %d: largest length fits its buffer", i);
        Check(m > 0 && m < MorphDelay::kApSize[i], msg);
    }
    r.d.Clear();
    bool zero = r.d.StageSum() == 0;
    for (int i = 0; i < MorphDelay::kStages; ++i)
    {
        for (float v : r.apStorage[i])
        {
            zero = zero && v == 0.0f;
        }
    }
    Check(zero, "Clear zeroes every all-pass buffer");
}
}

int main()
{
    TestTransparent();
    TestSpreads();
    TestSizeSweep();
    TestStability();
    TestStorage();

    if (g_failures != 0)
    {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("MorphDelay_diffuser_test: all checks passed\n");
    return 0;
}
