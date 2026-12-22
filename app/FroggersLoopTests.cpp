// FroggersLoopTests.cpp -- the LooP page's loops (openspec/changes/loop-page).
// Each test names the spec scenario it checks. The loop player is driven
// directly at the device rate with a synthetic instrument signal, so the
// closing arithmetic is checked to the sample without a running engine.

#include "FroggersModulation.hpp"
#include "FroggersParameters.hpp"
#include "dsp/LoopBank.hpp"

#include "synth/EngineRateHost.hpp"
#include "synth/ParameterModulation.hpp"

#ifdef JUCE_MAJOR_VERSION
#error "Froggers loop tests must not see JUCE headers"
#endif

#include <array>
#include <chrono>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
std::atomic<long> gAllocations{0};
}

void* operator new(std::size_t size) {
    gAllocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace synth_froggers;
using dsp::LoopBank;
using dsp::LoopState;

namespace {

struct TestCase {
    const char* name;
    void (*fn)();
};

std::vector<TestCase>& Registry() {
    static std::vector<TestCase> tests;
    return tests;
}

struct Register {
    Register(const char* name, void (*fn)()) { Registry().push_back({name, fn}); }
};

#define TEST_CASE(name)                \
    void name();                       \
    Register reg_##name(#name, &name); \
    void name()

#define REQUIRE_TRUE(expr)                                                       \
    do {                                                                         \
        if (!(expr)) {                                                           \
            std::ostringstream oss;                                              \
            oss << __FILE__ << ":" << __LINE__ << " requirement failed: " #expr; \
            throw std::runtime_error(oss.str());                                 \
        }                                                                        \
    } while (false)

#define REQUIRE_EQ(actual, expected)                                                            \
    do {                                                                                        \
        const auto a_ = (actual);                                                               \
        const auto e_ = (expected);                                                             \
        if (!(a_ == e_)) {                                                                      \
            std::ostringstream oss;                                                             \
            oss << __FILE__ << ":" << __LINE__ << " " #actual " = " << a_ << ", expected " << e_; \
            throw std::runtime_error(oss.str());                                                \
        }                                                                                       \
    } while (false)

constexpr double kRate = 48000.0;
constexpr double kBeat120 = kRate * 60.0 / 120.0;  // 24000 frames
constexpr double kBeat30 = kRate * 60.0 / 30.0;    // 96000 frames

// A loud, never-repeating instrument signal: frame n is recognisable.
dsp::StereoSample Instrument(std::size_t n) {
    const float v = 0.5f * std::sin(0.001f * static_cast<float>(n) * (1.0f + 1e-5f * static_cast<float>(n)));
    return {v, -v};
}

struct Rig {
    LoopBank bank;
    std::array<dsp::LoopKnobs, LoopBank::kLoops> knobs{};
    std::size_t frame = 0;
    bool running = true;
    bool freeze = false;
    double beat = kBeat120;

    Rig() {
        bank.Allocate(kRate);
        while (!bank.PrepareNextPart()) {
        }
        bank.SetSampleRate(kRate);
    }
    dsp::StereoSample Step(bool silentInstrument = false) {
        const dsp::StereoSample in = silentInstrument ? dsp::StereoSample{} : Instrument(frame);
        ++frame;
        return bank.Process(in, knobs, beat, running, freeze);
    }
    void Run(std::size_t frames, bool silentInstrument = false) {
        for (std::size_t i = 0; i < frames; ++i) Step(silentInstrument);
    }
};

// --- 2.1 the LooP bank ---------------------------------------------------

TEST_CASE(loop_bank_has_sixteen_yellow_parameters_with_their_labels_and_defaults) {
    synth::ParameterManager manager;
    FroggersParameterModel model;
    model.Init(manager);
    const char* rows[4] = {"SPEED", "CRISPY", "PULL"};
    for (std::size_t column = 0; column < 4; ++column) {
        REQUIRE_EQ(model.LoopParameter(dsp::LoopRow::Loop, column).ShortName(),
                   std::string("LOOP ") + std::to_string(column + 1));
        for (std::size_t row = 1; row < 4; ++row) {
            REQUIRE_EQ(model.LoopParameter(static_cast<dsp::LoopRow>(row), column).ShortName(),
                       std::string(rows[row - 1]) + std::to_string(column + 1));
        }
        REQUIRE_EQ(model.LoopParameter(dsp::LoopRow::Loop, column).SceneCenter(0), 1.0f);
        REQUIRE_EQ(model.LoopParameter(dsp::LoopRow::Speed, column).SceneCenter(0), 0.5f);
        REQUIRE_EQ(model.LoopParameter(dsp::LoopRow::Crispy, column).SceneCenter(0), 0.0f);
        REQUIRE_EQ(model.LoopParameter(dsp::LoopRow::Pull, column).SceneCenter(0), 0.5f);
    }
    // Slot = row * 4 + column on the LooP bank's 16-slot grid.
    REQUIRE_TRUE(model.LoopBank().VisibleParameter(9) == &model.LoopParameter(dsp::LoopRow::Crispy, 1));
}

TEST_CASE(adding_loop_keeps_every_existing_parameter_id) {
    synth::ParameterManager manager;
    FroggersParameterModel model;
    model.Init(manager);
    // Crunchy is registered first, then each bank's 14 page parameters and
    // its Crispy, so the 91 existing ids run 0..90 in that order; LooP's
    // come after them.
    REQUIRE_EQ(model.Crunchy().Id(), 0u);
    REQUIRE_EQ(model.PageParameter(0, 0).Id(), 1u);
    REQUIRE_EQ(model.Crispy(kFroggersPageCount - 1).Id(), 90u);
    for (std::size_t slot = 0; slot < 16; ++slot) {
        REQUIRE_EQ(model.LoopParameter(static_cast<dsp::LoopRow>(slot / 4), slot % 4).Id(),
                   static_cast<synth::ParameterId>(91 + slot));
    }
}

TEST_CASE(loop_parameters_receive_no_crunchy_or_crispy) {
    // froggers-fuegoization: "LooP is outside the cascade".
    synth::ParameterManager manager;
    FroggersParameterModel model;
    model.Init(manager);
    manager.ComputeAllParameters();
    std::array<float, 16> before{};
    for (std::size_t slot = 0; slot < 16; ++slot)
        before[slot] = model.LoopParameter(static_cast<dsp::LoopRow>(slot / 4), slot % 4).CachedKnobValue(0);
    model.Crunchy().SceneCenter(0) = 1.0f;
    for (std::size_t bank = 0; bank < kFroggersPageCount; ++bank)
        model.Crispy(bank).SceneCenter(0) = 1.0f;
    manager.ComputeAllParameters();
    for (std::uint64_t n = 0; n < 4096; ++n) model.ProcessSample(n);
    for (std::size_t slot = 0; slot < 16; ++slot)
        REQUIRE_EQ(model.LoopParameter(static_cast<dsp::LoopRow>(slot / 4), slot % 4).CachedKnobValue(0),
                   before[slot]);
}

// --- 2.2 record, close on the beat, play, record again, clear ------------

TEST_CASE(a_late_press_drops_the_tail) {
    Rig rig;
    REQUIRE_TRUE(rig.bank.Press(0, rig.beat, true) == LoopBank::PressResult::Started);
    rig.Run(static_cast<std::size_t>(2.1 * kRate));
    REQUIRE_TRUE(rig.bank.Press(0, rig.beat, true) == LoopBank::PressResult::Closing);
    rig.Run(1);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
    REQUIRE_EQ(rig.bank.Beats(0), 4);
    REQUIRE_EQ(rig.bank.LengthFrames(0), static_cast<std::size_t>(2.0 * kRate));
}

TEST_CASE(an_early_press_waits_for_the_beat) {
    Rig rig;
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(1.9 * kRate));
    REQUIRE_TRUE(rig.bank.Press(0, rig.beat, true) == LoopBank::PressResult::Closing);
    rig.Run(static_cast<std::size_t>(0.09 * kRate));
    REQUIRE_TRUE(rig.bank.State(0) != LoopState::Playing);
    rig.Run(static_cast<std::size_t>(0.02 * kRate));
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
    REQUIRE_EQ(rig.bank.Beats(0), 4);
    REQUIRE_EQ(rig.bank.LengthFrames(0), static_cast<std::size_t>(2.0 * kRate));
}

TEST_CASE(the_limit_closes_on_a_beat) {
    Rig rig;
    rig.beat = kBeat30;
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(15.0 * kRate) + 1000);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
    REQUIRE_EQ(rig.bank.Beats(0), 7);
    REQUIRE_EQ(rig.bank.LengthFrames(0), static_cast<std::size_t>(14.0 * kRate));
}

TEST_CASE(a_closed_loop_plays_the_recording_on_the_beat) {
    // "Centre is the recording": Speed centre, Crispy zero, Pull centre;
    // away from the seam the loop plays the recorded samples unchanged, and
    // a pass starts on each fourth beat after the take began.
    Rig rig;
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(2.1 * kRate));
    rig.bank.Press(0, rig.beat, true);
    const std::size_t length = static_cast<std::size_t>(2.0 * kRate);
    // Advance to the start of the third pass and compare with what was
    // recorded at the same offset, using a silent instrument so only the
    // loop is heard.
    while (rig.frame % length != 0) rig.Step(true);
    for (std::size_t i = 0; i < length; ++i) {
        const dsp::StereoSample out = rig.Step(true);
        if (i < 1000 || i > length - 1000) continue;  // the seam
        const dsp::StereoSample want = Instrument(i);
        REQUIRE_TRUE(out.l == want.l && out.r == want.r);
    }
}

TEST_CASE(recording_again_replaces_the_loop) {
    Rig rig;
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(2.1 * kRate));
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(1.0 * kRate));
    REQUIRE_TRUE(rig.bank.Press(0, rig.beat, true) == LoopBank::PressResult::Started);
    // The old loop is silent from the press, after its 5 ms fade.
    rig.Run(static_cast<std::size_t>(0.01 * kRate), true);
    float peak = 0.0f;
    for (int i = 0; i < 4000; ++i) peak = std::max(peak, std::fabs(rig.Step(true).l));
    REQUIRE_EQ(peak, 0.0f);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Recording);
    rig.Run(static_cast<std::size_t>(2.0 * kRate) - 4000 - static_cast<std::size_t>(0.01 * kRate));
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(0.02 * kRate));
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
    REQUIRE_EQ(rig.bank.Beats(0), 4);
}

TEST_CASE(loops_do_not_record_each_other) {
    // Loop 1 plays, the instrument is silent, loop 2 records: loop 2 is
    // silent, because a take holds the instrument's output without any loop.
    Rig rig;
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(2.1 * kRate));
    rig.bank.Press(0, rig.beat, true);
    rig.bank.Press(1, rig.beat, true);
    rig.Run(static_cast<std::size_t>(2.1 * kRate), true);
    rig.bank.Press(1, rig.beat, true);
    rig.Run(1, true);
    REQUIRE_TRUE(rig.bank.State(1) == LoopState::Playing);
    // Loop 1 really was sounding while loop 2 recorded.
    float loudest = 0.0f;
    for (int i = 0; i < 24000; ++i) loudest = std::max(loudest, std::fabs(rig.Step(true).l));
    REQUIRE_TRUE(loudest > 0.1f);
    rig.knobs[0].volume = 0.0f;
    rig.Run(2400, true);  // the volume slew settles
    float peak = 0.0f;
    for (std::size_t i = 0; i < static_cast<std::size_t>(2.0 * kRate); ++i)
        peak = std::max(peak, std::fabs(rig.Step(true).l));
    REQUIRE_EQ(peak, 0.0f);
}

TEST_CASE(starting_a_take_with_the_transport_stopped_is_refused) {
    Rig rig;
    rig.running = false;
    REQUIRE_TRUE(rig.bank.Press(0, rig.beat, false) == LoopBank::PressResult::Refused);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Empty);
    rig.Run(static_cast<std::size_t>(0.5 * kRate));  // past the double-press window
    REQUIRE_TRUE(rig.bank.Press(0, rig.beat, true) == LoopBank::PressResult::Started);
}

TEST_CASE(a_take_is_refused_until_memory_is_ready) {
    LoopBank bank;
    REQUIRE_TRUE(bank.Press(0, kBeat120, true) == LoopBank::PressResult::Refused);
    bank.Allocate(kRate);
    REQUIRE_TRUE(bank.Press(0, kBeat120, true) == LoopBank::PressResult::Refused);
    while (!bank.PrepareNextPart()) {
    }
    REQUIRE_TRUE(bank.Press(0, kBeat120, true) == LoopBank::PressResult::Started);
}

TEST_CASE(clear_is_local) {
    Rig rig;
    for (std::size_t loop = 0; loop < 4; ++loop) rig.bank.Press(loop, rig.beat, true);
    rig.Run(static_cast<std::size_t>(2.1 * kRate));
    for (std::size_t loop = 0; loop < 4; ++loop) rig.bank.Press(loop, rig.beat, true);
    rig.Run(100);
    rig.bank.Clear(1);
    REQUIRE_TRUE(rig.bank.State(1) == LoopState::Empty);
    for (std::size_t loop : {0u, 2u, 3u}) {
        REQUIRE_TRUE(rig.bank.State(loop) == LoopState::Playing);
        REQUIRE_EQ(rig.bank.Beats(loop), 4);
    }
}

TEST_CASE(every_loop_empty_adds_exactly_nothing) {
    Rig rig;
    for (int i = 0; i < 10000; ++i) {
        const dsp::StereoSample out = rig.Step();
        REQUIRE_TRUE(out.l == 0.0f && out.r == 0.0f);
    }
    REQUIRE_TRUE(!rig.bank.AnyAudio());
}

TEST_CASE(the_audio_thread_never_allocates) {
    Rig rig;
    const long before = gAllocations.load();
    for (std::size_t loop = 0; loop < 4; ++loop) rig.bank.Press(loop, rig.beat, true);
    rig.Run(static_cast<std::size_t>(2.1 * kRate));
    for (std::size_t loop = 0; loop < 4; ++loop) rig.bank.Press(loop, rig.beat, true);
    rig.Run(static_cast<std::size_t>(1.0 * kRate));
    rig.bank.Press(2, rig.beat, true);
    rig.bank.Clear(3);
    rig.Run(static_cast<std::size_t>(1.0 * kRate));
    REQUIRE_EQ(gAllocations.load() - before, 0L);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing && rig.bank.State(2) == LoopState::Recording);
}


// --- 2.3 volume and Speed ------------------------------------------------

// Records `seconds` of `signal` into loop 0 at 120 BPM and closes it.
template <class Signal>
void RecordLoop(Rig& rig, double seconds, Signal signal) {
    rig.bank.Press(0, rig.beat, true);
    for (std::size_t n = 0; n < static_cast<std::size_t>(seconds * kRate) + 4800; ++n) {
        rig.bank.Process(signal(n), rig.knobs, rig.beat, true);
        if (n == static_cast<std::size_t>(seconds * kRate)) rig.bank.Press(0, rig.beat, true);
    }
}

dsp::StereoSample SineAt(double hz, std::size_t n, float amplitude = 0.5f) {
    const float v = amplitude * static_cast<float>(std::sin(2.0 * M_PI * hz * static_cast<double>(n) / kRate));
    return {v, v};
}

float PlayRms(Rig& rig, std::size_t frames) {
    rig.Run(9600, true);  // the copy crossfade and the rate smoothing settle
    double sum = 0.0;
    for (std::size_t i = 0; i < frames; ++i) {
        const float x = rig.Step(true).l;
        sum += static_cast<double>(x) * x;
    }
    return static_cast<float>(std::sqrt(sum / static_cast<double>(frames)));
}

TEST_CASE(speed_curve_meets_its_table_and_never_jumps) {
    REQUIRE_EQ(dsp::SpeedFromKnob(1.0f), 4.0f);
    REQUIRE_EQ(dsp::SpeedFromKnob(0.5f), 1.0f);
    REQUIRE_EQ(dsp::SpeedFromKnob(0.25f), 0.0f);
    REQUIRE_EQ(dsp::SpeedFromKnob(0.125f), -1.0f);
    REQUIRE_EQ(dsp::SpeedFromKnob(0.0f), -4.0f);
    for (float k = dsp::kSpeedStopBandLow; k <= dsp::kSpeedStopBandHigh; k += 0.001f)
        REQUIRE_EQ(dsp::SpeedFromKnob(k), 0.0f);
    float largestStep = 0.0f;
    for (int i = 1; i <= 100000; ++i) {
        const float a = dsp::SpeedFromKnob(static_cast<float>(i - 1) / 100000.0f);
        const float b = dsp::SpeedFromKnob(static_cast<float>(i) / 100000.0f);
        largestStep = std::max(largestStep, std::fabs(b - a));
    }
    REQUIRE_TRUE(largestStep < 0.001f);
}

TEST_CASE(modulation_passes_through_the_stop) {
    // The knob sits outside the band and an oscillator sweeps it from
    // forward to reverse: the rate passes through zero without holding.
    const float base = 0.6f;
    int stoppedSteps = 0;
    bool wasForward = false, reachedReverse = false;
    for (int i = 0; i <= 10000; ++i) {
        const float modulated = base + 0.4f - static_cast<float>(i) * 0.9f / 10000.0f;
        const float speed = dsp::SpeedFromKnob(dsp::SpeedKnobAfterBand(base, modulated));
        if (speed > 0.0f) wasForward = true;
        if (speed == 0.0f) ++stoppedSteps;
        if (speed < 0.0f && wasForward) reachedReverse = true;
    }
    REQUIRE_TRUE(reachedReverse);
    REQUIRE_TRUE(stoppedSteps <= 1);
}

TEST_CASE(a_hand_stopped_loop_ignores_modulation) {
    for (float modulated = 0.0f; modulated <= 1.0f; modulated += 0.01f)
        REQUIRE_EQ(dsp::SpeedFromKnob(dsp::SpeedKnobAfterBand(0.25f, modulated)), 0.0f);
    Rig rig;
    RecordLoop(rig, 2.0, [](std::size_t n) { return SineAt(440.0, n); });
    rig.knobs[0].speedBase = 0.25f;
    rig.knobs[0].speed = 0.9f;
    rig.Run(2400, true);
    for (int i = 0; i < 48000; ++i) REQUIRE_EQ(rig.Step(true).l, 0.0f);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
}

TEST_CASE(down_is_silent_whatever_crispy_does) {
    for (float crispy : {0.0f, 0.2f, 0.5f, 0.8f, 1.0f}) {
        Rig rig;
        RecordLoop(rig, 2.0, [](std::size_t n) { return SineAt(440.0, n); });
        rig.knobs[0].volume = 0.0f;
        rig.knobs[0].crispy = crispy;
        rig.Run(480, true);
        for (int i = 0; i < 96000; ++i) REQUIRE_EQ(rig.Step(true).l, 0.0f);
    }
}

TEST_CASE(fast_playback_is_filtered_against_aliasing) {
    struct Case { float knob; double passHz; double aliasHz; };
    // x2 reads the half-rate copy, x3 the quarter-rate one.
    for (const Case c : {Case{0.75f, 1000.0, 17000.0}, Case{0.5f + 0.5f * std::log2(3.0f) / 2.0f, 1000.0, 10000.0}}) {
        Rig pass;
        RecordLoop(pass, 2.0, [&](std::size_t n) { return SineAt(c.passHz, n); });
        pass.knobs[0].speed = pass.knobs[0].speedBase = c.knob;
        const float passRms = PlayRms(pass, 24000);
        REQUIRE_TRUE(passRms > 0.3f);  // a 0.5 sine is 0.354 RMS
        Rig alias;
        RecordLoop(alias, 2.0, [&](std::size_t n) { return SineAt(c.aliasHz, n); });
        alias.knobs[0].speed = alias.knobs[0].speedBase = c.knob;
        const float aliasRms = PlayRms(alias, 24000);
        std::cout << "  speed knob " << c.knob << ": pass " << passRms << ", alias " << aliasRms << "\n";
        REQUIRE_TRUE(aliasRms < 0.0035f);  // 40 dB below the input
    }
}


TEST_CASE(a_grain_sped_up_midway_is_filtered_against_aliasing) {
    // Crispy at its first step plays 1-second grains of a 2-second loop. A
    // grain starts at x1 on the recording; Speed then goes to x2 within that
    // grain. The rest of the grain must read the filtered half-rate copy: a
    // 17 kHz tone stays 40 dB below a 1 kHz one heard the same way.
    const auto midGrainRms = [](double hz) {
        Rig rig;
        RecordLoop(rig, 2.0, [&](std::size_t n) { return SineAt(hz, n); });
        rig.knobs[0].crispy = 0.01f;
        rig.knobs[0].speed = rig.knobs[0].speedBase = 0.5f;
        while (rig.bank.GrainsStarted(0) == 0) rig.Step(true);
        rig.Run(2400, true);
        rig.knobs[0].speed = rig.knobs[0].speedBase = 0.75f;  // x2
        rig.Run(9600, true);
        double sum = 0.0;
        for (std::size_t i = 0; i < 7200; ++i) {
            const float x = rig.Step(true).l;
            sum += static_cast<double>(x) * x;
        }
        REQUIRE_EQ(rig.bank.GrainsStarted(0), 1u);  // still the same grain
        return static_cast<float>(std::sqrt(sum / 7200.0));
    };
    const float pass = midGrainRms(1000.0);
    const float alias = midGrainRms(17000.0);
    std::cout << "  mid-grain x2: pass " << pass << ", alias " << alias << "\n";
    REQUIRE_TRUE(pass > 0.01f);
    REQUIRE_TRUE(alias < pass * 0.01f);
}

TEST_CASE(a_second_take_plays_none_of_the_first_at_any_speed) {
    // A loud 2-second take, then a silent 1-second take over it, closed by a
    // press and, separately, by Stop. Played at x2 and x4 (the half-rate and
    // quarter-rate copies) across its seam, the silent take is silent: no
    // part of the copies near the seam is left over from the first take.
    for (const bool byStop : {false, true}) {
        Rig rig;
        RecordLoop(rig, 2.0, [](std::size_t n) { return SineAt(1000.0, n, 0.9f); });
        rig.Run(24000, true);
        if (!byStop) {
            RecordLoop(rig, 1.0, [](std::size_t) { return dsp::StereoSample{}; });
        } else {
            rig.bank.Press(0, rig.beat, true);
            for (std::size_t n = 0; n < 49000; ++n) rig.Step(true);  // two beats and a little
            rig.running = false;
            rig.Step(true);
            rig.running = true;
        }
        REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
        for (const float knob : {0.75f, 1.0f}) {
            rig.knobs[0].speed = rig.knobs[0].speedBase = knob;
            float loudest = 0.0f;
            for (std::size_t n = 0; n < 4 * rig.bank.LengthFrames(0); ++n)
                loudest = std::max(loudest, std::fabs(rig.Step(true).l));
            std::cout << "  " << (byStop ? "stop" : "press") << " knob " << knob << ": loudest " << loudest << "\n";
            REQUIRE_TRUE(loudest < 1e-6f);
        }
    }
}

// How far loop 0's reader moves over `frames` frames at the current knobs.
double ReaderTravel(Rig& rig, std::size_t frames) {
    const double length = static_cast<double>(rig.bank.LengthFrames(0));
    double travel = 0.0, previous = rig.bank.ReadPosition(0);
    for (std::size_t i = 0; i < frames; ++i) {
        rig.Step(true);
        double step = rig.bank.ReadPosition(0) - previous;
        if (step < -length / 2) step += length;
        travel += step;
        previous = rig.bank.ReadPosition(0);
    }
    return travel;
}

TEST_CASE(a_sample_rate_change_keeps_the_loops) {
    // Recorded at 96 kHz and played at 48 kHz, a loop is kept and plays at
    // its original pitch: two recorded frames a frame at x1. The correction
    // counts towards the x4 limit, so x4 is four, not eight. The other way,
    // it plays half a frame a frame.
    Rig rig;
    rig.bank.SetSampleRate(96000.0);
    rig.beat = kBeat120 * 2.0;
    RecordLoop(rig, 1.0, [](std::size_t n) { return SineAt(500.0, n); });
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
    const std::size_t length = rig.bank.LengthFrames(0);
    rig.bank.SetSampleRate(48000.0);
    rig.beat = kBeat120;
    rig.knobs[0].speed = rig.knobs[0].speedBase = 0.5f;
    rig.Run(4800, true);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
    REQUIRE_EQ(rig.bank.LengthFrames(0), length);
    REQUIRE_TRUE(std::fabs(ReaderTravel(rig, 1000) - 2000.0) < 1e-6);
    rig.knobs[0].speed = rig.knobs[0].speedBase = 1.0f;
    rig.Run(9600, true);
    REQUIRE_TRUE(std::fabs(ReaderTravel(rig, 1000) - 4000.0) < 1e-6);

    Rig other;
    RecordLoop(other, 1.0, [](std::size_t n) { return SineAt(500.0, n); });
    other.bank.SetSampleRate(96000.0);
    other.knobs[0].speed = other.knobs[0].speedBase = 0.5f;
    other.Run(4800, true);
    REQUIRE_TRUE(std::fabs(ReaderTravel(other, 1000) - 500.0) < 1e-6);
}

TEST_CASE(an_engine_rate_change_keeps_the_loops) {
    // openspec/changes/loop-page/specs/froggers-engine-rate/spec.md, "Up to 48
    // kHz reduces the engine rate, and switching back matches the device
    // again". A host at 96 kHz with no saved choice runs the engine at 96 kHz,
    // then at 48 kHz once "Up to 48 kHz" is chosen, then at 96 kHz again once
    // "Match device" is. The rate each choice gives comes from the host's own
    // decision (synth::ReducesEngineRate into the converter), and the loops are
    // handed it the way PrepareToPlay hands the app its rate. A loop recorded
    // before the first change plays at its recorded pitch after each: a frame
    // a frame at x1 at its own rate, two recorded frames a frame once the engine
    // runs half as fast, a frame again after.
    synth::RuntimeConfig config;
    config.offerEngineRateReduction = true;
    synth::AudioDeviceState choice;
    synth::EngineRateConverter converter;
    const auto engineRateAfter = [&](bool reduced) {
        choice.engineRateReduced = reduced;
        converter.Prepare(96000.0, 256, synth::ReducesEngineRate(config, choice));
        return converter.EngineRate();
    };

    Rig rig;
    const double matched = engineRateAfter(false);
    REQUIRE_EQ(matched, 96000.0);
    rig.bank.SetSampleRate(matched);
    rig.beat = kBeat120 * matched / kRate;
    RecordLoop(rig, 1.0, [](std::size_t n) { return SineAt(500.0, n); });
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
    const std::size_t length = rig.bank.LengthFrames(0);
    rig.knobs[0].speed = rig.knobs[0].speedBase = 0.5f;
    rig.Run(9600, true);
    REQUIRE_TRUE(std::fabs(ReaderTravel(rig, 1000) - 1000.0) < 1e-6);

    const double reduced = engineRateAfter(true);
    REQUIRE_EQ(reduced, 48000.0);
    rig.bank.SetSampleRate(reduced);
    rig.beat = kBeat120;
    rig.Run(4800, true);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
    REQUIRE_EQ(rig.bank.LengthFrames(0), length);
    REQUIRE_TRUE(std::fabs(ReaderTravel(rig, 1000) - 2000.0) < 1e-6);

    const double matchedAgain = engineRateAfter(false);
    REQUIRE_EQ(matchedAgain, 96000.0);
    rig.bank.SetSampleRate(matchedAgain);
    rig.beat = kBeat120 * matchedAgain / kRate;
    rig.Run(9600, true);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
    REQUIRE_EQ(rig.bank.LengthFrames(0), length);
    REQUIRE_TRUE(std::fabs(ReaderTravel(rig, 1000) - 1000.0) < 1e-6);
}

TEST_CASE(clearing_is_immediate_at_any_length) {
    // A full 15-second loop is double-pressed empty and a take started in its
    // place: neither block takes longer than an ordinary one. Timed, so the
    // fastest of five tries is compared with an ordinary block, allowing half
    // as much again and 5 us. Zeroing the whole loop instead takes about 33 us.
    using Clock = std::chrono::steady_clock;
    constexpr std::size_t kBlock = 256;
    double ordinary = 1e9, clearing = 1e9, starting = 1e9;
    for (int attempt = 0; attempt < 5; ++attempt) {
        Rig rig;
        rig.bank.Press(0, rig.beat, true);
        while (rig.bank.State(0) != LoopState::Playing) rig.Step();
        REQUIRE_TRUE(rig.bank.LengthFrames(0) >= static_cast<std::size_t>(14.5 * kRate));
        rig.Run(static_cast<std::size_t>(0.5 * kRate), true);
        const auto timeBlock = [&](auto&& before) {
            const auto start = Clock::now();
            before();
            for (std::size_t i = 0; i < kBlock; ++i) rig.Step(true);
            return std::chrono::duration<double>(Clock::now() - start).count();
        };
        for (int b = 0; b < 20; ++b) ordinary = std::min(ordinary, timeBlock([] {}));
        clearing = std::min(clearing, timeBlock([&] {
            rig.bank.Press(0, rig.beat, true);
            rig.bank.Press(0, rig.beat, true);
        }));
        REQUIRE_TRUE(rig.bank.State(0) == LoopState::Empty);
        rig.Run(static_cast<std::size_t>(0.5 * kRate), true);
        starting = std::min(starting, timeBlock([&] { rig.bank.Press(0, rig.beat, true); }));
        REQUIRE_TRUE(rig.bank.State(0) == LoopState::Recording);
    }
    std::cout << "  ordinary " << ordinary * 1e6 << " us, clearing " << clearing * 1e6 << " us, starting "
              << starting * 1e6 << " us\n";
    REQUIRE_TRUE(clearing <= 1.5 * ordinary + 5e-6);
    REQUIRE_TRUE(starting <= 1.5 * ordinary + 5e-6);
}

// --- 2.4 Crispy grains ---------------------------------------------------

TEST_CASE(the_scramble_is_the_instruments_crispy_and_a_permutation) {
    for (int k = 2; k <= 8; ++k)
        for (std::size_t column = 0; column < 4; ++column) {
            std::array<int, 256> seen{};
            for (int x = 0; x < 256; ++x) {
                const std::uint8_t y = dsp::LoopScramble(k, column, static_cast<std::uint8_t>(x));
                ++seen[y];
                // Only the low k bits move.
                REQUIRE_EQ(static_cast<int>(y) >> k, x >> k);
            }
            for (int count : seen) REQUIRE_EQ(count, 1);
        }
}

// The integer scramble that openspec/changes/loop-page/LoopGrains.lean
// proves things about, transcribed from Fuegoize.
int IntegerScramble(int k, int column, int x) {
    const int mask = (1 << k) - 1;
    int low = x & mask;
    low ^= (low << 3) & mask;
    low ^= (low >> 5) & mask;
    low ^= (low << 1) & mask;
    low ^= (low >> (1 + column % (mask + 1))) & mask;
    return (x - (x & mask)) + low;
}

TEST_CASE(the_proof_models_the_scramble_the_app_runs) {
    for (int k = 2; k <= 8; ++k)
        for (int column = 0; column < 4; ++column)
            for (int x = 0; x < 256; ++x)
                REQUIRE_EQ(static_cast<int>(dsp::LoopScramble(k, static_cast<std::size_t>(column), static_cast<std::uint8_t>(x))),
                           IntegerScramble(k, column, x));
}

TEST_CASE(every_place_is_a_starting_point_once) {
    for (int k = 2; k <= 8; ++k)
        for (std::size_t column = 0; column < 4; ++column)
            for (std::uint32_t first : {0u, 37u, 1000u}) {
                std::array<int, 256> seen{};
                for (std::uint32_t n = first; n < first + 256; ++n) ++seen[dsp::GrainStartStep(k, column, n)];
                for (int count : seen) REQUIRE_EQ(count, 1);
            }
}

TEST_CASE(grains_are_never_louder_than_the_knob) {
    for (std::size_t column = 0; column < 4; ++column) {
        float quietest = 1.0f, loudest = 0.0f;
        for (std::uint32_t n = 0; n < 256; ++n) {
            const float g = dsp::GrainLoudness(8, column, n);
            quietest = std::min(quietest, g);
            loudest = std::max(loudest, g);
        }
        REQUIRE_EQ(quietest, 0.0f);
        REQUIRE_EQ(loudest, 1.0f);
        for (int k = 2; k <= 8; ++k)
            for (std::uint32_t n = 0; n < 256; ++n) {
                const float g = dsp::GrainLoudness(k, column, n);
                REQUIRE_TRUE(g >= 0.0f && g <= 1.0f);
            }
    }
}

TEST_CASE(loudness_does_not_follow_position) {
    // design.md: for k from 5 to 8, in every column, the correlation of
    // loudness with start, and with the grain before, stays within 0.25.
    const auto correlation = [](const std::vector<double>& a, const std::vector<double>& b) {
        const double n = static_cast<double>(a.size());
        double ma = 0, mb = 0;
        for (std::size_t i = 0; i < a.size(); ++i) { ma += a[i] / n; mb += b[i] / n; }
        double sab = 0, saa = 0, sbb = 0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            sab += (a[i] - ma) * (b[i] - mb); saa += (a[i] - ma) * (a[i] - ma); sbb += (b[i] - mb) * (b[i] - mb);
        }
        return sab / std::sqrt(saa * sbb);
    };
    for (int k = 5; k <= 8; ++k)
        for (std::size_t column = 0; column < 4; ++column) {
            std::vector<double> loud, start, prev;
            for (std::uint32_t n = 1; n <= 256; ++n) {
                loud.push_back(dsp::GrainLoudness(k, column, n));
                start.push_back(dsp::GrainStartStep(k, column, n));
                prev.push_back(dsp::GrainLoudness(k, column, n - 1));
            }
            REQUIRE_TRUE(std::fabs(correlation(loud, start)) <= 0.25);
            REQUIRE_TRUE(std::fabs(correlation(loud, prev)) <= 0.25);
        }
}

TEST_CASE(no_dead_travel) {
    // Crispy's first step plays the loop as two grains whose starting
    // points change from pass to pass.
    REQUIRE_EQ(dsp::CrispyBits(0.0f), 0);
    REQUIRE_EQ(dsp::CrispyBits(0.01f), 2);
    REQUIRE_EQ(dsp::CrispyBits(1.0f), 8);
    for (std::size_t column = 0; column < 4; ++column) {
        REQUIRE_TRUE(dsp::GrainStartStep(2, column, 0) != dsp::GrainStartStep(2, column, 2));
        REQUIRE_TRUE(dsp::GrainStartStep(2, column, 1) != dsp::GrainStartStep(2, column, 3));
    }
}

TEST_CASE(long_grains_turn_often_and_short_ones_rarely) {
    for (std::size_t column = 0; column < 4; ++column) {
        int first = 0, last = 0;
        for (std::uint32_t n = 0; n < 256; ++n) {
            first += dsp::GrainTurns(2, column, n);
            last += dsp::GrainTurns(8, column, n);
        }
        REQUIRE_EQ(first, 127);
        REQUIRE_EQ(last, 1);
    }
}

// An 8-beat loop at 120 BPM: 4 seconds.
void RecordEightBeats(Rig& rig) {
    RecordLoop(rig, 4.0, [](std::size_t n) { return SineAt(220.0, n); });
}

TEST_CASE(grains_keep_time) {
    // Grains begin every 4, 2, 1, 1/2, 1/4, 1/8 and 1/16 of a beat.
    for (int k = 2; k <= 8; ++k) {
        Rig rig;
        RecordEightBeats(rig);
        rig.knobs[0].crispy = (static_cast<float>(k - 2) + 0.5f) / 7.0f;
        REQUIRE_EQ(dsp::CrispyBits(rig.knobs[0].crispy), k);
        const std::size_t length = rig.bank.LengthFrames(0);
        rig.Run(length, true);  // the first grain has begun
        const std::uint64_t before = rig.bank.GrainsStarted(0);
        rig.Run(length, true);
        const std::uint64_t grainsPerPass = rig.bank.GrainsStarted(0) - before;
        REQUIRE_EQ(grainsPerPass, std::uint64_t{1} << (k - 1));
        // 8 beats per pass: a grain every 8 / G beats.
        REQUIRE_EQ(8.0 / static_cast<double>(grainsPerPass), 4.0 / static_cast<double>(1 << (k - 2)));
    }
}

TEST_CASE(grains_turn_in_the_running_loop) {
    for (int k : {2, 8}) {
        Rig rig;
        RecordEightBeats(rig);
        rig.knobs[0].crispy = (static_cast<float>(k - 2) + 0.5f) / 7.0f;
        rig.Run(rig.bank.LengthFrames(0), true);
        const std::uint64_t grains0 = rig.bank.GrainsStarted(0), turns0 = rig.bank.GrainsTurned(0);
        while (rig.bank.GrainsStarted(0) - grains0 < 256) rig.Step(true);
        const std::uint64_t turns = rig.bank.GrainsTurned(0) - turns0;
        // 127 of 256 at the first step and 1 at the last, give or take the
        // grain in flight at each end of the count.
        REQUIRE_TRUE(turns + 1 >= (k == 2 ? 127u : 1u) && turns <= (k == 2 ? 128u : 2u));
    }
}

TEST_CASE(a_reversed_loop_is_sent_forward_partway) {
    Rig rig;
    RecordEightBeats(rig);
    rig.knobs[0].speed = rig.knobs[0].speedBase = 0.125f;  // x1 reverse
    rig.knobs[0].crispy = 0.5f / 7.0f;                     // two grains a pass
    const double length = static_cast<double>(rig.bank.LengthFrames(0));
    const std::uint64_t turns0 = rig.bank.GrainsTurned(0);
    double previous = rig.bank.ReadPosition(0);
    double largestJump = 0.0;
    std::uint64_t grains = rig.bank.GrainsStarted(0);
    std::uint64_t turns = turns0;
    bool sawForward = false;
    // At x1, a grain's length in frames is its length in the recording.
    const double grainFrames = length / 2.0;
    std::size_t turnedAt = 0;
    bool turnedThisGrain = false;
    double lastStep = 0.0;
    std::size_t judged = 0;  // grains that turned with more than an eighth to play
    // Grains move on one step a pass, so the first to turn reach the start
    // with little travel left; run until several with enough left are judged.
    for (std::size_t i = 0; i < static_cast<std::size_t>(200 * length) && !(judged >= 3 && sawForward); ++i) {
        rig.Step(true);
        const double now = rig.bank.ReadPosition(0);
        if (rig.bank.GrainsStarted(0) == grains) {  // within one grain
            double step = now - previous;
            if (step > length / 2) step -= length;
            if (step < -length / 2) step += length;
            largestJump = std::max(largestJump, std::fabs(step));
            if (step > 0.5) sawForward = true;
            lastStep = step;
            if (rig.bank.GrainsTurned(0) != turns) {
                turnedAt = i;
                turnedThisGrain = true;
            }
        } else {
            // The grain just ended: one that turned with more than an eighth
            // of its length to play must have finished going forward.
            // The stop comes an eighth of the grain after the turn begins
            // (design.md), so exactly an eighth ends at the stop.
            if (turnedThisGrain && static_cast<double>(i - turnedAt) > grainFrames / 8.0) {
                REQUIRE_TRUE(lastStep > 0.0);
                ++judged;
            }
            turnedThisGrain = false;
        }
        turns = rig.bank.GrainsTurned(0);
        grains = rig.bank.GrainsStarted(0);
        previous = now;
    }
    REQUIRE_TRUE(rig.bank.GrainsTurned(0) - turns0 >= 4);
    REQUIRE_TRUE(sawForward);
    REQUIRE_TRUE(judged >= 3);
    REQUIRE_TRUE(largestJump <= 1.0 + 1e-9);  // no jump at the turn
}

TEST_CASE(crispy_off_never_turns) {
    Rig rig;
    RecordEightBeats(rig);
    rig.Run(4 * rig.bank.LengthFrames(0), true);
    REQUIRE_EQ(rig.bank.GrainsTurned(0), 0u);
    REQUIRE_EQ(rig.bank.GrainsStarted(0), 0u);
}

TEST_CASE(modulated_crispy_cannot_pile_up_grains) {
    // An audio-rate source sweeps Crispy and Speed at full depth on a short
    // loop: grains that fall due while both readers are busy wait, so the
    // grain count stays within one per fade.
    Rig rig;
    RecordLoop(rig, 0.5, [](std::size_t n) { return SineAt(330.0, n); });
    std::uint64_t fades = 0;
    float previous = 0.0f, largestJump = 0.0f;
    for (std::size_t i = 0; i < 96000; ++i) {
        const float lfo = 0.5f + 0.5f * std::sin(2.0f * 3.14159265f * 200.0f * static_cast<float>(i) / 48000.0f);
        rig.knobs[0].crispy = lfo;
        rig.knobs[0].speed = 1.0f - lfo;
        rig.knobs[0].speedBase = 0.6f;
        const dsp::StereoSample out = rig.Step(true);
        REQUIRE_TRUE(std::isfinite(out.l) && std::fabs(out.l) <= 4.0f);
        if (i > 0) largestJump = std::max(largestJump, std::fabs(out.l - previous));
        previous = out.l;
        ++fades;
    }
    // The shortest fade is a quarter of the shortest grain (0.5 s / 128 / 4,
    // 46 frames at 48 kHz): at most one grain per that many frames.
    REQUIRE_TRUE(rig.bank.GrainsStarted(0) <= fades / 46 + 1);
    // A grain never cuts off one still fading: measured 2026-12-20, the
    // largest step between samples is 0.09 with the wait and 0.50 when a
    // new grain takes a reader mid-fade.
    REQUIRE_TRUE(largestJump < 0.2f);
}


// --- 2.5 Stop, Freeze, Reset and Randomize --------------------------------

TEST_CASE(stop_during_a_take_keeps_whole_beats) {
    Rig rig;
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(2.6 * kRate));
    rig.running = false;
    rig.Run(1);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
    REQUIRE_EQ(rig.bank.Beats(0), 5);
    REQUIRE_EQ(rig.bank.LengthFrames(0), static_cast<std::size_t>(2.5 * kRate));
}

TEST_CASE(a_take_shorter_than_a_beat_is_discarded) {
    Rig rig;
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(0.4 * kRate));
    rig.running = false;
    rig.Run(1);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Empty);
}

// R47: a take keeps recording through Freeze (it closed there under R22),
// and closes on whole beats when pressed again.
TEST_CASE(freeze_during_a_take_keeps_recording) {
    Rig rig;
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(1.1 * kRate));
    rig.running = false;
    rig.freeze = true;
    rig.Run(static_cast<std::size_t>(1.0 * kRate));
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Recording);
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(0.02 * kRate));
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Playing);
    REQUIRE_EQ(rig.bank.Beats(0), 4);
}

TEST_CASE(stop_then_play) {
    // All output falls silent within the bound, then the loops resume where
    // they stopped.
    Rig rig;
    for (std::size_t loop = 0; loop < 4; ++loop) rig.bank.Press(loop, rig.beat, true);
    rig.Run(static_cast<std::size_t>(2.1 * kRate));
    for (std::size_t loop = 0; loop < 4; ++loop) rig.bank.Press(loop, rig.beat, true);
    rig.Run(12345, true);
    rig.running = false;
    rig.Run(static_cast<std::size_t>(LoopBank::kSeamSeconds * kRate), true);
    const double held = rig.bank.ReadPosition(2);
    for (int i = 0; i < 48000; ++i) REQUIRE_EQ(rig.Step(true).l, 0.0f);
    REQUIRE_EQ(rig.bank.ReadPosition(2), held);
    rig.running = true;
    float loudest = 0.0f;
    for (int i = 0; i < 4800; ++i) loudest = std::max(loudest, std::fabs(rig.Step(true).l));
    REQUIRE_TRUE(loudest > 0.1f);
    REQUIRE_EQ(rig.bank.ReadPosition(2), held + 4800.0);
}

TEST_CASE(freeze_keeps_loops_playing) {
    Rig rig;
    RecordLoop(rig, 2.0, [](std::size_t n) { return SineAt(440.0, n); });
    rig.running = false;
    rig.freeze = true;
    const double before = rig.bank.ReadPosition(0);
    float loudest = 0.0f;
    for (int i = 0; i < 4800; ++i) loudest = std::max(loudest, std::fabs(rig.Step(true).l));
    REQUIRE_TRUE(loudest > 0.3f);
    REQUIRE_TRUE(rig.bank.ReadPosition(0) != before);
}

struct ModelFixture {
    synth::ParameterManager manager;
    FroggersParameterModel model;
    FroggersModulationSlate slate;
    ModelFixture() {
        model.Init(manager);
        slate.Init(model.Group(), FroggersModulationSlate::kDepthParameterStorageCapacity);
        slate.Prepare(48000.0);
        ApplyFroggersDefaultPatch(model);
        manager.ComputeAllParameters();
    }
    float Value(std::size_t slot) { return model.LoopParameterAtSlot(slot).SceneCenter(0); }
    bool HasDepth(std::size_t slot) {
        for (std::size_t m = 0; m < FroggersParameterModel::kNumModulators; ++m) {
            synth::Parameter* d = model.LoopParameterAtSlot(slot).ModulationDepthParameter(m);
            if (d != nullptr && (d->SceneCenter(0) != 0.0f || d->SceneCenter(1) != 0.0f)) return true;
        }
        return false;
    }
};

TEST_CASE(reset_returns_loop_knobs_to_default_and_keeps_the_audio) {
    ModelFixture fx;
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Audio));
    for (std::size_t slot = 0; slot < 16; ++slot)
        for (const synth::SceneState& pole : detail::kScenePoles) fx.model.LoopParameterAtSlot(slot).HandleSetAbsolute(pole, 0.3f);
    ResetAll(fx.manager, drillIn, fx.model);
    for (std::size_t slot = 0; slot < 16; ++slot) REQUIRE_EQ(fx.Value(slot), dsp::kLoopRowDefaults[slot / 4]);
    // Reset Page on the LooP page does the same for its own 16.
    FroggersModulationDrillIn loopDrill(fx.model.LoopBank());
    for (std::size_t slot = 0; slot < 16; ++slot)
        for (const synth::SceneState& pole : detail::kScenePoles) fx.model.LoopParameterAtSlot(slot).HandleSetAbsolute(pole, 0.7f);
    ResetPage(fx.manager, loopDrill, fx.model);
    for (std::size_t slot = 0; slot < 16; ++slot) REQUIRE_EQ(fx.Value(slot), dsp::kLoopRowDefaults[slot / 4]);
}

TEST_CASE(the_global_press_reaches_every_loop) {
    ModelFixture fx;
    FroggersModulationDrillIn drillIn(fx.model.BankAt(FroggersBankId::Audio));
    std::array<bool, 16> moved{}, modulated{};
    for (int press = 0; press < 80; ++press) {
        RandomizeAll(fx.manager, drillIn, fx.model, fx.slate);
        for (std::size_t slot = 0; slot < 16; ++slot) {
            moved[slot] = moved[slot] || fx.Value(slot) != dsp::kLoopRowDefaults[slot / 4];
            modulated[slot] = modulated[slot] || fx.HasDepth(slot);
        }
    }
    for (std::size_t slot = 0; slot < 16; ++slot) {
        REQUIRE_TRUE(moved[slot]);
        // Speed, Crispy and Pull are given first-level modulation; the Loop
        // row never is.
        REQUIRE_EQ(modulated[slot], slot >= 4);
    }
}

TEST_CASE(the_page_press_on_loop_moves_its_sixteen_knobs) {
    ModelFixture fx;
    FroggersModulationDrillIn drillIn(fx.model.LoopBank());
    RandomizePage(fx.manager, drillIn, &fx.model.LoopBank());
    int moved = 0;
    for (std::size_t slot = 0; slot < 16; ++slot) moved += fx.Value(slot) != dsp::kLoopRowDefaults[slot / 4];
    REQUIRE_EQ(moved, 16);
    for (std::size_t slot = 0; slot < 16; ++slot) REQUIRE_TRUE(!fx.HasDepth(slot));
}


// --- 4 Pull and the bent clock -------------------------------------------

float SpeedKnobFor(double speed) { return static_cast<float>(0.5 + std::log2(speed) / 4.0); }
constexpr float kLead = 0.0f, kFree = 0.5f, kFollow = 1.0f;

TEST_CASE(one_leader_is_followed_exactly) {
    // An 8-beat, 4-second loop leads fully and its Speed is raised to x1.25:
    // the tempo is 150 BPM.
    Rig rig;
    RecordEightBeats(rig);
    REQUIRE_TRUE(std::fabs(rig.bank.NaturalTempoOf(0) - 120.0) < 1e-9);
    rig.knobs[0].pull = kLead;
    rig.knobs[0].speed = rig.knobs[0].speedBase = SpeedKnobFor(1.25);
    const auto lead = rig.bank.LeadTempo(rig.knobs, 120.0);
    REQUIRE_TRUE(lead.leading);
    REQUIRE_TRUE(std::fabs(lead.bpm - 150.0) < 1e-3);
}

TEST_CASE(four_leaders_average) {
    // Four loops lead fully and ask for 120, 120, 120 and 240 BPM: 150.
    Rig rig;
    for (std::size_t loop = 0; loop < 4; ++loop) rig.bank.Press(loop, rig.beat, true);
    rig.Run(static_cast<std::size_t>(4.0 * kRate) + 4800);
    for (std::size_t loop = 0; loop < 4; ++loop) rig.bank.Press(loop, rig.beat, true);
    rig.Run(10);
    for (std::size_t loop = 0; loop < 4; ++loop) {
        rig.knobs[loop].pull = kLead;
        rig.knobs[loop].speed = rig.knobs[loop].speedBase = SpeedKnobFor(loop == 3 ? 2.0 : 1.0);
    }
    const auto lead = rig.bank.LeadTempo(rig.knobs, 120.0);
    REQUIRE_TRUE(std::fabs(lead.bpm - 150.0) < 1e-3);
}

TEST_CASE(parking_a_leader_in_the_stop_band) {
    // A loop leading fully has its Speed turned into the stop band: it falls
    // silent and the tempo returns to the BPM slider.
    Rig rig;
    RecordEightBeats(rig);
    rig.knobs[0].pull = kLead;
    rig.knobs[0].speed = rig.knobs[0].speedBase = 0.25f;
    const auto lead = rig.bank.LeadTempo(rig.knobs, 97.0);
    REQUIRE_TRUE(!lead.leading);
    REQUIRE_EQ(lead.bpm, 97.0);
}

TEST_CASE(an_empty_or_free_loop_neither_leads_nor_follows) {
    Rig rig;
    rig.knobs[0].pull = kLead;
    REQUIRE_TRUE(!rig.bank.LeadTempo(rig.knobs, 120.0).leading);  // empty
    RecordEightBeats(rig);
    rig.knobs[0].pull = kFree;
    REQUIRE_TRUE(!rig.bank.LeadTempo(rig.knobs, 120.0).leading);
    // At centre the loop ignores the tempo.
    const double before = rig.bank.ReadPosition(0);
    rig.bank.Process({}, rig.knobs, rig.beat, true, false, 240.0);
    double step = rig.bank.ReadPosition(0) - before;
    if (step < 0) step += static_cast<double>(rig.bank.LengthFrames(0));
    REQUIRE_EQ(step, 1.0);
}

TEST_CASE(a_follower_keeps_its_beats) {
    // One loop leads fully and another follows fully at Speed x1: with Crispy
    // at zero the follower completes each pass in exactly its own beats.
    Rig rig;
    RecordEightBeats(rig);  // 8 beats recorded at 120
    rig.knobs[0].pull = kFollow;
    const double tempo = 150.0;
    const double framesPerBeat = kRate * 60.0 / tempo;
    const double length = static_cast<double>(rig.bank.LengthFrames(0));
    double previous = rig.bank.ReadPosition(0);
    std::size_t frames = 0, wraps = 0, firstWrap = 0;
    while (wraps < 3) {
        rig.bank.Process({}, rig.knobs, rig.beat, true, false, tempo);
        ++frames;
        const double now = rig.bank.ReadPosition(0);
        if (now < previous) {
            if (++wraps == 1) firstWrap = frames;
        }
        previous = now;
    }
    const double framesPerPass = static_cast<double>(frames - firstWrap) / 2.0;
    REQUIRE_TRUE(std::fabs(framesPerPass - 8.0 * framesPerBeat) <= 1.0);
    (void)length;
}

TEST_CASE(a_follower_past_x4_plays_at_half_time) {
    // A loop recorded at 60 BPM follows fully at 300: its rate is halved
    // until it is at most x4 (x5 becomes x2.5), so each pass starts on a beat.
    Rig rig;
    rig.beat = kRate;  // 60 BPM
    RecordLoop(rig, 4.0, [](std::size_t n) { return SineAt(220.0, n); });
    REQUIRE_TRUE(std::fabs(rig.bank.NaturalTempoOf(0) - 60.0) < 1e-9);
    rig.knobs[0].pull = kFollow;
    const double before = rig.bank.ReadPosition(0);
    rig.bank.Process({}, rig.knobs, rig.beat, true, false, 300.0);
    double step = rig.bank.ReadPosition(0) - before;
    if (step < 0) step += static_cast<double>(rig.bank.LengthFrames(0));
    REQUIRE_TRUE(std::fabs(step - 2.5) < 1e-6);
}

TEST_CASE(the_bent_clock_is_exactly_the_master_until_a_loop_leads) {
    dsp::BentClock clock;
    REQUIRE_EQ(clock.Offset(), 0.0);
    for (int i = 0; i < 100000; ++i) {
        clock.Advance(false, 1.0, 1.0 / 24000.0);
        REQUIRE_EQ(clock.Offset(), 0.0);
    }
}

TEST_CASE(settling_never_runs_the_clock_backwards) {
    // The worst case: a loop leads until the offset is 0.9 of a quarter note
    // past a pair of beats, then stops; settling back slows the clock but
    // never stops or reverses it.
    dsp::BentClock clock;
    const double step = 1.0 / 24000.0;
    while (clock.Offset() < 0.9) clock.Advance(true, 2.0, step);
    double master = 0.0, previous = clock.Offset();
    for (int i = 0; i < 24000 * 60; ++i) {
        clock.Advance(false, 1.0, step);
        master += step;
        const double position = master + clock.Offset();
        REQUIRE_TRUE(position > previous);
        previous = position;
    }
    REQUIRE_EQ(clock.Offset(), 0.0);
}

TEST_CASE(fast_modulation_fires_each_beat_once) {
    // A leading loop's Pull modulated at audio rate at full depth swings the
    // tempo between 30 and 300: the bent position increases every sample, so
    // no quarter note fires twice or is skipped; then, once it stops leading,
    // it settles on a pair of beats, still only going forward.
    dsp::BentClock clock;
    const double base = 120.0;
    const double step = base / 60.0 / kRate;  // quarter notes per sample
    double previous = -1.0;
    std::uint64_t quarters = 0;
    double master = 0.0;
    for (int i = 0; i < 480000; ++i) {
        const double bpm = 165.0 + 135.0 * std::sin(2.0 * M_PI * 100.0 * i / kRate);
        clock.Advance(i < 240000, bpm / base, step);
        master += step;
        const double position = master + clock.Offset();
        REQUIRE_TRUE(position > previous);
        if (std::floor(position) != std::floor(previous) && previous >= 0.0) {
            REQUIRE_EQ(std::floor(position) - std::floor(previous), 1.0);
            ++quarters;
        }
        previous = position;
    }
    for (int i = 0; i < 48000 * 20; ++i) {
        clock.Advance(false, 1.0, step);
        master += step;
        const double position = master + clock.Offset();
        REQUIRE_TRUE(position > previous);
        previous = position;
    }
    REQUIRE_TRUE(quarters > 0);
    REQUIRE_EQ(std::fmod(clock.Offset(), 2.0), 0.0);
}


// --- R39 V and +, R40 double press ----------------------------------------

TEST_CASE(a_double_press_clears_from_any_state) {
    // Playing, recording and empty: two presses within 0.3 s leave the loop
    // empty, and the other loops are untouched.
    Rig rig;
    for (std::size_t loop = 0; loop < 2; ++loop) rig.bank.Press(loop, rig.beat, true);
    rig.Run(static_cast<std::size_t>(2.1 * kRate));
    for (std::size_t loop = 0; loop < 2; ++loop) rig.bank.Press(loop, rig.beat, true);
    rig.Run(static_cast<std::size_t>(1.0 * kRate));
    rig.bank.Press(0, rig.beat, true);                   // playing: silences, starts a take
    rig.Run(static_cast<std::size_t>(0.2 * kRate));
    REQUIRE_TRUE(rig.bank.Press(0, rig.beat, true) == LoopBank::PressResult::Cleared);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Empty);
    REQUIRE_TRUE(rig.bank.State(1) == LoopState::Playing);
    rig.Run(static_cast<std::size_t>(0.5 * kRate));
    rig.bank.Press(2, rig.beat, true);                   // empty: starts a take
    REQUIRE_TRUE(rig.bank.State(2) == LoopState::Recording);  // at once, not after the window
    rig.Run(static_cast<std::size_t>(0.1 * kRate));
    REQUIRE_TRUE(rig.bank.Press(2, rig.beat, true) == LoopBank::PressResult::Cleared);
    REQUIRE_TRUE(rig.bank.State(2) == LoopState::Empty);
    rig.Run(static_cast<std::size_t>(0.5 * kRate));
    rig.bank.Press(3, rig.beat, true);
    rig.Run(static_cast<std::size_t>(1.0 * kRate));
    rig.bank.Press(3, rig.beat, true);                   // recording: closes
    rig.Run(static_cast<std::size_t>(0.25 * kRate));
    REQUIRE_TRUE(rig.bank.Press(3, rig.beat, true) == LoopBank::PressResult::Cleared);
    REQUIRE_TRUE(rig.bank.State(3) == LoopState::Empty);
    REQUIRE_TRUE(rig.bank.State(1) == LoopState::Playing);
}

TEST_CASE(presses_further_apart_are_two_single_presses) {
    Rig rig;
    rig.bank.Press(0, rig.beat, true);
    rig.Run(static_cast<std::size_t>(0.35 * kRate));
    REQUIRE_TRUE(rig.bank.Press(0, rig.beat, true) == LoopBank::PressResult::Closing);
    // and a third press soon after a clear is a fresh single press
    rig.Run(static_cast<std::size_t>(1.0 * kRate));
    rig.bank.Press(0, rig.beat, true);
    rig.bank.Press(0, rig.beat, true);
    REQUIRE_TRUE(rig.bank.State(0) == LoopState::Empty);
    REQUIRE_TRUE(rig.bank.Press(0, rig.beat, true) == LoopBank::PressResult::Started);
}

TEST_CASE(plus_resamples_the_other_loops) {
    // + is chosen, loop 1 plays, the instrument is silent and loop 2
    // records: loop 2 holds loop 1's sound. With V it would be silent
    // (loops_do_not_record_each_other).
    Rig rig;
    RecordLoop(rig, 2.0, [](std::size_t n) { return SineAt(440.0, n); });
    rig.bank.SetTakesHearLoops(true);
    rig.Run(static_cast<std::size_t>(0.5 * kRate), true);
    rig.bank.Press(1, rig.beat, true);
    rig.Run(static_cast<std::size_t>(2.1 * kRate), true);
    rig.bank.Press(1, rig.beat, true);
    rig.Run(10, true);
    REQUIRE_TRUE(rig.bank.State(1) == LoopState::Playing);
    rig.knobs[0].volume = 0.0f;
    rig.Run(2400, true);
    float loudest = 0.0f;
    for (int i = 0; i < 48000; ++i) loudest = std::max(loudest, std::fabs(rig.Step(true).l));
    REQUIRE_TRUE(loudest > 0.3f);
}

}  // namespace

int main() {
    int failed = 0;
    for (const auto& test : Registry()) {
        try {
            test.fn();
            std::cout << "[PASS] " << test.name << "\n";
        } catch (const std::exception& ex) {
            ++failed;
            std::cerr << "[FAIL] " << test.name << ": " << ex.what() << "\n";
        }
    }
    std::cout << (Registry().size() - static_cast<std::size_t>(failed)) << "/" << Registry().size()
              << " tests passed\n";
    return failed == 0 ? 0 : 1;
}
