// The Guitar Delay page's knob mappings (design.md section 2). A guitarist
// turning TIME, FDBK, DIFF, GRAN, SIZE and PTCH gets the delay times, feedback
// gains, pitch shifts and grain sizes the manual prints, so each mapping is
// asserted at its endpoints, at the defaults, and across a 1001-point grid.

#include "DelayMappings.hpp"

#include <cmath>
#include <cstdio>

#include "Check.hpp"

using namespace DelayMappings;

namespace
{
// Relative error <= 1e-6 against a non-zero target; a zero target must be exactly zero.
void CheckEndpoint(float got, float want, const char* what)
{
    bool ok = (want == 0.0f) ? (got == 0.0f) : (std::fabs(got - want) <= 1e-6f * std::fabs(want));
    if (!ok)
    {
        std::printf("  %s: got %.9g want %.9g\n", what, got, want);
    }
    Check(ok, what);
}

constexpr int kGrid = 1001;

float GridX(int i)
{
    return static_cast<float>(i) / static_cast<float>(kGrid - 1);
}

// Finite, within [lo, hi], and non-decreasing across the grid.
template<typename F>
void CheckWellBehaved(F f, float lo, float hi, const char* what)
{
    bool finite = true, bounded = true, monotonic = true;
    float prev = f(0.0f);
    for (int i = 0; i < kGrid; ++i)
    {
        float v = f(GridX(i));
        finite = finite && std::isfinite(v);
        bounded = bounded && v >= lo - 1e-6f * std::fabs(lo) - 1e-9f && v <= hi + 1e-6f * std::fabs(hi) + 1e-9f;
        monotonic = monotonic && v >= prev;
        prev = v;
    }
    char msg[96];
    std::snprintf(msg, sizeof msg, "%s is finite on the grid", what);
    Check(finite, msg);
    std::snprintf(msg, sizeof msg, "%s is bounded on the grid", what);
    Check(bounded, msg);
    std::snprintf(msg, sizeof msg, "%s is monotonic on the grid", what);
    Check(monotonic, msg);
}
}

int main()
{
    // Scenario "Endpoints".
    CheckEndpoint(TimeSeconds(0.0f), 0.001f, "TIME(0) = 1 ms");
    CheckEndpoint(TimeSeconds(1.0f), 5.0f, "TIME(1) = 5000 ms");
    CheckEndpoint(FeedbackGain(0.0f), 0.0f, "FDBK(0) = 0");
    CheckEndpoint(FeedbackGain(1.0f), 1.10f, "FDBK(1) = 1.10");
    CheckEndpoint(DiffusionCoefficient(0.0f), 0.0f, "DIFF(0) = 0");
    CheckEndpoint(DiffusionCoefficient(1.0f), 0.75f, "DIFF(1) = 0.75");
    CheckEndpoint(Morph(0.0f), 0.0f, "GRAN(0) = 0");
    CheckEndpoint(Morph(1.0f), 1.0f, "GRAN(1) = 1");
    CheckEndpoint(GrainSeconds(0.0f), 0.005f, "SIZE(0) grain = 5 ms");
    CheckEndpoint(GrainSeconds(1.0f), 0.5f, "SIZE(1) grain = 500 ms");
    CheckEndpoint(PtchSemitones(0.0f), -24.0f, "PTCH(0) = -24 st");
    CheckEndpoint(PtchSemitones(1.0f), 24.0f, "PTCH(1) = +24 st");
    CheckEndpoint(PtchLfoDepthMs(0.0f), -5.0f, "PTCH(0) LFO depth = -5 ms");
    CheckEndpoint(PtchLfoDepthMs(1.0f), 5.0f, "PTCH(1) LFO depth = +5 ms");
    CheckEndpoint(PtchIncrement(0.0f), 0.25f, "PTCH(0) increment = 0.25");
    CheckEndpoint(PtchIncrement(1.0f), 4.0f, "PTCH(1) increment = 4.0");
    Check(std::fabs(FeedbackGain(0.698489f) - 1.0f) <= 1e-5f, "FDBK(0.698489) = 1.0 +- 1e-5");

    // Requirement lead: finite, bounded and monotonic in x.
    CheckWellBehaved([](float x) { return TimeSeconds(x); }, 0.001f, 5.0f, "TIME");
    CheckWellBehaved([](float x) { return FeedbackGain(x); }, 0.0f, 1.10f, "FDBK");
    CheckWellBehaved([](float x) { return DiffusionCoefficient(x); }, 0.0f, 0.75f, "DIFF");
    CheckWellBehaved([](float x) { return Morph(x); }, 0.0f, 1.0f, "GRAN");
    CheckWellBehaved([](float x) { return GrainSeconds(x); }, 0.005f, 0.5f, "SIZE grain");
    CheckWellBehaved([](float x) { return PtchBipolar(x); }, -1.0f, 1.0f, "PTCH b");
    CheckWellBehaved([](float x) { return PtchLfoDepthMs(x); }, -5.0f, 5.0f, "PTCH LFO depth");
    CheckWellBehaved([](float x) { return PtchSemitones(x); }, -24.0f, 24.0f, "PTCH semitones");
    CheckWellBehaved([](float x) { return PtchIncrement(x); }, 0.25f, 4.0f, "PTCH increment");

    // Inputs outside [0, 1] clamp to the endpoints.
    Check(TimeSeconds(-0.5f) == TimeSeconds(0.0f) && TimeSeconds(1.5f) == TimeSeconds(1.0f), "TIME clamps x");
    Check(FeedbackGain(-0.5f) == FeedbackGain(0.0f) && FeedbackGain(1.5f) == FeedbackGain(1.0f), "FDBK clamps x");
    Check(PtchBipolar(-0.5f) == PtchBipolar(0.0f) && PtchBipolar(1.5f) == PtchBipolar(1.0f), "PTCH clamps x");
    Check(GrainSeconds(-0.5f) == GrainSeconds(0.0f) && GrainSeconds(1.5f) == GrainSeconds(1.0f), "SIZE clamps x");

    // Scenario "PTCH shape", on a 1001-point grid.
    {
        bool odd = true, strict = true, roundTrip = true;
        float worstOdd = 0.0f, worstRound = 0.0f;
        for (int i = 0; i < kGrid; ++i)
        {
            float x = GridX(i);
            float b = PtchBipolar(x);
            float oddErr = std::fabs(PtchBipolar(1.0f - x) + b);
            float rtErr = std::fabs(PtchInverse(b) - x);
            worstOdd = std::fmax(worstOdd, oddErr);
            worstRound = std::fmax(worstRound, rtErr);
            odd = odd && oddErr <= 1e-6f;
            roundTrip = roundTrip && rtErr <= 1e-5f;
            if (i > 0)
            {
                strict = strict && b > PtchBipolar(GridX(i - 1));
            }
        }
        std::printf("PTCH grid: worst |b(1-x)+b(x)| = %.3g, worst inverse round trip = %.3g\n", worstOdd, worstRound);
        Check(odd, "PTCH b(1 - x) = -b(x) within 1e-6");
        Check(strict, "PTCH b strictly increasing");
        Check(roundTrip, "PTCH inverse round-trips within 1e-5");

        // |db/dx| by finite difference on the grid spacing: centred at 0.5, backward at 1.0.
        float h = GridX(1);
        float slopeCentre = std::fabs(PtchBipolar(0.5f + h) - PtchBipolar(0.5f - h)) / (2.0f * h);
        float slopeEdge = std::fabs(PtchBipolar(1.0f) - PtchBipolar(1.0f - h)) / h;
        std::printf("PTCH |db/dx|: x=0.5 -> %.4f, x=1.0 -> %.4f\n", slopeCentre, slopeEdge);
        Check(slopeCentre < slopeEdge, "PTCH |db/dx| at 0.5 is less than at 1.0");

        Check(std::fabs(PtchInverse(12.0f / 24.0f) - 0.8653f) <= 1e-4f, "PTCH x(+12/24) = 0.8653 +- 1e-4");
        Check(std::fabs(PtchInverse(-12.0f / 24.0f) - 0.1347f) <= 1e-4f, "PTCH x(-12/24) = 0.1347 +- 1e-4");
    }

    // Scenario "Defaults", mapped-value half (the stored defaults are task 4.1).
    Check(std::fabs(TimeSeconds(0.687777f) - 0.350f) <= 0.01e-3f, "TIME default 0.687777 -> 350 ms +- 0.01 ms");
    Check(std::fabs(FeedbackGain(0.174277f) - 0.35f) <= 1e-4f, "FDBK default 0.174277 -> 0.35 +- 1e-4");
    Check(PtchBipolar(0.5f) == 0.0f, "PTCH default b = 0 exactly");
    Check(PtchSemitones(0.5f) == 0.0f, "PTCH default 0 st exactly");
    Check(PtchIncrement(0.5f) == 1.0f, "PTCH default increment 1.0 exactly");
    Check(PtchLfoDepthMs(0.5f) == 0.0f, "PTCH default LFO depth 0 ms exactly");

    if (g_failures != 0)
    {
        std::printf("DelayMappings_test: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("DelayMappings_test: all checks passed\n");
    return 0;
}
