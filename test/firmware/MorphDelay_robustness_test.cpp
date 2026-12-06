// The Guitar Delay page's robustness (spec requirement "Robustness", scenario "Long randomized run",
// first THEN bullet). A guitarist hammering Randomize, CV and FUEG never gets a NaN, a blow-up or a
// memory fault from the delay: 5,000,000 samples with a fixed seed, all seven normalized Delay values
// redrawn every 480 samples (FUEG scrambles only move these values), a 1-in-8 jump of every value to
// an extreme, and an input that cycles every 0.25 s through silence, impulses, a full-scale sine and
// white noise. The page-change bullet needs the engine in the firmware and belongs to task 4.1.

#include "MorphDelay.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>

#include "Check.hpp"
#include "MorphDelay_rig.hpp"

int main()
{
    constexpr long kSamples = 5000000;
    constexpr long kRedraw = 480;
    constexpr long kSegment = 12000;     // 0.25 s at 48 kHz
    constexpr long kImpulseEvery = 1000;
    constexpr double kTwoPi = 6.283185307179586;

    std::mt19937 rng(20261206u);
    std::uniform_real_distribution<float> uni(0.0f, 1.0f);
    std::uniform_real_distribution<double> logFreq(std::log(20.0), std::log(20000.0));

    Rig rig;
    float* const v[7] = {&rig.p.time, &rig.p.fdbk, &rig.p.diff, &rig.p.gran, &rig.p.size, &rig.p.ptch, &rig.p.sprd};
    double sinePhase = 0.0, sineInc = 0.0;
    long nonFinite = 0, overCeiling = 0, extremeJumps = 0;
    float peak = 0.0f, fbPeak = 0.0f;

    for (long n = 0; n < kSamples; ++n)
    {
        if (n % kRedraw == 0)
        {
            const bool extreme = rng() % 8 == 0;
            extremeJumps += extreme ? 1 : 0;
            for (float* x : v)
            {
                *x = extreme ? static_cast<float>(rng() & 1u) : uni(rng);
            }
        }
        const long segment = n / kSegment;
        if (n % kSegment == 0)
        {
            sineInc = kTwoPi * std::exp(logFreq(rng)) / MorphRig::kFs;
        }
        float in = 0.0f;
        switch (segment % 4)
        {
            case 0: break;                                          // silence
            case 1: in = n % kImpulseEvery == 0 ? 1.0f : 0.0f; break;
            case 2: in = static_cast<float>(std::sin(sinePhase)); sinePhase += sineInc; break;
            default: in = 2.0f * uni(rng) - 1.0f; break;            // white noise, amplitude 1.0
        }
        if (n % 48 == 0)
        {
            rig.d.SetParams(rig.p.time, rig.p.fdbk, rig.p.diff, rig.p.gran, rig.p.size, rig.p.ptch, rig.p.sprd);
        }
        const float out = rig.d.Process(in);
        if (!std::isfinite(out))
        {
            ++nonFinite;
        }
        else
        {
            peak = std::max(peak, std::fabs(out));
            fbPeak = std::max(fbPeak, std::fabs(rig.d.LastFeedback()));
            overCeiling += std::fabs(out) > MorphDelay::kSatCeiling ? 1 : 0;
        }
    }

    std::printf("samples %ld, extreme jumps %ld, peak |wet| %.6f (ceiling %.2f)\n", kSamples, extremeJumps, peak,
                static_cast<double>(MorphDelay::kSatCeiling));
    std::printf("peak |feedback| %.6f\n", fbPeak);
    std::printf("conventional reads %llu, age violations %llu; grain reads %llu, violations %llu\n",
                static_cast<unsigned long long>(rig.d.ReadCount()), static_cast<unsigned long long>(rig.d.AgeViolations()),
                static_cast<unsigned long long>(rig.d.GrainReads()), static_cast<unsigned long long>(rig.d.GrainViolations()));

    Check(rig.d.ReadCount() > 0, "conventional reads counted (check is not vacuous)");
    Check(rig.d.GrainReads() > 0, "grain reads counted (check is not vacuous)");
    Check(extremeJumps > 0, "the run took extreme jumps");
    Check(peak > 0.0f, "the run produced output");
    Check(nonFinite == 0, "every output sample is finite");
    Check(overCeiling == 0, "|wet| never exceeds the wet saturator ceiling");
    // The wet output saturator alone would hide a feedback loop that grew without bound; the protector's
    // own ceiling (the same constant) is what keeps the history bounded.
    Check(fbPeak <= MorphDelay::kSatCeiling, "|feedback| never exceeds the protector saturator ceiling");
    Check(rig.d.AgeViolations() == 0, "no conventional read-age violation");
    Check(rig.d.GrainViolations() == 0, "no grain read-age violation");

    std::printf(g_failures == 0 ? "PASS\n" : "FAILED: %d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
