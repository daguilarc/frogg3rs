#pragma once

// Shared rig for the MorphDelay host tests: one engine on its own caller-supplied storage
// (history plus the four diffuser buffers), driven in 48-sample blocks like the firmware.

#include "MorphDelay.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace MorphRig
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
    std::vector<float> apStorage[MorphDelay::kStages];
    MorphDelay d;
    Params p;
    long n = 0;

    Rig()
    {
        float* ap[MorphDelay::kStages];
        for (int i = 0; i < MorphDelay::kStages; ++i)
        {
            apStorage[i].assign(MorphDelay::kApSize[i], 0.0f);
            ap[i] = apStorage[i].data();
        }
        d.Init(storage.data(), ap, kFs);
    }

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
}

using namespace MorphRig;
