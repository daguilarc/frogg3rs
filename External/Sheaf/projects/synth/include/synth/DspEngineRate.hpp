#pragma once

// Runs an engine at a reduced rate when the host runs above 48 kHz.
//
// The engine runs at the host rate divided by EngineRateDivider(): the
// smallest power of two that brings it to 48 kHz or below (proved in the
// Frogg3rs openspec/specs/froggers-engine-rate/EngineRateDivider.lean). At 48 kHz and below the
// divider is 1 and Process() calls the engine with the host's own buffers,
// so nothing changes. Above it, input is decimated and output interpolated by
// a linear-phase Kaiser lowpass of 72 * N - 1 taps, cut off at 11 / (24 * N)
// of the host rate: 22 kHz at 96 and 192 kHz, the same filter as the 4:1
// decimator in DspBuffers.hpp when N is 4.
//
// Converted output is clamped to [-1, 1], because the interpolator overshoots
// sharp edges and an engine's full-scale output must stay full scale.
//
// Prepare() allocates and must not run on the audio thread. Process() never
// allocates and accepts any number of frames, including more than prepared.

#include "synth/DspBuffers.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace synth {

inline constexpr double kEngineRateCeilingHz = 48000.0;
inline constexpr std::size_t kEngineRateMaxDivider = 8;

constexpr std::size_t EngineRateDivider(double hostRate) {
    std::size_t divider = 1;
    while (divider < kEngineRateMaxDivider && hostRate > kEngineRateCeilingHz * static_cast<double>(divider)) {
        divider *= 2;
    }
    return divider;
}

namespace detail {

constexpr std::size_t EngineRateTaps(std::size_t divider) { return 72 * divider - 1; }

inline constexpr auto kEngineRateCoefficients2 =
    MakeKaiserLowpass<EngineRateTaps(2)>(11.0 / 48.0, 9.0);
inline constexpr auto kEngineRateCoefficients8 =
    MakeKaiserLowpass<EngineRateTaps(8)>(11.0 / 192.0, 9.0);

}  // namespace detail

class EngineRateConverter {
public:
    static constexpr std::size_t kMaxChannels = 2;
    static constexpr std::size_t kMaxTaps = detail::EngineRateTaps(kEngineRateMaxDivider);
    // Every polyphase branch of the interpolator has at most this many taps.
    static constexpr std::size_t kPhaseTaps = 72;

    // reduce = false keeps the engine at the host rate whatever it is.
    void Prepare(double hostRate, std::size_t maxHostFrames, bool reduce = true) {
        hostRate_ = hostRate;
        divider_ = reduce ? EngineRateDivider(hostRate) : 1;
        maxHostFrames_ = maxHostFrames;
        const std::size_t chunkFrames = std::max<std::size_t>(1, maxHostFrames);
        taps_ = divider_ == 1 ? 0 : detail::EngineRateTaps(divider_);
        coefficients_.fill(0.0f);
        const double* source = nullptr;
        if (divider_ == 2) {
            source = detail::kEngineRateCoefficients2.data();
        } else if (divider_ == 4) {
            source = kFourToOneDecimatorCoefficients.data();
        } else if (divider_ == 8) {
            source = detail::kEngineRateCoefficients8.data();
        }
        for (std::size_t i = 0; i < taps_; ++i) {
            coefficients_[i] = static_cast<float>(source[i]);
        }
        const std::size_t engineFrames = chunkFrames / divider_ + 1;
        for (std::size_t c = 0; c < kMaxChannels; ++c) {
            engineIn_[c].assign(engineFrames, 0.0f);
            engineOut_[c].assign(engineFrames, 0.0f);
            decimatorHistory_[c].fill(0.0f);
            interpolatorHistory_[c].fill(0.0f);
            // Holds what one call can produce beyond what it hands back.
            fifo_[c].assign(chunkFrames + 2 * divider_, 0.0f);
        }
        decimatorWrite_ = 0;
        interpolatorNewest_ = 0;
        phase_ = 0;
        fifoRead_ = 0;
        // N - 1 zeros up front, so a call always has enough output to hand
        // back whatever its frame count.
        fifoCount_ = divider_ - 1;
        chunkOffset_ = 0;
    }

    std::size_t Divider() const { return divider_; }
    double HostRate() const { return hostRate_; }
    double EngineRate() const { return hostRate_ / static_cast<double>(divider_); }
    // At divider 1 the engine sees the host's own blocks, so this is the
    // host's size unchanged.
    std::size_t MaxEngineFrames() const {
        return divider_ == 1 ? maxHostFrames_ : maxHostFrames_ / divider_ + 1;
    }

    // Host samples from the engine writing a sample to it reaching the host:
    // the interpolator's group delay plus the N - 1 zeros.
    std::size_t OutputLatencyHostSamples() const {
        return divider_ == 1 ? 0 : (taps_ - 1) / 2 + (divider_ - 1);
    }

    // Host samples from host input to host output through an engine that
    // passes input straight to output: both filters' delays. The zeros do not
    // add, because an engine sample is formed from the last of its divider_
    // host samples, which is divider_ - 1 samples after the first.
    std::size_t RoundTripLatencyHostSamples() const {
        return divider_ == 1 ? 0 : taps_ - 1;
    }

    // During an engine call: the host frame where the chunk being converted
    // starts, so a host can stamp each chunk of an oversized block with its
    // own time.
    std::size_t CurrentChunkHostOffset() const { return chunkOffset_; }

    // engineCall(const float* const* in, int numIn, float* const* out, int numOut, std::size_t frames)
    template <typename EngineCall>
    void Process(const float* const* inputs, int numInputs, float* const* outputs, int numOutputs,
                 std::size_t frames, EngineCall&& engineCall) {
        if (divider_ == 1) {
            engineCall(inputs, numInputs, outputs, numOutputs, frames);
            return;
        }
        std::size_t done = 0;
        while (done < frames) {
            const std::size_t chunk = std::min(frames - done, std::max<std::size_t>(1, maxHostFrames_));
            chunkOffset_ = done;
            ProcessChunk(inputs, numInputs, outputs, numOutputs, done, chunk, engineCall);
            done += chunk;
        }
    }

private:
    template <typename EngineCall>
    void ProcessChunk(const float* const* inputs, int numInputs, float* const* outputs, int numOutputs,
                      std::size_t offset, std::size_t frames, EngineCall& engineCall) {
        const std::size_t inChannels =
            inputs == nullptr ? 0 : std::min<std::size_t>(kMaxChannels, static_cast<std::size_t>(std::max(0, numInputs)));
        const std::size_t outChannels =
            outputs == nullptr ? 0 : std::min<std::size_t>(kMaxChannels, static_cast<std::size_t>(std::max(0, numOutputs)));

        // Decimate: one engine sample per divider_ host samples.
        std::size_t engineFrames = 0;
        for (std::size_t f = 0; f < frames; ++f) {
            for (std::size_t c = 0; c < kMaxChannels; ++c) {
                const float x = c < inChannels && inputs[c] != nullptr ? inputs[c][offset + f] : 0.0f;
                decimatorHistory_[c][decimatorWrite_] = x;
            }
            decimatorWrite_ = decimatorWrite_ + 1 == taps_ ? 0 : decimatorWrite_ + 1;
            if (++phase_ < divider_) {
                continue;
            }
            phase_ = 0;
            for (std::size_t c = 0; c < inChannels; ++c) {
                float sum = 0.0f;
                std::size_t index = decimatorWrite_;
                for (std::size_t tap = 0; tap < taps_; ++tap) {
                    index = index == 0 ? taps_ - 1 : index - 1;
                    sum += coefficients_[tap] * decimatorHistory_[c][index];
                }
                engineIn_[c][engineFrames] = sum;
            }
            ++engineFrames;
        }

        if (engineFrames > 0) {
            const float* engineInputs[kMaxChannels] = {engineIn_[0].data(), engineIn_[1].data()};
            float* engineOutputs[kMaxChannels] = {engineOut_[0].data(), engineOut_[1].data()};
            for (std::size_t c = 0; c < outChannels; ++c) {
                std::fill_n(engineOut_[c].data(), engineFrames, 0.0f);
            }
            engineCall(inChannels == 0 ? nullptr : engineInputs, static_cast<int>(inChannels),
                       engineOutputs, static_cast<int>(outChannels), engineFrames);
        }

        // Interpolate: divider_ host samples per engine sample, into the FIFO.
        const std::size_t fifoSize = fifo_[0].size();
        const float gain = static_cast<float>(divider_);
        for (std::size_t j = 0; j < engineFrames; ++j) {
            interpolatorNewest_ = interpolatorNewest_ == 0 ? kPhaseTaps - 1 : interpolatorNewest_ - 1;
            for (std::size_t c = 0; c < kMaxChannels; ++c) {
                interpolatorHistory_[c][interpolatorNewest_] = c < outChannels ? engineOut_[c][j] : 0.0f;
            }
            for (std::size_t p = 0; p < divider_; ++p) {
                const std::size_t write = (fifoRead_ + fifoCount_) % fifoSize;
                for (std::size_t c = 0; c < outChannels; ++c) {
                    float sum = 0.0f;
                    std::size_t index = interpolatorNewest_;
                    for (std::size_t tap = p; tap < taps_; tap += divider_) {
                        sum += coefficients_[tap] * interpolatorHistory_[c][index];
                        index = index + 1 == kPhaseTaps ? 0 : index + 1;
                    }
                    // The filter can overshoot; the engine's output never
                    // leaves full scale, so neither does the host's.
                    fifo_[c][write] = std::clamp(sum * gain, -1.0f, 1.0f);
                }
                ++fifoCount_;
            }
        }

        // Hand back exactly `frames` host samples.
        for (std::size_t f = 0; f < frames; ++f) {
            for (std::size_t c = 0; c < outChannels; ++c) {
                if (outputs[c] != nullptr) {
                    outputs[c][offset + f] = fifo_[c][fifoRead_];
                }
            }
            fifoRead_ = fifoRead_ + 1 == fifoSize ? 0 : fifoRead_ + 1;
            --fifoCount_;
        }
        // Extra device channels repeat the converted pair, as an app that opts
        // in does itself at the engine rate (Frogg3rs repeats L/R).
        for (int c = static_cast<int>(outChannels); c < numOutputs; ++c) {
            if (outputs == nullptr || outputs[c] == nullptr) {
                continue;
            }
            const float* source = outChannels == 0 ? nullptr : outputs[static_cast<std::size_t>(c) % outChannels];
            if (source == nullptr) {
                std::fill_n(outputs[c] + offset, frames, 0.0f);
            } else {
                std::copy_n(source + offset, frames, outputs[c] + offset);
            }
        }
    }

    double hostRate_ = 48000.0;
    std::size_t divider_ = 1;
    std::size_t maxHostFrames_ = 1;
    std::size_t taps_ = 0;
    std::array<float, kMaxTaps> coefficients_{};
    std::array<std::array<float, kMaxTaps>, kMaxChannels> decimatorHistory_{};
    std::array<std::array<float, kPhaseTaps>, kMaxChannels> interpolatorHistory_{};
    std::array<std::vector<float>, kMaxChannels> engineIn_;
    std::array<std::vector<float>, kMaxChannels> engineOut_;
    std::array<std::vector<float>, kMaxChannels> fifo_;
    std::size_t decimatorWrite_ = 0;
    std::size_t interpolatorNewest_ = 0;
    std::size_t phase_ = 0;
    std::size_t fifoRead_ = 0;
    std::size_t fifoCount_ = 0;
    std::size_t chunkOffset_ = 0;
};

}  // namespace synth
