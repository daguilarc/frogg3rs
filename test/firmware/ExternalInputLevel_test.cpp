// What an external signal does on the Guitar build, at the stored defaults: the level it comes out
// at, and how loud it has to be to open the gate.
#include "FroggersEngine.hpp"
#include "Page.hpp"

#include <cmath>
#include <cstdio>
#include <memory>

#include "Check.hpp"

namespace
{
constexpr float kSampleRate = 48000.0f;
constexpr int kBlock = 48;

struct Rig
{
    PageManager pages;
    FroggersEngine e;

    Rig()
    {
        e.Config(&pages);
        pages.SetAllParamsTracking();
        e.SetSampleRate(kSampleRate);
    }
};

float Db(float ratio)
{
    return 20.0f * std::log10(ratio);
}

// Chain level over input level, in dB, averaged over guitar-range sines so that the comb's peaks
// and notches do not decide the answer. Each tone settles for one second and is measured for one.
float GainDb(float amplitude)
{
    double inPower = 0.0;
    double outPower = 0.0;
    for (const float hz : {82.4f, 110.0f, 146.8f, 196.0f, 246.9f, 329.6f, 440.0f, 659.3f})
    {
        auto rig = std::make_unique<Rig>();
        for (int s = 0; s < 2 * static_cast<int>(kSampleRate); s += kBlock)
        {
            float in[kBlock];
            float out[kBlock];
            for (int i = 0; i < kBlock; ++i)
            {
                in[i] = amplitude * std::sin(2.0f * float(M_PI) * std::fmod(hz * float(s + i) / kSampleRate, 1.0f));
            }
            rig->e.ProcessBlock(in, out, kBlock);
            for (int i = 0; s >= static_cast<int>(kSampleRate) && i < kBlock; ++i)
            {
                inPower += double(in[i]) * in[i];
                outPower += double(out[i]) * out[i];
            }
        }
    }
    return Db(static_cast<float>(std::sqrt(outPower / inPower)));
}

// Holds the input at each level for two seconds in turn and reports whether the gate ended open.
bool GateAfter(std::initializer_list<float> levels)
{
    auto rig = std::make_unique<Rig>();
    for (const float level : levels)
    {
        float in[kBlock];
        float out[kBlock];
        for (float& x : in)
        {
            x = level;
        }
        for (int s = 0; s < 2 * static_cast<int>(kSampleRate); s += kBlock)
        {
            rig->e.ProcessBlock(in, out, kBlock);
        }
    }
    return rig->e.m_extGate.m_state;
}
} // namespace

int main()
{
    // An external signal comes out at about the level it went in, quiet or loud.
    for (const float amplitude : {0.01f, 0.1f, 0.5f})
    {
        const float gain = GainDb(amplitude);
        std::printf("  input peak %.2f: %+.1f dB through the Guitar chain\n", amplitude, gain);
        Check(std::fabs(gain) <= 6.0f, "an external signal comes out within 6 dB of its input level");
    }

    // The gate, in the input's own level: opens above 0.002 and closes below 0.001.
    Check(!GateAfter({0.0018f}), "an input level of 0.0018 leaves the gate closed");
    Check(GateAfter({0.0022f}), "an input level of 0.0022 opens the gate");
    Check(GateAfter({0.0022f, 0.0012f}), "falling to 0.0012 keeps an open gate open");
    Check(!GateAfter({0.0022f, 0.0008f}), "falling to 0.0008 closes it");

    if (g_failures == 0)
    {
        std::printf("PASS: ExternalInputLevel_test\n");
        return 0;
    }
    std::printf("FAILED: %d check(s)\n", g_failures);
    return 1;
}
