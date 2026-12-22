#pragma once

// Calls an engine through an EngineRateConverter from a host's AudioBlock.
// At divider 1 the engine receives a block with the host's own fields.

#include "synth/AppContext.hpp"
#include "synth/DspEngineRate.hpp"
#include "synth/PatchPersistence.hpp"

#include <cstdint>

namespace synth {

// Whether a host reduces the engine rate above 48 kHz: the app asks for it
// (RuntimeConfig::reduceEngineRateAbove48k) and the player has not chosen
// "Match device" on the Audio page. Hosts pass this to
// EngineRateConverter::Prepare as its `reduce` argument.
inline bool ReducesEngineRate(const RuntimeConfig& config, const AudioDeviceState& state) {
    return config.reduceEngineRateAbove48k && !state.engineRateMatchesDevice;
}

// Whether changing the "Engine rate" choice from `wasReduced` to `reduce` moves
// the engine to a different rate for a host at `hostRate`. At 48 kHz and below
// both choices give the same rate, so a host re-prepares nothing (and its
// transport keeps running).
inline bool EngineRateChoiceNeedsReprepare(double hostRate, bool wasReduced, bool reduce) {
    const std::size_t before = wasReduced ? EngineRateDivider(hostRate) : 1;
    const std::size_t after = reduce ? EngineRateDivider(hostRate) : 1;
    return before != after;
}

template <typename EngineT>
void ProcessAtEngineRate(EngineRateConverter& converter, EngineT& engine, const AudioBlock& host,
                         std::uint64_t timestamp) {
    converter.Process(host.inputs, host.numInputChannels, host.outputs, host.numOutputChannels, host.numFrames,
        [&](const float* const* inputs, int numInputs, float* const* outputs, int numOutputs, std::size_t frames) {
            AudioBlock block;
            block.inputs = inputs;
            block.outputs = outputs;
            block.numInputChannels = numInputs;
            block.numOutputChannels = numOutputs;
            block.numFrames = frames;
            block.numRequestedInputChannels = host.numRequestedInputChannels;
            // Each chunk of an oversized host block carries its own time.
            const std::size_t offset = converter.CurrentChunkHostOffset();
            const std::uint64_t offsetMicros = offset == 0 || !(converter.HostRate() > 0.0)
                ? 0
                : static_cast<std::uint64_t>(1.0e6 * static_cast<double>(offset) / converter.HostRate());
            engine.ProcessBlock(block, timestamp + offsetMicros);
        });
}

}  // namespace synth
