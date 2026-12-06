// Click baseline: max |y[n]-y[n-1]| of the Guitar chain (FroggersEngine::ProcessBlock,
// FROGGERS_VARIANT_GUITAR) at default knobs, 48 kHz, 48-sample blocks.
#include "FroggersEngine.hpp"
#include "Page.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

static const int kFs = 48000;
static const int kN = 2 * kFs;      // 96000 samples per signal
static const int kWarm = kFs / 2;   // steady-state window starts at 0.5 s
static const unsigned kSeed = 12345;

static bool gDiag = false;
static void stats(const char* name, const std::vector<float>& in)
{
    static PageManager* pm = nullptr;
    PageManager* pageManager = new PageManager();
    FroggersEngine* engine = new FroggersEngine();
    (void)pm;
    engine->Config(pageManager);
    pageManager->SetAllParamsTracking();
    engine->SetSampleRate(48000.0f);
    engine->SetSimFxInsert(nullptr, nullptr);
    if (gDiag) for (int r = 0; r < 3; r++) engine->m_audioGenParams->m_parameters[r].m_knobValue = 0.0f; // DIAGNOSTIC: V1VO..V3VO = 0
    std::vector<float> out(in.size());
    for (size_t i = 0; i < in.size(); i += 48)
        engine->ProcessBlock(in.data() + i, out.data() + i, 48);
    for (int pass = 0; pass < 2; pass++)
    {
        int start = pass == 0 ? 1 : kWarm;
        std::vector<double> d;
        double mx = 0, peak = 0;
        for (int i = start; i < kN; i++)
        {
            double s = std::fabs((double)out[i] - (double)out[i - 1]);
            d.push_back(s);
            mx = std::max(mx, s);
            peak = std::max(peak, (double)std::fabs(out[i]));
        }
        std::sort(d.begin(), d.end());
        double p999 = d[(size_t)std::ceil(0.999 * d.size()) - 1];
        std::printf("%-26s window=%s samples=%zu maxStep=%.6f p99.9=%.6f outPeak=%.4f n(step>0.5)=%d\n", name,
                    pass == 0 ? "all(from n=1)" : "steady(n>=24000)", d.size(), mx, p999, peak, (int)(d.end() - std::upper_bound(d.begin(), d.end(), 0.5)));
    }
    delete engine;
    delete pageManager;
}

int main(int argc, char** argv)
{
    gDiag = argc > 1;
    std::printf("mode=%s\n", gDiag ? "DIAGNOSTIC V1VO..V3VO=0" : "default knobs");
    std::printf("seed=%u fs=%d N=%d block=48\n", kSeed, kFs, kN);
    for (double A : {0.5, 1.0})
    {
        std::vector<float> s(kN);
        for (int i = 0; i < kN; i++)
            s[i] = (float)(A * std::sin(2.0 * M_PI * 440.0 * i / kFs));
        char nm[64];
        std::snprintf(nm, sizeof nm, "sine440 A=%.1f", A);
        stats(nm, s);
        std::printf("   analytic max step of pure sine = %.6f\n", 2.0 * M_PI * 440.0 / kFs * A);
    }
    stats("silence (osc only)", std::vector<float>(kN, 0.0f));
    std::mt19937 rng(kSeed);
    std::uniform_real_distribution<float> u(-0.5f, 0.5f);
    std::vector<float> n(kN, 0.0f);
    for (int i = 0; i < kN; i++)
        if ((i / 2400) % 2 == 0) n[i] = u(rng);
    stats("noise bursts 50/50 A=0.5", n);
    return 0;
}
