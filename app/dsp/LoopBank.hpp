#pragma once

// The LooP page's four loops (openspec/specs/froggers-loop-page, design in
// openspec/changes/loop-page/design.md). They run at the device rate, after
// the instrument's own limiter and decimator: a take records the
// instrument alone, and the sum of the loops comes back out of Process()
// for the caller to add and limit.
//
// Threads. Allocate() and PrepareNextPart() run on the message thread,
// before any take, and touch every page of the storage so the audio thread
// never first-touches memory (design.md, "Keeping CPU bounded"). Everything
// else runs on the audio thread and never allocates, waits, or goes over a
// whole loop: a close blends at most kSeamSeconds of samples, and Clear only
// marks a loop empty.

#include "DspMath.hpp"
#include "Fuegoize.hpp"
#include "HalfbandDecimator.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>

namespace synth_froggers::dsp {

inline constexpr std::size_t kLoopColumns = 4;

// Row of a knob on the LooP page, top to bottom; slot = row * 4 + column.
enum class LoopRow : std::size_t { Loop = 0, Speed = 1, Crispy = 2, Pull = 3 };

// Each row's default knob: Loop full (the recorded level), Speed centre
// (x1), Crispy zero (the whole loop), Pull centre (free).
inline constexpr std::array<float, kLoopColumns> kLoopRowDefaults{1.0f, 0.5f, 0.0f, 0.5f};

enum class LoopState {
    Empty,      // no audio; adds nothing and costs nothing
    Recording,  // a take is open
    Closing,    // the take's length is fixed; recording runs on to the beat
    Playing,
};

// One column's knob values, 0..1, as the parameter model hands them over.
// `speedBase` is Speed before modulation, which decides whether the knob
// itself sits in the stop band (R35).
struct LoopKnobs {
    float volume = 1.0f;
    float speed = 0.5f;
    float speedBase = 0.5f;
    float crispy = 0.0f;
    float pull = 0.5f;
};

// Speed's stop band around a quarter of the knob's travel (R34). Its width
// is set by feel on screen and on a controller; design.md records it.
inline constexpr float kSpeedStopBandLow = 0.21f;
inline constexpr float kSpeedStopBandHigh = 0.29f;
inline constexpr float kSpeedStopped = 0.5f * (kSpeedStopBandLow + kSpeedStopBandHigh);
inline constexpr float kSpeedBandWidth = kSpeedStopBandHigh - kSpeedStopBandLow;

// True while a Speed knob, as set by hand and scene blend, sits in the band
// (edges included): its loop is stopped, and a colour controller lights it
// red (R44).
inline constexpr bool SpeedKnobInStopBand(float knob) {
    return knob >= kSpeedStopBandLow && knob <= kSpeedStopBandHigh;
}

// Knob position to playback speed, design.md's table: x4 reverse at 0,
// x1 reverse at 0.125, stopped across the band, x1 at 0.5, x4 at 1.
// Linear between x1 reverse and x1 outside the band, exponential beyond.
// Continuous everywhere, so no jump.
inline float SpeedFromKnob(float knob) {
    const float k = std::clamp(knob, 0.0f, 1.0f);
    if (k >= 0.5f) return std::exp2(2.0f * (k - 0.5f) / 0.5f);
    if (k > kSpeedStopBandHigh) return (k - kSpeedStopBandHigh) / (0.5f - kSpeedStopBandHigh);
    if (k >= kSpeedStopBandLow) return 0.0f;
    if (k >= 0.125f) return -(kSpeedStopBandLow - k) / (kSpeedStopBandLow - 0.125f);
    return -std::exp2(2.0f * (0.125f - k) / 0.125f);
}

// Modulation skips the band (R35). With the knob in the band the loop
// stays stopped whatever modulation does. Otherwise the band counts as
// one point: the modulation offset is applied in a travel with the band
// removed, then mapped back, so a sweep passes through the stop without
// dwelling there.
inline float SpeedKnobAfterBand(float base, float modulated) {
    if (base >= kSpeedStopBandLow && base <= kSpeedStopBandHigh) return kSpeedStopped;
    const auto collapse = [](float k) { return k < kSpeedStopBandLow ? k : k - kSpeedBandWidth; };
    const float c = std::clamp(collapse(base) + (modulated - base), 0.0f, 1.0f - kSpeedBandWidth);
    if (c < kSpeedStopBandLow) return c;
    if (c == kSpeedStopBandLow) return kSpeedStopped;
    return c + kSpeedBandWidth;
}

// Crispy on a loop (design.md, "Crispy on a loop"). The knob sets `k`
// scrambled bits: zero is no grains, and the rest of its travel maps evenly
// to 2..8, since k = 1 would scramble nothing.
inline int CrispyBits(float knob) {
    if (!(knob > 0.0f)) return 0;
    return 2 + std::min(6, static_cast<int>(knob * 7.0f));
}

// The instrument's own Crispy function at `k` bits on an 8-bit step, keyed
// by column so each loop differs. It scrambles the low k bits and keeps the
// rest, so it is a permutation of 0..255 (checked in FroggersLoopTests.cpp
// and openspec/specs/froggers-loop-page/LoopGrains.lean).
inline std::uint8_t LoopScramble(int k, std::size_t column, std::uint8_t step) {
    if (k <= 0) return step;
    const float out = Fuegoize((static_cast<float>(step) + 0.5f) / 255.0f, static_cast<float>(k) / 8.0f,
                               static_cast<std::uint8_t>(column));
    return static_cast<std::uint8_t>(std::floor(out * 255.0f));
}

// The recording is 256 steps; at `k` bits it is cut into G = 2^(k-1)
// grains of S = 256 / G steps. Grain `n` is aimed at its own place in the
// loop, moved on one step per pass, before the scramble.
inline std::uint8_t GrainStartArgument(int k, std::uint32_t n) {
    const std::uint32_t grains = 1u << (k - 1);
    const std::uint32_t steps = 256u / grains;
    return static_cast<std::uint8_t>((n % grains) * steps + (n / grains) % steps);
}
inline std::uint8_t GrainStartStep(int k, std::size_t column, std::uint32_t n) {
    return LoopScramble(k, column, GrainStartArgument(k, n));
}
// Loudness relative to the Loop knob: never above it. The factor 51 keeps
// loudness from following position.
inline float GrainLoudness(int k, std::size_t column, std::uint32_t n) {
    const std::uint32_t mask = (1u << k) - 1u;
    return 1.0f - static_cast<float>(LoopScramble(k, column, static_cast<std::uint8_t>((51u * n) & mask))) / 255.0f;
}
// A grain turns when it would run into the end of the recording.
inline bool GrainTurns(int k, std::size_t column, std::uint32_t n) {
    return static_cast<std::uint32_t>(GrainStartStep(k, column, n)) + (256u >> (k - 1)) > 256u;
}

// The bent clock (design.md, "The bent clock"): an offset in quarter notes
// on top of the master clock. Each frame a loop leads, it gains
// (bpm / base - 1) times the clock's own step, so the bent clock moves at
// bpm / base of the master's rate: always positive, since both tempos are
// within 30..300, so it never runs backwards. Once no loop leads, the offset
// slews to the nearest multiple of two quarter notes, because Swing pairs
// beats, at most a quarter faster or slower than the master, so it still
// only goes forward. While no loop has ever led, it is exactly 0.
class BentClock {
public:
    static constexpr double kSettleRate = 0.25;   // the largest change of rate while settling
    static constexpr double kSettleFloor = 0.02;  // the smallest
    void Advance(bool leading, double ratio, double quarterNotesPerSample) {
        if (leading) {
            offset_ += (ratio - 1.0) * quarterNotesPerSample;
            return;
        }
        if (offset_ == 0.0) return;
        // Proportional far away, never slower than kSettleFloor near the
        // target, so it lands on it exactly rather than only approaching.
        const double target = 2.0 * std::round(offset_ / 2.0);
        const double difference = target - offset_;
        const double rate = std::clamp(std::fabs(difference) * kSettleRate, kSettleFloor, kSettleRate);
        const double move = rate * quarterNotesPerSample;
        if (std::fabs(difference) <= move) {
            offset_ = target;
            return;
        }
        offset_ += difference > 0.0 ? move : -move;
    }
    double Offset() const { return offset_; }
    // The transport starting: the bent clock is the master clock again.
    void Reset() { offset_ = 0.0; }

private:
    double offset_ = 0.0;
};

class LoopBank {
public:
    static constexpr std::size_t kLoops = kLoopColumns;
    static constexpr double kMaxSeconds = 15.0;       // R3
    static constexpr double kSeamSeconds = 0.005;     // the crossfade at the seam and at a cut
    static constexpr double kVolumeSlewSeconds = 0.01;
    static constexpr float kMaxRate = 4.0f;           // after every factor, either way
    static constexpr double kRateSmoothingSeconds = 0.02;  // for choosing the copy only
    static constexpr std::size_t kPrepareFramesPerPart = std::size_t{1} << 16;

    enum class PressResult { Started, Closing, Refused, Cleared };
    static constexpr double kDoublePressSeconds = 0.3;  // R40

    // V (false) or + (true): whether takes started from now on hear the
    // other loops as well as the instrument (R39).
    void SetTakesHearLoops(bool hear) { takesHearLoops_.store(hear, std::memory_order_relaxed); }
    bool TakesHearLoops() const { return takesHearLoops_.load(std::memory_order_relaxed); }

    // What the screen draws for one loop (design.md: "The audio thread
    // updates one of 256 stored peaks as it writes. The screen draws those
    // and never scans the audio.") Read on the UI thread.
    static constexpr std::size_t kPeaks = 256;
    struct View {
        LoopState state = LoopState::Empty;
        float playhead = 0.0f;  // the loop's own position, 0..1
        float grain = 0.0f;     // where the reader playing is, 0..1
        float taken = 0.0f;     // while recording: how much of the limit is used, 0..1
        std::array<float, kPeaks> peaks{};
    };
    View ViewOf(std::size_t i) const {
        const Published& p = published_.at(i);
        View v;
        v.state = static_cast<LoopState>(p.state.load(std::memory_order_acquire));
        v.playhead = p.playhead.load(std::memory_order_relaxed);
        v.grain = p.grain.load(std::memory_order_relaxed);
        v.taken = p.taken.load(std::memory_order_relaxed);
        for (std::size_t j = 0; j < kPeaks; ++j) v.peaks[j] = p.peaks[j].load(std::memory_order_relaxed);
        return v;
    }

    // The scramble orders are tables built here, once, so no scramble runs
    // per sample: 9 settings of k, 4 columns, 256 steps.
    LoopBank() {
        for (int k = 0; k <= 8; ++k)
            for (std::size_t column = 0; column < kLoops; ++column)
                for (int step = 0; step < 256; ++step)
                    scramble_[k][column][step] = LoopScramble(k, column, static_cast<std::uint8_t>(step));
    }

    // Message thread. Sized for kMaxSeconds at `maxSampleRate` plus one
    // seam, stereo, with a half-rate and a quarter-rate copy after it (so
    // 1.75 times the recording). A second call at the same size keeps the
    // storage and the loops in it.
    void Allocate(double maxSampleRate) {
        const std::size_t maxFrames = static_cast<std::size_t>(std::floor(kMaxSeconds * maxSampleRate));
        const std::size_t capacity = maxFrames + SeamFramesAt(maxSampleRate) + kCopyTailFrames;
        if (capacity == capacityFrames_ && storage_[0] != nullptr) return;
        ready_.store(false, std::memory_order_seq_cst);
        capacityFrames_ = capacity;
        halfOffset_ = capacity * 2;
        quarterOffset_ = halfOffset_ + (capacity / 2 + 2) * 2;
        totalFloats_ = quarterOffset_ + (capacity / 4 + 2) * 2;
        for (auto& buffer : storage_) buffer = std::make_unique_for_overwrite<float[]>(totalFloats_);
        preparedFloats_ = 0;
        loops_ = {};
    }

    // Message thread. Touches the next part of every loop's storage;
    // returns true once all of it is ready, and from then on takes are
    // accepted.
    bool PrepareNextPart() {
        if (storage_[0] == nullptr) return false;
        if (preparedFloats_ < totalFloats_) {
            const std::size_t part = std::min(kPrepareFramesPerPart * 2, totalFloats_ - preparedFloats_);
            for (auto& buffer : storage_) std::fill_n(buffer.get() + preparedFloats_, part, 0.0f);
            preparedFloats_ += part;
        }
        if (preparedFloats_ >= totalFloats_) ready_.store(true, std::memory_order_release);
        return Ready();
    }

    bool Ready() const { return ready_.load(std::memory_order_acquire); }

    // Before audio starts. Loops are kept across a rate change and play at
    // the pitch they were recorded at (R22).
    void SetSampleRate(double sampleRate) {
        sampleRate_ = sampleRate;
        seamFrames_ = SeamFramesAt(sampleRate);
        volumeStep_ = static_cast<float>(1.0 / std::max(1.0, kVolumeSlewSeconds * sampleRate));
        smoothing_ = static_cast<float>(1.0 - std::exp(-1.0 / (kRateSmoothingSeconds * sampleRate)));
    }

    // Audio thread, for a block in which no loop runs: the time still counts
    // towards the double-press window (R40), which Process() otherwise keeps.
    void SkipFrames(std::size_t frames) {
        if (Ready()) frame_ += frames;
    }

    // Audio thread: a press on the Loop knob. Empty starts a take; a take
    // in progress closes on the nearest whole beat; a recorded loop is
    // silenced and a new take replaces it (R33, R34). A new take needs
    // loops playing (the transport running, or Freeze on: R47) and the
    // storage ready.
    PressResult Press(std::size_t i, double samplesPerBeat, bool loopsPlay) {
        if (!Ready() || i >= kLoops) return PressResult::Refused;
        Loop& loop = loops_[i];
        // A second press within kDoublePressSeconds leaves the loop empty,
        // whatever the first did (R40). The first press is never delayed.
        const double window = kDoublePressSeconds * sampleRate_;
        if (loop.lastPress != kNoPress && static_cast<double>(frame_ - loop.lastPress) <= window) {
            loop.lastPress = kNoPress;
            Clear(i);
            return PressResult::Cleared;
        }
        loop.lastPress = frame_;
        switch (loop.state) {
        case LoopState::Recording:
            BeginClose(loop, std::max(1.0, std::round(static_cast<double>(loop.written) / samplesPerBeat)),
                       samplesPerBeat);
            FinishCloseIfDue(i);
            return PressResult::Closing;
        case LoopState::Closing:
            return PressResult::Closing;
        case LoopState::Empty:
        case LoopState::Playing:
            if (!loopsPlay) return PressResult::Refused;
            StartFadeOut(loop);
            loop.state = LoopState::Recording;
            loop.written = 0;
            loop.copies = {};
            loop.readers = {};
            loop.hearsLoops = TakesHearLoops();
            ClearPeaks(i);
            published_[i].state.store(static_cast<int>(LoopState::Recording), std::memory_order_release);
            return PressResult::Started;
        }
        return PressResult::Refused;
    }

    // Audio thread. Empties one loop; the others are untouched.
    void Clear(std::size_t i) {
        if (i >= kLoops) return;
        StartFadeOut(loops_[i]);
        loops_[i].state = LoopState::Empty;
        loops_[i].written = 0;
        ClearPeaks(i);
        published_[i].state.store(static_cast<int>(LoopState::Empty), std::memory_order_release);
    }

    // Audio thread, once per device frame. `instrument` is what a take
    // records. Returns the sum of the loops, which is exactly zero while
    // every loop is empty. With the transport stopped and Freeze off, a take
    // closes on the whole beats it has (one shorter than a beat is discarded)
    // and loops fade out and hold their place; Freeze keeps loops playing and
    // a take recording (design.md, "Transport", R22 and R47).
    StereoSample Process(StereoSample instrument, const std::array<LoopKnobs, kLoops>& knobs, double samplesPerBeat,
                         bool transportRunning, bool freezeLatched = false, double tempoBpm = 0.0) {
        const bool loopsPlay = transportRunning || freezeLatched;
        tempoBpm_ = tempoBpm;
        StereoSample sum{};
        if (!Ready()) return sum;
        ++frame_;
        // First what each loop plays, then the takes: with "+" chosen a take
        // hears the instrument and the other loops, never its own (R39).
        std::array<StereoSample, kLoops> heard{};
        for (std::size_t i = 0; i < kLoops; ++i) {
            Loop& loop = loops_[i];
            if (loop.state == LoopState::Empty && loop.fadeLeft == 0) continue;
            float* const data = storage_[i].get();
            const float volumeTarget = std::clamp(knobs[i].volume, 0.0f, 1.0f);
            loop.volume += std::clamp(volumeTarget - loop.volume, -volumeStep_, volumeStep_);

            if (loop.fadeLeft > 0) {
                const std::size_t at = static_cast<std::size_t>(loop.fadePosition) % loop.fadeLength;
                const float gain = loop.volume * static_cast<float>(loop.fadeLeft) / static_cast<float>(seamFrames_);
                heard[i].l += data[at * 2] * gain;
                heard[i].r += data[at * 2 + 1] * gain;
                loop.fadePosition += 1.0;
                --loop.fadeLeft;
            }
            if (loop.state == LoopState::Playing) {
                const float rate = loopsPlay ? PlaybackRate(loop, knobs[i]) : 0.0f;
                Published& p = published_[i];
                const double length = static_cast<double>(loop.length);
                p.playhead.store(static_cast<float>(loop.playhead / length), std::memory_order_relaxed);
                p.grain.store(static_cast<float>(loop.readers[loop.current].position / length), std::memory_order_relaxed);
                const StereoSample s = PlayReaders(loop, i, data, rate, knobs[i].crispy);
                heard[i].l += s.l * loop.volume;
                heard[i].r += s.r * loop.volume;
            }
            sum.l += heard[i].l;
            sum.r += heard[i].r;
        }
        for (std::size_t i = 0; i < kLoops; ++i) {
            Loop& loop = loops_[i];
            float* const data = storage_[i].get();
            switch (loop.state) {
            case LoopState::Empty:
            case LoopState::Playing:
                break;
            case LoopState::Recording:
            case LoopState::Closing: {
                if (!loopsPlay) {
                    CloseOnStop(i, samplesPerBeat);
                    break;
                }
                StereoSample input = instrument;
                if (loop.hearsLoops) {
                    input.l += sum.l - heard[i].l;
                    input.r += sum.r - heard[i].r;
                }
                if (loop.written < capacityFrames_) {
                    data[loop.written * 2] = FlushTiny(input.l);
                    data[loop.written * 2 + 1] = FlushTiny(input.r);
                    NotePeak(i, loop.written, std::max(std::fabs(data[loop.written * 2]), std::fabs(data[loop.written * 2 + 1])));
                    ++loop.written;
                    WriteCopies(loop, data);
                }
                if (loop.state == LoopState::Recording && loop.written >= MaxFramesNow()) {
                    BeginClose(loop, std::max(1.0, std::floor(static_cast<double>(loop.written) / samplesPerBeat)),
                               samplesPerBeat);
                }
                FinishCloseIfDue(i);
                break;
            }
            }
            published_[i].state.store(static_cast<int>(loop.state), std::memory_order_release);
        }
        return sum;
    }

    // Pull's knob is -1 (lead) fully left, 0 at centre, +1 (follow) fully
    // right.
    static double PullAmount(float pull) { return 2.0 * static_cast<double>(std::clamp(pull, 0.0f, 1.0f)) - 1.0; }

    // The tempo while loops lead (design.md): base + sum(w * (A - base)) /
    // max(1, sum(w)), within 30..300, where w is each loop's lead and A the
    // tempo at which it lasts its beats at its Speed. An empty loop, a
    // stopped one and one in the stop band ask for nothing. `leading` is
    // false when none asks, and then the tempo is `base`.
    struct Lead {
        double bpm = 0.0;
        bool leading = false;
    };
    static constexpr double kTempoMin = 30.0;
    static constexpr double kTempoMax = 300.0;
    Lead LeadTempo(const std::array<LoopKnobs, kLoops>& knobs, double base) const {
        double weights = 0.0, pull = 0.0;
        for (std::size_t i = 0; i < kLoops; ++i) {
            const Loop& loop = loops_[i];
            if (loop.state != LoopState::Playing || loop.length == 0) continue;
            const double lead = std::max(0.0, -PullAmount(knobs[i].pull));
            const double speed = std::fabs(SpeedFromKnob(SpeedKnobAfterBand(knobs[i].speedBase, knobs[i].speed)));
            if (lead <= 0.0 || speed == 0.0) continue;
            const double asks = std::clamp(NaturalTempo(loop) * speed, kTempoMin, kTempoMax);
            weights += lead;
            pull += lead * (asks - base);
        }
        if (weights <= 0.0) return {base, false};
        return {std::clamp(base + pull / std::max(1.0, weights), kTempoMin, kTempoMax), true};
    }

    LoopState State(std::size_t i) const { return loops_.at(i).state; }
    double NaturalTempoOf(std::size_t i) const { return loops_.at(i).length == 0 ? 0.0 : NaturalTempo(loops_.at(i)); }
    std::uint64_t GrainsStarted(std::size_t i) const { return loops_.at(i).grainsStarted; }
    std::uint64_t GrainsTurned(std::size_t i) const { return loops_.at(i).grainsTurned; }
    // The position of the reader now playing, in frames of the recording.
    double ReadPosition(std::size_t i) const { return loops_.at(i).readers[loops_.at(i).current].position; }
    int Beats(std::size_t i) const { return loops_.at(i).beats; }
    std::size_t LengthFrames(std::size_t i) const { return loops_.at(i).length; }
    // False until the storage is ready, so the audio thread never reads
    // loops_ while the message thread is allocating it.
    bool AnyAudio() const {
        if (!Ready()) return false;
        return std::any_of(loops_.begin(), loops_.end(),
                           [](const Loop& l) { return l.state != LoopState::Empty || l.fadeLeft > 0; });
    }

private:
    struct Loop {
        LoopState state = LoopState::Empty;
        std::size_t written = 0;   // frames of the open take
        std::size_t target = 0;    // the take's length once it is closing
        int targetBeats = 0;
        std::size_t length = 0;    // the playing loop's frames
        int beats = 0;
        double playhead = 0.0;
        double recordedRate = 48000.0;
        float volume = 1.0f;
        // A loop silenced by a new take or a clear fades over one seam,
        // reading where it was, so the cut does not click.
        std::size_t fadeLeft = 0;
        double fadePosition = 0.0;
        std::size_t fadeLength = 1;
        // Halfband filters that keep the half-rate and quarter-rate copies
        // up to date as the take is written.
        struct Copies {
            std::array<HalfbandDecimator2x, 2> half{};
            std::array<HalfbandDecimator2x, 2> quarter{};
            std::size_t halfWritten = 0;
            std::size_t quarterWritten = 0;
        } copies;
        // Exactly two readers: the one playing and the one fading out
        // (design.md, "Keeping CPU bounded"). `level` is which copy it reads:
        // 0 the recording, 1 half rate, 2 quarter rate.
        struct Reader {
            double position = 0.0;  // in frames of the recording
            int level = 0;
            float gain = 0.0f;
            float target = 0.0f;
            float fadeStep = 0.0f;  // gain per frame
            float loudness = 1.0f;
            // A grain's direction relative to Speed: +1, or -1 once it has
            // turned at the end of the recording.
            float direction = 1.0f;
            float directionStep = 0.0f;  // per frame of commanded travel while turning
            double travelled = 0.0;      // commanded travel since the grain began
            double toEnd = 0.0;          // travel at which it reaches the end
            bool willTurn = false;
            bool turning = false;
            bool countsTurn = true;  // false on a grain's copy fading out after a change of copy
        };
        std::array<Reader, 2> readers{};
        std::size_t current = 0;
        bool readerStarted = false;
        float smoothedRate = 1.0f;
        bool hearsLoops = false;          // this take's V or +
        std::uint64_t lastPress = ~std::uint64_t{0};
        // Grains: `grainBits` is the k of the grain playing (0 while the loop
        // plays whole), `grainIndex` which grain of the loop the position is
        // in, `grainNumber` the n of design.md.
        int grainBits = 0;
        std::int64_t grainIndex = -1;
        std::uint32_t grainNumber = 0;
        bool grainDue = false;
        float lastDirection = 1.0f;
        std::uint64_t grainsStarted = 0;
        std::uint64_t grainsTurned = 0;
    };

    // The copies' filters delay them; these are the delays in frames of the
    // recording, so a copy is read time-aligned with the original.
    static constexpr double kHalfDelay = 22.0;
    static constexpr double kQuarterDelay = 66.0;
    // How far past the seam a closed take is carried on, with the loop's own
    // start, so the copies hold this take wherever the seam join and the
    // interpolator read them: the quarter copy's delay and four of its points.
    static constexpr std::size_t kCopyTailFrames = 80;

    float* Half(float* data) const { return data + (halfOffset_ - 0); }
    float* Quarter(float* data) const { return data + quarterOffset_; }

    void WriteCopies(Loop& loop, float* data) {
        if (loop.written % 2 != 0) return;
        const std::size_t a = loop.written - 2;
        float* const half = Half(data);
        const std::size_t m = loop.copies.halfWritten++;
        for (std::size_t c = 0; c < 2; ++c)
            half[m * 2 + c] = loop.copies.half[c].Process(data[a * 2 + c], data[(a + 1) * 2 + c]);
        if (loop.copies.halfWritten % 2 != 0) return;
        float* const quarter = Quarter(data);
        const std::size_t k = loop.copies.quarterWritten++;
        for (std::size_t c = 0; c < 2; ++c)
            quarter[k * 2 + c] = loop.copies.quarter[c].Process(half[(m - 1) * 2 + c], half[m * 2 + c]);
    }

    // The copy that suits a speed: the recording up to x1, the half-rate
    // copy up to x2, the quarter-rate copy up to x4, so a read never needs
    // more than the four-point interpolator and every rate costs the same.
    static int LevelFor(float absRate, int currentLevel) {
        constexpr float kUp[2] = {1.05f, 2.1f};
        constexpr float kDown[2] = {0.95f, 1.9f};
        int level = currentLevel;
        while (level < 2 && absRate > kUp[level]) ++level;
        while (level > 0 && absRate < kDown[level - 1]) --level;
        return level;
    }

    StereoSample ReadLevel(float* data, const Loop& loop, int level, double position) const {
        switch (level) {
        case 1: return ReadUnwrapped(Half(data), (position + kHalfDelay) / 2.0);
        case 2: return ReadUnwrapped(Quarter(data), (position + kQuarterDelay) / 4.0);
        default: return ReadAt(data, loop.length, position);
        }
    }

    // The loop's own position always advances at the rate, so grains keep
    // time with it. Played whole, the reader follows that position and the
    // copy changes by a crossfade through the other reader. As grains, a new
    // grain begins each time the position enters the next G-th of the loop,
    // on the free reader, and the old one fades out; a grain that falls due
    // while the other reader is still fading waits for it.
    StereoSample PlayReaders(Loop& loop, std::size_t column, float* data, float rate, float crispy) {
        const float absRate = std::fabs(rate);
        loop.smoothedRate += (absRate - loop.smoothedRate) * smoothing_;
        if (rate != 0.0f) loop.lastDirection = rate > 0.0f ? 1.0f : -1.0f;
        const double length = static_cast<double>(loop.length);
        const float seamStep = 1.0f / static_cast<float>(seamFrames_);
        if (!loop.readerStarted) {  // the first read after a close
            loop.readers[loop.current] = Loop::Reader{.position = loop.playhead,
                                                      .level = LevelFor(loop.smoothedRate, 0),
                                                      .gain = 1.0f,
                                                      .target = 1.0f,
                                                      .fadeStep = seamStep};
            loop.readerStarted = true;
        }
        // A stopped loop is silent, with no held offset: its reader fades
        // out and keeps its place.
        const float audible = rate == 0.0f ? 0.0f : 1.0f;
        Loop::Reader& active = loop.readers[loop.current];
        Loop::Reader& other = loop.readers[1 - loop.current];

        // Grain boundaries on the grid of the grain playing, or of the knob
        // while the loop plays whole (new settings take effect at the next
        // grain).
        const int knobBits = CrispyBits(crispy);
        const int gridBits = loop.grainBits != 0 ? loop.grainBits : knobBits;
        if (gridBits != 0) {
            const double grainFrames = length / static_cast<double>(1u << (gridBits - 1));
            const std::int64_t index = static_cast<std::int64_t>(std::floor(loop.playhead / grainFrames));
            if (index != loop.grainIndex) {
                if (loop.grainIndex >= 0) loop.grainDue = true;
                loop.grainIndex = index;
            }
        } else {
            loop.grainIndex = -1;
            loop.grainDue = false;
        }

        if (loop.grainDue && other.gain == 0.0f) {
            loop.grainDue = false;
            if (knobBits == 0) {
                // Back to the whole loop, at its own position.
                other = Loop::Reader{.position = loop.playhead, .level = LevelFor(loop.smoothedRate, 0),
                                     .target = audible, .fadeStep = seamStep};
                active.target = 0.0f;
                active.fadeStep = seamStep;
                loop.grainBits = 0;
            } else {
                const std::uint32_t grains = 1u << (knobBits - 1);
                const double grainFrames = length / static_cast<double>(grains);
                const std::uint8_t start = scramble_[knobBits][column][GrainStartArgument(knobBits, loop.grainNumber)];
                const double startFrame = static_cast<double>(start) * length / 256.0;
                // Reversed, starts are measured backwards from the end.
                double position = loop.lastDirection > 0.0f ? startFrame : length - startFrame;
                if (position >= length) position -= length;
                const float fade = 1.0f / static_cast<float>(
                    std::max<double>(1.0, std::min<double>(static_cast<double>(seamFrames_), grainFrames / 4.0)));
                const std::uint32_t mask = (1u << knobBits) - 1u;
                other = Loop::Reader{
                    .position = position,
                    .level = LevelFor(loop.smoothedRate, 0),
                    .target = audible,
                    .fadeStep = fade,
                    .loudness = 1.0f - static_cast<float>(scramble_[knobBits][column][(51u * loop.grainNumber) & mask]) / 255.0f,
                    .toEnd = length - startFrame,
                    .willTurn = static_cast<std::uint32_t>(start) + (256u >> (knobBits - 1)) > 256u,
                };
                // The turn slews the direction from +1 to -1 over a quarter
                // of the grain's length of commanded travel.
                other.directionStep = static_cast<float>(-2.0 / std::max(1.0, grainFrames / 4.0));
                active.target = 0.0f;
                active.fadeStep = fade;
                loop.grainBits = knobBits;
                ++loop.grainNumber;
                ++loop.grainsStarted;
            }
            loop.current = 1 - loop.current;
        } else if (loop.grainBits == 0) {
            const int wanted = LevelFor(loop.smoothedRate, active.level);
            if (wanted != active.level && other.gain == 0.0f) {
                other = Loop::Reader{.position = active.position, .level = wanted, .target = audible,
                                     .fadeStep = seamStep};
                active.target = 0.0f;
                active.fadeStep = seamStep;
                loop.current = 1 - loop.current;
            } else {
                active.target = audible;
            }
        } else {
            // A grain whose rate now wants another copy changes to it the
            // same way: the same grain, read from the other copy, crossfades
            // in while this one fades out; it waits while the other reader
            // is busy (design.md, "Keeping CPU bounded").
            const int wanted = LevelFor(loop.smoothedRate, active.level);
            if (wanted != active.level && other.gain == 0.0f) {
                other = active;
                other.level = wanted;
                other.gain = 0.0f;
                other.target = audible;
                other.fadeStep = seamStep;
                active.target = 0.0f;
                active.fadeStep = seamStep;
                active.countsTurn = false;
                loop.current = 1 - loop.current;
            } else {
                active.target = audible;
            }
        }

        StereoSample out{};
        for (Loop::Reader& r : loop.readers) {
            r.gain = r.target > r.gain ? std::min(r.target, r.gain + r.fadeStep)
                                       : std::max(r.target, r.gain - r.fadeStep);
            if (r.gain > 0.0f) {
                const StereoSample s = ReadLevel(data, loop, r.level, r.position);
                const float g = r.gain * r.loudness;
                out.l += s.l * g;
                out.r += s.r * g;
            }
            if (r.willTurn && r.travelled >= r.toEnd) {
                r.willTurn = false;
                r.turning = true;
                if (r.countsTurn) ++loop.grainsTurned;
            }
            if (r.turning) {
                r.direction = std::max(-1.0f, r.direction + r.directionStep * absRate);
                if (r.direction <= -1.0f) r.turning = false;
            }
            r.travelled += absRate;
            r.position += static_cast<double>(rate * r.direction);
            if (r.position >= length) r.position -= length;
            if (r.position < 0.0) r.position += length;
        }
        loop.playhead += rate;
        if (loop.playhead >= length) loop.playhead -= length;
        if (loop.playhead < 0.0) loop.playhead += length;
        return out;
    }

    // A copy is read without wrapping: its recording runs one seam past the
    // loop's end, which covers the filter delay and the interpolator.
    static StereoSample ReadUnwrapped(const float* data, double position) {
        const double whole = std::floor(position);
        const float f = static_cast<float>(position - whole);
        const std::size_t i1 = static_cast<std::size_t>(whole);
        const auto at = [data](std::size_t i, std::size_t c) { return data[i * 2 + c]; };
        StereoSample s;
        for (std::size_t c = 0; c < 2; ++c) {
            const float y0 = at(i1 - 1, c), y1 = at(i1, c), y2 = at(i1 + 1, c), y3 = at(i1 + 2, c);
            const float c1 = 0.5f * (y2 - y0);
            const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
            const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            (c == 0 ? s.l : s.r) = ((c3 * f + c2) * f + c1) * f + y1;
        }
        return s;
    }

    // The copies' starts are joined to what followed the loop's end with the
    // same weights as the recording, so a read crossing the seam at any
    // speed does not click.
    void JoinCopySeams(float* data, std::size_t length, std::size_t seam) const {
        const auto join = [&](float* copy, double factor, double delay) {
            const double shift = static_cast<double>(length) / factor;
            const std::size_t first = static_cast<std::size_t>(std::ceil(delay / factor));
            const std::size_t count = static_cast<std::size_t>(std::ceil(static_cast<double>(seam) / factor));
            for (std::size_t m = first; m < first + count; ++m) {
                const double source = static_cast<double>(m) * factor - delay;
                const float w = std::clamp(static_cast<float>((source + 0.5) / static_cast<double>(seam)), 0.0f, 1.0f);
                const double tail = static_cast<double>(m) + shift;
                const std::size_t t = static_cast<std::size_t>(tail);
                const float frac = static_cast<float>(tail - static_cast<double>(t));
                for (std::size_t c = 0; c < 2; ++c) {
                    const float later = copy[t * 2 + c] + frac * (copy[(t + 1) * 2 + c] - copy[t * 2 + c]);
                    copy[m * 2 + c] = copy[m * 2 + c] * w + later * (1.0f - w);
                }
            }
        };
        join(Half(data), 2.0, kHalfDelay);
        join(Quarter(data), 4.0, kQuarterDelay);
    }

    static std::size_t SeamFramesAt(double rate) {
        return std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(kSeamSeconds * rate)));
    }

    // kMaxSeconds at the current rate, leaving one seam and the copies' tail
    // of room after it.
    std::size_t MaxFramesNow() const {
        const std::size_t atRate = static_cast<std::size_t>(std::floor(kMaxSeconds * sampleRate_));
        return std::min(atRate, capacityFrames_ - seamFrames_ - kCopyTailFrames);
    }

    // Fixes the beat count, at most what fits in kMaxSeconds.
    void BeginClose(Loop& loop, double beats, double samplesPerBeat) {
        const double fit = std::floor(static_cast<double>(MaxFramesNow()) / samplesPerBeat);
        const double b = std::max(1.0, std::min(beats, fit));
        loop.targetBeats = static_cast<int>(b);
        loop.target = static_cast<std::size_t>(std::llround(b * samplesPerBeat));
        loop.state = LoopState::Closing;
    }

    // Once one seam past the beat has been recorded, the start of the loop
    // is crossfaded with what followed its end, so the seam joins, and the
    // loop plays from where it would have been had it started on the beat.
    void FinishCloseIfDue(std::size_t i) {
        Loop& loop = loops_[i];
        if (loop.state != LoopState::Closing) return;
        const std::size_t seam = std::min(seamFrames_, loop.target / 4);
        if (loop.written < loop.target + seam) return;
        FinishClose(i, seam);
    }

    // Stop during a take (Freeze no longer, R47) keeps the whole beats recorded; a take
    // shorter than one beat is discarded. What was recorded past the last
    // whole beat, if any, joins the seam.
    void CloseOnStop(std::size_t i, double samplesPerBeat) {
        Loop& loop = loops_[i];
        const double beats = std::floor(static_cast<double>(loop.written) / samplesPerBeat);
        if (beats < 1.0) {
            loop.state = LoopState::Empty;
            loop.written = 0;
            ClearPeaks(i);
            return;
        }
        loop.targetBeats = static_cast<int>(beats);
        loop.target = std::min(loop.written, static_cast<std::size_t>(std::llround(beats * samplesPerBeat)));
        FinishClose(i, std::min({seamFrames_, loop.target / 4, loop.written - loop.target}));
    }

    void FinishClose(std::size_t i, std::size_t seam) {
        Loop& loop = loops_[i];
        float* const data = storage_[i].get();
        for (std::size_t n = 0; n < seam; ++n) {
            const float w = (static_cast<float>(n) + 0.5f) / static_cast<float>(seam);
            for (std::size_t c = 0; c < 2; ++c) {
                float& head = data[n * 2 + c];
                head = head * w + data[(loop.target + n) * 2 + c] * (1.0f - w);
            }
        }
        // After the end comes the loop's start: carry the take on with it,
        // through the copies' filters, so no copy sample the seam join or a
        // fast read uses is left from an earlier take. At most a seam and
        // kCopyTailFrames, once per close.
        const std::size_t recorded = loop.written;
        const std::size_t through = std::min(loop.target + seam + kCopyTailFrames, capacityFrames_);
        while (loop.written < through) {
            const std::size_t from = (loop.written - loop.target) % loop.target;
            data[loop.written * 2] = data[from * 2];
            data[loop.written * 2 + 1] = data[from * 2 + 1];
            ++loop.written;
            WriteCopies(loop, data);
        }
        JoinCopySeams(data, loop.target, seam);
        SpreadPeaksOver(i, loop.target);
        loop.length = loop.target;
        loop.beats = loop.targetBeats;
        loop.recordedRate = sampleRate_;
        loop.playhead = static_cast<double>((recorded - loop.target) % loop.length);
        loop.readers = {};
        loop.current = 0;
        loop.readerStarted = false;
        loop.grainBits = 0;
        loop.grainIndex = -1;
        loop.grainNumber = 0;
        loop.grainDue = false;
        loop.state = LoopState::Playing;
    }

    void StartFadeOut(Loop& loop) {
        if (loop.state != LoopState::Playing) {
            loop.fadeLeft = 0;
            return;
        }
        loop.fadeLeft = seamFrames_;
        loop.fadePosition = loop.playhead;
        loop.fadeLength = loop.length;
    }

    // design.md, "Speed, Pull and tempo": playback rate is
    // s * (1 + f * (bpm / N - 1)), with the sample-rate correction, limited
    // to x4 either way. Following uses N, not the tempo the loop would ask
    // for, so Speed still multiplies a following loop. A follower that would
    // need more than x4 plays at half time, then quarter time, so it stays
    // on the beat (R22).
    float PlaybackRate(const Loop& loop, const LoopKnobs& knobs) const {
        const double speed = SpeedFromKnob(SpeedKnobAfterBand(knobs.speedBase, knobs.speed));
        const double correction = loop.recordedRate / sampleRate_;
        const double follow = std::max(0.0, PullAmount(knobs.pull));
        double rate = speed * correction;
        if (follow > 0.0 && tempoBpm_ > 0.0) {
            rate *= 1.0 + follow * (tempoBpm_ / NaturalTempo(loop) - 1.0);
            while (std::fabs(rate) > kMaxRate) rate *= 0.5;
        }
        return static_cast<float>(std::clamp(rate, -static_cast<double>(kMaxRate), static_cast<double>(kMaxRate)));
    }

    // The tempo at which a loop at x1 lasts exactly its beats.
    static double NaturalTempo(const Loop& loop) {
        return 60.0 * static_cast<double>(loop.beats) * loop.recordedRate / static_cast<double>(loop.length);
    }

    // Four-point Hermite read across the joined seam. At a whole-number
    // position it returns the stored sample exactly.
    static StereoSample ReadAt(const float* data, std::size_t length, double position) {
        const double whole = std::floor(position);
        const float f = static_cast<float>(position - whole);
        const std::size_t i1 = static_cast<std::size_t>(whole) % length;
        if (f == 0.0f) return {data[i1 * 2], data[i1 * 2 + 1]};
        const std::size_t i0 = (i1 + length - 1) % length;
        const std::size_t i2 = (i1 + 1) % length;
        const std::size_t i3 = (i1 + 2) % length;
        const auto hermite = [f](float y0, float y1, float y2, float y3) {
            const float c1 = 0.5f * (y2 - y0);
            const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
            const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            return ((c3 * f + c2) * f + c1) * f + y1;
        };
        return {hermite(data[i0 * 2], data[i1 * 2], data[i2 * 2], data[i3 * 2]),
                hermite(data[i0 * 2 + 1], data[i1 * 2 + 1], data[i2 * 2 + 1], data[i3 * 2 + 1])};
    }

    static float FlushTiny(float x) {
        if (!std::isfinite(x)) return 0.0f;
        return std::fabs(x) < std::numeric_limits<float>::min() ? 0.0f : x;
    }

    std::array<std::array<std::array<std::uint8_t, 256>, kLoops>, 9> scramble_{};

    // The screen's copy of each loop. While a take is recorded its peaks
    // fill left to right across the 15-second limit, and a finer set is
    // kept so that, when the loop closes, its 256 peaks are redrawn across
    // its own length from those (4096 values, never the audio).
    static constexpr std::size_t kFinePeaks = 4096;
    struct Published {
        std::atomic<int> state{static_cast<int>(LoopState::Empty)};
        std::atomic<float> playhead{0.0f};
        std::atomic<float> grain{0.0f};
        std::atomic<float> taken{0.0f};
        std::array<std::atomic<float>, kPeaks> peaks{};
    };
    std::array<Published, kLoops> published_{};
    std::array<std::array<float, kFinePeaks>, kLoops> finePeaks_{};

    void ClearPeaks(std::size_t i) {
        finePeaks_[i].fill(0.0f);
        for (auto& peak : published_[i].peaks) peak.store(0.0f, std::memory_order_relaxed);
        published_[i].taken.store(0.0f, std::memory_order_relaxed);
    }

    void NotePeak(std::size_t i, std::size_t frame, float magnitude) {
        const std::size_t limit = std::max<std::size_t>(1, MaxFramesNow());
        const std::size_t fine = std::min<std::uint64_t>(kFinePeaks - 1, std::uint64_t{frame} * kFinePeaks / limit);
        finePeaks_[i][fine] = std::max(finePeaks_[i][fine], magnitude);
        std::atomic<float>& coarse = published_[i].peaks[std::min<std::uint64_t>(kPeaks - 1, std::uint64_t{frame} * kPeaks / limit)];
        if (magnitude > coarse.load(std::memory_order_relaxed)) coarse.store(magnitude, std::memory_order_relaxed);
        published_[i].taken.store(static_cast<float>(frame) / static_cast<float>(limit), std::memory_order_relaxed);
    }

    void SpreadPeaksOver(std::size_t i, std::size_t length) {
        const std::size_t limit = std::max<std::size_t>(1, MaxFramesNow());
        std::array<float, kPeaks> spread{};
        for (std::size_t fine = 0; fine < kFinePeaks; ++fine) {
            const std::size_t frame = static_cast<std::size_t>(std::uint64_t{fine} * limit / kFinePeaks);
            if (frame >= length) break;
            const std::size_t j = std::min<std::uint64_t>(kPeaks - 1, std::uint64_t{frame} * kPeaks / length);
            spread[j] = std::max(spread[j], finePeaks_[i][fine]);
        }
        for (std::size_t j = 0; j < kPeaks; ++j) published_[i].peaks[j].store(spread[j], std::memory_order_relaxed);
    }
    std::array<std::unique_ptr<float[]>, kLoops> storage_{};
    std::array<Loop, kLoops> loops_{};
    std::size_t capacityFrames_ = 0;
    std::size_t halfOffset_ = 0;
    std::size_t quarterOffset_ = 0;
    std::size_t totalFloats_ = 0;
    std::size_t preparedFloats_ = 0;
    float smoothing_ = 0.001f;
    double tempoBpm_ = 0.0;  // the tempo followers fit, this frame
    static constexpr std::uint64_t kNoPress = ~std::uint64_t{0};
    std::uint64_t frame_ = 0;  // device frames processed, for the double press
    std::atomic<bool> takesHearLoops_{false};
    std::atomic<bool> ready_{false};
    double sampleRate_ = 48000.0;
    std::size_t seamFrames_ = 240;
    float volumeStep_ = 1.0f / 480.0f;
};

}  // namespace synth_froggers::dsp
