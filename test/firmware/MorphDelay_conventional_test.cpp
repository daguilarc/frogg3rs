// The Guitar Delay page's conventional reader (design.md sections 1, 3, 4, 6). A guitarist
// hears clean, modulated and multitap echoes whose feedback decays as set and never blows up,
// and TIME moves glide like tape instead of clicking. Every scenario of the spec requirement
// "Conventional delay timing, taps, LFO and feedback" is asserted with its stated tolerance,
// plus the TIME-glide slew bound from tasks.md 3.2, the read-age range, and the protector.

#include "MorphDelay.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "Check.hpp"
#include "TanhSaturator.hpp"

using namespace DelayMappings;

namespace
{
constexpr float kFs = 48000.0f;

// Inverse of TimeSeconds / FeedbackGain, so a test names seconds and gains, not knob positions.
float XForTime(float seconds)
{
    return std::log(seconds * 1000.0f) / std::log(5000.0f);
}

float XForGain(float gain)
{
    return 1.0f - std::sqrt(1.0f - gain / 1.10f);
}

struct Params
{
    float time = XForTime(0.1f);
    float fdbk = 0.0f;
    float diff = 0.0f;
    float gran = 0.0f;
    float size = 0.0f;
    float ptch = 0.5f;
    float sprd = 0.0f;
};

// One engine on its own caller-supplied storage, driven in 48-sample blocks like the firmware.
struct Rig
{
    std::vector<float> storage = std::vector<float>(MorphDelay::kCapacity);
    MorphDelay d;
    Params p;
    long n = 0;

    Rig() { d.Init(storage.data(), kFs); }

    // Runs `count` samples of input(n); returns the wet signal. Params are re-applied each block.
    template<typename In>
    std::vector<float> Run(long count, In input)
    {
        std::vector<float> out(count);
        for (long i = 0; i < count; ++i, ++n)
        {
            if (n % 48 == 0)
            {
                d.SetParams(p.time, p.fdbk, p.diff, p.gran, p.size, p.ptch, p.sprd);
            }
            out[i] = d.Process(input(n));
        }
        return out;
    }
};

// Impulse of `amp` at sample `at`.
auto Impulse(float amp, long at)
{
    return [=](long n) { return n == at ? amp : 0.0f; };
}

// Peak magnitude within [lo, hi] and its index.
float PeakIn(const std::vector<float>& y, long lo, long hi, long* where = nullptr)
{
    float best = 0.0f;
    for (long i = std::max(0L, lo); i <= hi && i < static_cast<long>(y.size()); ++i)
    {
        if (std::fabs(y[i]) > best)
        {
            best = std::fabs(y[i]);
            if (where)
            {
                *where = i;
            }
        }
    }
    return best;
}

// Energy-weighted position of the echo around its peak (sub-sample).
double Centroid(const std::vector<float>& y, long lo, long hi)
{
    long at = lo;
    PeakIn(y, lo, hi, &at);
    double num = 0.0, den = 0.0;
    for (long i = at - 6; i <= at + 6; ++i)
    {
        num += static_cast<double>(i) * std::fabs(y[i]);
        den += std::fabs(y[i]);
    }
    return num / den;
}

void TestFeedbackZero()
{
    Rig r;
    r.p.fdbk = 0.0f;
    long samples = 4 * 4800;
    bool zeroFb = true;
    bool zeroAfter = true;
    std::vector<float> y(samples);
    for (long i = 0; i < samples; ++i, ++r.n)
    {
        if (r.n % 48 == 0)
        {
            r.d.SetParams(r.p.time, r.p.fdbk, r.p.diff, r.p.gran, r.p.size, r.p.ptch, r.p.sprd);
        }
        y[i] = r.d.Process(r.n == 0 ? 0.5f : 0.0f);
        zeroFb = zeroFb && r.d.LastFeedback() == 0.0f;
        if (i > 4800 + 1)
        {
            zeroAfter = zeroAfter && y[i] == 0.0f;
        }
    }
    Check(zeroFb, "FDBK 0: the history's feedback input is exactly 0 at every sample");
    Check(zeroAfter, "FDBK 0: wet output is exactly 0 after the first echo");
    float peak = PeakIn(y, 4799, 4801);
    std::printf("  feedback zero: first echo %.6f, %ld samples checked\n", peak, samples);
    Check(std::fabs(peak - 0.5f) <= 0.005f, "FDBK 0: first echo peak is 0.5 +- 0.005");
}

void TestEchoDecay()
{
    for (float gain : {0.25f, 0.5f})
    {
        Rig r;
        r.p.fdbk = XForGain(gain);
        Check(std::fabs(FeedbackGain(r.p.fdbk) - gain) < 1e-5f, "decay: mapping gives the requested gain");
        auto y = r.Run(9 * 4800, Impulse(0.1f, 0));
        float prev = PeakIn(y, 4800 - 2, 4800 + 2);
        double worst = 0.0;
        for (int k = 2; k <= 8; ++k)
        {
            float pk = PeakIn(y, 4800 * k - 2, 4800 * k + 2);
            double ratio = pk / prev;
            worst = std::max(worst, std::fabs(ratio / gain - 1.0));
            prev = pk;
        }
        std::printf("  decay gain %.2f: worst successive-echo ratio error %.4f %% (limit 2 %%)\n", gain, 100.0 * worst);
        char msg[96];
        std::snprintf(msg, sizeof msg, "echo peak ratio equals gain %.2f within 2 %%", gain);
        Check(worst <= 0.02, msg);
    }
}

// Echo positions and peaks for a unit impulse at 0 (run at 0.5 and scaled), FDBK 0, TIME 100 ms.
void TestTaps()
{
    {
        // SPRD 0 with feedback: one echo per cycle, nothing else above 1 % of the first echo.
        Rig r;
        r.p.fdbk = XForGain(0.5f);
        r.p.sprd = 0.0f;
        auto y = r.Run(6 * 4800, Impulse(0.5f, 0));
        float first = PeakIn(y, 4798, 4802);
        bool clean = true;
        int echoes = 0;
        for (long i = 0; i < static_cast<long>(y.size()); ++i)
        {
            if (std::fabs(y[i]) > 0.01f * first)
            {
                long k = (i + 4800 / 2) / 4800;
                clean = clean && k >= 1 && std::abs(i - 4800 * k) <= 1;
                echoes += (i == 4800 * k);
            }
        }
        std::printf("  SPRD 0: %d echoes in 6 cycles, all within +-1 sample of a feedback cycle\n", echoes);
        Check(clean, "SPRD 0: every sample above 1 % of the echo lies within 1 sample of a cycle");
        Check(echoes >= 5, "SPRD 0: one echo in each of the first five cycles");
    }
    for (float s : {1.0f, 0.5f})
    {
        Rig r;
        r.p.sprd = s;
        // Amplitude 0.5 keeps the echoes under the wet saturator's 0.5 knee; results are scaled back to unit.
        auto y = r.Run(10000, Impulse(0.5f, 0));
        for (float& v : y)
        {
            v *= 2.0f;
        }
        const double ages[3] = {4800.0, 4800.0 * (1.0 + 0.25 * s), 4800.0 * (1.0 + 0.75 * s)};
        const double w[3] = {1.0 - 2.0 * s / 3.0, s / 3.0, s / 3.0};
        double sum = 0.0;
        for (int k = 0; k < 3; ++k)
        {
            long lo = static_cast<long>(ages[k]) - 3, hi = static_cast<long>(ages[k]) + 3;
            long at = 0;
            PeakIn(y, lo, hi, &at);
            double mass = 0.0;
            for (long i = lo; i <= hi; ++i)
            {
                mass += y[i];
            }
            sum += mass;
            float pk = PeakIn(y, lo, hi);
            std::printf("  SPRD %.1f tap %d: peak at %ld (want %.0f) height %.5f (want %.5f)\n", s, k, at, ages[k], pk, w[k]);
            char msg[96];
            std::snprintf(msg, sizeof msg, "SPRD %.1f tap %d lands at %.0f +-1", s, k, ages[k]);
            Check(std::abs(at - static_cast<long>(ages[k])) <= 1, msg);
            std::snprintf(msg, sizeof msg, "SPRD %.1f tap %d peak is %.4f +-0.01", s, k, w[k]);
            Check(std::fabs(pk - w[k]) <= 0.01, msg);
        }
        std::printf("  SPRD %.1f: echo sum %.5f\n", s, sum);
        Check(std::fabs(sum - 1.0) <= 0.01, "taps sum to 1.0 +- 0.01");
        long extra = 0;
        for (long i = 0; i < static_cast<long>(y.size()); ++i)
        {
            bool nearTap = false;
            for (int k = 0; k < 3; ++k)
            {
                nearTap = nearTap || std::abs(i - static_cast<long>(ages[k])) <= 3;
            }
            extra += (!nearTap && y[i] != 0.0f);
        }
        Check(extra == 0, "no other non-zero samples between the taps");
    }
}

struct LfoRun
{
    std::vector<double> t;   // arrival time of each echo, s
    std::vector<double> d;   // measured delay, samples
};

// Impulses every 3000 samples for 4 s at TIME 100 ms, FDBK 0; the delay each echo saw.
LfoRun MeasureLfo(float ptch)
{
    Rig r;
    r.p.ptch = ptch;
    const long spacing = 3000, first = 1000, total = 4 * 48000 + 6000;
    auto y = r.Run(total, [&](long n) { return (n >= first && (n - first) % spacing == 0 && n < first + 4 * 48000) ? 0.4f : 0.0f; });
    LfoRun out;
    for (long n0 = first; n0 < first + 4 * 48000; n0 += spacing)
    {
        double c = Centroid(y, n0 + 4800 - 300, n0 + 4800 + 300);
        out.t.push_back(c / kFs);
        out.d.push_back(c - static_cast<double>(n0));
    }
    return out;
}

void TestPtchLfo()
{
    auto centre = MeasureLfo(0.5f);
    double worst = 0.0;
    for (double d : centre.d)
    {
        worst = std::max(worst, std::fabs(d - 4800.0));
    }
    std::printf("  PTCH centred: worst delay error %.4f samples over %zu echoes (limit 0.5)\n", worst, centre.d.size());
    Check(worst <= 0.5, "PTCH centred: delay constant within +-0.5 sample over 4 s");

    auto hi = MeasureLfo(1.0f);
    auto lo = MeasureLfo(0.0f);
    double mx = -1e9, mn = 1e9;
    for (double d : hi.d)
    {
        mx = std::max(mx, d);
        mn = std::min(mn, d);
    }
    double swing = mx - mn;
    // Frequency from the spacing of the zero crossings of the delay about its centre.
    std::vector<double> cross;
    for (size_t i = 1; i < hi.d.size(); ++i)
    {
        double a = hi.d[i - 1] - 4800.0, b = hi.d[i] - 4800.0;
        if ((a < 0) != (b < 0))
        {
            cross.push_back(hi.t[i - 1] + (hi.t[i] - hi.t[i - 1]) * (-a) / (b - a));
        }
    }
    double hz = 0.0;
    if (cross.size() >= 2)
    {
        hz = 0.5 * (cross.size() - 1) / (cross.back() - cross.front());
    }
    double dot = 0.0, na = 0.0, nb = 0.0;
    for (size_t i = 0; i < hi.d.size(); ++i)
    {
        double a = hi.d[i] - 4800.0, b = lo.d[i] - 4800.0;
        dot += a * b;
        na += a * a;
        nb += b * b;
    }
    double corr = dot / std::sqrt(na * nb);
    std::printf("  PTCH 1.0: swing %.2f samples (want 480 +-10), %.4f Hz from %zu crossings (want 0.5 +-0.05), PTCH 0.0 correlation %.5f\n",
        swing, hz, cross.size(), corr);
    Check(std::fabs(swing - 480.0) <= 10.0, "PTCH 1.0: delay swings 480 +- 10 samples peak to peak");
    Check(cross.size() >= 3 && std::fabs(hz - 0.5) <= 0.05, "PTCH 1.0: LFO runs at 0.5 +- 0.05 Hz");
    Check(corr < -0.99, "PTCH 0.0 swings in opposite phase to PTCH 1.0");
}

// Max |sample step| of a 440 Hz sine at 0.5 through the isolated reader, TIME 350 ms held
// 2 s then moved to t2 (t2 = 0.35 holds it), measured over the 4 s after the move.
double MaxStepAfterMove(float t2)
{
    Rig r;
    r.p.time = XForTime(0.35f);
    auto sine = [](long n) { return 0.5f * std::sin(6.28318530718f * 440.0f * static_cast<float>(n % 48000) / kFs); };
    auto warm = r.Run(2 * 48000, sine);
    r.p.time = XForTime(t2);
    auto y = r.Run(4 * 48000, sine);
    // The step into the first moved sample counts: prepend the last held sample.
    double worst = 0.0, prev = warm.back();
    for (float v : y)
    {
        worst = std::max(worst, std::fabs(static_cast<double>(v) - prev));
        prev = v;
    }
    return worst;
}

void TestSlew()
{
    double S = MaxStepAfterMove(0.35f);
    std::printf("  slew: S (TIME held 350 ms) = %.6f (analytic sine step 0.028798)\n", S);
    Check(S > 0.02 && S < 0.035, "slew: held-TIME max step is a clean 440 Hz sine step (0.02..0.035)");
    // 0.36, 0.5, 1.5 are the tasks.md 3.2 values; 150 ms and 1150 ms are whole 440 Hz cycles, so an
    // unsmoothed jump there is invisible. 0.42 and 0.97 are extra values that are not whole cycles.
    for (float t2 : {0.36f, 0.42f, 0.5f, 0.97f, 1.5f})
    {
        double step = MaxStepAfterMove(t2);
        double bound = S * (1.0 + std::fabs(t2 - 0.35) / 0.298) * 1.05;
        std::printf("  slew: TIME 350 ms -> %.0f ms: max step %.6f, bound %.6f (%.1f %% of bound)\n", t2 * 1000.0, step, bound, 100.0 * step / bound);
        char msg[96];
        std::snprintf(msg, sizeof msg, "slew: TIME 350 ms -> %.0f ms stays within S(1+|dT|/0.298)(1.05)", t2 * 1000.0);
        Check(step <= bound, msg);
    }
}

void TestSaturatorAndProtector()
{
    // Why TanhSaturator is not used: its small-signal gain at 0.25 FS.
    float tanhGain = TanhSaturator<false>::Saturate(0.25f) / 0.25f;
    std::printf("  TanhSaturator<false> gain at 0.25 FS = %.5f (%.2f %% below unity; limit for use 1 %%)\n", tanhGain, 100.0f * (1.0f - tanhGain));

    bool identity = true, monotonic = true, below = true;
    float prev = -2.0f, maxOut = 0.0f;
    for (int i = -200000; i <= 200000; ++i)
    {
        float x = static_cast<float>(i) * 1e-4f;       // -20 .. 20
        float y = MorphDelay::SoftSaturate(x);
        if (std::fabs(x) <= 0.5f)
        {
            identity = identity && y == x;
        }
        monotonic = monotonic && y >= prev;
        prev = y;
        maxOut = std::max(maxOut, std::fabs(y));
        below = below && std::fabs(y) < 1.0f;
    }
    float huge = MorphDelay::SoftSaturate(3.0e38f);
    std::printf("  saturator: identity to 0.5, ceiling %.6f (asymptote %.2f), max |out| on [-20, 20] %.6f, at 3e38 %.6f\n",
        MorphDelay::kSatCeiling, MorphDelay::kSatCeiling, maxOut, huge);
    Check(identity, "saturator is exactly x for |x| <= 0.5");
    Check(monotonic, "saturator is monotonic");
    Check(below && huge < 1.0f && huge <= MorphDelay::kSatCeiling, "saturator output stays below 1.0 (ceiling 0.95)");
}

// FDBK at its maximum with loud input: the left-jack signal stays finite and under the ceiling.
void TestNeverBlowsUp()
{
    Rig r;
    r.p.fdbk = 1.0f;                                   // gain 1.10
    r.p.time = XForTime(0.05f);
    uint32_t seed = 12345;
    auto noise = [&](long n) {
        if (n >= 24000) { return 0.0f; }
        seed = seed * 1664525u + 1013904223u;
        return 1.8f * (static_cast<float>(seed >> 8) / 16777216.0f - 0.5f);
    };
    auto y = r.Run(30 * 48000, noise);
    bool finite = true;
    float peak = 0.0f, lastSecond = 0.0f;
    for (size_t i = 0; i < y.size(); ++i)
    {
        finite = finite && std::isfinite(y[i]);
        peak = std::max(peak, std::fabs(y[i]));
        if (i >= y.size() - 48000)
        {
            lastSecond = std::max(lastSecond, std::fabs(y[i]));
        }
    }
    std::printf("  gain 1.10, 30 s: finite=%d peak |wet| %.6f, last-second peak %.6f (ceiling 0.95)\n", finite, peak, lastSecond);
    Check(finite, "gain 1.10: wet output is finite for 30 s");
    Check(peak < 1.0f && peak <= MorphDelay::kSatCeiling, "gain 1.10: wet output stays below the 0.95 ceiling");
    Check(lastSecond > 0.01f, "gain 1.10: the loop regenerates to a bounded level (not silent)");
}

// Non-finite input, and a finite input large enough that gain * wet overflows to infinity.
void TestNonFinite()
{
    for (int kind = 0; kind < 3; ++kind)
    {
        Rig r;
        r.p.fdbk = 1.0f;
        r.p.time = XForTime(0.05f);
        float bad = kind == 0 ? std::nanf("") : (kind == 1 ? HUGE_VALF : 3.2e38f);
        auto y = r.Run(5 * 48000, [&](long n) { return n == 100 ? bad : (n == 200 ? 0.3f : 0.0f); });
        bool finite = true;
        float peak = 0.0f;
        for (float v : y)
        {
            finite = finite && std::isfinite(v);
            peak = std::max(peak, std::fabs(v));
        }
        const char* names[] = {"NaN", "inf", "3.2e38 (gain * wet overflows)"};
        std::printf("  input %s: finite=%d peak %.6f\n", names[kind], finite, peak);
        char msg[96];
        std::snprintf(msg, sizeof msg, "input %s: wet stays finite and under the ceiling", names[kind]);
        Check(finite && peak <= MorphDelay::kSatCeiling, msg);
    }
}

// Every read, at corner settings, is within [G, capacity - G]; Clear really clears.
void TestReadAges()
{
    uint64_t reads = 0, violations = 0;
    double minAge = 1e18, maxAge = 0.0;
    for (int combo = 0; combo < 16; ++combo)
    {
        Rig r;
        r.p.time = (combo & 1) ? 1.0f : 0.0f;
        r.p.size = (combo & 2) ? 1.0f : 0.0f;
        r.p.ptch = (combo & 4) ? 1.0f : 0.0f;
        r.p.sprd = (combo & 8) ? 1.0f : 0.0f;
        r.p.fdbk = 1.0f;
        for (long i = 0; i < 2 * 48000; ++i, ++r.n)
        {
            if (r.n % 48 == 0)
            {
                r.d.SetParams(r.p.time, r.p.fdbk, r.p.diff, r.p.gran, r.p.size, r.p.ptch, r.p.sprd);
            }
            r.d.Process(i < 4800 ? 0.3f : 0.0f);
            for (int k = 0; k < 3; ++k)
            {
                minAge = std::min(minAge, r.d.TapAge(k));
                maxAge = std::max(maxAge, r.d.TapAge(k));
            }
        }
        reads += r.d.ReadCount();
        violations += r.d.AgeViolations();
    }
    std::printf("  read ages: %llu reads over 16 corner settings, %llu violations, ages in [%.1f, %.1f] (G = 2, capacity - G = %u)\n",
        static_cast<unsigned long long>(reads), static_cast<unsigned long long>(violations), minAge, maxAge, MorphDelay::kCapacity - 2);
    Check(reads == 16ull * 2 * 48000 * 3, "every tap read of every sample was counted");
    Check(violations == 0, "no read age outside [G, capacity - G]");
    Check(minAge == 2.0, "the lower clamp was reached (TIME 1 ms, SIZE 1, PTCH 0 forces the raw age below G)");
}

void TestClear()
{
    Rig r;
    r.Run(48000, [](long n) { return 0.5f * std::sin(0.1f * static_cast<float>(n)); });
    Check(r.d.Written() == 48000, "written counter counts samples");
    r.d.Clear();
    bool zero = true;
    for (uint32_t i = 0; i < MorphDelay::kCapacity; ++i)
    {
        zero = zero && r.d.History()[i] == 0.0f;
    }
    Check(zero && r.d.Written() == 0, "Clear zeroes the history and the written counter");
    Rig big;
    big.Run(MorphDelay::kCapacity + 10, [](long) { return 0.1f; });
    Check(big.d.Written() == MorphDelay::kCapacity, "written counter saturates at capacity");
}
}

int main()
{
    TestFeedbackZero();
    TestEchoDecay();
    TestTaps();
    TestPtchLfo();
    TestSlew();
    TestSaturatorAndProtector();
    TestNeverBlowsUp();
    TestNonFinite();
    TestReadAges();
    TestClear();

    if (g_failures != 0)
    {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("MorphDelay_conventional_test: all checks passed\n");
    return 0;
}
