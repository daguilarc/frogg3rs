// FroggersCpuBenchmark.cpp -- how long the slowest audio block takes, as a
// share of the time the device allows for it, and how large the saved patch is.
//
// Run by hand (`make benchmark`), with nothing else running: it is a
// measurement, not a pass/fail test, so it is not part of `make test`.
//
// The engine is timed as the hosts call it: through the engine-rate
// converter, which runs it at a reduced rate above 48 kHz. Every run is seeded, so block N does the
// same work each time; the whole run is repeated and each block keeps its
// fastest time. That removes interruptions by other programs, which would
// otherwise decide the slowest block.

#include "Froggers.hpp"

#include "synth/Engine.hpp"
#include "synth/EngineRateHost.hpp"
#include "synth/PatchPersistence.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

using Engine = synth::Engine<synth_froggers::FroggersApp>;

constexpr std::size_t kRepeats = 5;
constexpr std::size_t kSeeds = 8;
constexpr double kWarmUpSeconds = 0.25;
constexpr double kMeasuredSeconds = 1.0;
// The loop scenario records four 15-second loops per run, so it repeats less.
constexpr std::size_t kLoopRepeats = 3;
constexpr std::size_t kLoopSeeds = 4;

enum class Scenario { Default, Randomized, Loops };

struct Run {
    std::vector<double> blockSeconds;
    double pressSeconds = 0.0;  // the block that applied Randomize All
    std::size_t liveDepths = 0;
    std::size_t patchBytes = 0;
    float peak = 0.0f;
    bool finite = true;
    std::size_t loopsModulated = 0;  // Speed knobs given their oscillator (loop scenario)
    std::size_t loopsPlaying = 0;    // loops recorded and playing before the re-take (loop scenario)
    bool leading = false;            // a loop led the tempo (loop scenario)
};

// Every draw comes from `seed`, except that the first index Randomize All asks
// for, how many parameters get modulation, is forced to its densest quarter.
void SeedDensestRandomize(synth::ParameterManager& manager, std::uint32_t seed) {
    auto generator = std::make_shared<std::mt19937>(seed);
    auto first = std::make_shared<bool>(true);
    const auto unit = [generator] {
        return static_cast<float>((*generator)() >> 8) / static_cast<float>(1u << 24);
    };
    manager.SetRandomSource(unit, unit, [generator, first](std::size_t maximum) {
        if (*first) {
            *first = false;
            return maximum - 1;
        }
        return static_cast<std::size_t>((*generator)() % static_cast<std::uint64_t>(maximum));
    });
}

Run Measure(double sampleRate, std::size_t frames, Scenario scenario, std::uint32_t seed) {
    const bool randomized = scenario != Scenario::Default;
    synth_froggers::FroggersModulationSlate::SetLaunchSaltForTests(0x5EED);
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "froggers-cpu-benchmark";
    std::filesystem::remove_all(root);
    synth::RuntimeDataPaths paths = synth::RuntimeDataPaths::FromDataRoot(root);
    std::filesystem::create_directories(paths.patchesRoot);

    std::uint64_t timestamp = 0;
    auto engine = std::make_unique<Engine>([&timestamp] { return timestamp; });
    engine->SetRuntimeDataPaths(std::move(paths));
    engine->Initialize();
    synth::EngineRateConverter engineRate;
    // The R45 limits are measured on the "Up to 48 kHz" path above 48 kHz, so
    // the reduction is asked for here, not taken from the default.
    engineRate.Prepare(sampleRate, frames, true);
    engine->Prepare(engineRate.EngineRate(), static_cast<int>(engineRate.MaxEngineFrames()));

    std::vector<float> input(frames, 0.0f), left(frames, 0.0f), right(frames, 0.0f);
    const float* inputs[] = {input.data(), input.data()};
    const int inputCount = synth_froggers::FroggersApp::Config().numAudioInputs;
    float* outputs[] = {left.data(), right.data()};
    Run run;
    const auto process = [&] {
        synth::AudioBlock block;
        block.inputs = inputs;
        block.outputs = outputs;
        block.numInputChannels = inputCount;
        block.numOutputChannels = 2;
        block.numFrames = frames;
        block.numRequestedInputChannels = inputCount;
        timestamp += static_cast<std::uint64_t>(1.0e6 * static_cast<double>(frames) / sampleRate);
        const auto start = std::chrono::steady_clock::now();
        synth::ProcessAtEngineRate(engineRate, *engine, block, timestamp);
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
        for (std::size_t i = 0; i < frames; ++i) {
            run.finite = run.finite && std::isfinite(left[i]) && std::isfinite(right[i]);
            run.peak = std::max({run.peak, std::fabs(left[i]), std::fabs(right[i])});
        }
        engine->MessageThreadTick();
        return elapsed.count();
    };
    const auto blocksIn = [&](double seconds) {
        return static_cast<std::size_t>(std::ceil(seconds * sampleRate / static_cast<double>(frames)));
    };

    engine->UiBus().Push(synth::MessageIn::Start(timestamp));
    for (std::size_t i = 0; i < blocksIn(kWarmUpSeconds); ++i) process();
    auto& app = engine->Application();
    const auto dispatch = [&](const char* action, std::string value = {}) {
        app.PortableSurface().DispatchAction(value.empty() ? synth::ui::Action::Named(action)
                                                           : synth::ui::Action::WithValue(action, value));
        process();
    };
    if (scenario == Scenario::Loops) {
        // design.md, "Keeping CPU bounded": four loops recorded at full
        // length, 15 seconds each, all at once.
        dispatch(synth_froggers::FroggersActions::kLoopPage);
        while (!app.LoopMemoryReady()) process();
        for (std::size_t column = 0; column < 4; ++column)
            dispatch(synth_froggers::FroggersActions::kEncoderPress, std::to_string(column));
        for (std::size_t i = 0; i < blocksIn(15.2); ++i) process();
    }
    if (randomized) {
        SeedDensestRandomize(engine->Manager(), seed);
        engine->Application().PortableSurface().DispatchAction(
            synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
        run.pressSeconds = process();
    }
    if (scenario == Scenario::Loops) {
        // Over the Randomize All patch: every loop at x4 with full Crispy;
        // loop 1 leads the tempo, the others follow fully; Speed, Crispy and
        // Pull each get full depth from a VCO's audio, an oscillator at
        // audio rate; then loop 4 records again through the measurement.
        auto& model = app.Parameters();
        const auto set = [&](std::size_t slot, float value) {
            for (const synth::SceneState& pole : synth_froggers::detail::kScenePoles)
                model.LoopParameterAtSlot(slot).HandleSetAbsolute(pole, value);
        };
        for (std::size_t column = 0; column < 4; ++column) {
            set(4 + column, 1.0f);                       // SPEED: x4
            set(8 + column, 1.0f);                       // CRISPY: full
            set(12 + column, column == 0 ? 0.0f : 1.0f);  // PULL: lead, then follow
        }
        for (std::size_t slot = 4; slot < 16; ++slot) {
            dispatch(synth_froggers::FroggersActions::kEncoderPress, std::to_string(slot));
            const std::size_t source = synth_froggers::kModSlotVco1Audio + slot % 3;
            dispatch(synth_froggers::FroggersActions::kEncoderDrag,
                     synth_froggers::FormatFroggersEncoderDrag(source, 4.0f));
            dispatch(synth_froggers::FroggersActions::kLoopPage);  // leave the view and the page
            dispatch(synth_froggers::FroggersActions::kLoopPage);  // and open LooP again at its top
        }
        for (std::size_t column = 0; column < 4; ++column) {
            run.loopsPlaying += app.Loops().State(column) == synth_froggers::dsp::LoopState::Playing;
            run.loopsModulated += model.LoopParameterAtSlot(4 + column).ModulationDepthParameter(
                                      synth_froggers::kModSlotVco1Audio + (4 + column) % 3) != nullptr;
        }
        dispatch(synth_froggers::FroggersActions::kEncoderPress, "3");
        for (std::size_t i = 0; i < blocksIn(kWarmUpSeconds); ++i) process();
        run.leading = app.LoopTempoBpm() > 0.0f;
    }
    for (std::size_t i = 0; i < blocksIn(kMeasuredSeconds); ++i) run.blockSeconds.push_back(process());

    run.liveDepths = engine->Application().Parameters().Group().LiveLocalParameterCount();
    synth::JsonArena arena(std::size_t{64} * 1024 * 1024);
    synth::BuildPatchJSON(arena, "benchmark", engine->Manager(), engine->InstrumentSnapshot(), {},
                          engine->MidiCatalog().patchCarriesMappings);
    run.patchBytes = arena.m_failed ? 0 : arena.m_off;
    return run;
}

void Report(const char* name, double sampleRate, std::size_t frames, Scenario scenario) {
    const bool randomized = scenario != Scenario::Default;
    const bool loops = scenario == Scenario::Loops;
    std::size_t fewestModulated = 4, fewestPlaying = 4;
    bool leading = true;
    const double deadline = static_cast<double>(frames) / sampleRate;
    double slowest = 0.0, slowestMean = 0.0, slowestPress = 0.0;
    std::size_t mostDepths = 0, mostBytes = 0;
    float peak = 0.0f;
    bool finite = true;
    const std::size_t seeds = loops ? kLoopSeeds : randomized ? kSeeds : 1;
    for (std::uint32_t seed = 1; seed <= seeds; ++seed) {
        Run best;
        for (std::size_t repeat = 0; repeat < (loops ? kLoopRepeats : kRepeats); ++repeat) {
            Run run = Measure(sampleRate, frames, scenario, seed);
            if (repeat == 0) {
                best = std::move(run);
                continue;
            }
            best.pressSeconds = std::min(best.pressSeconds, run.pressSeconds);
            for (std::size_t i = 0; i < best.blockSeconds.size(); ++i) {
                best.blockSeconds[i] = std::min(best.blockSeconds[i], run.blockSeconds[i]);
            }
        }
        double sum = 0.0;
        for (const double seconds : best.blockSeconds) {
            sum += seconds;
            slowest = std::max(slowest, seconds);
        }
        slowestMean = std::max(slowestMean, sum / static_cast<double>(best.blockSeconds.size()));
        slowestPress = std::max(slowestPress, best.pressSeconds);
        mostDepths = std::max(mostDepths, best.liveDepths);
        mostBytes = std::max(mostBytes, best.patchBytes);
        peak = std::max(peak, best.peak);
        finite = finite && best.finite;
        fewestModulated = std::min(fewestModulated, best.loopsModulated);
        fewestPlaying = std::min(fewestPlaying, best.loopsPlaying);
        leading = leading && best.leading;
    }
    std::printf("%-14s %6.0f Hz %4zu frames | mean %5.1f%% | slowest %5.1f%% (%.3f ms) | press block %5.1f%% | "
                "depths %4zu | patch %7zu bytes | peak %.2f%s\n",
                name, sampleRate, frames, 100.0 * slowestMean / deadline, 100.0 * slowest / deadline,
                1000.0 * slowest, 100.0 * slowestPress / deadline, mostDepths, mostBytes,
                static_cast<double>(peak), finite ? "" : " NOT FINITE");
    if (loops && (fewestModulated != 4 || fewestPlaying != 4 || !leading))
        std::printf("  loop setup incomplete: %zu of 4 playing, %zu of 4 Speed knobs modulated, leading %s\n",
                    fewestPlaying, fewestModulated, leading ? "yes" : "no");
    std::fflush(stdout);
}

}  // namespace

int main() {
#if defined(FROGGERS_BROWSER_HOST_RATE)
    // An audio worklet always asks for 128 frames.
    for (const double rate : {48000.0}) {
        Report("default", rate, 128, Scenario::Default);
        Report("randomize-all", rate, 128, Scenario::Randomized);
        Report("loops", rate, 128, Scenario::Loops);
    }
#else
    for (const double rate : {48000.0, 96000.0, 192000.0}) {
        Report("default", rate, 256, Scenario::Default);
        Report("randomize-all", rate, 256, Scenario::Randomized);
        Report("loops", rate, 256, Scenario::Loops);
    }
#endif
    return 0;
}
