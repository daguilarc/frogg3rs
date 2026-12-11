#pragma once

#include "../core/FroggersEngine.hpp"
#include "daisy.h"

using namespace daisy;

// The delay's history (2 MiB) and four all-pass buffers (1.44 MB) live in SDRAM. They are plain
// zero-initialised arrays: SDRAM is not usable until DaisyIO::Init has run m_field.Init(), so
// nothing here touches them. The constructor only hands their addresses to the engine;
// OnHardwareReady() (called by DaisyIO::Init after m_field.Init(), before StartAudio) clears them.
DSY_SDRAM_BSS static float s_delayHistory[MorphDelay::kCapacity];
DSY_SDRAM_BSS static float s_delayAp0[MorphDelay::kApSize[0]];
DSY_SDRAM_BSS static float s_delayAp1[MorphDelay::kApSize[1]];
DSY_SDRAM_BSS static float s_delayAp2[MorphDelay::kApSize[2]];
DSY_SDRAM_BSS static float s_delayAp3[MorphDelay::kApSize[3]];

struct FroggersGuitar : FroggersEngine
{
    FroggersGuitar()
    {
        float* const ap[MorphDelay::kStages] = {s_delayAp0, s_delayAp1, s_delayAp2, s_delayAp3};
        SetDelayStorage(s_delayHistory, ap);
    }

    // Left jack: the delay's wet signal only. Right jack: the chain, as the left jack carried it
    // before the Delay page existed.
    void Process(AudioHandle::InputBuffer& in, AudioHandle::OutputBuffer& out, size_t size)
    {
        ProcessBlockWetAndChain(in[0], out[0], out[1], size);
    }
};
