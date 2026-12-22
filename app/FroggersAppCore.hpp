#pragma once

// synth_froggers::FroggersAppCore -- the app's Core/UI/outer-composition
// split, following Braid 4's own shape (apps/braid-4/Braid4Core.hpp +
// Braid4UI.hpp + Braid4.hpp).
//
// This class contains the `FroggersApp` state (Config/Init/PrepareToPlay/
// ProcessBlock/RouteAudioSample and every existing accessor) plus
// `ApplyAppCommand`, the audio-thread hook described below. The composed
// `synth_froggers::FroggersApp` (still that exact name, so every existing
// test TU's `#include "Froggers.hpp"` / `synth_froggers::FroggersApp` keeps
// working unchanged) lives in Froggers.hpp as a thin wrapper: `class
// FroggersApp : public FroggersAppCore` that adds only the
// `FroggersUiSurface` member and `PortableSurface()` -- exactly Braid4.hpp's
// own shape.
//
// ============================================================================
// The command / value / publication rule
// ============================================================================
// Everything that crosses between the message thread and the audio thread
// is one of three things:
//   - A COMMAND is counted and ordered: it travels as a `synth::MessageIn`
//     on `context_->uiBus` and is applied on the audio thread, in the order
//     it was pushed, by the same drain (`synth::Engine::DrainMessageBus`,
//     before `ProcessBlock()`) that applies encoder drags and scene blend.
//     The eight presses (encoder press, page select and its two carousel
//     arrows, Randomize All/Page, Reset All/Page) are `FroggersCommand`
//     values carried on `MessageIn::AppCommand` and applied by
//     `ApplyAppCommand` below, the hook `AppConcepts.hpp`'s
//     `synth::HasAppCommands` concept detects and `synth::Engine` calls from
//     that same drain. The BPM slider is a command too
//     (`MessageIn::SetTempoBpmNormalized`), applied by `MasterClock` itself.
//     Start, Continue, Stop and Clock are realtime messages the engine lifts
//     out of both buses and applies after both have drained, unaffected by
//     this rule.
//   - A VALUE is last-writer-wins and unordered against commands: one
//     atomic one thread writes for another to read. The routed-input
//     signal, the Freeze latch, the Swing amount and the Record arm are
//     values the audio thread reads; the desired transport state is a value `PrepareToPlay`
//     reads, on whichever thread calls `Engine::Prepare`.
//   - An AUDIO-THREAD PUBLICATION is written by the audio thread for the UI
//     to read once per block: the drill level shown in the header, whether
//     the last randomize drew short, and the recorded frame count and
//     truncation flag.
//
// One member is outside this rule and says so at its declaration:
// `recordWriterInBlock_`, the Record writer handshake the audio thread
// raises around a block.
//
// Crunchy is a `Parameter` shared across all six banks, addressed at slot 15
// exactly like any other bank parameter (generic encoder press/drag over
// `context_->uiBus`); it carries no command of its own.

#include "synth/DspBuffers.hpp"
#include "synth/DspEngineRate.hpp"
#include "FroggersModulation.hpp"
#include "FroggersParameters.hpp"
#include "FroggersTransferFunctionVisualizer.hpp"

#include "dsp/Delay.hpp"
#include "dsp/Drive.hpp"
#include "dsp/DspMath.hpp"
#include "dsp/FilterFx.hpp"
#include "dsp/Limiter.hpp"
#include "dsp/RecoveryTier.hpp"
#include "dsp/Reverb.hpp"
#include "dsp/Swing.hpp"
#include "dsp/ExternalInput.hpp"
#include "dsp/Vco.hpp"
#include "dsp/VoiceEnvelope.hpp"

#include "synth/AppConcepts.hpp"
#include "synth/AppContext.hpp"
#include "synth/Color.hpp"
#include "synth/DspScope.hpp"
// ClockDiagnosticsPublication's full definition (AppContext.hpp only
// forward-declares it): ArmRecording() below reads
// context_->clockDiagnostics->Snapshot() to know whether the transport is
// running, the same publication AppContext::clockDiagnostics documents.
#include "synth/Engine.hpp"
#include "synth/MasterClock.hpp"
#include "synth/PortableScopeVisualizer.hpp"
#include "synth/PortableUI.hpp"
#include "synth/PortableUIBuilders.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>       // QueueRecordingExport's local-date file name.
#include <cmath>
#include <condition_variable>  // FroggersExportEncoder's worker wait.
#include <cstdio>   // Stop diagnostic (stopDiagBlocks_): std::fprintf.
#include <cstdlib>  // Stop diagnostic (stopDiagEnabled_): std::getenv.
#include <cstddef>
#include <cstdint>      // EncodeWavPcm16Mono's byte/sample types.
#include <ctime>        // QueueRecordingExport's local-date file name.
#include <deque>    // FroggersExportEncoder's job/finished-export queues.
#include <limits>
#include <memory>   // recordBuffer_'s std::unique_ptr<float[]>.
#include <mutex>    // FroggersExportEncoder's own mutex.
#include <optional>
#include <span>
#include <stdexcept>
#include <thread>   // FroggersExportEncoder's worker thread.
#include <type_traits>
#include <utility>
#include <vector>

namespace synth_froggers {

// The bank the editor is showing: whichever one the published UI-state
// snapshot marks selected (`AppContext::uiState->banks[].selected`, written
// by ParameterManager::PopulateUIState). Read from that snapshot and never
// from BankSlot::SelectedBank(), a plain non-atomic pointer the audio thread
// writes with no synchronization, unsafe for message-thread callers.
inline std::size_t FroggersVisiblePageIndex(const synth::AppContext& context) {
    if (context.uiState == nullptr) {
        return 0;
    }
    for (std::size_t bankIx = 0; bankIx < context.uiState->bankCapacity; ++bankIx) {
        if (context.uiState->banks[bankIx].selected.load(std::memory_order_relaxed)) {
            return bankIx;
        }
    }
    return 0;
}

// Whether the transport is running, read from the engine's own clock
// diagnostics publication rather than a mirror kept elsewhere. Used by
// every reader that needs the live transport state: the surface's Play
// plate draw factory, the Freeze latch's ENGAGE side, and ArmRecording()
// below.
inline bool FroggersTransportIsRunning(const synth::AppContext* context) {
    return context != nullptr && context->clockDiagnostics != nullptr &&
           context->clockDiagnostics->Snapshot().transportState == synth::ClockTransportState::Running;
}

// Whether the engine is currently slaved to an external MIDI clock, read
// from the requested sync configuration rather than a mirror kept
// elsewhere. Used by the surface's BPM control (to render read-only while
// slaved) and its kBpm action guard (to refuse a tempo push while slaved).
inline bool FroggersExternallyClocked(const synth::AppContext* context) {
    return context != nullptr && context->syncConfiguration && context->syncConfiguration().receiveClock;
}

// Forward-declared so QueueRecordingExport() (below, inside the class) can
// call it -- the definition (a pure std:: WAV encoder) sits after the class,
// beside its own tests' idiom of exercising it standalone; see its own
// comment there.
inline std::vector<std::uint8_t> EncodeWavPcm16Mono(std::span<const float> samples, float sampleRate);

// Encodes a finished take to WAV on its own thread, so a long take's Stop
// never holds the UI/message thread for the encode
// (QueueRecordingExport()'s own comment covers moving the recorded buffer
// out instead of copying it). EnsureStarted() is called by the first ArmRecording()
// only -- an app with no Record (the plugin) never starts a thread here.
// One mutex, held only to push or pop a job or a finished export, never
// during an encode; the worker waits on a condition variable between jobs.
class FroggersExportEncoder {
public:
    // A queued take: its sample storage, moved out of recordBuffer_ (never
    // copied) with the capacity it was allocated at, the frame count
    // actually recorded within it, and what the finished export should be
    // named/noted.
    struct Job {
        std::unique_ptr<float[]> storage;
        std::size_t capacity = 0;
        std::uint64_t frameCount = 0;
        float sampleRate = 0.0f;
        std::string fileName;
        std::string note;
    };
    // A finished encode: the FileExport QueueRecordingExport used to build
    // itself before this class existed, plus the job's storage and capacity
    // handed back so TakePendingFileExport() can return it to
    // recordBuffer_.
    struct FinishedExport {
        synth::FileExport fileExport;
        std::unique_ptr<float[]> storage;
        std::size_t capacity = 0;
    };

    FroggersExportEncoder() = default;
    FroggersExportEncoder(const FroggersExportEncoder&) = delete;
    FroggersExportEncoder& operator=(const FroggersExportEncoder&) = delete;
    ~FroggersExportEncoder() {
        if (thread_.joinable()) {
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                stop_ = true;
            }
            cv_.notify_all();
            thread_.join();
        }
    }

    // UI/message thread, from ArmRecording() only. A no-op once the thread
    // already exists.
    void EnsureStarted() {
        if (!thread_.joinable()) {
            thread_ = std::thread([this] { WorkerLoop(); });
        }
    }

    // UI/message thread, from QueueRecordingExport() only.
    void Enqueue(Job job) {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            jobs_.push_back(std::move(job));
        }
        cv_.notify_one();
    }

    // UI/message thread. One finished export in the order Enqueue() queued
    // it (one worker thread, one queue each way), or nullopt if none has
    // completed yet.
    std::optional<FinishedExport> TakeFinished() {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (finished_.empty()) {
            return std::nullopt;
        }
        FinishedExport result = std::move(finished_.front());
        finished_.pop_front();
        return result;
    }

    // How many jobs the worker has finished encoding so far -- test-only,
    // so a case can wait for an encode to actually run rather than racing
    // it.
    std::uint64_t EncodedCount() const { return encodedCount_.load(std::memory_order_acquire); }

private:
    void WorkerLoop() {
        while (true) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this] { return stop_ || !jobs_.empty(); });
                if (jobs_.empty()) {
                    return;  // only reachable via stop_, the wait's own predicate
                }
                job = std::move(jobs_.front());
                jobs_.pop_front();
            }
            // The encode itself runs with no lock held.
            synth::FileExport fileExport;
            fileExport.fileName = job.fileName;
            fileExport.mediaType = "audio/wav";
            fileExport.bytes =
                EncodeWavPcm16Mono(std::span<const float>(job.storage.get(), job.frameCount), job.sampleRate);
            fileExport.note = job.note;
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                finished_.push_back(FinishedExport{std::move(fileExport), std::move(job.storage), job.capacity});
            }
            encodedCount_.fetch_add(1, std::memory_order_release);
        }
    }

    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stop_ = false;
    std::deque<Job> jobs_;
    std::deque<FinishedExport> finished_;
    std::atomic<std::uint64_t> encodedCount_{0};
};

// The app's own command numbers for the presses that travel on
// `synth::AppContext::uiBus` as `synth::MessageIn::AppCommand` (Sheaf never
// reads this number, it is only ever produced and consumed by this app --
// see `FroggersAppCore::ApplyAppCommand` below). One number per press this
// surface dispatches through the command route; the BPM slider and every
// other control travel their own message kinds instead (Freeze/Record are
// values, not commands -- see this file's header comment).
enum class FroggersCommand : std::size_t {
    kPageSelect,
    kPagePrevious,
    kPageNext,
    kEncoderPress,
    kRandomizeAll,
    kRandomizePage,
    kResetAll,
    kResetPage,
    // Selects the LooP page (openspec/specs/froggers-loop-page).
    kLoopPage,
};

// The Swing slider's range in percent, shared with the MIDI catalog, and the
// step one encoder detent is worth.
inline constexpr float kFroggersSwingMin = 0.0f;
inline constexpr float kFroggersSwingMax = 100.0f * dsp::kMaxSwing;
inline constexpr float kFroggersSwingPerDetent = 1.0f;

// What a routed external input does (openspec/specs/froggers-external-pass-through/spec.md):
// None ignores it, Mod feeds only External Audio and External Audio EF, Pass
// also puts it in the audio chain and mutes those two sources (R3). Host input
// state, never a patch parameter (D1). Mod is the default so a host that never
// sets a mode keeps today's behaviour: a routed input is a modulation source.
enum class ExternalInputMode : int { None = 0, Mod = 1, Pass = 2 };

class FroggersAppCore {
public:
    // The ONLY hand-written constructor work this class needs -- everything
    // else is default member initializers. Reserves the VCO scope's four
    // channels (one per VCO, one for the external input) and wires each VCO's ScopeWriterHolder/color,
    // then constructs the two transfer-function Visualizers over this
    // instance's own peakUiState_/combUiState_ (UIState members, populated
    // once per block in ProcessBlock()).
    // `synth::ui::ScopeVisualizer`/`synth_froggers::TransferFunctionVisualizer`
    // have no default constructor, so this class cannot rely on implicit
    // default construction.
    FroggersAppCore()
        : vco1ScopeHolder_(vcoScopeWriter_.ReserveChans(1)),
          vco2ScopeHolder_(vcoScopeWriter_.ReserveChans(1)),
          vco3ScopeHolder_(vcoScopeWriter_.ReserveChans(1)),
          externalInputScopeHolder_(vcoScopeWriter_.ReserveChans(1)),
          vcoScopeVisualizer_(
              std::array<dsp::Vco::UIState*, 4>{&vco1ScopeUiState_, &vco2ScopeUiState_, &vco3ScopeUiState_,
                                               &externalInputScopeUiState_},
              // Sizing verdict: the defaults below are correct for this app;
              // no change needed.
              //   - Read window 512 samples across a 340px-wide panel
              //     (FroggersUiSurface's kScopeWidth) is ~1.5 samples per
              //     pixel -- slightly oversampled, which is the right side to
              //     err on: the polyline builder decimates, it cannot invent
              //     detail. At 48kHz, 512 samples = 10.7ms, so the lowest
              //     default voice (110Hz, 9.1ms period) shows ~1.2 cycles and
              //     the highest (330Hz) ~3.5. That is a readable window.
              //   - ScopeWriter's default ring is maxFrames=4096 (DspScope.hpp),
              //     8x the read window and 85ms of history, with 4 of its 16
              //     channels reserved. Ample.
              //   - Braid 4's kScopeFrames = 6'553'600 is NOT a target to
              //     match: that sizes a marker-aligned long-window display it
              //     hand-builds. Copying the number without the display it
              //     serves would just allocate ~400MB for nothing.
              /*minY=*/-1.0f, /*maxY=*/1.0f, /*numSamples=*/512, /*drawMarkers=*/true),
          mainFilterVisualizer_(mainFilterUiState_, synth::Color::Blue),
          peakVisualizer_(peakUiState_, synth::Color::Blue),
          combVisualizer_(combUiState_, synth::Color::Blue.AdjustBrightness(0.7f)) {
        audioVcos_[0].SetScopeWriterHolder(&vco1ScopeHolder_);
        audioVcos_[1].SetScopeWriterHolder(&vco2ScopeHolder_);
        audioVcos_[2].SetScopeWriterHolder(&vco3ScopeHolder_);
        // These were previously Red/Orange/Yellow -- three hues that collapse
        // together under red-green colour blindness (protanopia/deuteranopia), an operator
        // report from the running build. `synth::Color` has `Cyan` and
        // `Yellow` (External/Sheaf/projects/synth/include/synth/Color.hpp)
        // but no `Pink`/`Magenta` (verified by grep of that file), so pink
        // is `Color::Rgb(255, 105, 180)` -- bright against the panel's dark
        // background and separated from cyan/yellow in both blue channel
        // and luminance. Do NOT restore Red/Orange/Yellow.
        audioVcos_[0].SetScopeColor(synth::Color::Cyan);
        audioVcos_[1].SetScopeColor(synth::Color::Rgb(255, 105, 180));  // pink -- no synth::Color::Pink/Magenta exists.
        audioVcos_[2].SetScopeColor(synth::Color::Yellow);
    }

    // Unregisters the routed-input callback Init() below registers, if any.
    // `context_->inputRoutingSignal` is host-owned and can outlive this
    // object (it is declared to survive exactly that -- see Runtime.hpp's
    // own member-ordering comment), so a still-registered callback capturing
    // `this` would dangle the moment this destructor finishes; clearing it
    // here removes that registration first.
    ~FroggersAppCore() {
        if (context_ != nullptr) {
            context_->SetInputRoutedChangedCallback({});
        }
    }

    static synth::RuntimeConfig Config() {
        synth::RuntimeConfig config;
        config.appName = "Frogg3rs Synth";
        // The runtime's own first sidebar page is called "Audio", and so is
        // this instrument's first parameter page, so the two buttons read as
        // the same thing on screen and are not. The page selects the output
        // device AND the input device, so it is named for both rather than
        // for the input alone. Set for every host: the page is called Audio
        // in the standalone as much as in the browser.
        config.audioPageTitle = "Audio I/O";
        // Above 48 kHz the engine runs at a reduced rate so its work stops
        // growing with the device rate (R24 to R26 in
        // openspec/changes/loop-page/proposal.md).
        config.reduceEngineRateAbove48k = true;
        // One input channel is requested. That alone never means an input is
        // actually available to the operator: requesting any nonzero count
        // also opens a platform-default input device at launch, before any
        // device selection is made -- on this machine, the built-in
        // microphone, unasked (Runtime.hpp's `initialiseWithDefaultDevices`
        // call). The external-audio modulation sources
        // (`kModSlotExternalAudio`/`kModSlotExternalAudioEf`,
        // FroggersModulation.hpp) never treat channel presence as consent:
        // `Init()` below subscribes their `connected` state to the host's
        // routed-input signal instead (`synth::AppContext::InputRouted()`/
        // `SetInputRoutedChangedCallback()`), which reads true only while an
        // operator-selected input device is open and current, and stays
        // false for a platform-default device nobody chose.
        config.numAudioInputs = 1;
        config.numAudioOutputs = 2;
        config.preferredSampleRate = 48000.0;
        config.preferredBlockSize = 256;
        config.uiWidth = 900;
        // This literal is just the window's INITIAL size, not a derived
        // cross-check. Sheaf's own layout engine resolves one declarative
        // grid's regions against whatever root extent it is given
        // (`FroggersPageLayout::RootBounds()`), so there is nothing for
        // this literal to be derived FROM.
        // 632 -> 712, +80px (4 encoder rows x
        // `synth_froggers::FroggersEncoderGridLayout::kLabelBandHeight`,
        // 20px each -- FroggersUiSurface.hpp), so the label band added below
        // each encoder ring has somewhere to live without shrinking the ring
        // or the window's other rows -- the operator's own ruling was "do
        // not shrink the encoder ring" / "space you should have ADDED below
        // each encoder". This is simply a plain, hand-picked initial window
        // size, matching `synth_froggers::FroggersPageLayout::kDefaultHeight`
        // (FroggersUiSurface.hpp) by hand, not derivation (that file's own
        // comment explains why no cross-check test exists for this pair --
        // such a test can pass even when both sides are already wrong).
        // `FroggersSurfaceTests.cpp`'s fit-guard tests assert the surface
        // actually fits its declared grid at this size (and at a smaller and
        // a larger one), which is a stronger guarantee than a cross-check
        // ever was -- the old test could never fail even when wrong.
        config.uiHeight = 712;
#if defined(__ANDROID__)
        // JUCE's software renderer on Android redraws the whole window on
        // every UI frame that changes anything, and at 30 Hz that starves the
        // audio callback (DSP pinned at 100%). OpenGL avoided it on the
        // emulator but hung a real phone's GPU, so Android ticks the UI
        // slower instead.
        config.uiFrameHz = 10;
#else
        config.uiFrameHz = 30;
#endif
        return config;
    }

    void Init(synth::AppContext* context) {
        if (context == nullptr || context->parameterManager == nullptr) {
            throw std::invalid_argument("FroggersApp requires a valid app context");
        }
        context_ = context;
        // Builds the six 16-slot parameter banks (Crispy@14/Crunchy@15 in
        // every bank), the shared BankSlot, and the mono ParameterGroup +
        // scenes. See FroggersParameters.hpp.
        // peakVisualizer_/combVisualizer_ are constructed by this class's own
        // constructor (see its comment), ahead of Init() always running --
        // passed in so FroggersParameterModel can attach them as the Filter
        // bank's Peak/Comb parameter underlays.
        parameters_.Init(*context->parameterManager, &peakVisualizer_, &combVisualizer_, &mainFilterVisualizer_);

        // Registers all 15 modulation sources -- see FroggersModulation.hpp
        // for the full list and ordering.
        modulation_.Init(parameters_.Group());

        // Drives the external-audio modulation sources' connected state from
        // the host's routed-input signal: true only while an
        // operator-selected input device is open and current (see
        // synth::AppContext::InputRouted()'s own doc comment), never from
        // channel presence alone. The callback runs on the message thread
        // (InputRoutingSignal::Publish's contract) and only ever queues the
        // new value -- ProcessFrame() below (audio thread, once per block)
        // is what actually applies it to the slate's metadata, because
        // Modulators::UpdateModValues() reads that same metadata every
        // sample on the audio thread and a direct write from here would
        // race it.
        context_->SetInputRoutedChangedCallback([this](bool routed) {
            pendingExternalAudioRouted_.store(routed ? 1 : 0, std::memory_order_release);
        });
        // Applied directly, not through the pending atomic above: nothing
        // else touches modulation_'s metadata until the audio thread starts
        // running, so the signal's current value can be read and applied
        // here, once, without racing anything.
        externalAudioRouted_ = context_->InputRouted();
        modulation_.SetExternalAudioConnected(ExternalSourcesConnected());

        // Applies the default patch once, on first start, now that slate
        // indices 6-8 (VCO audio sources) exist.
        ApplyFroggersDefaultPatch(parameters_);

        // The single active-bank authority plus its own drill-in level
        // tracker, constructed against bank 0 -- the same default active
        // selection FroggersParameterModel::Init() already made via
        // `slot_->SelectBank(banks_[0])`.
        drillIn_.emplace(parameters_.BankAt(activePageIx_));
    }

    // Sample-rate-dependent modulation-slate setup: detected and called
    // automatically by synth::Engine via the optional HasPrepareToPlay hook
    // (External/Sheaf/projects/synth/include/synth/AppConcepts.hpp) once the host negotiates a real sample rate.
    // Everything else in this class is sample-rate-independent at Init()
    // time.
    // The fallback used when the host hands this hook a non-positive sample
    // rate. See PrepareToPlay()'s own comment for why that is a real
    // possibility, not a hypothetical -- this is the ONE place that
    // possibility is handled.
    static constexpr double kFallbackSampleRateHz = 44100.0;
    static constexpr std::size_t kOversampledEngineFactor = synth::RateSeparatedParameters::kFactor;
#if defined(FROGGERS_BROWSER_HOST_RATE)
    static constexpr std::size_t kEngineFactor = 1;
#else
    static constexpr std::size_t kEngineFactor = kOversampledEngineFactor;
#endif
    double EngineSampleRate() const { return sampleRate_; }
    double MatrixSampleRate() const { return hostSampleRate_; }
    std::uint64_t EngineSamplesProcessed() const {
        if constexpr (kEngineFactor == 1) {
            return hostRateEngineSamples_;
        }
        return parameters_.RateProcessing().EngineSamples();
    }
    std::uint64_t MatrixFramesProcessed() const {
        if constexpr (kEngineFactor == 1) {
            return hostRateMatrixFrames_;
        }
        return parameters_.RateProcessing().MatrixFrames();
    }
    static constexpr std::size_t OutputLatencyHostSamples() {
        if constexpr (kEngineFactor == 1) {
            return 0;
        }
        return (synth::kFourToOneDecimatorTaps - 1 + 2 * kEngineFactor - 1) / (2 * kEngineFactor);
    }

    void PrepareToPlay(double sampleRate, int /*blockSize*/) {
        // `synth::Engine::Prepare()`
        // (External/Sheaf/projects/synth/include/synth/Engine.hpp) guards
        // `sampleRate > 0.0 && blockSize > 0` before its OWN two uses
        // (MasterClock::Prepare, the uiPublishInterval_ computation) but
        // forwards this hook's `sampleRate`/`blockSize` UNCONDITIONALLY --
        // Sheaf's own engine treats a non-positive rate as real enough to
        // guard twice, then hands the raw value to the app hook regardless.
        // The real host origin is `synth_runtime::Runtime<App>::
        // audioDeviceAboutToStart`
        // (External/Sheaf/projects/synth/runtime/Runtime.hpp): `double sampleRate =
        // device->getCurrentSampleRate();` straight into `engine_.Prepare(
        // sampleRate, blockSize)`, no validation of its own -- a live
        // `juce::AudioIODevice` query, not a compile-time constant. A
        // non-positive rate is therefore genuinely reachable here, so it is
        // validated ONCE, before any use (including ConfigureProcessingTiming
        // below, which used to read the raw parameter directly), rather than
        // re-guarded downstream. This makes every per-unit guard this same
        // condition used to need (dsp/EnvelopeFollowers.hpp,
        // dsp/VoiceEnvelope.hpp, dsp/Delay.hpp, dsp/Limiter.hpp,
        // FroggersModulationSlate::Prepare) unreachable; each of those was
        // deleted rather than left duplicating this check with its own
        // fallback (44100.0, 1.0f via std::max, and 48000.0 all disagreed).
        // 44100.0 is the value that survives: a standard audio rate, unlike
        // Limiter's old 1.0f (which would have collapsed attack/release to
        // near-instant, not "a limiter", had it ever actually fired).
        if (!(sampleRate > 0.0)) {
            sampleRate = kFallbackSampleRateHz;
        }
        hostSampleRate_ = static_cast<float>(sampleRate);
        modulation_.Prepare(sampleRate * kEngineFactor, kEngineFactor == kOversampledEngineFactor);
        inputConditioner_.Prepare(static_cast<float>(sampleRate));
        feedbackGuard_.Prepare(static_cast<float>(sampleRate));
        inputInterpolator_.Reset();
        if constexpr (kEngineFactor == kOversampledEngineFactor) {
            outputStage_.Reset();
        } else {
            hostRateEngineSamples_ = 0;
            hostRateMatrixFrames_ = 0;
        }

        // The audio-path DSP units below are a
        // SEPARATE set of instances from modulation_'s own private VCOs
        // (FroggersModulation.hpp's vco1_/vco2_/vco3_, which exist solely to
        // produce the six VCO-audio-rate modulation-source values and are
        // never summed to the output bus -- see that header's own scope
        // note). These need their own sample-rate-dependent setup.
        sampleRate_ = static_cast<float>(sampleRate * kEngineFactor);
        passLevelLimit_.Prepare(sampleRate_);
        audioAdsr_.init(sampleRate_);

        // The matrix and its UI/Fuego phases run once per host frame. Target
        // Computes keep Sheaf's default cadence (16 samples at 48 kHz, scaled
        // to the host rate): modulation is applied in every lite step, so a
        // Compute per frame only re-walks every parameter and depth. Measured
        // 2026-11-17: a block after Randomize All cost 3.10 ms at interval 1
        // against 2.25 ms at the default.
        const std::size_t targetComputeInterval = synth::ConvertSampleInterval(
            synth::kDefaultTargetComputeIntervalSamples, 48000.0, sampleRate);
        parameters_.Group().ConfigureProcessingTiming(synth::ParameterProcessingTiming{
            .processLiteAlpha =
                synth::ConvertOnePoleAlpha(synth::kDefaultProcessLiteAlpha, 48000.0, sampleRate),
            .targetComputeIntervalSamples = targetComputeInterval,
            .uiDisplayCenterAlpha =
                synth::ConvertOnePoleAlpha(synth::kDefaultUiDisplayCenterAlpha, 48000.0, sampleRate),
            .uiDisplaySpreadAlpha =
                synth::ConvertOnePoleAlpha(synth::kDefaultUiDisplaySpreadAlpha, 48000.0, sampleRate),
            .targetCenterAlpha = synth::ConvertOnePoleAlpha(synth::kDefaultTargetCenterAlpha,
                48000.0 / synth::kDefaultTargetComputeIntervalSamples,
                sampleRate / static_cast<double>(targetComputeInterval)),
        });
        if constexpr (kEngineFactor == kOversampledEngineFactor) {
            parameters_.ConfigureEngineRate();
        }
        // The ASR gate is not forced permanently on -- it is driven per-sample in
        // ProcessBlock() from the master clock's transport quarter-note
        // pulse (see TransportQuarterNotesAt()/the gate computation there).
        // audioAdsr_.init() above already leaves the gate low
        // (VcoAdsrState::init() sets m_gateHigh = false, Stage::Idle), which
        // is the correct starting state for "silent until the transport
        // runs."
        drive_.SetSampleRate(sampleRate_);  // Tone's coefficient is per sample.
        delay_.SetSampleRate(sampleRate_);  // Also (re)configures wetLimiterL/R's coeffs, see dsp/Delay.hpp.
        outputLimiter_.Configure(sampleRate_);  // The limiter's attack/release coefficients are sample-rate-dependent.
        // The loops run at the device rate, after the decimator (design.md,
        // "Signal path"), and so does the limiter after their sum.
        loops_.SetSampleRate(hostSampleRate_);
        // An instant attack: four full loops and the instrument can sum to
        // several times full scale, and a gain that lagged each peak by the
        // master's 1 ms would leave the last-guard clamp to hard-clip them.
        // Released at the shared rate, so it does not pump.
        loopSumLimiter_.Configure(hostSampleRate_, dsp::OutputLimiter::kDefaultThreshold, dsp::kSharedCeiling,
                                  kLoopLimiterAttackSeconds, dsp::kSharedReleaseSeconds);
        filterChain_.Configure(sampleRate_);  // The Filter page's own limiter's coeffs, same reason.
        reverb_.Configure(sampleRate_);  // Reverb's own wetLimiter coeffs, same reason.
        driveBlendPhase_.Configure(sampleRate_);  // This stage's own outputLimiter coeffs, same reason.

        // Root-cause fix (a robustness gap found while diagnosing "Play
        // produces no audio in the real Runtime"): `synth::Engine::Prepare()`
        // calls `MasterClock::Prepare()` UNCONDITIONALLY before this hook
        // runs (Engine.hpp's own Prepare(), which calls
        // `masterClock_.Prepare(sampleRate, blockSize)` first, then this
        // method) -- and `MasterClock::Prepare()` unconditionally resets
        // `transportState_` to `Stopped`
        // (External/Sheaf/projects/synth/src/MasterClock.cpp), with no
        // regard for whether the transport was already `Running`.
        // `synth::Engine::Prepare()` is not a one-time startup call: JUCE's
        // `synth_runtime::Runtime<App>::audioDeviceAboutToStart` (Runtime.hpp)
        // re-invokes it on EVERY audio-device renegotiation -- not just user
        // device switches (`ApplyAudioDeviceSelection`/
        // `ApplyAudioDeviceInputSelection`), but also spontaneous ones during
        // ordinary startup (verified against a real session's own log,
        // ~/Library/Sheaf/synth/sheaf-patch/logs/: three separate "Audio
        // prepared" lines fired before any user interaction at all, one of
        // them renegotiating the block size from 256 to 512 frames). Each
        // one silently re-closes the transport-gated ASR with no visual
        // indication and no automatic recovery -- a user who pressed Play
        // and then hit (or caused, e.g. by switching output devices while
        // troubleshooting) any such renegotiation gets permanent silence
        // with no way to know Play needs pressing again. Verified
        // reproducible headlessly: `synth::Engine::Prepare()` called a
        // second time after a `MessageIn::Start` mid-session drops
        // `TransportState()` back to `Stopped` and output back to silence,
        // exactly matching the reported symptom.
        //
        // Fix: track the surface's last explicit Play/Stop request
        // independently of `MasterClock::TransportState()` (which this same
        // Prepare() call may have just clobbered), and re-push the SAME
        // `MessageIn::Start` the Play button itself pushes
        // (`FroggersUiSurface::HandleAction`, via the sanctioned
        // message-thread-producer/audio-thread-consumer `uiBus`) so the very
        // next `ProcessBlock` (audio thread, which always drains `uiBus`
        // before touching the clock plan) restores `Running` before another
        // sample is produced. `PrepareToPlay()` runs on the thread that
        // called `Engine::Prepare()` -- the message thread for every runtime
        // device-renegotiation path -- so pushing onto `uiBus` here is the
        // same safe, already-relied-upon cross-thread path `FroggersUiSurface`
        // uses, not a new one.
        if (desiredTransportRunning_.load(std::memory_order_acquire) && context_ != nullptr &&
            context_->uiBus != nullptr) {
            const std::uint64_t timestamp = context_->now ? context_->now() : 0;
            context_->uiBus->Push(synth::MessageIn::Start(timestamp));
        }
    }

    // Records the surface's last explicit Play/Stop request so
    // PrepareToPlay() can re-assert it across a `MasterClock::Prepare()`
    // reset triggered by an audio-device renegotiation (see
    // PrepareToPlay()'s own comment). Called from
    // `FroggersUiSurface::HandleAction` alongside its existing `uiBus` push
    // -- this does not change Play/Stop's own behavior, it only lets a LATER
    // renegotiation event recover it.
    void SetDesiredTransportRunning(bool running) {
        desiredTransportRunning_.store(running, std::memory_order_release);
    }

    // The Freeze transport button's
    // latch -- toggled by FroggersUiSurface::HandleAction's kFreeze branch
    // (UI/message thread) and read every sample inside RouteAudioSample()
    // (audio thread, below) to set DelayParams::dfrzLatched before it
    // reaches dsp::StereoDelay::Process(). Same release/acquire pairing as
    // SetDesiredTransportRunning()/its own read just above -- a direct
    // UI-thread-write, audio-thread-read flag, not the separate "pending
    // request -> published display value" two-hop some of the atomics below
    // use.
    void SetFreezeLatched(bool latched) {
        freezeLatched_.store(latched, std::memory_order_release);
    }
    bool FreezeLatched() const { return freezeLatched_.load(std::memory_order_acquire); }

    // Swing, in percent of a quarter note (kFroggersSwingMin to
    // kFroggersSwingMax): how late the second beat of each pair sounds.
    // Written by the surface, read once per block by ProcessBlock().
    void SetSwingPercent(float percent) {
        swingPercent_.store(std::clamp(percent, kFroggersSwingMin, kFroggersSwingMax), std::memory_order_release);
    }
    float SwingPercent() const { return swingPercent_.load(std::memory_order_acquire); }

    // The ONE gate every stop-edge
    // teardown site reads -- ForceReleaseAll(), the six `stoppedKnob`
    // overrides (all through ONE lambda instance, RouteAudioSample() below),
    // and both the immediate and deferred `ForEachStatefulUnit(Reset)`
    // clears (ProcessBlock() below) -- instead of each re-deriving its own
    // `!running`/`!FreezeLatched()` check. `running` is the
    // transport's ACTUAL state at the call site: pass the freshly computed
    // local where the edge-detect block below has one (it reads this BEFORE
    // updating `wasTransportRunning_`, so the member would still be stale),
    // or `wasTransportRunning_` itself everywhere later in the same sample,
    // where it is already current (see that member's own comment).
    //
    // Stopped-and-unlatched is the only condition the teardown runs under;
    // while FreezeLatched() is true the instrument holds its sounding state
    // instead of tearing down. This is the operator's deliberate route to
    // the sustained-drive drone the Freeze button exists to reproduce -- the
    // effect only ever existed with the transport stopped, so suppressing the teardown here
    // is what makes it reachable again, not a bug being reintroduced.
    bool TransportTeardownActive(bool running) const { return !running && !FreezeLatched(); }

    // Arms/stops a bounded mono capture of
    // what the operator hears. UI-thread call. Refuses while the transport
    // is stopped -- v1 precedent for the wording
    // (b9a8199^:desktop/Source/MainComponent.cpp:201, reference only, not
    // ported): exactly "Press Play before recording." via
    // RecordRefusalReason() below.
    // Allocation happens here, on the UI thread, never on the audio thread
    // -- `capacityFramesOverride` lets tests bound the buffer far below the
    // real kMaxRecordSeconds*sampleRate_ cap (~345 MB at 30 minutes/48kHz);
    // production callers pass the default (0). The buffer is only
    // reallocated when it does not exist yet or the requested capacity
    // changed; a re-arm at the same capacity reuses it. Zeroing is spread
    // over parts (kCapturePrepareFramesPerPart's own comment): this call
    // does the one part that covers the buffer's start, so the audio thread
    // never first-touches an unprepared page at the very beginning of a
    // take, and MessageThreadTick() (below) prepares the rest across later
    // ticks, well ahead of the audio thread's real-time write position.
    bool ArmRecording(std::size_t capacityFramesOverride = 0) {
        if (!FroggersTransportIsRunning(context_)) {
            recordRefusalReason_ = kRecordRefusalReason;
            return false;
        }
        // A take is exported only after an arm, so the worker thread is
        // started here, lazily, the first time this ever succeeds -- an app
        // with no Record (the plugin) never starts one. A no-op on every
        // later call.
        exportEncoder_.EnsureStarted();
        // Disarm first, with sequential consistency, before touching
        // recordBuffer_ below -- see recordWriterInBlock_'s own comment for
        // why both this store and the wait's load must be seq_cst. Then wait
        // for a block that might already have read the old armed state to
        // finish: recordWriterInBlock_ brackets ProcessBlock()'s whole
        // per-sample loop, so once this read sees it false, that block is
        // done touching recordBuffer_ (or never armed at all this call) and
        // replacing it below is safe. At most one block long (5.3 ms at 256
        // frames/48 kHz); never spins while no block is running, since
        // recordWriterInBlock_ starts false and only ProcessBlock() sets it
        // true.
        recordArmed_.store(false, std::memory_order_seq_cst);
        while (recordWriterInBlock_.load(std::memory_order_seq_cst)) {
        }
        // A Record press that beats the engine's own per-tick
        // TakePendingFileExport() poll (see that method's own comment) would
        // otherwise have this call's reallocation below wipe out a
        // truncated capture that was never exported -- flush it first so a
        // fresh take never wipes an unsaved one.
        QueueTruncatedExportIfPending();
        const std::size_t capacityFrames = capacityFramesOverride != 0
            ? capacityFramesOverride
            : static_cast<std::size_t>(kMaxRecordSeconds * hostSampleRate_);
        if (recordBuffer_ == nullptr || capacityFrames != recordCapacityFrames_) {
            // Uninitialized storage, not zero-filled here: make_unique_for_overwrite
            // leaves the pages untouched, so first touch is this call's own
            // PrepareNextCaptureBufferPart() below and MessageThreadTick()'s
            // later ones, spread over parts instead of one zeroing pass
            // across the whole capacity at allocation.
            recordBuffer_ = std::make_unique_for_overwrite<float[]>(capacityFrames);
            recordCapacityFrames_ = capacityFrames;
            recordPreparedFrames_ = 0;
        }
        PrepareNextCaptureBufferPart();
        recordFrames_.store(0, std::memory_order_release);
        recordTruncated_.store(false, std::memory_order_release);
        recordRefusalReason_ = nullptr;
        captureExported_ = false;
        recordArmed_.store(true, std::memory_order_release);
        return true;
    }
    // Reason the LAST ArmRecording() call was refused, or nullptr if it
    // succeeded (or has never been called).
    const char* RecordRefusalReason() const { return recordRefusalReason_; }

    // UI-thread call to end a capture -- clears the armed flag only.
    // Captured data stays readable afterward via RecordedAudio()/
    // RecordedFrameCount() below (v1 precedent for the truncation wording,
    // reference only: "Recording stopped at the 30-minute limit.",
    // b9a8199^:desktop/Source/MainComponent.cpp:219).
    // seq_cst, not release: QueueRecordingExport()'s own comment (below)
    // argues that only seq_cst on both sides of both flags closes the
    // window where the audio thread's block still reads armed=true after
    // this store -- a release store here would let that read be reordered
    // ahead of it (store-buffering), the exact outcome recordWriterInBlock_'s
    // comment rules out.
    void StopRecording() { recordArmed_.store(false, std::memory_order_seq_cst); }

    // Read-back for the capture (UI thread). Safe to call while still armed
    // (reads whatever has been written so far).
    std::span<const float> RecordedAudio() const {
        return std::span<const float>(recordBuffer_.get(), RecordedFrameCount());
    }
    std::uint64_t RecordedFrameCount() const { return recordFrames_.load(std::memory_order_acquire); }
    bool RecordingTruncated() const { return recordTruncated_.load(std::memory_order_acquire); }
    float RecordSampleRate() const { return hostSampleRate_; }

    // Whether a capture is currently armed -- the
    // surface's transport-row Record glyph and HandleAction both need this
    // (BuildRecordDrawCommands' colour swap, and the toggle branch's
    // arm-vs-stop decision), same one-line-acquire-load shape as
    // FreezeLatched() above.
    bool RecordArmed() const { return recordArmed_.load(std::memory_order_acquire); }

    // Queues the just-stopped recording as a file export -- called by the
    // SURFACE (FroggersUiSurface::HandleAction) once it decides a stop
    // counted as "finished with data," never internally by StopRecording()
    // itself. UI-thread call: moves the captured samples (not a copy) into a
    // job for exportEncoder_'s worker thread, which encodes them to WAV off
    // this thread and names the file from today's local date; the finished
    // export reaches the host's engine through TakePendingFileExport() below
    // once the worker is done, to hand to whatever it installed through
    // Engine::SetFileExportHandler -- this class only names and encodes the
    // file; the host decides how (and whether) to save it.
    void QueueRecordingExport() {
        // Same handshake ArmRecording() uses before touching recordBuffer_/
        // recordCapacityFrames_ (see recordWriterInBlock_'s own comment for
        // the ordering argument): recordArmed_ is already false by every
        // caller's own guard (QueueTruncatedExportIfPending's
        // !RecordArmed(), or the surface's Stop, which calls
        // StopRecording() first), but the audio thread may still be
        // finishing the block that saw the old armed state, and this call
        // moves recordBuffer_ out from under it.
        while (recordWriterInBlock_.load(std::memory_order_seq_cst)) {
        }

        const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        char dateBuffer[16] = {};
        std::strftime(dateBuffer, sizeof(dateBuffer), "%Y-%m-%d", std::localtime(&now));

        FroggersExportEncoder::Job job;
        job.storage = std::move(recordBuffer_);
        job.capacity = recordCapacityFrames_;
        job.frameCount = RecordedFrameCount();
        job.sampleRate = RecordSampleRate();
        job.fileName = std::string(dateBuffer) + ".wav";
        job.note = RecordingTruncated() ? "stopped at the 30-minute limit" : "";
        // recordBuffer_ is now null; the audio thread's bound check reads
        // recordCapacityFrames_ before ever indexing it, so zeroing the
        // capacity here (recordArmed_ already false) keeps that check safe
        // even for a block already past the wait above with a stale read.
        recordCapacityFrames_ = 0;
        recordPreparedFrames_ = 0;
        exportEncoder_.Enqueue(std::move(job));
        captureExported_ = true;
    }
    // Satisfies synth::HasFileExports -- the engine calls this once per
    // message-thread tick and hands whatever comes back to the handler the
    // host installed. Flushes a truncated capture first (see
    // QueueTruncatedExportIfPending()'s own comment): the audio thread
    // disarms on its own the instant it hits the cap, so no Stop/Record
    // press ever follows to queue that capture's export -- this poll is the
    // only place left that can pick it up. Returns at most one finished
    // export per call, in the order QueueRecordingExport() queued them; a
    // take still encoding returns nullopt until a later tick's poll finds
    // it done.
    std::optional<synth::FileExport> TakePendingFileExport() {
        QueueTruncatedExportIfPending();
        std::optional<FroggersExportEncoder::FinishedExport> finished = exportEncoder_.TakeFinished();
        if (!finished.has_value()) {
            return std::nullopt;
        }
        // The storage returns to recordBuffer_ only when nothing has armed
        // a newer take into it already; otherwise it is simply freed here
        // (finished->storage going out of scope). Its prepared count is set
        // to its own capacity, so a re-arm at the same capacity reuses it
        // with no further PrepareNextCaptureBufferPart() work -- a take
        // stopped so early that its buffer had not finished preparing when
        // it was queued (PrepareNextCaptureBufferPart() does not run while
        // a buffer is away encoding, since recordCapacityFrames_ reads 0
        // then) is treated as prepared anyway; only a reused buffer's
        // still-unprepared tail, in that narrow case, can still first-touch
        // on the audio thread the way the unfixed code always did.
        if (recordBuffer_ == nullptr) {
            recordCapacityFrames_ = finished->capacity;
            recordBuffer_ = std::move(finished->storage);
            recordPreparedFrames_ = recordCapacityFrames_;
        }
        return std::move(finished->fileExport);
    }

    // Satisfies synth::HasMessageThreadTick -- the engine calls this once
    // per message-thread tick, after the file exports above are drained
    // (Engine::MessageThreadTick's own comment). Prepares the next part of
    // the capture buffer (PrepareNextCaptureBufferPart() below) so a long
    // take's zeroing never lands on the UI thread in one block.
    void MessageThreadTick() {
        // Leading is switched off while the tempo comes from outside: MIDI
        // clock received, or a DAW's tempo in the plugin, which engages the
        // same receive-clock setting (FroggersPluginProcessor.cpp).
        externalTempo_.store(FroggersExternallyClocked(context_), std::memory_order_relaxed);
        PrepareNextCaptureBufferPart();
        PrepareLoopMemoryPart();
    }

    // LooP's storage (about 40 MB) is allocated and touched on the message
    // thread in parts, starting the first time it is asked for, so a player
    // who never opens LooP never pays for it. A take is refused until it is
    // ready. The engine never runs above synth::kEngineRateCeilingHz, so
    // that rate sizes it once for every device rate.
    void RequestLoopMemory() { loopMemoryRequested_.store(true, std::memory_order_release); }
    bool LoopMemoryReady() const { return loops_.Ready(); }
    // Samples on the loop path the last-guard clamp had to change (tests).
    std::uint64_t LoopClampedSamples() const { return loopClampedSamples_.load(std::memory_order_relaxed); }
    // What the loops read from their knobs this block (tests).
    std::array<dsp::LoopKnobs, dsp::kLoopColumns> LoopKnobsNow() { return ReadLoopKnobs(); }
    // The bent clock's offset from the master clock, in quarter notes.
    double BentClockOffset() const { return bentClock_.Offset(); }
    const dsp::LoopBank& Loops() const { return loops_; }
    static const char* RecordRefusalText() { return kRecordRefusalReason; }
    // The tempo leading loops set, for the BPM readout; 0 while none leads.
    float LoopTempoBpm() const { return loopTempoShown_.load(std::memory_order_relaxed); }
    // Surface: true once after a refused take, so it shows the notice.
    bool TakeLoopRefusal() { return loopTakeRefused_.exchange(false, std::memory_order_acq_rel); }

    // How many takes exportEncoder_'s worker has actually encoded --
    // test-only, same "TestXxx() convention read-only, measurement not
    // control" as TestDelay()/TestReverb() above, so a case can wait for a
    // real encode to have run rather than racing the worker thread.
    std::uint64_t TestExportEncoderCount() const { return exportEncoder_.EncodedCount(); }

    // Audio-thread publication, once per block from ProcessBlock()'s
    // existing end-of-block section below -- lets the surface (message
    // thread) read the current modulation drill-in level
    // (FroggersModulationDrillIn::Level(), audio-thread-owned via drillIn_)
    // for its "Modulation Level N" header without touching drillIn_ directly
    // from the wrong thread.
    std::size_t DrillLevel() const { return drillLevelDisplay_.load(std::memory_order_acquire); }

    // Audio-thread publication: true when ANY Randomize All/Page command
    // applied this block left `FroggersRandomizeResult.partial` true (the
    // OR of every such command in the block, not just the last) -- i.e.
    // `EnsureModulationDepth` hit `!group_.CanAllocate()`
    // (Sheaf, External/Sheaf/projects/synth/src/ParameterModulation.cpp)
    // and stopped that operation short of drawing its full chosen set.
    // Published from ProcessFrame() alongside the ComputeAllParameters()
    // reseed below -- makes a silent partial randomize observable to tests,
    // without inventing any new UI element the operator did not ask for.
    // Any operator-visible logging must read this atomic from the UI
    // thread -- ProcessFrame() itself never logs (fprintf on the audio
    // thread can allocate/lock/block, which is a dropout risk).
    bool LastRandomizePartial() const { return lastRandomizePartial_.load(std::memory_order_acquire); }

    // Sheaf's optional revert hook (AppConcepts.hpp's HasRestoreStartupState),
    // invoked right after a patch revert has rebuilt every parameter from its
    // REGISTERED default.
    //
    // That rebuild is correct for everything registration can express, and
    // registration cannot express a modulation depth. This app's startup state
    // is not only registered defaults: ApplyFroggersDefaultPatch materializes
    // the Audio bank's cross-VCO pitch detents as real modulation depths
    // (FroggersModulation.hpp's ApplyAudioBankOverlay), and a revert zeroes
    // every depth and then reclaims the neutral ones, so those six parameters
    // stop existing and the three oscillators land in unison.
    //
    // Re-applies the SAME function a fresh launch runs, not a snapshot of what
    // it produced, so launch, Reset All and New cannot drift apart -- the one
    // definition each of them reaches is ApplyFroggersDefaultPatch.
    //
    // Reseeds afterwards for the reason the reset drain below documents: a
    // patch write leaves the computed values walking toward it over several
    // blocks, and depth children are never reached by the per-sample path at
    // all.
    void RestoreStartupState() {
        ApplyFroggersDefaultPatch(parameters_);
        if (context_ != nullptr && context_->parameterManager != nullptr) {
            context_->parameterManager->ComputeAllParameters();
        }
    }

    // Detected via AppConcepts.hpp's HasAppCommands concept; synth::Engine's
    // DrainMessageBus hands every MessageIn::AppCommand here, on the audio
    // thread, in the order it was pushed, before ProcessFrame() runs (see
    // AppConcepts.hpp's own comment on the hook). Switches over
    // FroggersCommand with no default: the surface only ever emits the eight
    // values that enum declares, and an app-defined command number Sheaf
    // never interprets has no other producer. context_->parameterManager and
    // drillIn_ are read unguarded -- Init() above already refuses a null
    // context or manager, and constructs drillIn_ before returning, so both
    // are valid for the rest of this instance's life.
    void ApplyAppCommand(std::size_t command, float value) {
        switch (static_cast<FroggersCommand>(command)) {
        case FroggersCommand::kPageSelect: {
            const std::size_t bankIx = static_cast<std::size_t>(value);
            if (bankIx < kFroggersPageCount) {
                SelectPage(bankIx);
            }
            break;
        }
        case FroggersCommand::kPagePrevious:
            // The carousel arrows resolve their target from THIS thread's
            // own activePageIx_, never a published page a message-thread
            // dispatch would see stale inside a tick -- two presses here
            // each resolve their own target and both land (SUR-03). Gated
            // on the drill level the same way the parameter grid's own
            // header decides whether to show the arrows at all: a synthetic
            // press while drilled in is a no-op, not a silent exit from the
            // drill.
            if (drillIn_->Level() == 0) {
                // On the LooP page this press is V: takes hear the instrument
                // alone (R39). Controller mappings are unchanged.
                if (loopPageActive_) {
                    loops_.SetTakesHearLoops(false);
                } else {
                    SelectPage(FroggersBankAtDisplayPosition((FroggersDisplayPosition(activePageIx_) + kFroggersPageCount - 1) % kFroggersPageCount));
                }
            }
            break;
        case FroggersCommand::kPageNext:
            if (drillIn_->Level() == 0) {
                // On the LooP page this press is +: takes also hear the other
                // loops (R39).
                if (loopPageActive_) {
                    loops_.SetTakesHearLoops(true);
                } else {
                    SelectPage(FroggersBankAtDisplayPosition((FroggersDisplayPosition(activePageIx_) + 1) % kFroggersPageCount));
                }
            }
            break;
        case FroggersCommand::kEncoderPress: {
            const std::size_t encoderId = static_cast<std::size_t>(value);
            // On the LooP page at the top level, a press on the Loop row
            // records instead of opening modulation (froggers-loop-page,
            // "Pressing a Loop knob records"). One interception covers the
            // screen and every controller.
            if (loopPageActive_ && drillIn_->Level() == 0 && encoderId < dsp::kLoopColumns) {
                PressLoop(encoderId);
            } else if (encoderId < kFroggersSlotsPerBank) {
                drillIn_->PressEncoder(static_cast<synth::PhysicalEncoderId>(encoderId));
            }
            break;
        }
        case FroggersCommand::kRandomizeAll:
        case FroggersCommand::kRandomizePage: {
            const bool partial = static_cast<FroggersCommand>(command) == FroggersCommand::kRandomizeAll
                ? RandomizeAll(*context_->parameterManager, *drillIn_, parameters_, modulation_).partial
                : RandomizePage(*context_->parameterManager, *drillIn_, &parameters_.LoopBank()).partial;
            randomizePartialThisBlock_ = randomizePartialThisBlock_ || partial;
            randomizeRanThisBlock_ = true;
            recomputeNeeded_ = true;
            break;
        }
        case FroggersCommand::kResetAll:
            ResetAll(*context_->parameterManager, *drillIn_, parameters_);
            recomputeNeeded_ = true;
            break;
        case FroggersCommand::kResetPage:
            ResetPage(*context_->parameterManager, *drillIn_, parameters_);
            recomputeNeeded_ = true;
            break;
        case FroggersCommand::kLoopPage:
            SelectLoopPage();
            break;
        }
    }

    // Detected via AppConcepts.hpp's
    // HasProcessFrame concept; synth::Engine invokes this once per block,
    // after message drains (which already ran every command above, in bus
    // order) and before ProcessBlock() (AppConcepts.hpp's own comment on the
    // hook's placement).
    void ProcessFrame() {
        // Applies the most recent routed-input transition queued by Init()'s
        // callback (message thread), if any -- at most once per block, never
        // per sample, and always before ProcessBlock() reads it below.
        // The routed signal and the mode (SetExternalInputMode, message
        // thread) are applied together: the two sources are connected only
        // while an input is routed AND the mode is Mod (D6).
        const int routedRequest = pendingExternalAudioRouted_.exchange(-1, std::memory_order_acq_rel);
        const int modeRequest = pendingExternalInputMode_.exchange(-1, std::memory_order_acq_rel);
        if (routedRequest >= 0 || modeRequest >= 0) {
            if (routedRequest >= 0) externalAudioRouted_ = routedRequest != 0;
            if (modeRequest >= 0) externalInputMode_ = static_cast<ExternalInputMode>(modeRequest);
            const bool connected = ExternalSourcesConnected();
            const bool changed = connected != modulation_.ExternalAudioConnected();
            modulation_.SetExternalAudioConnected(connected);
            if (changed) {
                drillIn_->Refresh();
            }
        }

        // One release-and-recompute per block, however many of the commands
        // above asked for it (ApplyAppCommand() sets recomputeNeeded_ rather
        // than calling this pair itself, so two presses in the same block
        // still cost one pass, not two).
        //
        // A randomize redraws every value from a clean slate, and the
        // sources the new roll did not pick are left neutral -- but their
        // depth parameters stay materialized, and every live depth costs a
        // recursive Compute() descent at control rate from then on. Without
        // this, unused routes accumulate across presses, and per-block
        // traversal cost rises with the retained depth count. Reset
        // leaves a depth it clears in the same near-default, zero-route
        // state `Parameter::RevertAllToDefault`/`detail::
        // ZeroExistingModulationDepths` (FroggersModulation.hpp) put it in,
        // which is exactly what `CanRecycleLocal` below requires, so Reset
        // All and Reset Page need this same release and share this call.
        //
        // `CollectNeutralLocalParameters` keeps anything the current roll
        // still uses: `Parameter::CanRecycleLocal` requires a local id, zero
        // view pins, zero active routes, no non-null children, and
        // near-default state on both scene endpoints.
        //
        // The ordering here is load-bearing: this runs BEFORE the parameter
        // recompute below, so a depth a command just rolled holds its new
        // value only in `sceneCenters_`. It survives because
        // `HasNonZeroState`/`HasNonDefaultState` scan `sceneCenters_`
        // directly. Moving this after the recompute would also be safe;
        // removing that scan would silently discard freshly rolled depths.
        //
        // `ComputeAllParameters()` (public, External/Sheaf/projects/synth/include/synth/ParameterModulation.hpp)
        // is a full, non-lock-free graph traversal that `ParameterManager`
        // requires to run on the audio thread. It reseeds every parameter including depth
        // children -- ComputeAtDepth's recursionDepth_>0 branch takes the
        // instant snap-and-seed path, not the smoothed one -- which is why a
        // reset landing on a later block than a randomize does not leave the
        // instrument audibly running on the outgoing patch: the per-sample
        // path never walks a depth child toward its target the way it walks
        // a top-level parameter, so only this call ever reseeds them.
        if (recomputeNeeded_) {
            context_->parameterManager->CollectNeutralLocalParameters();
            context_->parameterManager->ComputeAllParameters();
            recomputeNeeded_ = false;
        }
        if (randomizeRanThisBlock_) {
            // Surfaces a partial randomize -- observable to tests via
            // LastRandomizePartial(). Not a per-parameter/per-press signal
            // (the randomize helper can be called dozens of times per
            // operation); one publish per block covering every Randomize
            // All/Page command that ran in it. No log is emitted here --
            // ProcessFrame() runs on the audio thread, and any
            // operator-visible logging must instead read this atomic from
            // the UI thread.
            lastRandomizePartial_.store(randomizePartialThisBlock_, std::memory_order_release);
            randomizeRanThisBlock_ = false;
            randomizePartialThisBlock_ = false;
        }
    }

    // Drives the per-sample parameter-model (scene-blend, fuego), then steps
    // the DSP behind the 15 modulation sources every sample (this class's
    // modulation_ member) BEFORE parameters_.ProcessSample() so its
    // group_->UpdateModValues() call reads freshly-updated values through
    // the pointers registered in FroggersModulationSlate::Init. Routes the
    // now-resolved (post-fuego, post-modulation) parameter values into the
    // real DSP chain and sums it to the stereo output bus.
    void ProcessBlock(synth::AudioBlock& block) {
        // External audio (slots 13/14) connectedness is never derived from
        // `block.inputs` itself: whether a channel is present in the block
        // is a different question from whether the operator actually routed
        // something in, and this method never conflates the two. The
        // sources' `connected` state is driven entirely from the host's
        // routed-input signal (see Init()'s and ProcessFrame()'s own
        // comments, above). `block.inputs` IS read below, once per sample,
        // purely as the SIGNAL those sources step from while connected --
        // reached only through `AudioInputView` (channel 0, this app's own
        // `numAudioInputs == 1`), never as a second connectedness check.
        // `InputView()` is cheap (a plain struct built from already-clamped
        // fields, no per-call work) but still hoisted out of the per-sample
        // loop below, same as `hasOutputs` just under it, since both are
        // loop-invariant for the whole block.
        const synth::AudioInputView externalAudioInputView = block.InputView();

        // Source #6's tempo-following recompute
        // happens ONCE PER BLOCK, not per sample, from the block's clock-plan rate (independent of transport
        // running/stopped -- a rate, not a position). A null clock plan
        // falls back to a safe default inside PrepareBlockClock() itself.
        std::optional<double> quarterNotesPerSample;
        if (block.clockPlan != nullptr) {
            quarterNotesPerSample = block.clockPlan->QuarterNotesPerSample();
        }
        // A beat in device frames, for closing a take on it. With no clock
        // plan, 120 BPM; a take cannot start then anyway.
        const double samplesPerBeat = quarterNotesPerSample && *quarterNotesPerSample > 0.0
            ? 1.0 / *quarterNotesPerSample
            : 0.5 * hostSampleRate_;
        lastQuarterNotesPerHostSample_ = quarterNotesPerSample;
        const bool loopsActive = loops_.AnyAudio();
        if (!loopsActive) loops_.SkipFrames(block.numFrames);
        auto loopKnobs = loopsActive ? ReadLoopKnobs() : std::array<dsp::LoopKnobs, dsp::kLoopColumns>{};
        ShowParkedSpeedKnobs();
        // The BPM slider's tempo (or the outside tempo), which loops that
        // lead bend away from (design.md, "The bent clock").
        const double hostQuarterNotesPerSample = quarterNotesPerSample.value_or(0.0);
        const double baseBpm = hostQuarterNotesPerSample > 0.0
            ? hostQuarterNotesPerSample * 60.0 * static_cast<double>(hostSampleRate_)
            : synth::MasterClock::kDefaultTempoBpm;
        const bool externalTempoNow = externalTempo_.load(std::memory_order_relaxed);
        if (quarterNotesPerSample) *quarterNotesPerSample /= kEngineFactor;
        // Random S&H 6 takes the tempo at the block's start; times 1.0,
        // exactly, while no loop has led.
        std::optional<double> blockClockRate = quarterNotesPerSample;
        if (blockClockRate) *blockClockRate *= lastBendRatio_;
        modulation_.PrepareBlockClock(blockClockRate);

        const float swing = SwingPercent() / 100.0f;

        // `block.outputs` is `AudioBlock`'s own field
        // (External/Sheaf/projects/synth/include/synth/AppContext.hpp)
        // -- set once for the whole callback, never reassigned inside this
        // function -- so re-testing it every frame below was re-evaluating a
        // loop-invariant up to 48,000x/second. Hoisted here, once per block.
        const bool hasOutputs = block.outputs != nullptr;

        // Brackets this whole per-sample loop (cleared again just after it,
        // below) so ArmRecording() never resizes recordBuffer_ while this
        // call might still be writing into it or reading its size -- see
        // recordWriterInBlock_'s own comment for the ordering argument.
        recordWriterInBlock_.store(true, std::memory_order_seq_cst);
        // Read once per block, not once per sample, and held for the whole
        // block -- same reasoning and same std::memory_order_seq_cst as the
        // store just above; see recordWriterInBlock_'s own comment.
        const bool recordArmedThisBlock = recordArmed_.load(std::memory_order_seq_cst);

        for (std::size_t frame = 0; frame < block.numFrames; ++frame) {
            const std::uint64_t absoluteOutputSample = block.startSample + frame;

            // The ASR gate follows
            // the master clock's transport quarter-note pulse -- see
            // TransportQuarterNotesAt()'s own comment for the citation chain
            // (apps/miniapp/MiniAppCore.hpp's gate idiom, adapted to the
            // containment-safe Try accessor). Gated open for the first half
            // of every quarter note, closed for the second half; closed
            // outright whenever the transport isn't running or the block has
            // no clock plan. Swing moves where the second of each pair of
            // quarter notes falls (dsp/Swing.hpp).
            const std::optional<double> transportQuarterNotes =
                TransportQuarterNotesAt(block, absoluteOutputSample);
            // LooP: leading loops bend the clock the gate, the stepped
            // sources and Swing read. With no loop ever having led, the
            // offset is exactly 0 and the ratio exactly 1, so these reads are
            // bit-identical to the master clock's.
            if (loopsActive) loopKnobs = ReadLoopKnobs();
            const dsp::LoopBank::Lead lead = loopsActive && !externalTempoNow
                ? loops_.LeadTempo(loopKnobs, baseBpm)
                : dsp::LoopBank::Lead{baseBpm, false};
            const double bendRatio = lead.leading ? lead.bpm / baseBpm : 1.0;
            if (transportQuarterNotes.has_value()) {
                // While no loop has led since the transport started, the bent
                // clock is the master clock (spec, "The tempo can bend").
                if (!wasTransportRunning_) bentClock_.Reset();
                bentClock_.Advance(lead.leading, bendRatio, hostQuarterNotesPerSample);
            }
            lastBendRatio_ = bendRatio;
            loopTempo_ = lead.leading ? lead.bpm : 0.0;
            std::optional<double> bentQuarterNotes = transportQuarterNotes;
            if (bentQuarterNotes) *bentQuarterNotes += bentClock_.Offset();
            bool gateOpen = false;
            if (transportQuarterNotes.has_value()) {
                const double position = swingClock_.Position(*bentQuarterNotes, swing);
                const double phase = position - std::floor(position);
                gateOpen = phase >= 0.0 && phase < 0.5;
            } else {
                swingClock_.Reset();
            }
            // Measured in the built app: the drone "lasts only a few
            // seconds" if only the stop-edge teardown is suppressed -- that
            // alone is NOT sufficient to hold the drone, and this line is
            // why: the gate closes whenever the transport is not running, so engaging
            // Freeze -- which stops the transport (HandleAction's kFreeze
            // branch) -- let every voice release NATURALLY and reach Idle
            // within its release time, leaving only a decaying delay/reverb
            // tail. The teardown gate only ever skipped the FORCED release,
            // the stopped-state overrides and the buffer clear; it never
            // touched this.
            //
            // The accidental state this button reproduces was sustained by
            // voices that never reached Idle (curve~1 stuck envelopes)
            // CONTINUOUSLY exciting the chain -- that is what
            // made it a drone rather than a tail. A ramp bound elsewhere removed
            // that mechanism deliberately and permanently, so the latch has
            // to hold the voices open itself: while Freeze is engaged the
            // gate stays OPEN, voices sit at their sustain level, and the
            // chain keeps being fed for as long as the operator holds the
            // latch. Releasing the latch while the transport was stopped
            // when Freeze engaged drops the gate back to the transport's own
            // answer (false), so the voices release and the teardown
            // silences the instrument. Releasing it while the transport was
            // running when Freeze engaged instead restarts the transport
            // (FroggersUiSurface.hpp's kFreeze release branch pushes the
            // same MessageIn::Start the kPlay branch pushes), so the gate
            // stays open on the transport's own answer and the drone
            // continues as ordinary playback rather than silencing -- but
            // only once Start drains: `FreezeLatched()` is a direct
            // UI-thread-write, audio-thread-read flag (this method's
            // SetFreezeLatched() comment), so it clears the very next
            // sample, while `Start` sits on the UI message bus until the
            // next per-block drain. A release landing mid-block reads
            // `!gateOpen && !FreezeLatched()` for the rest of that block,
            // which is `latchReleasedWhileStopped` below, and its teardown
            // force-releases every voice before Start ever drains; measured
            // in this file's own test rig (FroggersAudioRoutingTests.cpp):
            // holding a latched drone at peak 0.944715, then clearing the
            // latch with Start still unpushed, the very next block's peak
            // fell to 0.799286 before recovering to 0.923068 once Start
            // drained and the gate reopened.
            audioAdsr_.setGate(gateOpen || FreezeLatched());

            // Stop-transport reset (see wasTransportRunning_'s own comment):
            // `transportQuarterNotes.has_value()` above is already exactly
            // "transport running AND this sample is contained in a committed
            // plan" (TransportQuarterNotesAt()'s own comment), so the
            // running->stopped edge is read off that same already-computed
            // value rather than a second clock query. This runs on the
            // audio thread, inside the same per-sample loop that owns
            // delay_/reverb_ (RouteAudioSample(), below, is the one and only
            // caller of both), so there is no data race with the UI thread's
            // kStop handler (FroggersUiSurface.hpp's HandleAction), which
            // only pushes a MessageIn::Stop and never touches DSP state
            // directly. Resets every
            // unit ForEachStatefulUnit() enumerates (all 14 -- see that
            // method's own comment), not just delay_/reverb_. The comment
            // this replaces claimed "VCOs/filters/drive do not [self-
            // sustain]" as the reason to skip them; a direct measurement
            // found that claim false for the
            // comb (a recirculating delay line, 6.7s T60 at its longest
            // delay) and driveBlendPhase_ (a recursive allpass) -- both are
            // upstream of delay_/reverb_ and both have Reset(). The tag each
            // unit carries is ignored here on purpose: Stop is a hard
            // silence request, not a fault-recovery decision, so every unit
            // gets the same unconditional Reset() regardless of its
            // Recovery tier.
            const bool transportRunningNow = transportQuarterNotes.has_value();
            // DIAGNOSTIC: open the logging window on the Stop edge. The app
            // is the only place the bug reproduces -- two separate
            // measurements both found Stop working in the harness, and the
            // swept-knob one refuted the parametric hypothesis live -- so the remaining
            // question is which of these two the real failure is, and that can
            // only be read from a real session:
            //   pending stays true / AllIdle stays false -> the flush NEVER
            //     FIRES, and the bug is in the gate, not in what gets reset;
            //   flush fires (pending false) but peak stays up -> something
            //     REGENERATES after a full 14-unit reset with no input, and
            //     the only ungated energy source left is modulation.
            if (stopDiagEnabled_ && wasTransportRunning_ && !transportRunningNow) {
                stopDiagBlocks_ = kStopDiagBlocks;
            }
            // Releasing the Freeze
            // latch while the transport is already stopped is a SECOND
            // "stop edge" -- symmetric to the running->stopped edge just
            // below, keyed on the latch's own transition instead of the
            // transport's, and following the SAME idiom
            // (`wasTransportRunning_`'s edge check just below, and its own
            // comment) rather than inventing a new one. Read before
            // `wasFreezeLatched_` is updated at the bottom of this same
            // per-sample iteration, so this holds THIS sample's latch
            // state, not the previous one's.
            const bool freezeLatchedNow = FreezeLatched();
            const bool latchReleasedWhileStopped =
                wasFreezeLatched_ && !freezeLatchedNow && !transportRunningNow;
            // The stop-edge
            // teardown action itself, shared by BOTH edges capable of
            // firing it below (the running->stopped edge, and the latch-
            // released-while-stopped edge) so the two can never drift apart
            // in what "teardown" means. One lambda instance per sample,
            // cheap (no heap capture; `this` only).
            // Resets every stateful unit and clears the pending-clear flag --
            // the one clear this policy owes, shared by both the
            // already-idle-at-the-stop-edge site and the deferred-clear site
            // below so the two can never drift apart in what "clear" means.
            const auto clearDelayReverb = [this]() {
                // Pass processes the input whether or not the transport runs,
                // so a stop leaves its delay and reverb tails alone (Q3, R16).
                if (!PassActive()) {
                    ForEachStatefulUnit([](auto& unit, auto) { unit.Reset(); });
                }
                delayReverbClearPending_ = false;
            };
            const auto runStopTeardown = [this, &clearDelayReverb]() {
                // Forces
                // every non-idle voice into Release right at the edge,
                // BEFORE the AllIdle() check below reads its post-edge
                // state. `setGate(gateOpen)` above already ran for this
                // sample and, on play-time gate-close, only marks
                // m_releasePending -- it does NOT itself move a voice out
                // of Attack/Decay/Hold, so without this call a voice mid-
                // Attack/Decay at the stop instant would sit there through
                // the Grace minimum-hold and/or stage completion (up to
                // ~9s at kMaxAttack/Decay/GraceSeconds each) before ever
                // reaching Release, let alone Idle -- exactly the
                // "Stop doesn't stop" symptom this app used to have.
                // ForceReleaseAll() (VoiceEnvelope.hpp) is
                // idempotent on an already-idle voice (leaves it Idle), so
                // this is safe to call unconditionally on every edge here,
                // including the "gate already closed, every voice already
                // released naturally" case the comment below describes --
                // in that case every voice is already Idle and this is a
                // no-op, so `audioAdsr_.AllIdle()` just below still reads
                // true exactly as before this call existed. In the more
                // common case (a voice non-idle at the edge), this call
                // moves it to Release, so AllIdle() below correctly reads
                // false and the deferred-clear branch (delayReverbClearPending_
                // = true) arms -- a forced-Release voice is NOT idle at the
                // edge, so it still needs its (now ~50ms, kStopFadeReleaseKnob
                // below) release tail to finish before delay_/reverb_ can be
                // cleared; that ordering is unchanged.
                audioAdsr_.ForceReleaseAll();
                // Revised from an old "clear every block
                // while releasing" policy: a releasing voice is still
                // musically live and still feeding delay_/reverb_
                // (RouteAudioSample(), below, runs every sample regardless
                // of transport) -- it is supposed to keep ringing through
                // them wet, exactly as it would if the transport were still
                // running. So this edge does NOT clear unconditionally.
                // `audioAdsr_.setGate(gateOpen)` above already ran for this
                // sample, so AllIdle() here already reflects the post-edge
                // stage: false if that gate transition just occurred on a
                // live voice (setGate(false) no longer
                // forces Stage::Release synchronously -- it marks
                // m_releasePending and stepVoice() resolves it, see
                // VoiceEnvelope.hpp's own comments -- but a voice that was
                // Attack/Decay/Hold the sample before this edge is still
                // Attack/Decay/Hold immediately after it, i.e. still not
                // Idle, so this branch's "not Idle" conclusion holds
                // regardless of which mechanism moves it toward Release),
                // true only if the gate was already closed *before* this
                // edge (e.g. the transport stopped during the closed half of
                // the ASR gate cycle) and every voice had already finished
                // its Release
                // naturally.
                if (audioAdsr_.AllIdle()) {
                    // Nothing is left to inject further energy into
                    // delay_/reverb_ (or anything upstream of them) -- gate
                    // closed, every voice Idle -- so one clear right here is
                    // permanent. This is the "already idle at the stop edge"
                    // case: with no future Release to wait for, the
                    // pending-clear-on-AllIdle logic below would never get a
                    // false->true transition to fire on, so the clear has to
                    // happen here instead.
                    clearDelayReverb();
                } else {
                    // Still releasing: defer. Arms the sample-accurate watch
                    // below for the one clear this policy owes, fired the
                    // instant AllIdle() first turns true while still
                    // stopped.
                    delayReverbClearPending_ = true;
                }
            };
            if (wasTransportRunning_ && !transportRunningNow) {
                if (TransportTeardownActive(transportRunningNow)) {
                    runStopTeardown();
                }
                // Else -- FreezeLatched() is true, so NONE of
                // runStopTeardown() above runs. The instrument holds its
                // sounding state instead of tearing down; see
                // TransportTeardownActive()'s own comment for why this is
                // the deliberate exception, not a regression.
            } else if (latchReleasedWhileStopped) {
                // The latch's own release, while already stopped, is
                // the escape hatch out of the drone the edge above just
                // held open -- run the exact same teardown that edge would
                // have run had the latch not suppressed it. (No
                // TransportTeardownActive() call needed here: this branch's
                // own condition already implies !transportRunningNow &&
                // !FreezeLatched(), i.e. the gate is true by construction.)
                runStopTeardown();
            } else if (delayReverbClearPending_) {
                if (transportRunningNow) {
                    // Transport resumed mid-release: this is now a
                    // legitimately playing delay/reverb, not a stale
                    // release tail -- cancel instead of wiping it.
                    delayReverbClearPending_ = false;
                } else if (audioAdsr_.AllIdle() && TransportTeardownActive(transportRunningNow)) {
                    // This is the deferred-clear site -- the easy miss this
                    // gate exists to cover. AllIdle() alone used to be
                    // sufficient here. It no longer is -- if the latch got
                    // engaged during this release-tail window (armed while
                    // unlatched, then latched before AllIdle() turned true),
                    // this must NOT clear; the instrument keeps holding
                    // until the latch itself releases (the branch above).
                    // The moment every voice reaches Idle while still
                    // stopped AND unlatched: the release can no longer
                    // inject anything into delay_/reverb_ (or anything
                    // upstream of them), so this single clear is permanent.
                    // Checked per-sample (cheap: AllIdle() is just three
                    // stage comparisons) so the expensive part (every
                    // unit's own Reset(), O(its own state size) each) still
                    // runs exactly once for the whole release, not once per
                    // block for up to VoiceEnvelope.hpp's `kMaxReleaseSeconds`
                    // (2.5s) the way the old policy did.
                    clearDelayReverb();
                }
            }
            wasTransportRunning_ = transportRunningNow;
            wasFreezeLatched_ = freezeLatchedNow;

            // Pass (D2-D4): the input is conditioned once per host frame and,
            // on the oversampled build, interpolated to the engine rate; each
            // engine frame below reads its own phase. Filter state restarts
            // whenever Pass turns on, so no stale input is heard.
            const bool passActive = PassActive();
            if (passActive != wasPassActive_) {
                inputConditioner_.Reset();
                inputInterpolator_.Reset();
                feedbackGuard_.Reset();
                passLevelLimit_.Reset();
                wasPassActive_ = passActive;
            }
            float conditionedInput = 0.0f;
            if (passActive) {
                const float rawInput = externalAudioInputView.SampleOrSilence(0, frame);
                conditionedInput = feedbackGuard_.Process(rawInput) * inputConditioner_.Process(rawInput);
            }
            if constexpr (kEngineFactor == kOversampledEngineFactor) {
                if (passActive) inputInterpolator_.Push(conditionedInput);
            }

            const auto renderEngineFrame = [&, this](std::uint64_t internalSample) {
                const std::size_t phase = internalSample % kEngineFactor;
                if constexpr (kEngineFactor == kOversampledEngineFactor) {
                    passInputSample_ = passActive ? inputInterpolator_.Phase(phase) : 0.0f;
                } else {
                    passInputSample_ = conditionedInput;
                }
                const auto vcoDrive = [this](std::size_t voice) {
                    return FroggersModulationSlate::VcoDrive{
                        RoutedKnob(FroggersBankId::Audio, AudioSlot(voice, VcoSlotRole::Pitch)),
                        RoutedKnob(FroggersBankId::Audio, AudioSlot(voice, VcoSlotRole::Shape)),
                        RoutedKnob(FroggersBankId::Audio, AudioSlot(voice, VcoSlotRole::PhaseMod))};
                };
                if (transportRunningNow) {
                    auto position = bentQuarterNotes;
                    if (position && quarterNotesPerSample) *position += phase * *quarterNotesPerSample * bendRatio;
                    if (position) position = swingClock_.Position(*position, swing);
                    modulation_.Step(vcoDrive(0), vcoDrive(1), vcoDrive(2), position,
                        externalAudioInputView.SampleOrSilence(0, frame));
                }
                if constexpr (kEngineFactor == kOversampledEngineFactor) {
                    parameters_.ProcessEngineSample(absoluteOutputSample, phase, transportRunningNow);
                } else {
                    parameters_.ProcessSample(absoluteOutputSample);
                    ++hostRateMatrixFrames_;
                }
                const auto audio = RouteAudioSample();
                return std::array<float, 2>{audio.l, audio.r};
            };
            std::array<float, 2> output;
            if constexpr (kEngineFactor == kOversampledEngineFactor) {
                output = outputStage_.ProcessHostFrame(absoluteOutputSample, renderEngineFrame);
            } else {
                output = renderEngineFrame(absoluteOutputSample);
            }
            // Reconstruction can overshoot even bounded engine samples.
            // Enforce the device's full-scale bound after the final filter.
            const dsp::StereoSample instrument{
                std::clamp(GuardOutputSample(output[0]), -1.0f, 1.0f),
                std::clamp(GuardOutputSample(output[1]), -1.0f, 1.0f)};
            // LooP: a take records the instrument alone (the tap is before
            // the sum, so a loop never records another loop), then the sum
            // goes through its own limiter and the same full-scale bound.
            // With every loop empty this is skipped and the output is
            // bit-identical to the instrument's.
            dsp::StereoSample sample = instrument;
            if (loopsActive) {
                const dsp::StereoSample loopSum =
                    loops_.Process(instrument, loopKnobs, samplesPerBeat / bendRatio, transportRunningNow, freezeLatchedNow,
                                   lead.bpm);
                // No make-up gain here: the instrument already has its own,
                // and this limiter's ceiling is full scale.
                const dsp::StereoSample limited =
                    loopSumLimiter_.Process(dsp::StereoSample{instrument.l + loopSum.l, instrument.r + loopSum.r});
                // The limiter is what keeps the sum in bounds; the clamp below
                // is only a last guard, and this counts any sample it changes.
                if (std::fabs(limited.l) > 1.0f || std::fabs(limited.r) > 1.0f)
                    loopClampedSamples_.fetch_add(1, std::memory_order_relaxed);
                sample = {std::clamp(GuardOutputSample(limited.l), -1.0f, 1.0f),
                          std::clamp(GuardOutputSample(limited.r), -1.0f, 1.0f)};
            }

            // DIAGNOSTIC (2026-08-07), OFF unless FROGG3RS_STOP_DIAG is set
            // in the environment -- see stopDiagBlocks_'s own comment. Tracks
            // this block's output peak only while the diagnostic window is
            // open, so a normal run pays one already-loaded bool test.
            if (stopDiagBlocks_ > 0) {
                stopDiagPeak_ = std::max(stopDiagPeak_,
                                         std::max(std::fabs(sample.l), std::fabs(sample.r)));
            }

            // Capture hook -- post-limiter, and still a mono buffer. The chain
            // is stereo now, so what is recorded is the same fold a mono
            // device gets rather than one channel of a pair, which would
            // silently drop half the signal from every recording.
            if (recordArmedThisBlock && transportRunningNow) {
                const std::uint64_t recordedSoFar = recordFrames_.load(std::memory_order_acquire);
                if (recordedSoFar < recordCapacityFrames_) {
                    recordBuffer_[recordedSoFar] = 0.5f * (sample.l + sample.r);
                    recordFrames_.store(recordedSoFar + 1, std::memory_order_release);
                } else {
                    recordTruncated_.store(true, std::memory_order_release);
                    recordArmed_.store(false, std::memory_order_release);
                }
            }

            if (hasOutputs) {
                // Unlike `block.outputs`
                // above, an individual `block.outputs[channelIx]` is NOT
                // provably non-null by contract. `AudioBlock::outputs` is
                // `float* const*` -- "Channel counts are the device's actual
                // counts" (External/Sheaf/projects/synth/include/synth/AppContext.hpp) says nothing about every
                // slot in that count being populated, and Sheaf's own two
                // reference apps that consume this exact contract both guard
                // the identical way: `External/Sheaf/projects/synth/apps/braid-4/Braid4Core.hpp`
                // checks `block.outputs[0]`/`[1]`/`[channel] != nullptr`
                // individually even after already checking `block.outputs ==
                // nullptr`, and `External/Sheaf/projects/synth/apps/miniapp/MiniAppCore.hpp` does
                // `if (out == nullptr) { continue; }` per channel in the same
                // shape as here. Two independent call sites in Sheaf's own
                // codebase treating per-channel null as real is affirmative
                // evidence, not just an unproven possibility -- so this check
                // is real and stays, unlike the outer one above.
                // One channel is a mono device, and folding is what it needs:
                // the sum, not the left channel, or half the signal goes
                // missing. Two or more channels alternate L/R, so a stereo
                // device gets the image and a surround one gets the pair
                // repeated across its pairs rather than silence past the
                // second channel.
                const float monoFold = block.numOutputChannels == 1
                                           ? 0.5f * (sample.l + sample.r)
                                           : 0.0f;
                for (int channelIx = 0; channelIx < block.numOutputChannels; ++channelIx) {
                    float* const channel = block.outputs[static_cast<std::size_t>(channelIx)];
                    if (channel != nullptr) {
                        channel[frame] = block.numOutputChannels == 1
                                             ? monoFold
                                             : (channelIx % 2 == 0 ? sample.l : sample.r);
                    }
                }
            }

            // Moves the scope ring-buffer cursor once
            // per sample -- Sheaf's ScopeWriter needs both Write() (called
            // per-sample inside RouteAudioSample(), above, on the POST-gate
            // values -- moved off
            // dsp::Vco::Process() itself, see that struct's own comment) and
            // AdvanceIndex() (index_ += amount, External/Sheaf/projects/synth/include/synth/DspScope.hpp).
            // Mirrors Braid 4's own placement: AdvanceIndex() runs at the
            // end of its per-sample work, after that sample's audio/matrix
            // outputs are computed and published but before the per-sample
            // function returns (External/Sheaf/projects/synth/apps/braid-4/Braid4Core.hpp, immediately preceding
            // RecordInternalIndex()+return). Here the equivalent slot is
            // the end of this per-frame loop's body, after this sample's
            // output has been computed and written.
            vcoScopeWriter_.AdvanceIndex();
        }

        // Matches the store just before the loop above -- this call's
        // audio-thread writes into recordBuffer_ (if any, this block) are
        // done, so a waiting ArmRecording() may proceed.
        recordWriterInBlock_.store(false, std::memory_order_seq_cst);

        // MIDI clock sent to other gear follows the bent beat through a
        // smoothed tempo, re-anchored to the bent position every block so it
        // never drifts from the app's beat; it is not swung (design.md, "The
        // bent clock"). While no loop has ever led this hands over exactly 0
        // and 1, which leave the output as it was.
        if (context_->masterClock != nullptr && block.numFrames > 0) {
            const double blockSeconds = static_cast<double>(block.numFrames) / static_cast<double>(hostSampleRate_);
            const double alpha = 1.0 - std::exp(-blockSeconds / kOutputTempoSmoothingSeconds);
            outputBendRatio_ += alpha * (lastBendRatio_ - outputBendRatio_);
            if (std::fabs(outputBendRatio_ - lastBendRatio_) < 1e-12) outputBendRatio_ = lastBendRatio_;
            context_->masterClock->SetOutputBend(bentClock_.Offset(), outputBendRatio_);
        }
        // The audio thread publishes the loops' tempo; the screen reads only this.
        loopTempoShown_.store(static_cast<float>(loopTempo_), std::memory_order_relaxed);

        // No once-per-block clearing step here anymore -- the single
        // clear this policy owes (fired either at the running->stopped edge
        // if voices were already Idle, or the instant AllIdle() first turns
        // true afterward) is now detected and performed sample-accurately
        // inside the per-sample loop above, at the same place the
        // running->stopped edge itself is detected. See that block's own
        // comment.

        // Tier 1/Tier 2 per-unit recovery: see
        // RecoverPoisonedUnitState()'s own header comment for the full
        // design/trace. Runs once per block, after the per-sample loop, over
        // every unit with a Reset() -- this IS the mechanism that
        // fixes "audio never comes back": before this call existed, nothing
        // anywhere in this file ever reset audioVcos_[0]/[1]/[2]/
        // driveBlendPhase_/drive_'s sub-units/filterChain_'s sub-units, so a
        // poisoned recursive state in any of them (e.g. a biquad whose y1/y2
        // went non-finite, or diverged to an extreme finite magnitude) would
        // keep feeding forward into every future sample forever, regardless
        // of what the operator changed the knobs to afterward -- only
        // SanitizeOutputSample's clamp/zero at the very end of the chain
        // masked the symptom, it never cleared the cause.
        RecoverPoisonedUnitState(block.numFrames);

        // DIAGNOSTIC: one line per block while the post-Stop window is
        // open. Once per BLOCK, never per sample, and entirely skipped unless
        // FROGG3RS_STOP_DIAG is set. It does write to stderr from the audio
        // thread, which is a real-time violation and exactly why it is
        // env-gated and not on by default -- it exists to catch a bug that has
        // never reproduced in the test harness.
        if (stopDiagBlocks_ > 0) {
            --stopDiagBlocks_;
            std::fprintf(stderr, "F3DIAG block=%d allIdle=%d clearPending=%d peak=%.9g\n",
                         kStopDiagBlocks - stopDiagBlocks_, audioAdsr_.AllIdle() ? 1 : 0,
                         delayReverbClearPending_ ? 1 : 0, static_cast<double>(stopDiagPeak_));
            stopDiagPeak_ = 0.0f;
        }

        // Publishes this block's UI-facing state, once per
        // block after the per-sample loop -- the same end-of-ProcessBlock
        // placement apps/braid-4's own ProcessBlock uses for its
        // scopeWriter_.Publish()/PopulateUIState()/PublishUiState() sequence
        // (External/Sheaf/projects/synth/apps/braid-4/Braid4Core.hpp).
        vcoScopeWriter_.Publish();
        audioVcos_[0].PopulateUIState(vco1ScopeUiState_);
        audioVcos_[1].PopulateUIState(vco2ScopeUiState_);
        audioVcos_[2].PopulateUIState(vco3ScopeUiState_);
        externalInputScopeUiState_.scopeColor.Store(synth::Color::White);
        externalInputScopeUiState_.scope.store(externalInputScopeHolder_.Writer());
        externalInputScopeUiState_.scopeChannel.store(externalInputScopeHolder_.FlatChan());
        externalInputScopeUiState_.connected.store(PassActive());
        filterChain_.mainFilter.PopulateUIState(mainFilterUiState_);
        filterChain_.PopulatePeakUiState(peakUiState_);
        filterChain_.comb.PopulateUIState(combUiState_);
        modulation_.PublishUiState();

        // Publish the current drill-in level for the surface's header --
        // same once-per-block cross-thread publish shape as DrillLevel()'s
        // own comment describes. Tempo, external-clock and transport-running
        // are not mirrored here: the surface and ArmRecording() both
        // read them from AppContext::clockDiagnostics/syncConfiguration, the
        // engine's own publication, instead.
        drillLevelDisplay_.store(drillIn_->Level(), std::memory_order_release);
    }

    // Test/inspection access to the VCO scope plumbing.
    synth::ui::Visualizer& VcoScopeVisualizer() { return vcoScopeVisualizer_; }
    const dsp::Vco::UIState& VcoScopeUiState(std::size_t vcoIx) const {
        switch (vcoIx) {
            case 0: return vco1ScopeUiState_;
            case 1: return vco2ScopeUiState_;
            default: return vco3ScopeUiState_;
        }
    }

    // Test/inspection access: the scope's external-input trace, connected only
    // while Pass is active.
    const dsp::Vco::UIState& ExternalInputScopeUiState() const { return externalInputScopeUiState_; }

    // Test/inspection access to the transfer-function visualizers.
    synth::ui::Visualizer& PeakVisualizer() { return peakVisualizer_; }
    synth::ui::Visualizer& CombVisualizer() { return combVisualizer_; }

    // Test/inspection access to the parameter/bank model (also used
    // to wire fuego/modulation/UI).
    FroggersParameterModel& Parameters() { return parameters_; }

    // Test/inspection access to the modulation slate.
    FroggersModulationSlate& Modulation() { return modulation_; }

    // Message thread: the host's external-input mode (the plugin's IN:
    // button; the Audio I/O page's row on the other hosts). Queued, applied
    // by the next ProcessFrame(), like the routed-input signal.
    void SetExternalInputMode(ExternalInputMode mode) {
        pendingExternalInputMode_.store(static_cast<int>(mode), std::memory_order_release);
    }
    // Audio thread: true while the routed input belongs in the audio chain.
    bool PassActive() const { return externalAudioRouted_ && externalInputMode_ == ExternalInputMode::Pass; }

private:
    bool ExternalSourcesConnected() const {
        return externalAudioRouted_ && externalInputMode_ == ExternalInputMode::Mod;
    }

public:

    // Test/inspection access to this class's own page/drill-in bookkeeping.
    std::size_t ActivePageIndex() const { return activePageIx_; }
    FroggersModulationDrillIn& ActiveDrillIn() { return *drillIn_; }

    // Test/inspection access to the per-unit recovery targets --
    // the exact dsp:: unit instances RecoverPoisonedUnitState() watches, so
    // tests can inject a poisoned (non-finite or over-ceiling) state
    // directly into ONE unit and observe (a) that unit's own recovery
    // firing through the real ProcessBlock()/RunBlocks() path and (b) every
    // OTHER unit's state staying untouched -- same "Test/inspection access"
    // convention as VcoScopeUiState()/PeakVisualizer() above.
    dsp::Vco& TestAudioVco(std::size_t ix) {
        switch (ix) {
            case 0: return audioVcos_[0];
            case 1: return audioVcos_[1];
            default: return audioVcos_[2];
        }
    }
    // Read-only voice-state
    // probe, same convention as TestDelay()/TestReverb() -- measurement, not control.
    const dsp::VcoAdsrState& TestAudioAdsr() const { return audioAdsr_; }
    dsp::Oversampler2x& TestDriveOversampler() { return drive_.oversampler; }
    // Same convention as the accessors above -- added because a
    // silent-chain measurement case needs to read the live `flip`/
    // `hashBits` SetFlip()/SetHash() actually resolved to (Drive.hpp's
    // truncating/rounding casts), not assume the SceneCenter knob argument
    // maps the way the caller expects. Read-only; does not change behaviour.
    dsp::DigitalReorganizer& TestDriveDigitalReorganizer() { return drive_.digitalReorganizer; }
    const dsp::OnePoleLowPass& TestDriveTone() const { return drive_.tone; }
    dsp::SampleRateReducer& TestSampleRateReducer(std::size_t ix) {
        return ix == 0 ? drive_.sampleRateReducer1 : drive_.sampleRateReducer2;
    }
    dsp::RecoverableSvf& TestFilterPeak() { return filterChain_.peakFilter; }
    dsp::RecoverableSvf& TestFilterMain() { return filterChain_.mainFilter; }
    dsp::FilterFxChain& TestFilterChain() { return filterChain_; }
#ifdef FROGGERS_DSP_CHECKS
    void TestObserveFilterSamples(std::function<void()> observer) { filterSampleObserver_ = std::move(observer); }
#endif
    dsp::Comb& TestFilterComb() { return filterChain_.comb; }
    // Test/inspection access to the MASTER output limiter, same
    // convention as the accessors above -- lets tests call Process()/
    // Reset() directly and read `envelope` without going through the full
    // RouteAudioSample chain, e.g. to prove the bit-identical-passthrough
    // acceptance test. `auto&` kept as-is after that change (`dsp::OutputLimiter` is
    // now a public type, so `dsp::OutputLimiter&` would spell fine too, but
    // every other TestXxx() accessor above already returns `dsp::Xxx&` by
    // deduction-free convention -- `auto&` here is simply consistent with
    // those, not a workaround for privacy anymore).
    auto& TestOutputLimiter() { return outputLimiter_; }

    // Test/inspection access
    // to `delay_`/`reverb_`, same convention as the accessors above --
    // added because the Stop-flush measurement harness needs to read their
    // internal state magnitude directly (their delay lines/tanks, not just
    // the finiteness `RecoverIfNonFinite` already checks) to tell "cleared
    // once and stayed clear" apart from "cleared once, then refilled by a
    // still-ringing upstream unit." Read-only; does not change either
    // unit's behaviour.
    dsp::StereoDelay& TestDelay() { return delay_; }
    dsp::Reverb& TestReverb() { return reverb_; }

    // Test/inspection
    // access to the resolved Freeze-KNOB (dsp::DelayParams::dfrz) and
    // Reverb Tank-drive knob values RouteAudioSample() (below) last used,
    // same "TestXxx() convention read-only, measurement not control" as
    // TestDelay()/TestReverb() above. Neither value has a home on delay_/
    // reverb_ themselves to read back after the fact: `delayParams` is
    // RouteAudioSample()-local (constructed fresh every sample, see the
    // dfrzLatched comment below), and Reverb::Process computes `tankDrive`
    // from its knob argument as a purely local (dsp/Reverb.hpp,
    // TankDriveFromKnob) -- unlike Filter's comb.combDrive and Delay's own
    // fbDrive, which are members already reachable via TestFilterComb()/
    // TestDelay() above. Comb drive and Feedback drive tests read those
    // directly instead of adding parallel accessors here.
    float TestLastDelayFreezeKnobEffective() const { return lastDelayFreezeKnobEffective_; }
    float TestLastReverbTankDriveKnobEffective() const { return lastReverbTankDriveKnobEffective_; }
    // Same rationale as TestLastReverbTankDriveKnobEffective()
    // immediately above -- Reverb::Process computes `gritKnob01`'s use
    // (DigitalReorganizer::Mangle) as a purely local, no member to read
    // back after the fact.
    float TestLastReverbGritKnobEffective() const { return lastReverbGritKnobEffective_; }
    // The wet/dry mix actually handed to Reverb::Process, after the ceiling
    // this file applies to the knob. Same rationale as the two accessors
    // above: the ceiling is applied inline in the Process() argument list,
    // so nothing reads it back afterwards. A test asserting the ceiling
    // against this reads what the DSP was really given, rather than
    // restating the constant it was computed from.
    float TestLastReverbWetMixEffective() const { return lastReverbWetMixEffective_; }

    // The mapped Delay wet mix actually handed to MapRowsToDelayParams, read
    // the same way and for the same reason as the Reverb one above: a test
    // that asserted the constant would restate the edit rather than check it.
    float TestLastDelayWetMixEffective() const { return lastDelayWetMixEffective_; }

    // Test/inspection access to the actual `DelayParams::dfrzLatched`
    // value RouteAudioSample() (below) last handed to `delay_.Process()` --
    // same "TestXxx() convention" as the accessors above. `delayParams`
    // itself is a RouteAudioSample()-local (constructed fresh every sample),
    // so there is no other route for a test to confirm the wire at that call
    // site actually ran, as opposed to merely re-reading FreezeLatched()'s
    // own atomic a second time.

    // Test/inspection access to the live synth::ParameterManager, same
    // convention as TestOutputLimiter() above. `context_` (below) is
    // private and there is no other public route to it; this is the
    // narrowest accessor that reaches ComputeAllParameters(), which
    // FroggersAudioRoutingTests.cpp's ApplyPatchNow() needs to make a
    // SceneCenter write converge exactly before the first RunBlocks()
    // (the convergence's own settling rule).
    synth::ParameterManager& TestParameterManager() { return *context_->parameterManager; }
    // Test-only, same convention: queues a routed-input transition the way
    // Init()'s routed-signal callback does, for rigs that wire no signal.
    void TestQueueExternalAudioRouted(bool routed) {
        pendingExternalAudioRouted_.store(routed ? 1 : 0, std::memory_order_release);
    }

private:
    synth::AppContext* context_ = nullptr;

    // The single clock-read call
    // site for this class. Returns the transport quarter-note position at
    // `absoluteOutputSample`, or nullopt when the transport isn't running or
    // the committed plan doesn't contain the sample. Null-checking
    // `block.clockPlan` (`External/Sheaf/projects/synth/include/synth/AppContext.hpp`) is necessary but not
    // sufficient for containment, so this calls the containment-safe
    // `TryTransportQuarterNotesAt` (`External/Sheaf/projects/synth/include/synth/MasterClock.hpp`) rather than the
    // precondition-carrying `TransportQuarterNotesAt` (same file, precondition
    // `Contains(...)`) -- the same shape
    // `External/Sheaf/projects/synth/apps/miniapp/MiniAppCore.hpp`'s own `MiniAppCore::ProcessBlock`
    // ADSR-gate idiom follows (guard, phase derivation, duty-cycle assignment),
    // substituting the Try accessor for miniapp's unchecked one. Factored
    // into its own method (rather than inlined at the gate's one call site in
    // ProcessBlock) so the master-clock-driven Marbles advance
    // can share this exact read instead of re-deriving the
    // null-check/guard/Try-call sequence a second time.
    static std::optional<double> TransportQuarterNotesAt(const synth::AudioBlock& block,
                                                          std::uint64_t absoluteOutputSample) {
        if (block.clockPlan == nullptr ||
            block.clockPlan->TransportState() != synth::ClockTransportState::Running) {
            return std::nullopt;
        }
        return block.clockPlan->TryTransportQuarterNotesAt(static_cast<double>(absoluteOutputSample));
    }

    float RoutedKnob(FroggersBankId bank, std::size_t ix) {
        return parameters_.PageParameter(bank, ix).CachedKnobValue(0);
    }

    // Stop-must-stop fix (operator bug report 2026-07-29: "the stop button
    // doesnt actually stop all audio in all circumstances"). Closing the
    // transport gate puts every voice into Stage::Release honouring the
    // PATCH's release knob -- up to kMaxReleaseSeconds. So Stop used to
    // begin a multi-second fade during which the voices kept re-exciting
    // the delay and reverb, and ProcessBlock's clear-at-AllIdle could not
    // fire until that fade finished. Lowering kMaxReleaseSeconds does not
    // fix this; even 5s reads as "Stop is broken".
    //
    // While the transport is STOPPED, substitute a fast release. The
    // operator's own release setting is untouched and applies normally the
    // moment the transport runs again -- this only overrides the knob on
    // the stop path. ~50ms is short enough to read as immediate and long
    // enough to avoid a click; an instantaneous cut would click.
    //
    // Derived from VcoAdsrState's own mapping rather than hardcoded, so it
    // stays a true 50ms if kMaxReleaseSeconds/kMinReleaseSeconds are ever
    // retuned again. mapRelease is now dsp::ExpMapCompute (deliberate
    // parity divergence, VoiceEnvelope.hpp), so this is that map's
    // inverse:
    //   mapRelease(k) = min * (max/min)^k
    //   k = ln(target/min) / ln(max/min)
    // `static const`, not `constexpr`: std::log is not a constant
    // expression on this toolchain, so the inversion is computed once on
    // this function's first call (function-local static init, no data
    // race -- audio processing is single-threaded) rather than every
    // sample, unlike the old linear inverse this replaces, which the
    // compiler folded to a literal at compile time.
    //
    // `wasTransportRunning_` is written earlier in this same per-sample
    // iteration (ProcessBlock's edge check, above this call), so it holds
    // THIS sample's transport state, not the previous one's.
    //
    // While the transport is
    // STOPPED, override effective knob values for the release knob
    // (releaseKnob, below -- already existed) PLUS the three drive
    // pre-gains (Delay slot 9 "Feedback drive", Reverb slot 10 "Tank
    // drive", Filter slot 7 "Comb drive" -- each maps through the SAME
    // ExpMapCompute(0.25,4,knob) idiom, unity at knob==0.5, see each
    // unit's own SetFeedbackDrive()/TankDriveFromKnob()/this file's
    // Filter-slot-7 comment for the citation) and Freeze (Delay slot
    // 5, dsp::DelayParams::dfrz, resolves to 0.0f) -- WITHOUT writing to
    // the parameter model, exactly as kStopFadeReleaseKnob's release
    // override above never writes the Release knob. Play resumes
    // bit-identical because the commanded value was never touched: the
    // instant `wasTransportRunning_` is true again, `stoppedKnob` below
    // just returns `knob(bank, slot)` unchanged.
    //
    // Reverb's Grit (slot 11) joins
    // the same list -- a third mechanism found by direct measurement.
    // With W1+W2 in place the pass-D 20-trial repro
    // still reproduced 20/20 -- measured cause: Grit's stage
    // (dsp::DigitalReorganizer::Mangle, dsp/Drive.hpp) sits
    // INSIDE the tank feedback path ahead of the loop's own
    // PadeSaturator::Saturate bound, and Mangle's 8-bit-bucket
    // quantize-then-XOR has UNBOUNDED local gain across a bucket
    // boundary, so at Hold-high (fb~=0.999) the ordinary sub-audible
    // release tail gets re-amplified every round trip into a
    // saturator-bounded but never-decaying limit cycle (control,
    // isolated dsp::Reverb: one 0.01 seed then exact zero for 6.25s --
    // locks at 0.306814 forever at the drawn Grit 0.8094; decays to
    // 1.98e-7 at Grit 0). Grit 0.0f is its own exact bit-identical
    // bypass by construction (Mangle(x,0,0) - Mangle(0,0,0) == x,
    // dsp/Reverb.hpp's `Reverb::Process`), so this override is silent by
    // construction too, same as the others.
    //
    // One shared lookup, not a sixth independent ternary --
    // `stoppedKnob(bank, slot, stoppedValue)` generalizes the
    // `wasTransportRunning_ ? knob(...) : override` shape the old
    // inlined `releaseKnob` used to hardcode to any (bank, slot,
    // override) triple, and `releaseKnob` itself is now defined in
    // terms of it below, so all SIX stopped-state overrides (release
    // x3 voices [already one call site via releaseKnob's own slot
    // argument], the three drive pre-gains, Freeze, Grit) render
    // through this ONE lambda instance.
    //
    // The condition below reads
    // TransportTeardownActive(wasTransportRunning_) -- the SAME gate
    // ForceReleaseAll() and both ForEachStatefulUnit(Reset) clears read
    // in ProcessBlock() above -- instead of the bare `wasTransportRunning_`
    // this used to test. `wasTransportRunning_` is current for THIS
    // sample already (ProcessBlock's edge-detect block updates it
    // before RouteAudioSample() runs, see that member's own comment),
    // so passing it through is exactly "is the transport actually
    // running", and the gate itself folds in "...or held open by the
    // latch": while FreezeLatched() is true and the transport is
    // stopped, these six overrides stay OFF (return the live knob, as
    // if still running) so the drone's above-unity drives and nonzero
    // Grit survive the stop instead of being forced to their
    // bypass/unity values.
    static constexpr float kStopUnityDriveKnob = 0.5f;  // ExpMapCompute(0.25,4,0.5) == 1.0 (unity) -- shared by all three drive pre-gains.
    static constexpr float kStopFreezeKnob = 0.0f;
    static constexpr float kStopGritKnob = 0.0f;  // Mangle(x,0,0) - Mangle(0,0,0) == x (dsp/Reverb.hpp's `Reverb::Process`) -- exact bit-identical bypass, same as Grit's own registered default.
    // The dry floor shared by Delay's and Reverb's wet/dry crossfades is
    // `dsp::kMinDryLevel` (dsp/Limiter.hpp) -- see that declaration for the
    // equal-power law it feeds and the guarantee it makes. It is applied
    // inside `dsp::StereoDelay::ToStereo`/`dsp::Reverb::Process`, AFTER
    // `WetAuthority()` has scaled the routed knob there, not here: this
    // class only routes the raw 0..1 knob down to those two calls (see
    // RouteDelayBank/RouteReverbBank below).

    float StoppedKnob(FroggersBankId bank, std::size_t slot, float stoppedValue) {
        return TransportTeardownActive(wasTransportRunning_) ? stoppedValue : RoutedKnob(bank, slot);
    }

    float ReleaseKnob(std::size_t slot) {
        constexpr float kStopFadeSeconds = 0.05f;
        static const float kStopFadeReleaseKnob =
            std::log(kStopFadeSeconds / dsp::VcoAdsrState::kMinReleaseSeconds) /
            std::log(dsp::VcoAdsrState::kMaxReleaseSeconds / dsp::VcoAdsrState::kMinReleaseSeconds);
        return StoppedKnob(FroggersBankId::Envelope, slot, kStopFadeReleaseKnob);
    }

    // -- Audio bank -> 3x dsp::Vco ---------------------------
    // Slots: VCO pitch 0-2, Shape (morph) 3-5, Phase mod 6-8 -- same
    // (paramIx, +3, +6) grouping ProcessBlock's own vcoDrive lambda uses
    // above for the modulation slate's separate VCO instances.
    //
    // Collapsed from three structurally identical statements
    // (audioVco1_/2_/3_, differing only by index 0,3,6 / 1,4,7 / 2,5,8)
    // into a loop over audioVcos_. Per-index order is preserved exactly
    // (i=0 is the old audioVco1_/slots 0,3,6; i=1 is audioVco2_/slots
    // 1,4,7; i=2 is audioVco3_/slots 2,5,8), and each dsp::Vco instance's
    // Process() call only ever reads its OWN persistent state
    // (carrierPhase/pmLfoPhase) plus this call's own arguments -- no
    // cross-VCO term exists (Vco.hpp's own header comment) -- so the
    // iteration order across i cannot change any instance's output.
    // Ring Mod occupies slots 9-11; PM runs at its fixed rate.
    std::array<float, 3> RouteAudioBank() {
        std::array<float, 3> vcoOut{};
        constexpr auto processVco = kEngineFactor == kOversampledEngineFactor
            ? &dsp::Vco::ProcessEngineSample : &dsp::Vco::Process;
        for (std::size_t i = 0; i < audioVcos_.size(); ++i) {
            vcoOut[i] = (audioVcos_[i].*processVco)(
                RoutedKnob(FroggersBankId::Audio, AudioSlot(i, VcoSlotRole::Pitch)),
                RoutedKnob(FroggersBankId::Audio, AudioSlot(i, VcoSlotRole::Shape)),
                RoutedKnob(FroggersBankId::Audio, AudioSlot(i, VcoSlotRole::PhaseMod)),
                RoutedKnob(FroggersBankId::Audio, AudioSlot(i, VcoSlotRole::RingMod)),
                sampleRate_);
        }
        return vcoOut;
    }

    // -- Envelope bank -> ASR + voice mix --------------------
    // Slots: Attack/Sustain/Release x VCO1-3, 0-8 in that order --
    // matches dsp::MixOscVoices's parameter order exactly.
    //
    // `gatedVoices` receives the POST-gate per-voice values via
    // MixOscVoices's out-parameter (VoiceEnvelope.hpp) -- written to the
    // scope just below instead of the pre-gate raw VCO output
    // Vco::Process() used to write (see that struct's own comment for
    // why). This is the single call site the out-parameter was added
    // for; do not re-apply `adsr.apply` anywhere else.
    float RouteEnvelopeBank(std::array<float, 3> vcoOut) {
        dsp::GatedVoices gatedVoices;
        // Envelope bank slots are interleaved ADSR, slot = 4*vco +
        // {0:Attack, 1:Decay, 2:Sustain, 3:Release} (FroggersParameters.hpp's
        // Envelope layout), plus slot 12 Curve and slot 13 Grace, shared
        // across all three voices. MixOscVoices now reads Decay (slots
        // 1/5/9), Curve (slot 12) and Grace (slot 13) too -- see
        // VoiceEnvelope.hpp's own comments for the ramp-shape and
        // deferred-release mechanisms these drive.
        // VCO balance (Audio slot 13, VBal) drives the mixed-average's crossfade
        // weights (dsp::ComputeVcoBalanceWeights); outGated's raw per-voice
        // values (scope tap below) are unaffected by balance.
        const float chainIn = dsp::MixOscVoices(
            audioAdsr_, vcoOut[0], vcoOut[1], vcoOut[2],
            RoutedKnob(FroggersBankId::Envelope, 0), RoutedKnob(FroggersBankId::Envelope, 1), RoutedKnob(FroggersBankId::Envelope, 2), ReleaseKnob(3),
            RoutedKnob(FroggersBankId::Envelope, 4), RoutedKnob(FroggersBankId::Envelope, 5), RoutedKnob(FroggersBankId::Envelope, 6), ReleaseKnob(7),
            RoutedKnob(FroggersBankId::Envelope, 8), RoutedKnob(FroggersBankId::Envelope, 9), RoutedKnob(FroggersBankId::Envelope, 10), ReleaseKnob(11),
            RoutedKnob(FroggersBankId::Envelope, 12), RoutedKnob(FroggersBankId::Envelope, 13),
            RoutedKnob(FroggersBankId::Audio, 13), RoutedKnob(FroggersBankId::Audio, 12), &gatedVoices);

        // Post-gate scope tap: writes the GATED values, not
        // the raw pre-gate VCO output -- so the scope stays flat until the
        // transport's ASR gate has actually opened at least one voice.
        vco1ScopeHolder_.Write(gatedVoices.v1);
        vco2ScopeHolder_.Write(gatedVoices.v2);
        vco3ScopeHolder_.Write(gatedVoices.v3);
        // The VCO envelope followers follow the same gated voices, one engine sample later.
        modulation_.SetVcoFollowerInput(gatedVoices.v1, gatedVoices.v2, gatedVoices.v3);

        return chainIn;
    }

    // -- Drive bank -> dsp::FrogBlock + DriveBlendPhase ------
    // src/core/FroggersEngine.hpp:290-297 order: Gain (SetGain) before Shape
    // (SetCoefs, which reads the just-set gain target -- Drive.hpp's own
    // comment), then SRR1/SRR2/XOR/BitDepth/Fuzz; Wet/Dry/Phase (slots 0, 8)
    // are the authored DriveBlendPhase stage, crossfading dry (chainIn)
    // against wet (FrogBlock's output).
    float RouteDriveBank(float chainIn) {
        drive_.polynomialDrive.SetGain(RoutedKnob(FroggersBankId::Drive, 1));
        drive_.polynomialDrive.SetCoefs(RoutedKnob(FroggersBankId::Drive, 2));
        drive_.sampleRateReducer1.SetFreq(
            dsp::ReducerFreqFromKnob(RoutedKnob(FroggersBankId::Drive, 3), sampleRate_));
        drive_.sampleRateReducer2.SetFreq(
            dsp::ReducerFreqFromKnob(RoutedKnob(FroggersBankId::Drive, 4), sampleRate_));
        drive_.digitalReorganizer.SetFlip(RoutedKnob(FroggersBankId::Drive, 5));
        drive_.digitalReorganizer.SetHash(RoutedKnob(FroggersBankId::Drive, 6));
        drive_.fuzz = RoutedKnob(FroggersBankId::Drive, 7);
        // -- Drive slots 9-13 -----
        drive_.oversampler.SetAntiAliasBrightness(RoutedKnob(FroggersBankId::Drive, 9));
        // Feedback (Drive slot 10) carries no ordering constraint against
        // SetCoefs: it wraps the folder leg inside FrogBlock::Process, not
        // the polynomial's own coefficients.
        drive_.SetFeedback(RoutedKnob(FroggersBankId::Drive, 10));
        drive_.SetFold(RoutedKnob(FroggersBankId::Drive, 11));
        drive_.SetTone(RoutedKnob(FroggersBankId::Drive, 12));
        drive_.SetSymmetry(RoutedKnob(FroggersBankId::Drive, 13));
        const float driveWet = drive_.Process(chainIn);
        // Wet/Dry carries no dry floor -- unlike Delay's and Reverb's wet
        // controls, this crossfade is allowed to reach fully wet (see
        // dsp::kMinDryLevel's own comment, dsp/Limiter.hpp, for why the
        // other two pages are floored and this one is not).
        const float driveOut = driveBlendPhase_.Process(
            chainIn, driveWet, RoutedKnob(FroggersBankId::Drive, 0), RoutedKnob(FroggersBankId::Drive, 8));
        return driveOut;
    }

    // Filter follows the actual VCO/envelope mix and Drive. The tracking
    // pitches and Balance values come from the same current sample caches
    // the oscillator mixer just consumed; no MIDI note or external test
    // signal supplies the key.
    float RouteFilterBank(float driveOut) {
        const std::array<float, 3> pitches{{
            RoutedKnob(FroggersBankId::Audio, AudioSlot(0, VcoSlotRole::Pitch)),
            RoutedKnob(FroggersBankId::Audio, AudioSlot(1, VcoSlotRole::Pitch)),
            RoutedKnob(FroggersBankId::Audio, AudioSlot(2, VcoSlotRole::Pitch))}};
        filterChain_.keyTracking.Update(pitches, RoutedKnob(FroggersBankId::Audio, 13),
            RoutedKnob(FroggersBankId::Audio, 12), sampleRate_);
        const auto knob = [this](std::size_t slot) { return RoutedKnob(FroggersBankId::Filter, slot); };
        const auto cutoffHz = [](float k) { return dsp::ExpMapCompute(20.0f, 20000.0f, k); };
        const auto resonance = [](float k) { return dsp::ExpMapCompute(0.5f, 5.5f, k); };
        filterChain_.mainInput.cutoff = filterChain_.keyTracking.Track(cutoffHz(knob(0)), 2.0f * knob(3) - 1.0f) / sampleRate_;
        filterChain_.mainInput.resonance = resonance(knob(1));
        filterChain_.mainInput.blend = 2.0f * knob(2) - 1.0f;
        filterChain_.mainMix = knob(4);
        filterChain_.pureDelay.SetDelaySeconds(std::min(dsp::ExpMapCompute(0.001f, 0.1f, knob(5)),
            static_cast<float>(dsp::PureDelay::kSize - 1) / sampleRate_), sampleRate_);
        const float tuneHz = filterChain_.keyTracking.Track(dsp::ExpMapCompute(100.0f, 10000.0f, knob(6)));
        filterChain_.comb.delaySamples = std::clamp(dsp::Comb::GetDelaySamples(tuneHz / sampleRate_),
            1.0f, static_cast<float>(dsp::Comb::kSize - 1));
        filterChain_.comb.SetFeedback(dsp::Comb::GetFeedback(knob(7)));
        const float lowPassHz = dsp::ExpMapCompute(std::min(4.0f * tuneHz, 20000.0f), 20000.0f, knob(8));
        filterChain_.comb.SetCutoffAlpha(1.0f - std::exp(-2.0f * static_cast<float>(M_PI) * lowPassHz / sampleRate_));
        filterChain_.comb.SetDrive(dsp::ExpMapCompute(0.25f, 4.0f,
            StoppedKnob(FroggersBankId::Filter, 9, kStopUnityDriveKnob)));
        filterChain_.peakInput.cutoff = cutoffHz(knob(10)) / sampleRate_;
        filterChain_.peakInput.resonance = resonance(knob(11));
        filterChain_.peakInput.blend = 0.0f;
        filterChain_.peakMorph = knob(12);
        filterChain_.peakMix = knob(13);
        const float output = filterChain_.Process(driveOut);
#ifdef FROGGERS_DSP_CHECKS
        if (filterSampleObserver_) filterSampleObserver_();
#endif
        return output;
    }

    // -- Delay bank -> dsp::StereoDelay ---------------------
    // Positioned exactly where the firmware engine's `m_simFxInsert` hook
    // sits: src/core/FroggersEngine.hpp:595-598, between the filter chain
    // (08b5fd3:src/core/FroggersEngine.hpp:824-839) and Reverb (src/core/FroggersEngine.hpp:599-618) -- confirmed by the retired
    // simulator's `WasmSimHost`, which wired this exact ported unit's
    // frozen counterpart (`DelayState::processInsert`) into that hook.
    // `processInsert`'s own shape is `delay.process(bumpIn, params)` then
    // `delay.toReverbMono(bumpIn, wet, params.dmix)`, reproduced
    // identically below.
    // The Freeze KNOB (Delay bank slot 5, dsp::DelayParams::dfrz) goes
    // through stoppedKnob too -- kStopFreezeKnob (0.0f) while stopped,
    // regardless of the commanded knob -- distinct from the Freeze
    // BUTTON's latch (dfrzLatched, set just below), which is off whenever
    // this override is on: TransportTeardownActive is false while the button
    // holds. lastDelayFreezeKnobEffective_ records the
    // resolved value for TestLastDelayFreezeKnobEffective() -- dfrz has
    // no other test-readable home since `delayParams` is local to this
    // function, freshly constructed every sample (this file's own
    // dfrzLatched comment, below).
    dsp::StereoSample RouteDelayBank(float filterOut) {
        const float delayFreezeKnobEffective = StoppedKnob(FroggersBankId::Delay, 5, kStopFreezeKnob);
        lastDelayFreezeKnobEffective_ = delayFreezeKnobEffective;
        // The routed knob, passed down unscaled: dsp::kMinDryLevel's dry
        // floor (dsp/Limiter.hpp, same constant the Reverb bank uses below)
        // is applied inside dsp::StereoDelay::ToStereo, to theta AFTER
        // WetAuthority() has scaled this value there -- not here, and not
        // by multiplying the knob. Delay needs a second protection Reverb
        // does not: its wet path is fed only through Send, which defaults
        // to zero, so ToStereo also scales the mix by what that path
        // actually holds. The dry floor bounds a fed path; the authority
        // handles an unfed one.
        const float delayWetMixEffective = RoutedKnob(FroggersBankId::Delay, 0);
        lastDelayWetMixEffective_ = delayWetMixEffective;
        dsp::DelayParams delayParams = dsp::MapRowsToDelayParams(
            RoutedKnob(FroggersBankId::Delay, 2), RoutedKnob(FroggersBankId::Delay, 1), RoutedKnob(FroggersBankId::Delay, 3),
            RoutedKnob(FroggersBankId::Delay, 4), delayFreezeKnobEffective, RoutedKnob(FroggersBankId::Delay, 6),
            delayWetMixEffective, RoutedKnob(FroggersBankId::Delay, 7), RoutedKnob(FroggersBankId::Delay, 8));
        // The Freeze BUTTON's override, applied where the
        // freeze mapping resolves the encoder's value -- MapRowsToDelayParams
        // just above sets `dfrz` from the clamped encoder alone and
        // never touches `dfrzLatched`, which dsp::StereoDelay::Process()
        // (dsp/Delay.hpp) already honours as a SINK but nothing
        // else ever sets as a SOURCE. Not folded into
        // MapRowsToDelayParams itself: dfrzLatched is not a row (this
        // file's own DelayParams::dfrzLatched comment).
        delayParams.dfrzLatched = FreezeLatched();
        // -- Delay slots 9-13 ---------------
        // stoppedKnob overrides Feedback drive to kStopUnityDriveKnob
        // while stopped, same idiom as the Filter comb drive above.
        delay_.SetFeedbackDrive(StoppedKnob(FroggersBankId::Delay, 9, kStopUnityDriveKnob));
        delay_.SetFeedbackTone(RoutedKnob(FroggersBankId::Delay, 10));
        delay_.SetHarmony(RoutedKnob(FroggersBankId::Delay, 11));
        delay_.SetPong(RoutedKnob(FroggersBankId::Delay, 12));
        delay_.SetCrush(RoutedKnob(FroggersBankId::Delay, 13));
        const dsp::DelayWetPair delayWet = delay_.Process(filterOut, delayParams);
        const dsp::StereoSample delayOut = delay_.ToStereo(filterOut, delayWet, delayParams.dmix);
        return delayOut;
    }

    // -- Reverb bank -> dsp::Reverb --------------------------
    // Last stage, matching the firmware's own reverb wet/dry blend around
    // `m_reverbWetL`/`m_reverbWetR` (src/core/FroggersEngine.hpp)
    // (folded into Reverb::Process's own return -- see that struct's
    // header comment).
    // The dry floor is dsp::kMinDryLevel (dsp/Limiter.hpp), shared with the
    // Delay bank; see its declaration for why the value is what it is.
    // Reverb's blend, and the floor's application to it, both live in
    // dsp/Reverb.hpp, folded into Process's own return -- this class passes
    // the routed knob straight through, unscaled.
    // stoppedKnob overrides Tank drive (slot 10) to
    // kStopUnityDriveKnob while stopped, same idiom as the Filter comb
    // drive and Delay feedback drive above. Reverb::Process computes
    // its own `tankDrive` from this knob as a LOCAL (dsp/Reverb.hpp,
    // TankDriveFromKnob), so there is no member to read back after the
    // fact -- lastReverbTankDriveKnobEffective_ records the resolved
    // knob value passed in here for TestLastReverbTankDriveKnobEffective().
    dsp::StereoSample RouteReverbBank(dsp::StereoSample delayOut) {
        const float reverbTankDriveKnobEffective = StoppedKnob(FroggersBankId::Reverb, 10, kStopUnityDriveKnob);
        lastReverbTankDriveKnobEffective_ = reverbTankDriveKnobEffective;
        // stoppedKnob overrides Grit (slot 11) to kStopGritKnob
        // (0.0f) while stopped, same idiom as the Tank drive override
        // immediately above -- see the comment above
        // kStopFadeReleaseKnob for why (measured: Grit is the
        // third mechanism keeping the tank sustained after Stop).
        // lastReverbGritKnobEffective_ records the resolved knob value for
        // TestLastReverbGritKnobEffective(), same convention as
        // lastReverbTankDriveKnobEffective_ immediately above (Reverb::
        // Process has no member to read gritKnob01's use back from either).
        const float reverbGritKnobEffective = StoppedKnob(FroggersBankId::Reverb, 11, kStopGritKnob);
        lastReverbGritKnobEffective_ = reverbGritKnobEffective;
        // Reverb slots 9-13 (Hold/Tank
        // drive/Grit/Tilt/Tuned) -- passed as Process()'s own trailing
        // arguments, mirroring how slot 8 (Mod) is already
        // wired here, rather than via separate Set*() calls (dsp::Reverb's
        // own established convention differs from dsp::StereoDelay's, which
        // does use separate setters -- see dsp/Reverb.hpp's own comment on
        // each of these).
        const float reverbWetMixEffective = RoutedKnob(FroggersBankId::Reverb, 0);
        lastReverbWetMixEffective_ = reverbWetMixEffective;
        // Reverb slot 8 ("Mod") is the collapsed Mod depth/Mod rate control
        // -- Mod rate no longer has a live knob of its own (dsp::Reverb::
        // Process's modRateKnob01 parameter is [[maybe_unused]] now; see its
        // own comment), so the fixed 0.5f default is passed explicitly here
        // rather than reading Reverb slot 9, which is Hold now.
        const dsp::StereoSample reverbOut = reverb_.Process(
            delayOut,
            reverbWetMixEffective,
            RoutedKnob(FroggersBankId::Reverb, 2), RoutedKnob(FroggersBankId::Reverb, 3),
            RoutedKnob(FroggersBankId::Reverb, 4), RoutedKnob(FroggersBankId::Reverb, 5), RoutedKnob(FroggersBankId::Reverb, 6),
            RoutedKnob(FroggersBankId::Reverb, 7), sampleRate_,
            RoutedKnob(FroggersBankId::Reverb, 8), RoutedKnob(FroggersBankId::Reverb, 9),
            /*modRateKnob01=*/0.5f, reverbTankDriveKnobEffective, reverbGritKnobEffective,
            RoutedKnob(FroggersBankId::Reverb, 12), RoutedKnob(FroggersBankId::Reverb, 13),
            /*sendKnob01=*/RoutedKnob(FroggersBankId::Reverb, 1));
        return reverbOut;
    }

    // The real audio path -- Audio/Envelope
    // banks -> 3x dsp::Vco + dsp::MixOscVoices ->
    // Drive bank -> dsp::FrogBlock + dsp::DriveBlendPhase ->
    // Filter bank -> dsp::FilterFxChain -> Delay bank ->
    // dsp::StereoDelay -> Reverb bank -> dsp::Reverb.
    //
    // Ordering proof (verified by reading the cited source, not assumed):
    // `Parameter::GetRaw()` (External/Sheaf's
    // External/Sheaf/projects/synth/src/ParameterModulation.cpp) sums the
    // scene-blended center with `Modulators::ApplyActive()` -- i.e.
    // modulation-depth routing is already baked in there. `Parameter::
    // ProcessLitePhase1()` writes `currentKnobValues_[v] =
    // GetRaw(v)`, and `ParameterGroup::ProcessSamplePhase1()` calls that for
    // every parameter -- so by the time `FroggersParameterModel::
    // ApplyFuegoSeam()` runs (between Phase1 and Phase2, FroggersParameters.
    // hpp), `Parameter::CachedKnobValue()` already reflects modulation, and
    // ApplyFuegoSeam() then overwrites it with the fuegoized value via
    // `ReplaceCachedKnobValue()`. `ProcessSamplePhase2()` ->
    // `ProcessLitePhase2()` only slews `uiDisplayCenters_` from
    // `currentKnobValues_` and never rewrites the latter, so the cache is
    // unaffected by Phase2. Every `CachedKnobValue()` read below -- taken
    // after `parameters_.ProcessSample()` has returned for this sample -- is
    // therefore post-modulation AND post-fuego, exactly as required; if this
    // were not achievable as structured, the fallback was to stop and report
    // rather than reading raw values, which is why this citation chain
    // exists.
    dsp::StereoSample RouteAudioSample() {
        if constexpr (kEngineFactor == 1) {
            ++hostRateEngineSamples_;
        }
        const std::array<float, 3> vcoOut = RouteAudioBank();
        const float vcoMix = RouteEnvelopeBank(vcoOut);
        // None and Mod feed the chain the VCO mix alone, unchanged; Pass mixes
        // the input in as Froggers Guitar does (D2).
        const bool pass = PassActive();
        const float chainIn = pass ? dsp::PassChainInput(passInputSample_, vcoMix) : vcoMix;
        const float driveOut = RouteDriveBank(chainIn);
        float filterOut = RouteFilterBank(driveOut);
        if (pass) {
            // Ahead of Delay and Reverb, so their tails ring out untouched (D8).
            filterOut = passLevelLimit_.Process(chainIn, filterOut);
            externalInputScopeHolder_.Write(passInputSample_);
        }
        const dsp::StereoSample delayOut = RouteDelayBank(filterOut);
        const dsp::StereoSample reverbOut = RouteReverbBank(delayOut);
        return SanitizeOutputSample(reverbOut);
    }

    // Output-stage limiter.
    // Supersedes the old unconditional hard clamp (see
    // `SanitizeOutputSample`'s own comment for the historical
    // record) -- the
    // `frogg3rs-dsp-recovery` spec requirement forbidding soft-knee
    // limiting is superseded along with it.
    //
    // GAIN REDUCTION, not per-sample waveshaping: `Process()` computes ONE
    // scalar gain per sample from a smoothed envelope of the input's own
    // instantaneous magnitude and multiplies the sample by it, rather than
    // reshaping the sample the way a saturator/waveshaper would. Below
    // `threshold`, the target gain is mathematically exactly 1.0f (see
    // `DesiredMagnitude()`), and `1.0f * x == x` is an IEEE-754 identity
    // (exact, no rounding) -- so once `envelope` itself settles to exactly
    // 1.0f (its `Reset()`/initial value, never disturbed while every sample
    // stays under threshold, per the Sterbenz-lemma argument in the
    // struct's own `Process()` comment), passthrough is bit-identical. That
    // is this stage's own acceptance test.
    //
    // The struct itself now lives in `dsp::OutputLimiter`
    // (`dsp/Limiter.hpp`), not here -- it was a PRIVATE nested type until
    // a SECOND, independently-tuned instance was needed on the Filter bank's
    // output (`FilterFxChain::outputLimiter`, `dsp/FilterFx.hpp`), which
    // needed the type reachable from a header below this one in the include
    // graph (this class includes `dsp/FilterFx.hpp`, never the reverse --
    // see `dsp/Limiter.hpp`'s own header comment for the full reasoning).
    // `outputLimiter_` below keeps its exact field name, its exact call
    // site (`outputLimiter_.Configure(sampleRate_)` in `PrepareToPlay()`,
    // unchanged), and its exact tuning (the single-argument `Configure()`
    // overload pins the master's original threshold/ceiling/attack/release,
    // `dsp/Limiter.hpp`'s own header comment) -- this move is behaviour-
    // neutral, not a retune.

    // This was the
    // final, unconditional hard clamp before a sample reached
    // `synth::AudioBlock::outputs`. In float audio, 1.0 IS full scale
    // (0 dBFS) -- the original 8.0f ceiling let this app hand the output
    // device a signal at +18 dBFS, which the device then hard-clipped into
    // a square wave (the operator-reported "blows the audio out"). Kept
    // here as the historical record of that fix (superseded by the
    // `OutputLimiter` above); the clamp itself no longer
    // runs -- `SanitizeOutputSample()` below now hands off to
    // `outputLimiter_.Process()` instead of `std::clamp`.
    //
    // The clamp alone was NOT recovery: it silently capped whatever the
    // upstream chain produced, sample by sample, forever, while a poisoned
    // recursive state upstream (e.g. a biquad or comb whose state went
    // non-finite or diverged) kept producing bad values underneath it.
    // Genuine recovery -- detecting and resetting the poisoned unit itself
    // -- is `RecoverPoisonedUnitState()` below, which the
    // limiter cooperates with but does not replace: the Filter bank's Comb
    // can self-oscillate (its feedback curve is asymmetric +-0.95 -- the
    // comb's sub-unity feedback bound, `dsp::Comb::GetFeedback` in
    // FilterFx.hpp -- see that function's own divergence-note comment) and the Reverb bank's
    // authored Hold control pushes its internal feedback
    // coefficient toward, but strictly below, 1.0, so both are ordinarily
    // bounded by construction -- the limiter is the safety net for when
    // "ordinarily" stops holding, not the primary defense (the sub-unity feedback bounds are).
    // Per-channel guards, then ONE linked limiter pass over the pair. The
    // guards are per-channel because a non-finite or subnormal value is a
    // property of the sample, not of the frame; the limiter is linked
    // because two independent envelopes would duck the channels differently
    // and swing the image. With l == r this is bit-identical to what the
    // mono path produced.
    dsp::StereoSample SanitizeOutputSample(dsp::StereoSample x) {
        x.l = GuardOutputSample(x.l);
        x.r = GuardOutputSample(x.r);
        constexpr float kMakeUpGain = 1.0f / dsp::kStageCeiling;  // 1.25x, +1.9 dB.
        const dsp::StereoSample limited = outputLimiter_.Process(x);
        // The hard output bound belongs after reconstruction in ProcessBlock.
        return {limited.l * kMakeUpGain, limited.r * kMakeUpGain};
    }

    static float GuardOutputSample(float x) {
        if (!std::isfinite(x)) {
            return 0.0f;
        }
        if (x != 0.0f && std::fabs(x) < std::numeric_limits<float>::min()) {
            return 0.0f;  // flush subnormal/denormal to zero.
        }
        return x;
    }

    // Limiter, then a hard bound: output is limited, then bounded.
    // `outputLimiter_` is a
    // feed-forward one-pole gain rider with no lookahead: its gain
    // reduction is computed from the signal it has already passed, so
    // it necessarily lags a fast-changing input and cannot itself
    // guarantee a ceiling -- measured, not assumed: a steady 1.5x
    // 200 Hz tone settled at a stable periodic peak of 1.027426 with
    // the gain envelope already converged at 0.685245, and the
    // self-oscillating-comb + near-unity-reverb-hold patch produced a
    // raw 1.560059 with the envelope at 0.62-0.64. Lookahead would fix
    // that lag but was rejected -- it adds latency to a live
    // instrument. So gain reduction does the work here, and the
    // std::clamp below only catches the residual overshoot the
    // limiter's lag lets through -- typically a few percent, which is
    // inaudible. This is NOT a reinstatement of the defect the old
    // unconditional 8x-full-scale clamp above caused (that produced a
    // guaranteed square wave); clamping a residual after gain
    // reduction has already brought the signal near 1.0 is a
    // different, harmless thing.
    //
    // Make-up gain: an earlier fix narrowed every per-stage limiter's
    // ceiling to dsp::kStageCeiling (0.80, dsp/Limiter.hpp) so the
    // master stops riding continuously below unity -- which also means
    // a fully-driven chain now arrives here around 0.80 instead of
    // 1.0. Restore that headroom AFTER the master limiter -- its
    // threshold/headroom math (DesiredMagnitude, dsp/Limiter.hpp) is
    // calibrated in absolute terms, so scaling BEFORE it would
    // silently retune every stage's budget -- and BEFORE the trailing
    // std::clamp, which stays as the residual-overshoot net. Derived
    // from kStageCeiling rather than hardcoded so the two constants
    // cannot drift apart.

    // "Sustained": a unit's state magnitude
    // must stay above dsp::kMaxUnitStateMagnitude for at least this much REAL
    // TIME, not merely "the last block-end snapshot", before it is treated
    // as a genuine divergence rather than a transient. Tracked in seconds
    // (not a block count) so the definition does not silently change shape
    // with block size -- app/Makefile's own tests span both blockSize==1
    // and blockSize==256/512
    // (everything else). 10ms is deliberately short: the ceiling's own
    // derivation (dsp/RecoveryTier.hpp) establishes that a real fault's exponential
    // divergence crosses from normal into "past 100" in milliseconds, so it
    // will still read as over-ceiling several block-boundaries later almost
    // certainly (its magnitude keeps growing, it does not hover exactly at
    // the crossing point) -- while a single loud transient that peaks once
    // and decays within a block will already be back under the ceiling by
    // the very next block-end snapshot, resetting this unit's counter to
    // zero before 10ms of continuous over-ceiling readings can ever
    // accumulate. 10ms is also short enough that, on the rare occasion a
    // real fault DOES take this path, the operator hears at most a brief
    // click before recovery, not an audible dropout.
    static constexpr float kSustainedOverCeilingSeconds = 0.01f;

    // One unit's worth of Tier 1 (finiteness) + Tier 2
    // (sustained magnitude) recovery, called once per block per unit from
    // RecoverPoisonedUnitState() below. `Unit` is any of the dsp:: structs
    // that carry `StateFinite()`/`StateMagnitude()`/`Reset()` (dsp::Vco,
    // dsp::RecoverableSvf, dsp::Comb, dsp::Oversampler2x,
    // dsp::SampleRateReducer, dsp::DriveBlendPhase) -- templated rather than
    // duplicated 10 times over, since the recovery POLICY (finiteness first,
    // then a sustained-magnitude watch) is identical for every one of them
    // and only the concrete unit type differs.
    //
    // Tier 1 fires immediately and unconditionally resets the sustained-
    // magnitude counter too (a unit that just went non-finite has no
    // meaningful prior magnitude history worth preserving). Tier 2 only
    // evaluates once Tier 1 has confirmed the state IS finite -- a
    // non-finite StateMagnitude() read (e.g. NaN) would never compare
    // `>` the ceiling, silently defeating Tier 2, so Tier 1 must run first.
    template <typename Unit>
    void RecoverUnitIfNeeded(Unit& unit, float& overCeilingSeconds, std::size_t blockFrames) {
        if (!unit.StateFinite()) {
            unit.Reset();
            overCeilingSeconds = 0.0f;
            return;
        }
        if (dsp::StateOverCeiling(unit)) {
            overCeilingSeconds += static_cast<float>(blockFrames) / hostSampleRate_;
            if (overCeilingSeconds >= kSustainedOverCeilingSeconds) {
                unit.Reset();
                overCeilingSeconds = 0.0f;
            }
        } else {
            overCeilingSeconds = 0.0f;
        }
    }

    // Tier 1 ONLY -- no magnitude/Tier 2 counter. Used for
    // `delay_`/`reverb_`: both are exposed to the exact same "a poisoned
    // sample from an upstream unit permanently latches this unit's own
    // state non-finite" failure Tier 1 exists to fix (see
    // dsp::Reverb::StateFinite()'s and dsp::StereoDelay::StateFinite()'s
    // own comments) -- BUT they deliberately do NOT get Tier 2's
    // sustained-magnitude watch, because dsp::kMaxUnitStateMagnitude's derivation
    // (dsp/RecoveryTier.hpp) is specific to the Filter-chain-bounded units below (measured
    // under 6 by construction); `delay_`'s feedback (up to 0.98)
    // and `reverb_`'s authored Hold (up to 0.999) are BIBO-stable feedback
    // loops that can LEGITIMATELY settle to a much larger-but-finite steady
    // state under sustained loud input (roughly input/(1-feedback), which
    // at reverb_'s extreme Hold alone is already >> 100) -- applying the
    // same ceiling there would misfire on a genuinely loud, stable, musical
    // tail, not just a fault.
    template <typename Unit>
    void RecoverIfNonFinite(Unit& unit) {
        if (!unit.StateFinite()) {
            unit.Reset();
        }
    }

    // Per-unit recovery, never global -- see this class's
    // header comment on why a global reset is wrong: it would cut the
    // reverb tail and delay repeats every time one unrelated filter
    // misbehaved). Called once per block, after ProcessBlock()'s per-sample
    // loop (RecoverUnitIfNeeded() above needs `block.numFrames` for Tier 2's
    // time accounting, hence taking it as a parameter rather than being
    // folded into the per-sample loop itself).
    //
    // The unit set this
    // watches is no longer listed here directly -- it walks
    // ForEachStatefulUnit() below, the single definition site (see that
    // method's own comment). Tier 2's per-unit sustained-over-ceiling
    // counter now lives ON each Magnitude-tagged unit itself
    // (`unit.overCeilingSeconds`, dsp::Vco/dsp::RecoverableSvf/dsp::Comb/
    // dsp::Oversampler2x/dsp::SampleRateReducer/dsp::DriveBlendPhase's own
    // member -- see dsp::Vco::overCeilingSeconds's own comment, Vco.hpp,
    // for why it moved there instead of staying a parallel member here) --
    // so no lookup/adapter is needed to pair a visited unit back to its own
    // counter; the visitor just reads it directly off whichever unit it was
    // called with.
    //
    // The tier passed to `visit` is a COMPILE-TIME tag type
    // (dsp::FiniteOnly/dsp::Magnitude, dsp/RecoveryTier.hpp), not a runtime
    // enum -- `if constexpr` below is what makes that necessary: it is the
    // only way to guard RecoverUnitIfNeeded() (which requires
    // `unit.StateMagnitude()`) from being instantiated for FiniteOnly-tagged
    // units that never defined that method (`outputLimiter_`,
    // `filterChain_.outputLimiter`) -- a runtime `if` on an enum value does
    // NOT prevent instantiation, since the compiler still has to type-check
    // both branches' bodies for every concrete `unit` type the generic
    // lambda below gets called with.
    //
    // Tier 1 ONLY (RecoverIfNonFinite, FiniteOnly-tagged units): `delay_`/
    // `reverb_`/`outputLimiter_`/`filterChain_.outputLimiter`, reusing their
    // EXISTING Reset()/ClearBuffers() (StereoDelay::Reset() is a thin alias
    // for ClearBuffers(), added so the same generic call works uniformly --
    // see that method's own comment) rather than adding duplicates. For
    // `delay_`/`reverb_`, this is IN
    // ADDITION to their existing, separate, transport-edge-gated reset
    // (`wasTransportRunning_`/`delayReverbClearPending_` above, which exists
    // for a different reason -- silencing self-sustaining feedback on Stop,
    // not fault recovery). The two do not conflict: Reset()/ClearBuffers()
    // is idempotent, and in NORMAL operation `delay_`/`reverb_` never
    // actually go non-finite on their own (both are BIBO-stable by
    // construction, per the comment above) -- Tier 1 only ever fires here
    // when a genuine upstream fault cascaded a non-finite sample into them,
    // exactly the case with no other recovery path. `outputLimiter_`'s and
    // `filterChain_.outputLimiter`'s envelopes get the same Tier-1-only
    // treatment: a finite input always keeps `envelope` in (0, 1] by
    // construction (dsp::OutputLimiter's own comment), so there is no
    // analogous "legitimately very large but finite" case Tier 2 would need
    // to tolerate.
    void RecoverPoisonedUnitState(std::size_t blockFrames) {
        ForEachStatefulUnit([this, blockFrames](auto& unit, auto tier) {
            if constexpr (std::is_same_v<decltype(tier), dsp::Magnitude>) {
                RecoverUnitIfNeeded(unit, unit.overCeilingSeconds, blockFrames);
            } else {
                RecoverIfNonFinite(unit);
            }
        });
    }

    FroggersParameterModel parameters_;
    FroggersModulationSlate modulation_;

    // The real audio path's own DSP state (sample-rate-dependent
    // members are (re)initialized in PrepareToPlay()). Deliberately separate
    // instances from modulation_'s private VCOs -- see this class's
    // PrepareToPlay() comment.
    float hostSampleRate_ = 48000.0f;
    float sampleRate_ = 48000.0f * kEngineFactor;
    std::uint64_t hostRateEngineSamples_ = 0;
    std::uint64_t hostRateMatrixFrames_ = 0;
    using OutputDecimator = synth::FirDecimator<kOversampledEngineFactor, 2, synth::kFourToOneDecimatorTaps>;
    synth::OversampledOutputStage<kOversampledEngineFactor, 2, OutputDecimator> outputStage_{
        OutputDecimator{synth::FourToOneDecimatorCoefficients()}};
    // Collapsed from three separately-named dsp::Vco audioVco1_/
    // audioVco2_/audioVco3_ members into one std::array -- dsp::Vco is
    // trivially copy/move constructible/assignable (all members are float,
    // a trivially-copyable synth::Color, and a raw pointer; verified by a
    // standalone compile+run before this refactor), which is what makes
    // std::array<dsp::Vco, 3> construction/element-access valid here.
    // Index 0/1/2 map to the old audioVco1_/audioVco2_/audioVco3_ identities
    // respectively, everywhere this class uses them (constructor scope
    // wiring, PopulateUIState, TestAudioVco, RouteAudioSample,
    // ForEachStatefulUnit).
    std::array<dsp::Vco, 3> audioVcos_{dsp::Vco::ForVoice(0), dsp::Vco::ForVoice(1), dsp::Vco::ForVoice(2)};
    dsp::VcoAdsrState audioAdsr_;
    dsp::FrogBlock drive_;
    dsp::DriveBlendPhase driveBlendPhase_;
    dsp::FilterFxChain filterChain_;
#ifdef FROGGERS_DSP_CHECKS
    std::function<void()> filterSampleObserver_;
#endif
    dsp::StereoDelay delay_;
    dsp::Reverb reverb_;
    // RouteAudioSample()'s last-resolved effective values for the
    // Freeze knob (dsp::DelayParams::dfrz), Reverb Tank-drive knob, and
    // Reverb Grit knob -- written every sample, read only by
    // TestLastDelayFreezeKnobEffective()/TestLastReverbTankDriveKnobEffective()/
    // TestLastReverbGritKnobEffective() above (test-only; production
    // code never reads these back). Default values match each knob's own
    // registered default (0.0f for Freeze, 0.5f/unity for Tank drive, 0.0f
    // for Grit) so an un-run instance reads a sane value rather than
    // 0-initialized noise.
    float lastDelayFreezeKnobEffective_ = 0.0f;
    float lastReverbTankDriveKnobEffective_ = 0.5f;
    float lastReverbGritKnobEffective_ = 0.0f;
    float lastReverbWetMixEffective_ = 0.0f;
    float lastDelayWetMixEffective_ = 0.0f;
    // The output-stage limiter's own per-sample
    // gain-envelope state -- see the comment above `SanitizeOutputSample()`
    // for the full design rationale, and `dsp::OutputLimiter`'s own
    // definition (`dsp/Limiter.hpp`, moved out separately) for the struct itself.
    dsp::OutputLimiter outputLimiter_;
    // LooP (openspec/specs/froggers-loop-page): the four loops, and the
    // limiter after their sum with the instrument. Its ceiling is full
    // scale, the most the instrument can put out alone, so loops can never
    // leave the app louder than that (R19).
    dsp::LoopBank loops_;
    dsp::OutputLimiter loopSumLimiter_;
    static constexpr float kLoopLimiterAttackSeconds = 1e-9f;  // a coefficient of exactly 0
    std::atomic<bool> loopMemoryRequested_{false};
    // Audio thread only: whether the LooP page is the one shown.
    bool loopPageActive_ = false;
    std::array<bool, dsp::kLoopColumns> speedKnobShownRed_{};
    // Set on the audio thread when a take is refused, read and cleared by
    // the surface, which shows the notice Record shows.
    std::atomic<bool> loopTakeRefused_{false};
    void PressLoop(std::size_t column) {
        const std::optional<double> rate = lastQuarterNotesPerHostSample_;
        // A beat of the bent clock, the one loops read.
        const double samplesPerBeat = (rate && *rate > 0.0 ? 1.0 / *rate : 0.5 * hostSampleRate_) / lastBendRatio_;
        // Loops record whenever they play: with the transport running, or
        // during Freeze at the tempo in force (R47).
        if (loops_.Press(column, samplesPerBeat, FroggersTransportIsRunning(context_) || FreezeLatched())
            == dsp::LoopBank::PressResult::Refused) {
            loopTakeRefused_.store(true, std::memory_order_release);
        }
    }
    std::optional<double> lastQuarterNotesPerHostSample_;

    // The bent clock (design.md): the offset the gate, the stepped sources
    // and Swing add to the master clock. See dsp::BentClock.
    dsp::BentClock bentClock_;
    double lastBendRatio_ = 1.0;
    double loopTempo_ = 0.0;
    static constexpr double kOutputTempoSmoothingSeconds = 0.05;
    double outputBendRatio_ = 1.0;
    std::atomic<bool> externalTempo_{false};
    std::atomic<float> loopTempoShown_{0.0f};
    std::atomic<std::uint64_t> loopClampedSamples_{0};
    void PrepareLoopMemoryPart() {
        if (!loopMemoryRequested_.load(std::memory_order_acquire) || loops_.Ready()) return;
        loops_.Allocate(synth::kEngineRateCeilingHz);
        loops_.PrepareNextPart();
    }
    // Audio thread: each column's knobs, read once per block. Speed's
    // unmodulated value is its scene-blended centre, which decides whether
    // the knob itself sits in the stop band (R35).
    // A LooP knob as set by hand and scene blend, before modulation.
    float KnobSet(dsp::LoopRow row, std::size_t column, const synth::SceneState& scene) {
        synth::Parameter& knob = parameters_.LoopParameter(row, column);
        return knob.SceneCenter(scene.leftScene)
            + scene.blend * (knob.SceneCenter(scene.rightScene) - knob.SceneCenter(scene.leftScene));
    }
    float SpeedKnobSet(std::size_t column, const synth::SceneState& scene) {
        return KnobSet(dsp::LoopRow::Speed, column, scene);
    }

    // R44: a Speed knob in the stop band is red on a colour controller and
    // its page colour otherwise; the screen keeps its own colour. Once per
    // block, touching a parameter only when its state changes.
    void ShowParkedSpeedKnobs() {
        const synth::SceneState& scene = context_->parameterManager->Scene();
        for (std::size_t column = 0; column < dsp::kLoopColumns; ++column) {
            const bool parked = dsp::SpeedKnobInStopBand(SpeedKnobSet(column, scene));
            if (parked == speedKnobShownRed_[column]) continue;
            synth::Parameter& speed = parameters_.LoopParameter(dsp::LoopRow::Speed, column);
            if (parked) speed.SetControllerColor(synth::Color::Red);
            else speed.ClearControllerColor();
            speedKnobShownRed_[column] = parked;
        }
    }

    std::array<dsp::LoopKnobs, dsp::kLoopColumns> ReadLoopKnobs() {
        std::array<dsp::LoopKnobs, dsp::kLoopColumns> knobs{};
        const synth::SceneState& scene = context_->parameterManager->Scene();
        for (std::size_t column = 0; column < dsp::kLoopColumns; ++column) {
            const auto value = [&](dsp::LoopRow row) {
                return parameters_.LoopParameter(row, column).CachedKnobValue(0);
            };
            knobs[column] = dsp::LoopKnobs{
                // The Loop knob takes no modulation, by any route.
                .volume = KnobSet(dsp::LoopRow::Loop, column, scene),
                .speed = value(dsp::LoopRow::Speed),
                .speedBase = SpeedKnobSet(column, scene),
                .crispy = value(dsp::LoopRow::Crispy),
                .pull = value(dsp::LoopRow::Pull),
            };
        }
        return knobs;
    }

    // This class's own contribution to the "every stateful
    // unit in the audio path" enumeration, COMPOSED from the members
    // declared above rather than re-listing dsp::FrogBlock's/
    // dsp::FilterFxChain's own sub-units here a second time (see those
    // structs' own ForEachStatefulUnit, dsp/Drive.hpp, dsp/FilterFx.hpp).
    // This is the SINGLE definition site both RecoverPoisonedUnitState
    // (below) and the Stop flush (ProcessBlock, above) call -- the fix here
    // was that the Stop flush used to be a SECOND,
    // independent, truncated definition of this same concept (2 units, only
    // delay_/reverb_) instead of calling this one. The tier passed to
    // `visit` is DECLARED here, never inferred from the unit's interface
    // (dsp::FiniteOnly's/dsp::Magnitude's own comment, dsp/RecoveryTier.hpp,
    // explains why). These are compile-time tag
    // TYPES, not a runtime enum value -- see RecoverPoisonedUnitState()'s
    // own comment below for why that distinction is load-bearing. Per-unit
    // Tier-2 sustained-over-ceiling bookkeeping now lives ON each Magnitude-tagged unit itself
    // (`unit.overCeilingSeconds`) rather than as ten parallel members here,
    // so unlike the first version of this method there is nothing else this
    // class needs to own alongside the unit references themselves.
    template <typename Visitor>
    void ForEachStatefulUnit(Visitor&& visit)
    {
        // Collapsed from three visit(audioVcoN_, ...) lines into a
        // loop over audioVcos_ -- same 3 dsp::Vco instances, same order
        // (index 0/1/2 == old audioVco1_/2_/3_), same dsp::Magnitude tag,
        // same visitor. Count/order/tag of every OTHER unit this method
        // enumerates is unchanged (nothing below this loop was touched), so
        // the total enumeration is still all 14 units in the same order.
        for (auto& vco : audioVcos_) {
            visit(vco, dsp::Magnitude{});
        }
        visit(driveBlendPhase_, dsp::Magnitude{});
        drive_.ForEachStatefulUnit(visit);
        filterChain_.ForEachStatefulUnit(visit);
        visit(delay_, dsp::FiniteOnly{});
        visit(reverb_, dsp::FiniteOnly{});
        visit(outputLimiter_, dsp::FiniteOnly{});
    }

    // Zeroes the next kCapturePrepareFramesPerPart frames of recordBuffer_
    // starting at recordPreparedFrames_ and advances it, or does nothing
    // once it reaches recordCapacityFrames_. Called from ArmRecording()
    // (once, so the very start of a take is always prepared before it can
    // be written) and from MessageThreadTick() (once per tick, until the
    // whole capacity is prepared) -- both UI/message-thread calls, never the
    // audio thread. recordBuffer_ is null only before the first ArmRecording
    // ever runs, when recordCapacityFrames_ is also 0, so the bound below
    // already skips the call in that case.
    void PrepareNextCaptureBufferPart() {
        if (recordPreparedFrames_ >= recordCapacityFrames_) {
            return;
        }
        const std::size_t remaining = recordCapacityFrames_ - recordPreparedFrames_;
        const std::size_t thisPart = std::min<std::size_t>(kCapturePrepareFramesPerPart, remaining);
        std::fill_n(recordBuffer_.get() + recordPreparedFrames_, thisPart, 0.0f);
        recordPreparedFrames_ += thisPart;
    }

    // A capture that hits its cap disarms itself on the audio thread the
    // instant it happens (recordArmed_.store(false) inside ProcessBlock's
    // per-sample loop above) -- no Stop/Record press ever
    // follows it, so nothing else would ever call QueueRecordingExport()
    // for that capture. TakePendingFileExport() and ArmRecording() both
    // call this first instead: the engine polls TakePendingFileExport()
    // once per message-thread tick regardless of any UI press, so that
    // poll alone is enough to pick a truncated capture up; a Record press
    // that beats the poll goes through ArmRecording(), so this call there
    // flushes the old capture before ArmRecording() replaces the buffer
    // from under it. captureExported_ keeps a capture from being queued
    // twice across repeated calls from either caller.
    void QueueTruncatedExportIfPending() {
        if (RecordingTruncated() && RecordedFrameCount() > 0 && !captureExported_ && !RecordArmed()) {
            QueueRecordingExport();
        }
    }

    // Stop-transport reset (operator report "Stop doesn't work" -- the ASR
    // gate closes on Stop but delay_/reverb_ are feedback structures that
    // self-sustain: StereoDelay feedback runs up to 0.98, Reverb Hold pushes
    // its feedback arbitrarily close to 1.0). Remembers the PREVIOUS frame's
    // transport-running state so ProcessBlock can detect the exact
    // running->stopped edge and reset both units, once, on the audio thread
    // that owns them -- see ProcessBlock's own comment at the gate/edge
    // computation for why this is not done from the UI thread's kStop
    // handler (FroggersUiSurface.hpp's HandleAction) instead.
    bool wasTransportRunning_ = false;

    // The PREVIOUS sample's Freeze-
    // latch state, same idiom as `wasTransportRunning_` just above --
    // remembered so ProcessBlock can detect the latch's own
    // latched->unlatched edge while the transport is already stopped (the
    // "release the latch" escape hatch out of the sustained drone) instead
    // of only the transport's running->stopped edge.
    bool wasFreezeLatched_ = false;

    // True while stopped and a clear is still owed --
    // armed either at the running->stopped edge (if a voice was still
    // releasing there) or left false (if the edge's own AllIdle() check
    // already fired the clear directly). Stays true, without re-clearing
    // every block, until either AllIdle() first turns true (fires the one
    // owed clear) or the transport resumes (cancels it, since a resumed
    // delay/reverb is legitimately playing and must not be wiped) -- see
    // ProcessBlock's per-sample loop, where the running->stopped edge is
    // detected, for the full logic.
    bool delayReverbClearPending_ = false;

    // One ScopeWriter, ReserveChans(1) per VCO and for the external input
    // returning a ScopeWriterHolder -- declared before the holders below
    // since the constructor's init list calls vcoScopeWriter_.ReserveChans()
    // to construct them (member init order follows declaration order, not
    // ctor init-list order).
    synth::ScopeWriter vcoScopeWriter_;
    synth::ScopeWriterHolder vco1ScopeHolder_;
    synth::ScopeWriterHolder vco2ScopeHolder_;
    synth::ScopeWriterHolder vco3ScopeHolder_;
    synth::ScopeWriterHolder externalInputScopeHolder_;
    // Populated once per block (ProcessBlock(), after the
    // per-sample loop) via dsp::Vco::PopulateUIState().
    dsp::Vco::UIState vco1ScopeUiState_;
    dsp::Vco::UIState vco2ScopeUiState_;
    dsp::Vco::UIState vco3ScopeUiState_;
    dsp::Vco::UIState externalInputScopeUiState_;
    // The ScopeVisualizer<UIState> instance itself -- this is the
    // "no app-level drawing code" half (VcoScopeVisualizer() above
    // exposes it for the surface to place).
    synth::ui::ScopeVisualizer<dsp::Vco::UIState> vcoScopeVisualizer_;

    // Populated once per block from filterChain_'s
    // live peak/comb, same convention as the VCO UIStates above.
    synth::ClassicStateVariableFilter::UIState mainFilterUiState_;
    dsp::PeakNotchUiState peakUiState_;
    dsp::Comb::UIState combUiState_;
    // One TransferFunctionVisualizer per filter, attached as
    // the Filter bank's Peak/Comb parameter underlays via
    // parameters_.Init()'s peakVisualizer_/combVisualizer_ arguments --
    // rendered automatically as grid-cell underlays, not
    // placed into the surface's own tree directly.
    TransferFunctionVisualizer mainFilterVisualizer_;
    TransferFunctionVisualizer peakVisualizer_;
    TransferFunctionVisualizer combVisualizer_;

    // Value: written by the message thread (Init()'s routed-input-changed
    // callback), read and applied once per block by ProcessFrame() (audio
    // thread), as a sentinel/exchange atomic. -1 = no pending transition,
    // 0 = not routed, 1 = routed.
    std::atomic<int> pendingExternalAudioRouted_{-1};
    // Same sentinel/exchange shape for SetExternalInputMode(): -1 = none
    // pending, otherwise an ExternalInputMode value.
    std::atomic<int> pendingExternalInputMode_{-1};
    // Audio-thread copies ProcessFrame() applies the two atomics into.
    bool externalAudioRouted_ = false;
    ExternalInputMode externalInputMode_ = ExternalInputMode::Mod;
    // Pass mode's input path (dsp/ExternalInput.hpp), audio thread only.
    dsp::ExternalInputConditioner inputConditioner_;
    dsp::FeedbackGuard feedbackGuard_;
    dsp::PassLevelLimit passLevelLimit_;
    dsp::FirInterpolator<kOversampledEngineFactor, synth::kFourToOneDecimatorTaps> inputInterpolator_{
        synth::kFourToOneDecimatorCoefficients};
    float passInputSample_ = 0.0f;
    bool wasPassActive_ = false;

    // ApplyAppCommand()/ProcessFrame() state: both run on the audio thread,
    // one right after the other within the same block (AppConcepts.hpp's
    // HasAppCommands/HasProcessFrame ordering), so these are plain members,
    // not atomics. recomputeNeeded_ batches the release-and-recompute pass
    // to once per block regardless of how many randomize/reset commands ran
    // in it; randomizeRanThisBlock_/randomizePartialThisBlock_ do the same
    // for the partial-draw publish, OR-ing together every Randomize
    // All/Page command's result before ProcessFrame() publishes it once.
    bool recomputeNeeded_ = false;
    bool randomizeRanThisBlock_ = false;
    bool randomizePartialThisBlock_ = false;

    // Audio-thread publication, once per block from ProcessBlock() -- see
    // DrillLevel()'s own comment.
    std::atomic<std::size_t> drillLevelDisplay_{0};
    // Audio-thread publication, once per block from ProcessFrame() -- see
    // LastRandomizePartial()'s own comment.
    std::atomic<bool> lastRandomizePartial_{false};

    // Value: written by the message thread (see PrepareToPlay()'s own
    // comment), read by PrepareToPlay() on whichever thread calls
    // Engine::Prepare -- the surface's last explicit Play(true)/Stop(false)
    // request, independent of `MasterClock::TransportState()`. Defaults
    // false so a fresh app (or a headless rig that never presses Play)
    // stays silent exactly as before.
    std::atomic<bool> desiredTransportRunning_{false};

    // Value: written by the message thread (SetFreezeLatched(), called from
    // FroggersUiSurface::HandleAction's kFreeze branch), read every sample
    // by RouteAudioSample() (audio thread, below) -- the Freeze transport
    // button's latch. Defaults false so a fresh app's Delay stays on the
    // ordinary clamped-encoder path until the operator latches it.
    std::atomic<bool> freezeLatched_{false};

    // Value: written by the message thread (SetSwingPercent()), read once per
    // block by the audio thread. Not part of a patch, like the tempo.
    std::atomic<float> swingPercent_{kFroggersSwingMin};
    // Audio-thread-only.
    dsp::SwingClock swingClock_;

    // A bounded mono capture buffer of what the
    // operator hears (post-limiter, pre-channel-fanout -- see the capture
    // hook inside ProcessBlock()'s per-sample loop below). recordArmed_ is a
    // UI-thread-write, audio-thread-read (and audio-thread-clearable, on
    // truncation) flag; the audio thread reads it once at the start of each
    // block (ProcessBlock(), below) rather than once per sample, and holds
    // that value for the whole block. recordWriterInBlock_ (below) brackets
    // the per-sample loop that may write into recordBuffer_, so
    // ArmRecording() (UI thread) can wait for an in-flight block to finish
    // before it replaces the buffer that block might still be writing into
    // or reading the capacity of -- see recordWriterInBlock_'s own comment
    // for the ordering argument, and ArmRecording()'s for the wait.
    // Allocation happens only in ArmRecording() (UI thread, above), and only
    // when the requested capacity changed; the audio thread only ever
    // appends to it or clears a flag, never allocates. Uninitialized
    // storage (make_unique_for_overwrite<float[]>, not std::vector's or
    // make_unique's zero-filling): ArmRecording() and MessageThreadTick() zero it in parts
    // (PrepareNextCaptureBufferPart() below) instead of one pass across the
    // whole capacity, so first touch happens on the UI/message thread ahead
    // of the audio thread's real-time write position, never on the audio
    // thread itself.
    std::unique_ptr<float[]> recordBuffer_;
    // The audio thread's own bound check reads this (ProcessBlock()'s
    // per-sample capture hook, below), not recordBuffer_'s own size --
    // std::unique_ptr<float[]> carries no size of its own.
    std::size_t recordCapacityFrames_ = 0;
    // UI/message-thread-only (never touched by the audio thread, same as
    // recordRefusalReason_/captureExported_ below): how many
    // frames from 0 have been written with zeros so far.
    // PrepareNextCaptureBufferPart() advances it; ArmRecording() resets it
    // to 0 whenever it allocates a new buffer.
    std::size_t recordPreparedFrames_ = 0;
    // Value: written by the message thread (ArmRecording()/StopRecording()),
    // and also cleared by the audio thread's own length-cap stop
    // (ProcessBlock()'s capture hook, below) once a take reaches
    // kMaxRecordSeconds -- the one member this rule's value class allows a
    // second, audio-thread writer for, since that write only ever turns the
    // flag off, the same direction ArmRecording()'s own disarm does.
    std::atomic<bool> recordArmed_{false};
    // True from just before ProcessBlock()'s per-sample loop starts to just
    // after it ends, unconditionally on every block -- brackets every block
    // in which the audio thread might touch recordBuffer_. This store and
    // ArmRecording()'s read of it are both std::memory_order_seq_cst,
    // paired with ArmRecording()'s own std::memory_order_seq_cst disarm
    // store and this flag's std::memory_order_seq_cst read of recordArmed_
    // at the top of each block: a seq_cst store then a seq_cst load of the
    // other side's flag, on both threads, guarantees ArmRecording() either
    // sees this flag set and waits for the block to finish, or the block's
    // own read of recordArmed_ sees the disarm and never touches the buffer
    // this call is about to resize. An acquire/release pairing is not
    // enough here: on arm64 an acquire load compiles to `ldapr`, which may
    // complete before the other thread's preceding `stlr` (a release store)
    // is visible, so only seq_cst on both sides of both flags closes the
    // window. Outside the command/value/publication rule this class states:
    // it is a writer handshake the audio thread raises around a block, not
    // a value one thread writes for another to read, and not a result the
    // audio thread publishes for the UI.
    std::atomic<bool> recordWriterInBlock_{false};
    // Audio-thread publications (ProcessBlock()'s capture hook, below).
    std::atomic<std::uint64_t> recordFrames_{0};
    std::atomic<bool> recordTruncated_{false};
    static constexpr float kMaxRecordSeconds = 30.0f * 60.0f;
    // The most PrepareNextCaptureBufferPart() zeroes in one call: the
    // largest multiple of 48,000 frames (one second at the production
    // sample rate) that takes at most a tenth of the 30 Hz UI tick
    // (3,333,333 ns) at the rate the unchanged code's single zeroing pass
    // measured -- 27,468,750 ns for 86,400,000 frames, 0.318 ns
    // per frame for allocation, first touch and zeroing together.
    static constexpr std::size_t kCapturePrepareFramesPerPart = 10'464'000;
    // UI-thread-only (written/read only from ArmRecording()/
    // RecordRefusalReason() above, never touched by the audio thread) -- no
    // atomic needed.
    static constexpr const char* kRecordRefusalReason = "Press Play before recording.";
    const char* recordRefusalReason_ = nullptr;

    // Encodes QueueRecordingExport()'s queued takes to WAV off this thread;
    // TakePendingFileExport() drains its finished exports. Owns its own
    // thread, started lazily by the first successful ArmRecording()
    // (EnsureStarted()'s own comment); its destructor stops and joins it,
    // same lifetime as this object.
    FroggersExportEncoder exportEncoder_;
    // Whether the CURRENT capture (the one ArmRecording() most recently
    // set up) has already been queued for export -- set by
    // QueueRecordingExport(), cleared by ArmRecording() for the next
    // capture. Lets QueueTruncatedExportIfPending() (below) queue a
    // cap-triggered truncation's export exactly once, even though both
    // TakePendingFileExport() and ArmRecording() call it on every
    // invocation. Message-thread-only, same as recordRefusalReason_ above.
    bool captureExported_ = false;

    // DIAGNOSTIC (2026-08-07). "Stop does not stop" has never
    // reproduced in the test harness: one measurement found a clean decay on a static
    // patch, and another refuted the parametric-oscillation hypothesis with the
    // modulated comb-feedback knob proven to sweep its full range while output
    // held at exactly 0. The operator still hears it in the real app, so the
    // harness is not reaching the real condition and the measurement has to
    // happen in a real session. Enabled ONLY by setting FROGG3RS_STOP_DIAG in
    // the environment; a normal launch reads the env var once at construction
    // and then pays a single bool test per block.
    //
    // ~46s at 48kHz/512 -- long enough to cover the operator's "over a minute"
    // report without unbounded logging.
    static constexpr int kStopDiagBlocks = 4096;
    const bool stopDiagEnabled_ = std::getenv("FROGG3RS_STOP_DIAG") != nullptr;
    int stopDiagBlocks_ = 0;
    float stopDiagPeak_ = 0.0f;

    // Switches the active page to bankIx, or, if bankIx is the page already
    // showing, backs a modulation drilldown out to that page's top-level
    // grid one level at a time -- "clicking on the page bank for the page we
    // are on is the way the user should always be able to get to that page,
    // even when they are in a modulation drilldown for a parameter on that
    // page." Called from ApplyAppCommand() above for all three page
    // commands (a direct select and both arrows, which resolve bankIx from
    // activePageIx_ before calling this).
    // The LooP page goes through the same bank slot as the page buttons, so
    // Sheaf publishes it as the selected bank and no page button shows
    // selected. It is not one of the six: activePageIx_ keeps the last page,
    // so the arrows, which do not visit LooP, move on from there.
    void SelectLoopPage() {
        RequestLoopMemory();
        // Pressed again, the LooP button returns to the page shown before
        // it (R41).
        if (loopPageActive_) {
            SelectPage(activePageIx_);
            return;
        }
        loopPageActive_ = true;
        parameters_.Slot().SelectBank(&parameters_.LoopBank());
        drillIn_.emplace(parameters_.LoopBank());
    }

    void SelectPage(std::size_t bankIx) {
        if (bankIx != activePageIx_ || loopPageActive_) {
            loopPageActive_ = false;
            activePageIx_ = bankIx;
            parameters_.Slot().SelectBank(&parameters_.BankAt(activePageIx_));
            // `BankSlot::SelectBank` Deselect()s the OUTGOING page
            // (External/Sheaf/projects/synth/src/ParameterModulation.cpp),
            // so a freshly-constructed drillIn_ (level_ starts at 0) for the
            // INCOMING page is always consistent with that page's real
            // state: either it was never drilled into, or it was
            // Deselect()ed the last time it was left active -- both are real
            // level 0. This is why exactly one drillIn_ instance,
            // reconstructed on every switch, never desyncs from six
            // persistent per-page instances would risk.
            drillIn_.emplace(parameters_.BankAt(activePageIx_));
        } else if (drillIn_->Level() > 0) {
            // Back()-until-zero reaches the same "full Deselect(), level 0"
            // state a genuine page switch produces above, without
            // reconstructing drillIn_ (same Bank&, no need) -- bounded to at
            // most 3 iterations (the level cap,
            // FroggersModulationDrillIn::kMaxDrillLevel). The `Level() > 0`
            // guard keeps a same-page click that is already at level 0 a
            // no-op: rebuilding identical state would be wasted work for no
            // behavior change.
            while (drillIn_->Level() > 0) {
                drillIn_->Back();
            }
        }
    }

    std::size_t activePageIx_ = 0;
    std::optional<FroggersModulationDrillIn> drillIn_;
};

// A pure std:: WAV encoder, kept in the no-JUCE core (check-no-juce, this
// file's own header comment) so it is testable headlessly -- no test binary
// compiles FroggersMain.cpp, the only place a juce::AudioFormatWriter could
// otherwise have done this -- and so the host stays a thin
// dialog-plus-byte-stream layer that calls this and writes exactly what it
// returns. Canonical 44-byte PCM header (RIFF/WAVE/fmt /data), mono, 16-bit
// signed little-endian samples, scaled by 32767 (not 32768) so +1.0f
// round-trips exactly and the encoder does not need a separate rule for the
// one negative value 32768 would otherwise reach -- the same convention
// most hand-rolled PCM16 encoders use.
inline std::vector<std::uint8_t> EncodeWavPcm16Mono(std::span<const float> samples, float sampleRate) {
    constexpr std::uint16_t kNumChannels = 1;
    constexpr std::uint16_t kBitsPerSample = 16;
    constexpr std::uint16_t kBytesPerSample = kBitsPerSample / 8;

    const auto sampleRateHz = static_cast<std::uint32_t>(sampleRate > 0.0f ? sampleRate : 0.0f);
    const auto dataSize = static_cast<std::uint32_t>(samples.size() * kBytesPerSample);
    const std::uint32_t byteRate = sampleRateHz * kNumChannels * kBytesPerSample;
    const auto blockAlign = static_cast<std::uint16_t>(kNumChannels * kBytesPerSample);

    std::vector<std::uint8_t> bytes;
    bytes.reserve(44 + dataSize);
    const auto appendTag = [&bytes](const char* fourCc) { bytes.insert(bytes.end(), fourCc, fourCc + 4); };
    const auto appendU32 = [&bytes](std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) {
            bytes.push_back(static_cast<std::uint8_t>((value >> shift) & 0xff));
        }
    };
    const auto appendU16 = [&bytes](std::uint16_t value) {
        bytes.push_back(static_cast<std::uint8_t>(value & 0xff));
        bytes.push_back(static_cast<std::uint8_t>((value >> 8) & 0xff));
    };

    appendTag("RIFF");
    appendU32(36 + dataSize);  // ChunkSize: everything after this field.
    appendTag("WAVE");
    appendTag("fmt ");
    appendU32(16);  // Subchunk1Size -- 16 for PCM.
    appendU16(1);   // AudioFormat -- 1 for integer PCM.
    appendU16(kNumChannels);
    appendU32(sampleRateHz);
    appendU32(byteRate);
    appendU16(blockAlign);
    appendU16(kBitsPerSample);
    appendTag("data");
    appendU32(dataSize);

    for (float sample : samples) {
        const float clamped = std::clamp(sample, -1.0f, 1.0f);
        const auto pcm = static_cast<std::int16_t>(
            std::clamp(std::lround(clamped * 32767.0f), static_cast<long>(-32768), static_cast<long>(32767)));
        appendU16(static_cast<std::uint16_t>(pcm));
    }
    return bytes;
}

}  // namespace synth_froggers
