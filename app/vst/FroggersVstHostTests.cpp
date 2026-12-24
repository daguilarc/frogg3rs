// FroggersVstHostTests.cpp -- tests DAW-external transport, host tempo, and
// the plugin-mode editor row, extended with a bank-agreement test and an
// end-to-end plugin-mode-surface test through the real processor. CTest-
// wired via app/vst/CMakeLists.txt's add_test(), same "drive the REAL
// compiled FroggersPluginProcessor, not a second copy" shape as
// FroggersVstSmokeTest.cpp (links the same FroggersVst shared-code target).
// This binary does NOT test the real FroggersPluginEditor's own
// construction/destruction -- that needs a juce::Component, not just a
// juce::AudioProcessor, and is isolated in its own CTest binary instead
// (FroggersVstEditorTest.cpp's own header comment explains why).
//
// Seven things this file needs proven, each its own section below:
//   1. Transport edges: a fake juce::AudioPlayHead drives
//      processBlock()'s real edge-detector; PumpMessageThreadForTest()
//      (timerCallback() itself, since a headless CTest binary runs no
//      message loop to fire a real juce::Timer -- see
//      FroggersPluginProcessor.hpp's own comment on that seam) drives the
//      real producer. Counted AT THE BUS (UiBusPendingCountForTest(),
//      engine_.UiBus().Size()) rather than inferred from eventual state, so
//      "exactly one message per transition, none while holding" is an
//      actual count, not a guess -- true for transitions the test spaces
//      out across pumps, as every case below does; pendingTransportEdge_ is
//      a single-slot coalescing atomic (FroggersPluginProcessor.hpp's own
//      comment on it), so transitions arriving faster than this class's
//      ~33ms (30Hz) pump rate collapse to the latest one, by design, not
//      tested here.
//   2. Freeze semantics: engaged via the real production seam
//      (PortableSurface().DispatchAction(kFreeze), the same call
//      FroggersUiSurface's Freeze button itself makes), mirroring the
//      DIRECTION of app/FroggersAudioRoutingTests.cpp's
//      freeze_alone_holds_the_ring_above_an_audible_floor_and_stops_the_
//      transport test -- transport reads stopped, FreezeLatched() true,
//      audio stays audible past stopping_transport_silences_...'s own
//      settle window -- on the DEFAULT patch rather than that test's
//      specially tuned self-sustaining delay/reverb ring: FroggersAppCore
//      forces `setGate(gateOpen || FreezeLatched())` while latched (that
//      file's own comment on why a single Freeze press both engages the
//      latch and stops the transport), so the envelope holds open
//      regardless of patch tuning -- the ring recipe exists to prove
//      something ELSE (recirculating energy persists), not to make the gate
//      stay open, so this simpler setup still exercises the actual property
//      needed here.
//   3. Tempo-follow: host bpm -> the engine's clock diagnostics/sync
//      configuration, a BPM slider push rejected while slaved, both
//      directions (works before engaging, rejected while slaved, works
//      again after disengaging).
//   4. Surface row: app/FroggersUiSurface.hpp's own
//      FroggersUiSurface, attached context-free (mirrors
//      FroggersSurfaceTests.cpp's BuildFroggersTreeAt/FindNodeById --
//      app/vst/ cannot include that .cpp, a standalone binary with its own
//      main(), so the same technique is reproduced here rather than
//      imported) -- default mode byte-identical children, plugin mode
//      thinned to Freeze + label. The REAL default-mode identity proof is
//      running app/FroggersSurfaceTests.cpp and the rest of the app suite
//      UNCHANGED; the check here is a second, explicit, redundant
//      confirmation of the same property from this binary.
//   5. Host automation addressing: PumpHostParameterBridge()
//      (FroggersPluginProcessor.cpp) resolves every host write directly
//      against its own entry's bank (MessageIn::ParamSetAbsoluteOnBank),
//      never through the shared BankSlot's current selection -- five
//      TEST_CASEs below cover a non-visible-bank write landing there while
//      the operator's own page/tab/page-scoped-action stays put, two banks
//      written in one pump not oscillating the visible page, an open
//      modulation drilldown surviving a cross-bank write, a same-bank write
//      during a drilldown landing on the top-level parameter rather than
//      whatever depth cell the drilldown maps that same encoder to, and a
//      positive control proving the operator's OWN page-select action does
//      move the page.
//   6. Plugin-mode surface tree end-to-end: the REAL processor's
//      surface (not a bare hand-built one) renders Play/Stop/Record absent,
//      Freeze + its "FREEZE" label present, and BPM as a display-only
//      StatusText while the host clock is engaged -- proving production
//      code actually calls SetPluginHostMode(true) (section 4's own test
//      never constructs a real processor, so it cannot see that call at
//      all), combined with the Tempo-follow section's own host-tempo-slaving.
//   7. VST3 bus posture: the processor's getVST3ClientExtensions() exists
//      and its getPluginHasMainInput() answers false, the one signal JUCE's
//      VST3 wrapper reads to designate input bus 0 aux instead of main
//      (FroggersPluginProcessor.hpp's own comment on that override) -- a
//      host that only offers a track's audio to an instrument through an
//      aux/sidechain bus can route into this one only when that answer is
//      false.

#include "FroggersPluginProcessor.hpp"

#include "FroggersMidiCatalog.hpp"
#include "FroggersPluginServices.hpp"
#include "FroggersRegistration.hpp"
#include "FroggersUiSurface.hpp"
#include "synth/AppRegistry.hpp"
#include "synth/ControllerWizard.hpp"
#include "synth/MidiController.hpp"
#include "synth/PatchPersistence.hpp"
#include "synth/PortableUI.hpp"
#include "synth/RuntimeMainComponent.hpp"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

// Same self-contained TEST_CASE/REQUIRE_TRUE idiom every app/*Tests.cpp file
// already defines locally (e.g. app/FroggersSurfaceTests.cpp's `TestCase`) --
// mirrored here rather than shared via a new header, matching that
// per-file-self-contained convention.
struct TestCase {
    const char* name;
    void (*fn)();
};

std::vector<TestCase>& Registry() {
    static std::vector<TestCase> tests;
    return tests;
}

struct Register {
    Register(const char* name, void (*fn)()) {
        Registry().push_back({name, fn});
    }
};

#define TEST_CASE(name)                \
    void name();                       \
    Register reg_##name(#name, &name); \
    void name()

#define REQUIRE_TRUE(expr)                                                        \
    do {                                                                          \
        if (!(expr)) {                                                            \
            std::ostringstream oss;                                               \
            oss << __FILE__ << ":" << __LINE__ << " requirement failed: " #expr;  \
            throw std::runtime_error(oss.str());                                  \
        }                                                                         \
    } while (false)

// Same shape as FroggersVstSmokeTest.cpp's ScratchDataPaths(), parameterized
// by test name so each TEST_CASE's processor gets its own scratch root
// (several processors are constructed in this one binary; a shared root
// would let one test's patch state leak into another's).
synth::RuntimeDataPaths ScratchDataPaths(const char* testName) {
    const std::filesystem::path dataRoot =
        std::filesystem::temp_directory_path() / "froggers-vst-host-tests" / testName;
    std::filesystem::remove_all(dataRoot);
    synth::RuntimeDataPaths paths = synth::RuntimeDataPaths::FromDataRoot(dataRoot);
    std::filesystem::create_directories(paths.patchesRoot);
    return paths;
}

// A minimal juce::AudioPlayHead test double: exactly the two PositionInfo
// fields the transport/tempo bridge reads (isPlaying, bpm). getPosition()'s own JUCE doc
// comment restricts real callers to processBlock() (see
// FroggersPluginProcessor.cpp's own citation of that comment) -- this class
// makes no such promise itself, it is only ever driven from this test's own
// single thread, calling processBlock() directly, so that restriction is
// respected by construction.
class FakePlayHead final : public juce::AudioPlayHead {
public:
    void SetPlaying(bool playing) { info_.setIsPlaying(playing); }
    void SetBpm(double bpm) { info_.setBpm(juce::Optional<double>(bpm)); }
    void ClearBpm() { info_.setBpm(juce::Optional<double>()); }

    juce::Optional<PositionInfo> getPosition() const override { return info_; }

private:
    PositionInfo info_;
};

// -- 1. Transport edges -------------------------------------------------------
// run -> stop -> run: exactly one message per transition, none while
// holding, counted at the bus (UiBusPendingCountForTest()), not inferred.
TEST_CASE(transport_edges_run_stop_run_produce_exactly_one_message_per_transition) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("transport_edges"));
    FakePlayHead playHead;
    processor.setPlayHead(&playHead);
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlock = [&] {
        buffer.clear();
        processor.processBlock(buffer, midi);
    };

    // First observation establishes the baseline (only on host play-state
    // TRANSITIONS) -- must NOT itself produce a message.
    playHead.SetPlaying(false);
    runBlock();
    processor.PumpMessageThreadForTest();
    REQUIRE_TRUE(processor.UiBusPendingCountForTest() == 0);

    // Holding "not playing" across several blocks: still nothing pending.
    runBlock();
    runBlock();
    processor.PumpMessageThreadForTest();
    REQUIRE_TRUE(processor.UiBusPendingCountForTest() == 0);

    // -- RUN (Stopped -> Playing transition #1) ------------------------------
    playHead.SetPlaying(true);
    runBlock();  // detects the edge, buffers it (does not push).
    processor.PumpMessageThreadForTest();  // pushes exactly the one Start.
    REQUIRE_TRUE(processor.UiBusPendingCountForTest() == 1);
    runBlock();  // drains+applies it.
    REQUIRE_TRUE(processor.UiBusPendingCountForTest() == 0);
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&processor.ContextForTest()));

    // Holding "playing" across several more blocks + pumps: no new message.
    runBlock();
    processor.PumpMessageThreadForTest();
    REQUIRE_TRUE(processor.UiBusPendingCountForTest() == 0);
    runBlock();
    processor.PumpMessageThreadForTest();
    REQUIRE_TRUE(processor.UiBusPendingCountForTest() == 0);
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&processor.ContextForTest()));

    // -- STOP (Playing -> Stopped transition) --------------------------------
    playHead.SetPlaying(false);
    runBlock();
    processor.PumpMessageThreadForTest();
    REQUIRE_TRUE(processor.UiBusPendingCountForTest() == 1);
    runBlock();
    REQUIRE_TRUE(processor.UiBusPendingCountForTest() == 0);
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&processor.ContextForTest()));

    // -- RUN again (Stopped -> Playing transition #2) ------------------------
    playHead.SetPlaying(true);
    runBlock();
    processor.PumpMessageThreadForTest();
    REQUIRE_TRUE(processor.UiBusPendingCountForTest() == 1);  // exactly one, not accumulated from before.
    runBlock();
    REQUIRE_TRUE(processor.UiBusPendingCountForTest() == 0);
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&processor.ContextForTest()));

    processor.releaseResources();
    processor.setPlayHead(nullptr);

    std::cout << "  [6.1] run->stop->run: exactly one bus message per transition, none while holding.\n";
}

// Absent playhead (standalone hosting) must never synthesize a transport
// message: handled gracefully -- no messages.
TEST_CASE(transport_absent_playhead_produces_no_messages) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("transport_absent_playhead"));
    // No setPlayHead() call at all -- getPlayHead() returns nullptr, exactly
    // the standalone-hosting case.
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    for (int i = 0; i < 8; ++i) {
        buffer.clear();
        processor.processBlock(buffer, midi);
    }
    processor.PumpMessageThreadForTest();
    REQUIRE_TRUE(processor.UiBusPendingCountForTest() == 0);
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&processor.ContextForTest()));

    processor.releaseResources();
    std::cout << "  [6.1] absent playhead: no messages across 8 blocks.\n";
}

// -- 2. Freeze semantics -----------------------------------------------------
// Mirrors the DIRECTION of app/FroggersAudioRoutingTests.cpp's
// freeze_alone_holds_the_ring_above_an_audible_floor_and_stops_the_transport
// test -- see this file's own header comment for why the default patch
// already exercises the property under test (setGate(gateOpen ||
// FreezeLatched())).
TEST_CASE(freeze_via_production_seam_holds_audio_and_reads_stopped_like_t7_3a) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("freeze_semantics"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlocksMeasuringPeak = [&](int blocks) {
        float peak = 0.0f;
        for (int i = 0; i < blocks; ++i) {
            buffer.clear();
            processor.processBlock(buffer, midi);
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch) {
                const float* samples = buffer.getReadPointer(ch);
                for (int s = 0; s < buffer.getNumSamples(); ++s) {
                    peak = std::max(peak, std::fabs(samples[s]));
                }
            }
        }
        return peak;
    };

    // Real production Play seam (same one TestStartTransport() now routes
    // through) -- start the transport and let the default patch settle into
    // audible steady state, same ~1s budget FroggersVstSmokeTest.cpp uses.
    processor.TestStartTransport();
    const float settledPeak = runBlocksMeasuringPeak(188);
    // Same -60dBFS silence floor FroggersVstSmokeTest.cpp establishes (that
    // file's own kSilenceFloorLinear citation of
    // app/FroggersAudioRoutingTests.cpp's constant).
    constexpr float kSilenceFloorLinear = 1.0e-3f;
    REQUIRE_TRUE(settledPeak >= kSilenceFloorLinear);  // actually audible before trusting anything below.

    // -- Engage Freeze via the REAL production seam --------------------------
    // (PortableSurface().DispatchAction(kFreeze), the exact call the Freeze
    // button itself makes -- FroggersUiSurface.hpp's kFreeze branch: latch
    // engage + Stop push + SetDesiredTransportRunning(false), all in one
    // press.)
    processor.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kFreeze));
    // One block to drain+apply the Stop the Freeze press pushed.
    buffer.clear();
    processor.processBlock(buffer, midi);

    REQUIRE_TRUE(processor.ApplicationForTest().FreezeLatched());
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&processor.ContextForTest()));  // transport reads stopped.

    // Past the settle window a plain (unlatched) Stop would have silenced
    // within: the gate is forced open by FreezeLatched(), so output must
    // STAY audible.
    const float heldPeak = runBlocksMeasuringPeak(94);  // ~0.5s, same window FroggersVstSmokeTest.cpp's own pre-start check uses.
    REQUIRE_TRUE(heldPeak >= kSilenceFloorLinear);
    REQUIRE_TRUE(processor.ApplicationForTest().FreezeLatched());  // still latched -- nothing released it.
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&processor.ContextForTest()));  // still stopped.

    std::cout << "  [Freeze] settledPeak=" << settledPeak << " heldPeak(frozen)=" << heldPeak
              << " (>= silence floor " << kSilenceFloorLinear << ")\n";

    // Cleanup: tears down the processor's resources. Does not touch the
    // Freeze latch or the transport -- this test's assertions above are
    // already complete by this point.
    processor.releaseResources();
}

// -- 3. Tempo-follow -----------------------------------------------------------
TEST_CASE(host_tempo_follows_and_suppresses_user_requests_while_slaved_both_directions) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("tempo_follow"));
    FakePlayHead playHead;
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlock = [&] {
        buffer.clear();
        processor.processBlock(buffer, midi);
    };

    // -- Positive control, direction 1: unslaved, user tempo works ----------
    // No playhead attached yet -- hostTempoValid_ is false by construction,
    // so this is the same "standalone hosting" state as
    // transport_absent_playhead_produces_no_messages above.
    REQUIRE_TRUE(!processor.ContextForTest().syncConfiguration().receiveClock);
    processor.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::WithValue(synth_froggers::FroggersActions::kBpm, "90.0"));
    runBlock();  // the pushed MessageIn::SetTempoBpmNormalized applies this block.
    REQUIRE_TRUE(std::fabs(processor.ContextForTest().clockDiagnostics->Snapshot().currentBpm - 90.0) < 0.5);

    // -- Engage: host reports a playhead with a tempo -----------------------
    processor.setPlayHead(&playHead);
    playHead.SetPlaying(false);  // 6.3 is tempo-only; transport state is irrelevant here.
    playHead.SetBpm(140.0);
    runBlock();                              // processBlock observes bpm=140, republishes it.
    processor.PumpMessageThreadForTest();    // engages receiveClock, pushes tick #1.
    runBlock();                              // drains+applies tick #1 (establishes hasLastClock only).
    REQUIRE_TRUE(processor.ContextForTest().syncConfiguration().receiveClock);  // receiveClock is now true.

    // A second, correctly-spaced tick is needed before activeBpm_ actually
    // reflects 140 (MasterClock::HandleExternalClock's own interval
    // estimator, see FroggersPluginProcessor.cpp's timerCallback() comment)
    // -- sleep past one tick interval (60e6/(24*140) ~= 17.9ms) so the next
    // pump's catch-up loop pushes ticks spaced by REAL elapsed time, then
    // pump+drain again.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    processor.PumpMessageThreadForTest();
    runBlock();

    const double displayedBpm = processor.ContextForTest().clockDiagnostics->Snapshot().currentBpm;
    std::cout << "  [6.3] host bpm=140 -> currentBpm=" << displayedBpm << "\n";
    REQUIRE_TRUE(std::fabs(displayedBpm - 140.0) < 5.0);
    REQUIRE_TRUE(processor.ContextForTest().syncConfiguration().receiveClock);

    // -- User request suppressed while slaved --------------------------------
    processor.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::WithValue(synth_froggers::FroggersActions::kBpm, "200.0"));
    runBlock();
    REQUIRE_TRUE(std::fabs(processor.ContextForTest().clockDiagnostics->Snapshot().currentBpm - 200.0) > 1.0);  // NOT accepted.
    REQUIRE_TRUE(processor.ContextForTest().syncConfiguration().receiveClock);

    // -- Positive control, direction 2: disengage, user tempo works again ---
    // The teardown concern: the host stops reporting a usable tempo
    // (here, no bpm at all) -- mirrors "the DAW vanishes."
    playHead.ClearBpm();
    runBlock();                            // hostTempoValid_ -> false.
    processor.PumpMessageThreadForTest();  // disengage: RequestSyncConfiguration({}).
    runBlock();                            // ApplySyncConfig applies the disengage.
    REQUIRE_TRUE(!processor.ContextForTest().syncConfiguration().receiveClock);

    processor.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::WithValue(synth_froggers::FroggersActions::kBpm, "90.0"));
    runBlock();
    REQUIRE_TRUE(std::fabs(processor.ContextForTest().clockDiagnostics->Snapshot().currentBpm - 90.0) < 0.5);  // works again.

    processor.releaseResources();
    processor.setPlayHead(nullptr);
    std::cout << "  [6.3] user request suppressed while slaved; both positive controls pass.\n";
}

// -- 3b. Teardown --------------------------------------------------------------
// Shared "get to a known-engaged state" fixture for the two teardown tests
// below -- factored out (unlike the tempo-follow test above, which predates
// this fix and is left as-is) since both new tests need the identical
// engage sequence.
struct EngagedClockFixture {
    frogg3rs_vst::FroggersPluginProcessor processor;
    FakePlayHead playHead;
    juce::AudioBuffer<float> buffer{2, 256};
    juce::MidiBuffer midi;

    explicit EngagedClockFixture(const char* scratchName) : processor(ScratchDataPaths(scratchName)) {
        processor.setRateAndBufferSizeDetails(48000.0, 256);
        processor.prepareToPlay(48000.0, 256);
    }

    void RunBlock() {
        buffer.clear();
        processor.processBlock(buffer, midi);
    }

    // Engages host-tempo slaving and confirms it before
    // returning -- both teardown tests below start from this known state.
    void EngageAt(double bpm) {
        processor.setPlayHead(&playHead);
        playHead.SetPlaying(false);
        playHead.SetBpm(bpm);
        RunBlock();
        processor.PumpMessageThreadForTest();
        RunBlock();
        REQUIRE_TRUE(processor.ContextForTest().syncConfiguration().receiveClock);
    }
};

// Data race: releaseResources() must be able to
// disengage the clock ON ITS OWN, immediately, without relying on
// processBlockCounter_'s staleness streak ever accumulating -- proving that
// requires a scenario where the streak provably never reaches
// kStaleProcessBlockPumpThreshold, i.e. exactly one processBlock() call
// after releaseResources() (needed only so ApplySyncConfig() on the audio
// thread can apply the disengage request the very next pump makes -- not
// itself part of the trigger under test).
TEST_CASE(release_resources_alone_disengages_the_clock_with_no_further_process_block) {
    EngagedClockFixture fixture("teardown_release_resources");

    fixture.EngageAt(120.0);
    REQUIRE_TRUE(fixture.processor.ContextForTest().syncConfiguration().receiveClock);

    fixture.processor.releaseResources();  // sets releaseResourcesSeen_ only.
    fixture.processor.PumpMessageThreadForTest();  // consumes it, forces disengage on THIS one pump.
    fixture.RunBlock();  // lets ApplySyncConfig() apply the disengage -- verification only.

    REQUIRE_TRUE(!fixture.processor.ContextForTest().syncConfiguration().receiveClock);
    fixture.processor.setPlayHead(nullptr);
    std::cout << "  [teardown] releaseResources() alone disengaged the clock on the very next pump "
                 "(no staleness streak needed).\n";
}

// Teardown gap: if the host simply stops calling
// processBlock() at all -- no releaseResources() either -- the clock must
// still disengage once REAL elapsed time (not pump count -- see the
// comment on kStaleActivityWindowMicros,
// FroggersPluginProcessor.hpp) reaches kStaleActivityWindowMicros with the
// counter unmoved. A single settling pump first is needed for a robust test
// (not part of the scenario under test): EngageAt()'s own last
// processBlock() call happens AFTER its own single pump, so
// lastActivityMicros_ has not yet observed that last increment; one more
// pump here syncs it, so the test below starts its own timing from a clean
// baseline regardless of EngageAt()'s internal call pattern.
//
// Proves BOTH triggers independently: (1) a POSITIVE CONTROL well before
// the ~1s window elapses --
// a handful of quick pumps must NOT disengage the clock, proving this is
// genuinely time-gated rather than a fixed pump count in a different shape
// -- then (2) the actual time-based trigger, reached only after sleeping
// past the real window.
TEST_CASE(clock_disengages_after_the_time_based_staleness_window_when_process_block_simply_stops) {
    EngagedClockFixture fixture("teardown_staleness_window");

    fixture.EngageAt(120.0);
    REQUIRE_TRUE(fixture.processor.ContextForTest().syncConfiguration().receiveClock);
    fixture.processor.PumpMessageThreadForTest();  // settle: sync lastActivityMicros_, see comment above.

    // -- Positive control: several quick pumps, no processBlock() in
    // between, well UNDER the ~1s window -- must still read engaged.
    for (int i = 0; i < 5; ++i) {
        fixture.processor.PumpMessageThreadForTest();
    }
    REQUIRE_TRUE(fixture.processor.ContextForTest().syncConfiguration().receiveClock);

    // The scenario under test: NO processBlock() call anywhere from here on
    // -- only the message thread's own pump keeps running, exactly like a
    // host that suspends/disables the track without a clean teardown call.
    // Sleep past the real kStaleActivityWindowMicros (~1s) window, with
    // margin, before pumping again.
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    fixture.processor.PumpMessageThreadForTest();
    fixture.RunBlock();  // lets ApplySyncConfig() apply the disengage -- verification only.

    REQUIRE_TRUE(!fixture.processor.ContextForTest().syncConfiguration().receiveClock);
    fixture.processor.setPlayHead(nullptr);
    std::cout << "  [teardown] clock disengaged after the ~1s time-based staleness window elapsed with zero "
                 "intervening processBlock() calls (and did NOT disengage on a handful of quick pumps well "
                 "under that window).\n";
}

// -- 4. Surface row -------------------------------------------------------------
// Context-free surface build, mirroring app/FroggersSurfaceTests.cpp's own
// BuildFroggersTreeAt/FindNodeById technique (that file's own lines 84-127,
// 309-318) -- reproduced here rather than included, since that file is a
// standalone binary with its own main() app/vst/ cannot link against.
const synth::ui::Node* FindNodeById(const synth::ui::NodeTree& tree, const std::string& id) {
    for (const synth::ui::Node& node : tree.nodes) {
        if (node.id.value == id) {
            return &node;
        }
    }
    return nullptr;
}

synth::ui::NodeTree BuildFroggersTree(bool pluginHostMode) {
    synth::RuntimeConfig config = synth_froggers::FroggersApp::Config();
    synth::AppContext context;
    context.config = &config;
    synth_froggers::FroggersUiSurface surface;
    surface.Attach(&context, nullptr);
    surface.SetPluginHostMode(pluginHostMode);
    return surface.BuildTree();
}

TEST_CASE(default_mode_transport_row_is_unchanged_play_stop_freeze_record) {
    const synth::ui::NodeTree tree = BuildFroggersTree(/*pluginHostMode=*/false);
    const synth::ui::Node* row = FindNodeById(tree, synth_froggers::FroggersNodeIds::kTransportRow);
    REQUIRE_TRUE(row != nullptr);
    REQUIRE_TRUE(row->children.size() == 5);
    REQUIRE_TRUE(row->children[0].value == synth_froggers::FroggersNodeIds::kPlay);
    REQUIRE_TRUE(row->children[1].value == synth_froggers::FroggersNodeIds::kStop);
    REQUIRE_TRUE(row->children[2].value == synth_froggers::FroggersNodeIds::kFreeze);
    REQUIRE_TRUE(row->children[3].value == synth_froggers::FroggersNodeIds::kRecord);
    REQUIRE_TRUE(row->children[4].value == synth_froggers::FroggersNodeIds::kLoopButton);
    REQUIRE_TRUE(FindNodeById(tree, synth_froggers::FroggersNodeIds::kFreezeLabel) == nullptr);
}

TEST_CASE(plugin_mode_transport_row_thins_to_freeze_and_label_only) {
    const synth::ui::NodeTree tree = BuildFroggersTree(/*pluginHostMode=*/true);
    const synth::ui::Node* row = FindNodeById(tree, synth_froggers::FroggersNodeIds::kTransportRow);
    REQUIRE_TRUE(row != nullptr);
    // A third child joined Freeze/its label in the freed row space -- the
    // plugin's own input-channel selection control -- and LooP sits beside
    // Freeze where Record is absent (froggers-loop-page).
    REQUIRE_TRUE(row->children.size() == 4);
    REQUIRE_TRUE(row->children[0].value == synth_froggers::FroggersNodeIds::kFreeze);
    REQUIRE_TRUE(row->children[1].value == synth_froggers::FroggersNodeIds::kFreezeLabel);
    REQUIRE_TRUE(row->children[2].value == synth_froggers::FroggersNodeIds::kLoopButton);
    REQUIRE_TRUE(row->children[3].value == synth_froggers::FroggersNodeIds::kInputSelect);

    REQUIRE_TRUE(FindNodeById(tree, synth_froggers::FroggersNodeIds::kPlay) == nullptr);
    REQUIRE_TRUE(FindNodeById(tree, synth_froggers::FroggersNodeIds::kStop) == nullptr);
    REQUIRE_TRUE(FindNodeById(tree, synth_froggers::FroggersNodeIds::kRecord) == nullptr);

    const synth::ui::Node* freeze = FindNodeById(tree, synth_froggers::FroggersNodeIds::kFreeze);
    REQUIRE_TRUE(freeze != nullptr);
    REQUIRE_TRUE(freeze->action.has_value() && freeze->action->name == synth_froggers::FroggersActions::kFreeze);

    const synth::ui::Node* label = FindNodeById(tree, synth_froggers::FroggersNodeIds::kFreezeLabel);
    REQUIRE_TRUE(label != nullptr);
    // Builder::Label() stores its text in Node::text, not Node::label
    // (External/Sheaf/projects/synth/include/synth/PortableUIBuilders.hpp) -- Node::label is per-kind CAPTION
    // text for controls that render their own (buttons/sliders/etc, see
    // that struct's own comment); a Label node's displayed text is `text`.
    REQUIRE_TRUE(label->text == "FREEZE");

    // A bare-context surface (app_ == nullptr, this function's
    // own Attach() call) never had SetInputOptions() called on it, so it
    // renders its own default -- just "None" -- the same "unavailable"
    // reading a disabled bus produces (inputOptionLabels_'s own NSDMI
    // comment, FroggersUiSurface.hpp). Builder::Button() stores its display
    // text in Node::label (not Node::text, unlike a Label node -- see the
    // comment on the Freeze label just above for the reverse case).
    const synth::ui::Node* inputSelect = FindNodeById(tree, synth_froggers::FroggersNodeIds::kInputSelect);
    REQUIRE_TRUE(inputSelect != nullptr);
    REQUIRE_TRUE(inputSelect->action.has_value() &&
                 inputSelect->action->name == synth_froggers::FroggersActions::kInputSelect);
    REQUIRE_TRUE(inputSelect->label == "IN: NONE");
}

// -- 5. Stable-ID host parameter surface --------------------------------------
// Every helper below reconstructs the SAME structural facts
// FroggersPluginProcessor::BuildHostParameterInventory() itself uses
// (kFroggersPageCount/kFroggersParamsPerBank/kFroggersCrispySlot/
// kFroggersCrunchySlot, FroggersParameters.hpp) -- not a copy of that
// method's own string-building, but the same INPUTS, so a test failure here
// means the plugin's actual construction order/IDs disagree with the
// model's own enumeration, not that two independent guesses disagree with
// each other.

// The expected ordered stable-ID list this plugin's construction order
// produces: bank0.slot0..13, bank0.crispy, bank1.slot0..13, bank1.crispy,
// ..., bank5.crispy, crunchy, freeze, swing. Computed from the model's own
// constants, never a hardcoded flat list -- see this section's own header
// comment on why (a hardcoded 92-entry snapshot would duplicate
// BuildHostParameterInventory()'s derivation and silently drift if the
// model ever grows).
std::vector<std::string> ExpectedHostParamIdsInOrder() {
    std::vector<std::string> ids;
    for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount; ++bankIx) {
        for (std::size_t paramIx = 0; paramIx < synth_froggers::kFroggersParamsPerBank; ++paramIx) {
            ids.push_back("bank" + std::to_string(bankIx) + ".slot" + std::to_string(paramIx));
        }
        ids.push_back("bank" + std::to_string(bankIx) + ".crispy");
    }
    ids.push_back("crunchy");
    ids.push_back("freeze");
    ids.push_back("swing");
    // LooP's 16 knobs, after every earlier id (froggers-loop-page).
    for (std::size_t slot = 0; slot < 16; ++slot) ids.push_back("loop.slot" + std::to_string(slot));
    return ids;
}

juce::AudioProcessorParameter* FindHostParamById(frogg3rs_vst::FroggersPluginProcessor& processor,
                                                 const std::string& id) {
    for (auto* p : processor.getParameters()) {
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(p)) {
            if (ranged->getParameterID().toStdString() == id) {
                return p;
            }
        }
    }
    return nullptr;
}

// -- Count: exposed parameter count equals the model's own enumeration ------
TEST_CASE(host_parameter_count_matches_the_models_own_enumeration) {
    // Computed from FroggersParameterModel's own constants (kFroggersPageCount
    // * kFroggersParamsPerBank page parameters + kFroggersPageCount Crispy +
    // 1 shared Crunchy), never a hardcoded literal, plus 1 each for Freeze and Swing
    // (not ParameterManager parameters at all -- see BuildHostParameterInventory()'s
    // own comment).
    const std::size_t expectedModelParamCount =
        synth_froggers::kFroggersPageCount * synth_froggers::kFroggersParamsPerBank
        + synth_froggers::kFroggersPageCount + 1 + 16;  // ... plus LooP's 16
    const std::size_t expectedHostParamCount = expectedModelParamCount + 2;

    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("param_count"));
    REQUIRE_TRUE(static_cast<std::size_t>(processor.getParameters().size()) == expectedHostParamCount);
    REQUIRE_TRUE(ExpectedHostParamIdsInOrder().size() == expectedHostParamCount);

    std::cout << "  [7.2] exposed host parameter count = " << processor.getParameters().size()
              << " (model enumeration: " << expectedModelParamCount << " + Freeze + Swing = " << expectedHostParamCount
              << ").\n";
}

// -- Stable IDs: deterministic across construction, structurally sound ------
TEST_CASE(host_parameter_ids_are_stable_structural_and_identical_across_construction) {
    const std::vector<std::string> expectedIds = ExpectedHostParamIdsInOrder();

    frogg3rs_vst::FroggersPluginProcessor processorA(ScratchDataPaths("param_ids_a"));
    frogg3rs_vst::FroggersPluginProcessor processorB(ScratchDataPaths("param_ids_b"));

    REQUIRE_TRUE(static_cast<std::size_t>(processorA.getParameters().size()) == expectedIds.size());
    REQUIRE_TRUE(static_cast<std::size_t>(processorB.getParameters().size()) == expectedIds.size());

    std::vector<std::string> seen;
    for (std::size_t i = 0; i < expectedIds.size(); ++i) {
        auto* rangedA = dynamic_cast<juce::RangedAudioParameter*>(processorA.getParameters()[static_cast<int>(i)]);
        auto* rangedB = dynamic_cast<juce::RangedAudioParameter*>(processorB.getParameters()[static_cast<int>(i)]);
        REQUIRE_TRUE(rangedA != nullptr && rangedB != nullptr);

        const std::string idA = rangedA->getParameterID().toStdString();
        const std::string idB = rangedB->getParameterID().toStdString();

        // Two independently constructed processors produce the IDENTICAL
        // ordered ID list (the governing requirement to "construct the
        // processor twice").
        REQUIRE_TRUE(idA == idB);
        // ...and match the structural expectation derived from the model's
        // own constants (this section's header comment).
        REQUIRE_TRUE(idA == expectedIds[i]);

        // Structural invariant: every page-parameter/Crispy ID is qualified
        // by its bank ("bankN." prefix); Crunchy/Freeze/Swing are not (exactly
        // one of each exists, globally).
        if (idA != "crunchy" && idA != "freeze" && idA != "swing") {
            REQUIRE_TRUE(idA.rfind("bank", 0) == 0 || idA.rfind("loop.slot", 0) == 0);
        }
        seen.push_back(idA);
    }

    // No duplicates -- every stable ID is unique.
    std::vector<std::string> sortedSeen = seen;
    std::sort(sortedSeen.begin(), sortedSeen.end());
    REQUIRE_TRUE(std::adjacent_find(sortedSeen.begin(), sortedSeen.end()) == sortedSeen.end());

    std::cout << "  [7.2] " << expectedIds.size()
              << " stable IDs identical across two independent constructions, all unique.\n";
}

// -- Automation round-trip: host write -> core follows -> host readback -----
TEST_CASE(host_write_round_trips_through_the_core_parameter_authority) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("param_roundtrip"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlock = [&] {
        buffer.clear();
        processor.processBlock(buffer, midi);
    };
    // ~1.5s of pumps+blocks: enough for (a) the message-thread pump to push
    // the write and (b) Parameter's own ~10Hz uiDisplayCenterAlpha one-pole
    // slew (ParameterModulation.hpp) to settle to within float epsilon.
    auto pumpAndSettle = [&] {
        for (int i = 0; i < 45; ++i) {
            processor.PumpMessageThreadForTest();
            for (int b = 0; b < 7; ++b) {
                runBlock();
            }
        }
    };

    // "bank5.slot3" = Reverb bank ("Pre-delay", FroggersBankLayouts()'s
    // Reverb row), an arbitrary non-Audio/non-bank-0 target chosen
    // specifically so this test also exercises the SelectParamBank
    // pre-step (PumpHostParameterBridge()'s own comment) -- bank 0 is
    // already selected by default (FroggersParameterModel::Init()), so a
    // bank-0 target alone would never prove that step actually runs.
    juce::AudioProcessorParameter* target = FindHostParamById(processor, "bank5.slot3");
    REQUIRE_TRUE(target != nullptr);

    constexpr float kHostTarget = 0.75f;
    target->setValue(kHostTarget);  // simulates the host applying automation.
    pumpAndSettle();

    // Assert at the REAL parameter authority (FroggersParameterModel::
    // PageParameter(5, 3), the literal Parameter object FroggersBankLayouts
    // ()[5].params[3] registers) -- not this bridge's own shadow/uiState
    // mirror.
    synth::Parameter& coreParam = processor.ApplicationForTest().Parameters().PageParameter(5, 3);
    constexpr float kTolerance = 0.01f;
    REQUIRE_TRUE(std::fabs(coreParam.UIDisplayCenter(0) - kHostTarget) < kTolerance);

    // Host readback matches too -- the core->host half of this bridge.
    REQUIRE_TRUE(std::fabs(target->getValue() - kHostTarget) < kTolerance);

    std::cout << "  [7.2] host wrote bank5.slot3=" << kHostTarget
              << " -> core UIDisplayCenter=" << coreParam.UIDisplayCenter(0) << " -> host readback=" << target->getValue()
              << ".\n";

    processor.releaseResources();
}

// -- Reverse direction: a core-side change is reflected to the host --------
TEST_CASE(core_side_randomize_is_reflected_to_every_host_parameter) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("param_reverse"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlock = [&] {
        buffer.clear();
        processor.processBlock(buffer, midi);
    };
    auto pumpAndSettle = [&] {
        for (int i = 0; i < 45; ++i) {
            processor.PumpMessageThreadForTest();
            for (int b = 0; b < 7; ++b) {
                runBlock();
            }
        }
    };

    pumpAndSettle();  // let construction-time defaults fully mirror before snapshotting.

    std::vector<float> before(static_cast<std::size_t>(processor.getParameters().size()));
    for (int i = 0; i < processor.getParameters().size(); ++i) {
        before[static_cast<std::size_t>(i)] = processor.getParameters()[i]->getValue();
    }

    // Real production "the app itself changed the value" seam -- dispatching
    // Randomize All pushes the SAME MessageIn::AppCommand the real
    // Randomize button drives via FroggersUiSurface.hpp's kRandomizeAll
    // branch, applied by FroggersAppCore::ApplyAppCommand, not a mock of the
    // press under test. ParameterManager's own random source is
    // fixed-seeded (`std::mt19937 randomEngine_{0x51EA5EEDu}`,
    // ParameterModulation.hpp), so this is deterministic, not flaky.
    processor.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
    pumpAndSettle();

    int changedCount = 0;
    for (int i = 0; i < processor.getParameters().size(); ++i) {
        if (std::fabs(processor.getParameters()[i]->getValue() - before[static_cast<std::size_t>(i)]) > 0.01f) {
            ++changedCount;
        }
    }
    REQUIRE_TRUE(changedCount > 0);  // Randomize actually moved something.

    // Every host parameter mirrors the real parameter authority -- walked
    // in the SAME construction order this plugin itself uses, so each
    // index lines up with a specific, known core Parameter without needing
    // to parse IDs back apart. The bridge's core -> host branch reads
    // rawKnobValue (FroggersPluginProcessor.cpp's own comment on why), not
    // the slewed display value, so that is what the host is compared
    // against here too: a Parameter::UIState snapshot, one voice, read
    // fresh per parameter the same way PopulateUIState() always is.
    synth_froggers::FroggersParameterModel& model = processor.ApplicationForTest().Parameters();
    synth::Parameter::UIState snapshot(1);
    auto rawKnobValueOf = [&](synth::Parameter& parameter) {
        parameter.PopulateUIState(snapshot);
        return snapshot.rawKnobValue.load(std::memory_order_relaxed);
    };
    int hostIx = 0;
    constexpr float kTolerance = 0.01f;
    for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount; ++bankIx) {
        for (std::size_t paramIx = 0; paramIx < synth_froggers::kFroggersParamsPerBank; ++paramIx) {
            const float hostValue = processor.getParameters()[hostIx++]->getValue();
            REQUIRE_TRUE(std::fabs(hostValue - rawKnobValueOf(model.PageParameter(bankIx, paramIx))) < kTolerance);
        }
        const float hostCrispy = processor.getParameters()[hostIx++]->getValue();
        REQUIRE_TRUE(std::fabs(hostCrispy - rawKnobValueOf(model.Crispy(bankIx))) < kTolerance);
    }
    const float hostCrunchy = processor.getParameters()[hostIx++]->getValue();
    REQUIRE_TRUE(std::fabs(hostCrunchy - rawKnobValueOf(model.Crunchy())) < kTolerance);
    // hostIx now points at Freeze -- RandomizeAll does not touch it
    // (transport-only latch), not asserted further here.

    std::cout << "  [7.2] RandomizeAll moved " << changedCount
              << "/" << processor.getParameters().size() << " host parameters; every one mirrors the core.\n";

    processor.releaseResources();
}

// -- No-feedback: bounded notifications, with a positive control -----------
struct CountingParamListener : juce::AudioProcessorParameter::Listener {
    int count = 0;
    void parameterValueChanged(int, float) override { ++count; }
    void parameterGestureChanged(int, bool) override {}
};

TEST_CASE(host_write_produces_a_bounded_number_of_notifications_not_an_endless_loop) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("param_no_feedback"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlock = [&] {
        buffer.clear();
        processor.processBlock(buffer, midi);
    };
    auto pumpAndSettle = [&] {
        for (int i = 0; i < 45; ++i) {
            processor.PumpMessageThreadForTest();
            for (int b = 0; b < 7; ++b) {
                runBlock();
            }
        }
    };

    juce::AudioProcessorParameter* target = FindHostParamById(processor, "bank2.slot5");
    REQUIRE_TRUE(target != nullptr);

    // Settle the core before attaching the listener, matching every other
    // pumpAndSettle() call in this file: with rawKnobValue seeded at
    // construction (BuildHostParameterInventory()'s own comment) and
    // carrying no slew of its own (PumpHostParameterBridge()'s own
    // comment), there is nothing left to converge here -- this step exists
    // so the steady-state control below starts from the same settled shape
    // every other TEST_CASE in this file does, not because anything is
    // still moving.
    pumpAndSettle();

    // setValueNotifyingHost() is the ONLY thing that fires
    // parameterValueChanged() (juce_AudioProcessorParameter.cpp: plain
    // setValue() -- what the test below calls to simulate the host's own
    // write -- does NOT notify listeners), so this listener counts
    // PumpHostParameterBridge()'s own core->host notifications exclusively,
    // never the simulated host write itself. Attached to EVERY host
    // parameter, not just `target`: the genuine-core-change control below
    // dispatches RandomizeAll, and which parameters that fixed-seeded pass
    // actually touches is not this test's concern -- only that the guard
    // still lets a real change through, and still goes flat once it stops.
    CountingParamListener listener;
    for (int i = 0; i < processor.getParameters().size(); ++i) {
        processor.getParameters()[i]->addListener(&listener);
    }

    // -- Positive control, part 1: steady state produces zero notifications.
    pumpAndSettle();
    REQUIRE_TRUE(listener.count == 0);

    // -- Simulated host write --------------------------------------------
    // rawKnobValue is the same scene-blend HandleSetAbsolute (the host ->
    // core branch) writes into directly, with no one-pole slew stage
    // between them (PumpHostParameterBridge()'s own comment) -- so the
    // pump that applies this write also leaves coreValue == shadowNormalized
    // already, and the core -> host branch has nothing left to report.
    target->setValue(0.42f);
    pumpAndSettle();
    REQUIRE_TRUE(listener.count == 0);

    // -- Genuine core-side change: RandomizeAll, the same fixed-seeded
    // production seam core_side_randomize_is_reflected_to_every_host_
    // parameter dispatches (that test's own comment on why it is
    // deterministic, not flaky). Positive control: the guard can fire at
    // all -- something WAS mirrored, proving this is not just an
    // always-suppress no-op.
    processor.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
    pumpAndSettle();
    const int countAfterRandomize = listener.count;
    REQUIRE_TRUE(countAfterRandomize > 0);

    // -- Bounded, not endless: well past convergence, the count must be
    // FLAT -- no further notifies once the core has genuinely settled.
    pumpAndSettle();
    REQUIRE_TRUE(listener.count == countAfterRandomize);

    std::cout << "  [7.2] host write -> 0 notifications (rawKnobValue has no slew to echo); RandomizeAll -> "
              << countAfterRandomize << " notifications, then flat (0 more) over a further ~1.5s of pumping.\n";

    for (int i = 0; i < processor.getParameters().size(); ++i) {
        processor.getParameters()[i]->removeListener(&listener);
    }
    processor.releaseResources();
}

// -- Ableton Live pitch drift: a host that echoes the plugin's own reports
// back to it must never move the patch -----------------------------------
// LCH-02 (VCO1/2/3 at 110/220/330 Hz on the default patch), PLG-08, PLG-09.
// A real DAW does not apply a plugin's setValueNotifyingHost() report
// synchronously: it queues it and hands it back in a LATER process() call's
// automation, the same way it would replay recorded automation
// (juce_audio_plugin_client_VST3.cpp's processParameterChanges ->
// setValueAndNotifyIfChanged(), reproduced below exactly as
// evidence/pitch/pitch_harness.cpp's own HostSim models it). Before this
// change, that stale echo landed on rawKnobValue's slewed predecessor
// (uiState->values[0]) and got written back into the core as the new scene
// center, ratcheting the patch every time an echo arrived late -- this is
// the mechanism the operator heard as "starts very low, then rises."
struct EchoingHostSim final : juce::AudioProcessorListener {
    bool onMessageThread = false;
    bool inbound = false;  // set around a delivery, so delivering an echo is never captured as a new report.
    std::map<int, float> pendingEdits;
    std::deque<std::pair<long, std::map<int, float>>> inFlight;

    void audioProcessorParameterChanged(juce::AudioProcessor*, int index, float v) override {
        if (inbound || !onMessageThread) return;
        pendingEdits[index] = v;
    }
    void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails&) override {}

    void EndTick(long nextBlockIx, int latencyBlocks) {
        if (!pendingEdits.empty()) {
            inFlight.emplace_back(nextBlockIx + latencyBlocks, std::move(pendingEdits));
            pendingEdits.clear();
        }
    }
    void DeliverBefore(long blockIx, juce::AudioProcessor& processor) {
        std::map<int, float> batch;
        while (!inFlight.empty() && inFlight.front().first <= blockIx) {
            for (auto& [index, v] : inFlight.front().second) batch[index] = v;
            inFlight.pop_front();
        }
        auto& params = processor.getParameters();
        for (auto& [index, v] : batch) {
            juce::AudioProcessorParameter* param = params[index];
            if (juce::approximatelyEqual(param->getValue(), v)) continue;
            inbound = true;
            param->setValueNotifyingHost(v);
            inbound = false;
        }
    }
};

struct Vco1PitchSample {
    float sceneCenter = 0.0f;
    float cachedKnob = 0.0f;
};

// Drives VCO1 through the exact cadence evidence/pitch/pitch_harness.cpp
// uses: 3 timer pumps (30 Hz, matching startTimerHz(30)) before the first
// 512-sample block, then pumps and blocks interleaved for `seconds`.
// `host` is null for the reference timeline (nothing echoes a report back);
// otherwise every report is delivered back onto its own parameter
// `latencyBlocks` process() calls later. Returns VCO1's
// SceneCenter(0)/CachedKnobValue(0) sampled after EVERY block.
std::vector<Vco1PitchSample> RunVco1PitchTrace(frogg3rs_vst::FroggersPluginProcessor& processor,
                                               EchoingHostSim* host, int latencyBlocks, double seconds) {
    constexpr double kSampleRate = 48000.0;
    constexpr int kBlockSize = 512;
    constexpr long kTickPeriod = 1600;  // 30 Hz at 48 kHz.
    constexpr int kPreTicks = 3;

    processor.setRateAndBufferSizeDetails(kSampleRate, kBlockSize);
    processor.prepareToPlay(kSampleRate, kBlockSize);
    juce::AudioBuffer<float> buffer(2, kBlockSize);
    juce::MidiBuffer midi;

    synth::Parameter& vco1 = processor.ApplicationForTest().Parameters().PageParameter(0, 0);

    const long firstBlock = static_cast<long>(kPreTicks) * kTickPeriod + 1;
    long nextTick = 0;
    long nextBlockTime = firstBlock;
    long blockIx = 0;
    const long endTime = static_cast<long>(seconds * kSampleRate) + firstBlock;

    std::vector<Vco1PitchSample> trace;
    while (true) {
        const long now = std::min(nextTick, nextBlockTime);
        if (now >= endTime) break;
        if (nextTick <= nextBlockTime) {
            if (host != nullptr) host->onMessageThread = true;
            processor.PumpMessageThreadForTest();
            if (host != nullptr) {
                host->onMessageThread = false;
                host->EndTick(blockIx, latencyBlocks);
            }
            nextTick += kTickPeriod;
        } else {
            if (host != nullptr) host->DeliverBefore(blockIx, processor);
            buffer.clear();
            processor.processBlock(buffer, midi);
            ++blockIx;
            nextBlockTime += kBlockSize;
            trace.push_back({vco1.SceneCenter(0), vco1.CachedKnobValue(0)});
        }
    }
    return trace;
}

TEST_CASE(host_echoes_of_the_plugins_own_reports_leave_the_default_patch_in_place) {
    constexpr double kRunSeconds = 10.0;
    constexpr int kLatencyBlocks = 4;  // "four process calls later" -- longer than one 33 ms tick period.

    // Reference: the identical pump/block timeline, nothing echoes a report
    // back.
    frogg3rs_vst::FroggersPluginProcessor referenceProcessor(ScratchDataPaths("pitch_echo_reference"));
    const std::vector<Vco1PitchSample> reference =
        RunVco1PitchTrace(referenceProcessor, /*host=*/nullptr, kLatencyBlocks, kRunSeconds);
    referenceProcessor.releaseResources();

    // Actual: the same timeline, with a host that echoes every report back.
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("pitch_echo_actual"));
    EchoingHostSim host;
    processor.addListener(&host);
    const std::vector<Vco1PitchSample> withEcho = RunVco1PitchTrace(processor, &host, kLatencyBlocks, kRunSeconds);

    REQUIRE_TRUE(withEcho.size() == reference.size());
    constexpr float kTolerance = 1.0e-6f;
    for (std::size_t i = 0; i < withEcho.size(); ++i) {
        REQUIRE_TRUE(std::fabs(withEcho[i].sceneCenter - reference[i].sceneCenter) < kTolerance);
        REQUIRE_TRUE(std::fabs(withEcho[i].cachedKnob - reference[i].cachedKnob) < kTolerance);
    }

    // Positive control: a genuine host write still lands and reads back
    // afterward, with the echo model still wired up on the same processor --
    // this is not "nothing moves because the bridge stopped working."
    juce::AudioProcessorParameter* vco1Param = FindHostParamById(processor, "bank0.slot0");
    REQUIRE_TRUE(vco1Param != nullptr);
    vco1Param->setValue(0.2f);
    juce::AudioBuffer<float> settleBuffer(2, 512);
    juce::MidiBuffer settleMidi;
    for (int i = 0; i < 45; ++i) {
        processor.PumpMessageThreadForTest();
        for (int b = 0; b < 3; ++b) {
            settleBuffer.clear();
            processor.processBlock(settleBuffer, settleMidi);
        }
    }

    synth::Parameter& vco1 = processor.ApplicationForTest().Parameters().PageParameter(0, 0);
    constexpr float kWriteTolerance = 1.0e-4f;
    REQUIRE_TRUE(std::fabs(vco1.SceneCenter(0) - 0.2f) < kWriteTolerance);
    REQUIRE_TRUE(std::fabs(vco1Param->getValue() - 0.2f) < kWriteTolerance);

    std::cout << "  [7.2] VCO1 SceneCenter(0)/CachedKnobValue(0) matched the no-echo reference within 1e-6 across "
              << withEcho.size() << " blocks (~" << kRunSeconds
              << "s); a host write of 0.2 afterward still lands and reads back 0.2.\n";

    processor.removeListener(&host);
    processor.releaseResources();
}

// -- 5. Host automation addressing: bank-scoped writes, never through the
// operator's own visible page --------------------------------------------
// PumpHostParameterBridge() (FroggersPluginProcessor.cpp) resolves a host
// write directly against its own entry's bank (MessageIn::
// ParamSetAbsoluteOnBank -> synth::Bank::HandleSetAbsoluteOnTopLevel, see
// that method's own header comment). It never selects a bank on the shared
// BankSlot and never touches FroggersAppCore::activePageIx_/drillIn_ at
// all. This proves the write reaches its target bank's real parameter
// while the operator's own view -- ActivePageIndex(), the rendered/
// selected page tab, and a page-scoped action (Reset Page) -- all stay on
// the page the OPERATOR is looking at, never the one automation last wrote.
TEST_CASE(host_automation_in_a_non_visible_bank_lands_there_and_leaves_the_operators_page_untouched) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("bank_agreement"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlock = [&] {
        buffer.clear();
        processor.processBlock(buffer, midi);
    };
    // Same "~1.5s settle" shape as the 7.2 round-trip tests above.
    auto pumpAndSettle = [&] {
        for (int i = 0; i < 45; ++i) {
            processor.PumpMessageThreadForTest();
            for (int b = 0; b < 7; ++b) {
                runBlock();
            }
        }
    };

    // FroggersParameterModel::Init() selects bank 0 by default
    // (`slot_->SelectBank(banks_[0])`).
    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == 0);

    // Bank 3, slot 2 -- an arbitrary non-visible target. Bank 0 (the
    // operator's own, active-by-default bank), slot 6 ("Ph.mod 1") is also
    // driven, so the Reset-Page check below has an unambiguous before/after
    // on the bank that action must actually affect. Slot 6 is deliberately
    // NOT one of the Audio bank's slots 0-2/3-5 (ApplyAudioBankOverlay,
    // FroggersModulation.hpp) -- those carry a default-patch modulation
    // overlay of their own, so their post-Reset UIDisplayCenter is not a
    // stable, single constant to assert against.
    constexpr std::size_t kTargetBank = 3;
    constexpr std::size_t kTargetSlot = 2;
    constexpr std::size_t kOperatorSlot = 6;
    juce::AudioProcessorParameter* target = FindHostParamById(processor, "bank3.slot2");
    juce::AudioProcessorParameter* operatorBankTarget = FindHostParamById(processor, "bank0.slot6");
    REQUIRE_TRUE(target != nullptr);
    REQUIRE_TRUE(operatorBankTarget != nullptr);

    constexpr float kHostTarget = 0.81f;
    constexpr float kOperatorBankHostTarget = 0.65f;
    target->setValue(kHostTarget);
    operatorBankTarget->setValue(kOperatorBankHostTarget);
    pumpAndSettle();

    constexpr float kTolerance = 0.01f;
    synth::Parameter& targetCoreParam =
        processor.ApplicationForTest().Parameters().PageParameter(kTargetBank, kTargetSlot);
    synth::Parameter& operatorBankParam =
        processor.ApplicationForTest().Parameters().PageParameter(0, kOperatorSlot);
    REQUIRE_TRUE(std::fabs(targetCoreParam.UIDisplayCenter(0) - kHostTarget) < kTolerance);  // the write landed.
    REQUIRE_TRUE(std::fabs(operatorBankParam.UIDisplayCenter(0) - kOperatorBankHostTarget) < kTolerance);

    // -- The operator's own bank never moved --------------------------------
    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == 0);

    // -- The REAL selection authority (BankSlot::SelectedBank(), published
    // via ParameterManager::PopulateUIState to uiState->banks[].selected)
    // agrees too, and this is SPECIFICALLY what the editor renders:
    // FroggersUiSurface::CurrentPageIndex() (app/FroggersUiSurface.hpp)
    // reads this live state directly, never ActivePageIndex().
    // Read via the SAME BuildTree() call the editor's PortableComponent
    // makes every refresh.
    const synth::ui::NodeTree tree = processor.ApplicationForTest().PortableSurface().BuildTree();
    const synth::ui::Node* targetPageTab =
        FindNodeById(tree, synth_froggers::FroggersNodeIds::PageButton(kTargetBank));
    REQUIRE_TRUE(targetPageTab != nullptr);
    REQUIRE_TRUE(!targetPageTab->selected);  // never flipped to the automated bank.
    const synth::ui::Node* startingPageTab = FindNodeById(tree, synth_froggers::FroggersNodeIds::PageButton(0));
    REQUIRE_TRUE(startingPageTab != nullptr);
    REQUIRE_TRUE(startingPageTab->selected);  // still the operator's own bank.

    // -- Page-scoped action (Reset Page) targets the OPERATOR's bank -------
    // RandomizePage/ResetPage both act on *drillIn_ (FroggersAppCore.hpp),
    // which only ever moves via FroggersAppCore::SelectPage -- not reached
    // anywhere on the host-automation path -- so it stays bound to the real
    // active bank (0) regardless of where automation last wrote. At drill
    // level 0, ResetPage reverts the whole bank via ResetBankToDefaultPatch
    // -> ApplyBankDefaultPatch (FroggersModulation.hpp), which sets each
    // page parameter back to its OWN registered
    // FroggersParamSpec::defaultValue -- read directly from that same
    // in-domain source below, not re-derived or assumed to be 0.0.
    const float kResetPageTarget = synth_froggers::FroggersBankLayouts()[0].params[kOperatorSlot].defaultValue;
    processor.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kResetPage));
    pumpAndSettle();

    REQUIRE_TRUE(std::fabs(operatorBankParam.UIDisplayCenter(0) - kResetPageTarget) < kTolerance);  // reset bank 0.
    REQUIRE_TRUE(std::fabs(targetCoreParam.UIDisplayCenter(0) - kHostTarget) < kTolerance);  // bank 3 untouched.
    REQUIRE_TRUE(std::fabs(target->getValue() - kHostTarget) < kTolerance);  // host readback still agrees.

    std::cout << "  [host automation] wrote bank " << kTargetBank << " slot " << kTargetSlot
              << " -> ActivePageIndex() stayed " << processor.ApplicationForTest().ActivePageIndex()
              << ", and Reset Page reset THAT bank's own parameter (-> "
              << operatorBankParam.UIDisplayCenter(0) << ") while leaving bank " << kTargetBank << " at "
              << targetCoreParam.UIDisplayCenter(0) << ".\n";

    processor.releaseResources();
}

// -- Two banks automated in the same pump must not oscillate the visible
// page -- there is no bank-select message on this path at all any more
// (see PumpHostParameterBridge()'s own header comment), so there is
// nothing left here that could move it, no matter how many banks a single
// pump's worth of host writes touches.
TEST_CASE(host_automation_of_two_banks_in_one_pump_does_not_move_the_visible_page) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("bank_no_oscillate"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlock = [&] {
        buffer.clear();
        processor.processBlock(buffer, midi);
    };
    auto pumpAndSettle = [&] {
        for (int i = 0; i < 45; ++i) {
            processor.PumpMessageThreadForTest();
            for (int b = 0; b < 7; ++b) {
                runBlock();
            }
        }
    };

    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == 0);

    juce::AudioProcessorParameter* targetA = FindHostParamById(processor, "bank2.slot1");
    juce::AudioProcessorParameter* targetB = FindHostParamById(processor, "bank4.slot6");
    REQUIRE_TRUE(targetA != nullptr);
    REQUIRE_TRUE(targetB != nullptr);

    constexpr float kTargetAValue = 0.33f;
    constexpr float kTargetBValue = 0.77f;
    // Both host writes are visible to PumpHostParameterBridge() the SAME
    // pump -- it walks all of hostParams_ in one pass, so this is exactly
    // the "two different banks in one pump" case.
    targetA->setValue(kTargetAValue);
    targetB->setValue(kTargetBValue);
    pumpAndSettle();

    constexpr float kTolerance = 0.01f;
    synth::Parameter& coreA = processor.ApplicationForTest().Parameters().PageParameter(2, 1);
    synth::Parameter& coreB = processor.ApplicationForTest().Parameters().PageParameter(4, 6);
    REQUIRE_TRUE(std::fabs(coreA.UIDisplayCenter(0) - kTargetAValue) < kTolerance);  // both writes landed.
    REQUIRE_TRUE(std::fabs(coreB.UIDisplayCenter(0) - kTargetBValue) < kTolerance);

    // -- Neither write, nor their combination, moved the visible page ------
    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == 0);
    const synth::ui::NodeTree tree = processor.ApplicationForTest().PortableSurface().BuildTree();
    REQUIRE_TRUE(FindNodeById(tree, synth_froggers::FroggersNodeIds::PageButton(0))->selected);
    REQUIRE_TRUE(!FindNodeById(tree, synth_froggers::FroggersNodeIds::PageButton(2))->selected);
    REQUIRE_TRUE(!FindNodeById(tree, synth_froggers::FroggersNodeIds::PageButton(4))->selected);

    std::cout << "  [no oscillation] bank2.slot1=" << coreA.UIDisplayCenter(0) << ", bank4.slot6="
              << coreB.UIDisplayCenter(0) << ", ActivePageIndex() stayed "
              << processor.ApplicationForTest().ActivePageIndex() << " throughout.\n";

    processor.releaseResources();
}

// -- An open modulation drilldown survives a cross-bank host write --------
// The operator's own bank (0) is drilled into one of its own parameters; a
// host write lands in a DIFFERENT bank (3). Since that write never selects
// a bank and never touches FroggersAppCore::drillIn_ (see
// PumpHostParameterBridge()'s own header comment), the open drilldown must
// still be open, on the same selected parameter, afterward.
TEST_CASE(open_modulation_drilldown_survives_a_cross_bank_host_write) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("drilldown_survives_cross_bank"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlock = [&] {
        buffer.clear();
        processor.processBlock(buffer, midi);
    };
    auto pumpAndSettle = [&] {
        for (int i = 0; i < 45; ++i) {
            processor.PumpMessageThreadForTest();
            for (int b = 0; b < 7; ++b) {
                runBlock();
            }
        }
    };

    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == 0);

    // Drill into bank 0's own slot 5 -- the real operator press seam
    // (a dispatched kEncoderPress action, applied by
    // FroggersAppCore::ApplyAppCommand on the very next block; see
    // FroggersModulation.hpp's FroggersModulationDrillIn::PressEncoder()).
    constexpr std::size_t kDrilledSlot = 5;
    processor.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::WithValue(synth_froggers::FroggersActions::kEncoderPress, std::to_string(kDrilledSlot)));
    runBlock();

    synth::Bank& bank0 = processor.ApplicationForTest().ActiveDrillIn().BankRef();
    synth::Parameter& drilledParam = processor.ApplicationForTest().Parameters().PageParameter(0, kDrilledSlot);
    REQUIRE_TRUE(bank0.ShowingModulation());
    REQUIRE_TRUE(bank0.SelectedParameter() == &drilledParam);
    REQUIRE_TRUE(processor.ApplicationForTest().ActiveDrillIn().Level() == 1);

    // -- Cross-bank host write ----------------------------------------------
    juce::AudioProcessorParameter* target = FindHostParamById(processor, "bank3.slot2");
    REQUIRE_TRUE(target != nullptr);
    constexpr float kHostTarget = 0.81f;
    target->setValue(kHostTarget);
    pumpAndSettle();

    constexpr float kTolerance = 0.01f;
    synth::Parameter& targetCoreParam = processor.ApplicationForTest().Parameters().PageParameter(3, 2);
    REQUIRE_TRUE(std::fabs(targetCoreParam.UIDisplayCenter(0) - kHostTarget) < kTolerance);  // the write landed.

    // -- The drilldown is untouched -----------------------------------------
    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == 0);
    REQUIRE_TRUE(bank0.ShowingModulation());
    REQUIRE_TRUE(bank0.SelectedParameter() == &drilledParam);
    REQUIRE_TRUE(processor.ApplicationForTest().ActiveDrillIn().Level() == 1);

    std::cout << "  [drilldown survives] bank 3 slot 2 automated to " << kHostTarget
              << "; bank 0's drilldown on slot " << kDrilledSlot << " is still open.\n";

    processor.releaseResources();
}

// -- THE IMPORTANT CASE: a same-bank host write during a drilldown must
// land on the TOP-LEVEL parameter, never on the modulation-depth cell the
// SAME physical encoder maps to while drilled in --------------------------
// The operator's own bank (0) is drilled into slot 5's modulation view;
// that view remaps EVERY physical encoder (Bank::OpenModulationView,
// External/Sheaf/projects/synth/src/ParameterModulation.cpp) to a
// modulation-depth cell, including slot 0 -- the position this test then
// automates. Removing the MessageIn::SelectParamBank push -- it
// used to force the bank's visible page back to top level as a side effect
// -- puts this case at risk: MessageIn::ParamSetAbsoluteOnBank must resolve
// against bankIx's own TOP-LEVEL mapping (synth::Bank::
// HandleSetAbsoluteOnTopLevel) regardless of what the bank currently has
// visible, or the write would silently land on whatever depth cell slot 0
// happens to show instead.
TEST_CASE(host_automation_of_the_viewed_banks_own_parameter_lands_on_top_level_not_the_drilldowns_depth_cell) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("same_bank_write_during_drilldown"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlock = [&] {
        buffer.clear();
        processor.processBlock(buffer, midi);
    };
    auto pumpAndSettle = [&] {
        for (int i = 0; i < 45; ++i) {
            processor.PumpMessageThreadForTest();
            for (int b = 0; b < 7; ++b) {
                runBlock();
            }
        }
    };

    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == 0);

    // Drill into slot 5 -- distinct from slot 0, the position this test
    // writes below, so top-level and depth-cell targets are unambiguously
    // different parameters.
    constexpr std::size_t kDrilledSlot = 5;
    processor.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::WithValue(synth_froggers::FroggersActions::kEncoderPress, std::to_string(kDrilledSlot)));
    runBlock();

    synth::Bank& bank0 = processor.ApplicationForTest().ActiveDrillIn().BankRef();
    synth::Parameter& drilledParam = processor.ApplicationForTest().Parameters().PageParameter(0, kDrilledSlot);
    REQUIRE_TRUE(bank0.ShowingModulation());
    REQUIRE_TRUE(bank0.SelectedParameter() == &drilledParam);

    // Slot 0's own physical encoder now shows the drilled-in parameter's
    // modulation-depth cell for modulator 0 (Random S&H 1 -- registered
    // `connected=true` unconditionally, FroggersModulation.hpp's
    // RegisterSources(), so this cell is always materialized, never null).
    synth::Parameter* depthCellAtSlot0 = drilledParam.ModulationDepthParameter(0);
    REQUIRE_TRUE(depthCellAtSlot0 != nullptr);
    REQUIRE_TRUE(bank0.VisibleParameter(0) == depthCellAtSlot0);
    const float depthBefore = depthCellAtSlot0->UIDisplayCenter(0);

    synth::Parameter& topLevelSlot0Param = processor.ApplicationForTest().Parameters().PageParameter(0, 0);
    const float topLevelBefore = topLevelSlot0Param.UIDisplayCenter(0);

    // -- Automate slot 0, in THIS same, currently-drilled-into bank --------
    juce::AudioProcessorParameter* target = FindHostParamById(processor, "bank0.slot0");
    REQUIRE_TRUE(target != nullptr);
    constexpr float kHostTarget = 0.81f;
    // An unambiguous positive control: the target is far
    // from both the top-level parameter's and the depth cell's own current
    // values, so whichever one actually moved is unmistakable.
    REQUIRE_TRUE(std::fabs(topLevelBefore - kHostTarget) > 0.1f);
    REQUIRE_TRUE(std::fabs(depthBefore - kHostTarget) > 0.1f);
    target->setValue(kHostTarget);
    pumpAndSettle();

    constexpr float kTolerance = 0.01f;
    // The write landed on the TOP-LEVEL parameter...
    REQUIRE_TRUE(std::fabs(topLevelSlot0Param.UIDisplayCenter(0) - kHostTarget) < kTolerance);
    // ...and the depth cell the drilldown shows at that same physical
    // position is untouched.
    REQUIRE_TRUE(std::fabs(depthCellAtSlot0->UIDisplayCenter(0) - depthBefore) < kTolerance);
    // The drilldown itself is still exactly where it was.
    REQUIRE_TRUE(bank0.ShowingModulation());
    REQUIRE_TRUE(bank0.SelectedParameter() == &drilledParam);

    std::cout << "  [top-level not depth-cell] bank0.slot0 automated to " << kHostTarget << " -> top-level="
              << topLevelSlot0Param.UIDisplayCenter(0) << " (target), depth cell stayed "
              << depthCellAtSlot0->UIDisplayCenter(0) << " (was " << depthBefore << ").\n";

    processor.releaseResources();
}

// -- POSITIVE CONTROL: the operator's OWN page-select action does move the
// visible page -- without this, every "the page did not move" assertion
// above would prove only that nothing moves anything.
TEST_CASE(operator_selecting_a_page_does_move_the_visible_page) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("operator_bank_select_moves_page"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlock = [&] {
        buffer.clear();
        processor.processBlock(buffer, midi);
    };

    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == 0);

    constexpr std::size_t kOperatorTargetPage = 4;
    // The exact same public seam FroggersUiSurface.hpp's own page buttons
    // call (app/FroggersUiSurface.hpp's `HandleAction`).
    processor.ApplicationForTest().PortableSurface().DispatchAction(synth::ui::Action::WithValue(
        synth_froggers::FroggersActions::kPageSelect, std::to_string(kOperatorTargetPage)));
    runBlock();  // ApplyAppCommand() applies the press -- ActivePageIndex() itself moves this block.
    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == kOperatorTargetPage);

    // BuildTree() below reads synth::ParameterManager::UIState, which
    // Engine::ProcessBlock() only re-publishes every uiPublishInterval_
    // blocks (Engine.hpp's own UI-state publish throttle) -- run a handful
    // more blocks so at least one publish has definitely landed before
    // reading it.
    for (int i = 0; i < 10; ++i) {
        runBlock();
    }
    const synth::ui::NodeTree tree = processor.ApplicationForTest().PortableSurface().BuildTree();
    REQUIRE_TRUE(FindNodeById(tree, synth_froggers::FroggersNodeIds::PageButton(kOperatorTargetPage))->selected);
    REQUIRE_TRUE(!FindNodeById(tree, synth_froggers::FroggersNodeIds::PageButton(0))->selected);

    std::cout << "  [positive control] page select(" << kOperatorTargetPage << ") -> ActivePageIndex()="
              << processor.ApplicationForTest().ActivePageIndex() << ".\n";

    processor.releaseResources();
}

// -- 6. Plugin-mode surface tree, end-to-end through the REAL processor
// ----------------------------------------------------------------------------
// The existing plugin_mode_transport_row_thins_to_freeze_and_label_only
// test above already proves FroggersUiSurface's OWN branching logic is
// correct GIVEN pluginHostMode_ == true, using a bare, hand-constructed
// surface THIS FILE sets the flag on directly (BuildFroggersTree()). What
// that test cannot prove -- because it never constructs a real
// FroggersPluginProcessor at all -- is that PRODUCTION actually calls
// SetPluginHostMode(true) anywhere (FroggersPluginProcessor.cpp's
// constructor is its first production caller). This test drives the REAL
// processor and reads the REAL engine_.Application().PortableSurface() --
// the exact instance the editor's PortableComponent renders -- to close
// that gap, and combines it with an ENGAGED host clock (EngagedClockFixture,
// already defined above for the teardown tests) to additionally prove the
// BPM control's "display-only while slaved" rendering (governed entirely by
// the context's sync configuration, read in AppendBpmControl() in
// app/FroggersUiSurface.hpp, independent of pluginHostMode_ itself) still works correctly
// for a plugin-hosted surface. Extends, not duplicates, the branching-logic
// coverage above.
TEST_CASE(production_processor_surface_is_plugin_mode_with_bpm_display_only_while_host_tempo_engaged) {
    EngagedClockFixture fixture("plugin_mode_surface_tree");
    fixture.EngageAt(128.0);

    const synth::ui::NodeTree tree = fixture.processor.ApplicationForTest().PortableSurface().BuildTree();

    // -- Plugin-mode row shape: belt-and-suspenders confirmation of the
    // branching-logic proof above, now through the REAL production object
    // graph.
    const synth::ui::Node* row = FindNodeById(tree, synth_froggers::FroggersNodeIds::kTransportRow);
    REQUIRE_TRUE(row != nullptr);
    // The input select and LooP joined Freeze/its label -- see
    // plugin_mode_transport_row_thins_to_freeze_and_label_only's own
    // updated comment for why.
    REQUIRE_TRUE(row->children.size() == 4);
    REQUIRE_TRUE(row->children[0].value == synth_froggers::FroggersNodeIds::kFreeze);
    REQUIRE_TRUE(row->children[1].value == synth_froggers::FroggersNodeIds::kFreezeLabel);
    REQUIRE_TRUE(row->children[2].value == synth_froggers::FroggersNodeIds::kLoopButton);
    REQUIRE_TRUE(row->children[3].value == synth_froggers::FroggersNodeIds::kInputSelect);
    REQUIRE_TRUE(FindNodeById(tree, synth_froggers::FroggersNodeIds::kPlay) == nullptr);
    REQUIRE_TRUE(FindNodeById(tree, synth_froggers::FroggersNodeIds::kStop) == nullptr);
    REQUIRE_TRUE(FindNodeById(tree, synth_froggers::FroggersNodeIds::kRecord) == nullptr);
    const synth::ui::Node* freezeLabel = FindNodeById(tree, synth_froggers::FroggersNodeIds::kFreezeLabel);
    REQUIRE_TRUE(freezeLabel != nullptr && freezeLabel->text == "FREEZE");

    // -- BPM display-only while host-tempo-slaved (the governing explicit
    // requirement) -- AppendBpmControl() emits a StatusText (not a Slider)
    // while the context's sync configuration reads receiveClock true.
    const synth::ui::Node* bpm = FindNodeById(tree, synth_froggers::FroggersNodeIds::kBpm);
    REQUIRE_TRUE(bpm != nullptr);
    REQUIRE_TRUE(bpm->kind == synth::ui::NodeKind::StatusText);

    fixture.processor.releaseResources();
    fixture.processor.setPlayHead(nullptr);
    std::cout << "  [8.2] production processor's surface: plugin-mode transport row + BPM StatusText \""
              << bpm->text << "\" while host-tempo-slaved.\n";
}

// -- Pre-audio editor rendering ----------------------------------------------
// A DAW may open a plugin's editor before ever calling processBlock() -- the
// operator drops the plugin on a track and looks at it before pressing
// play. Parameter controls must already show their real values at that
// moment, not blank/default-looking ones. The seam that makes this possible
// is engine_.MessageThreadTick()'s own claim-and-publish of
// ParameterManager::UIState (the vendored External/Sheaf Engine.hpp), which
// runs from this plugin's timerCallback() -- the SAME function
// PumpMessageThreadForTest() drives -- independently of
// processBlock()'s own (audio-thread-only) publish. This test never calls
// processBlock() at all.
TEST_CASE(editor_surface_renders_real_parameter_values_before_any_process_block_call) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("pre_audio_render"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    // Positive control: push a page parameter to a value distinctly away
    // from both its own registered default AND the grid's background-arc
    // midpoint (0.5, drawn for every cell regardless of state) -- directly
    // on the core Parameter object, via Parameter::HandleSetAbsolute (the
    // SAME call a host-automation write or an operator's encoder turn
    // ultimately makes, ParameterModulation.cpp) followed by directly
    // driving Parameter::ProcessSample() itself, NOT
    // processor.processBlock(): this settles UIDisplayCenter()'s own
    // one-pole slew toward the new target entirely off the audio pump, the
    // exact technique the vendored External/Sheaf library's own pre-audio-
    // population test uses (engine_tests.cpp,
    // engine_message_thread_populates_ui_state_before_audio_ever_runs:
    // "with NO engine.ProcessBlock(...) call anywhere in this test").
    // Bank 0 is already the visible/active bank by default (no bank-select
    // pump needed). Slot 6 ("Ph.mod 1"), not slots 0-2/3-5: those carry the
    // Audio bank's own default-patch modulation overlay
    // (ApplyAudioBankOverlay, FroggersModulation.hpp -- see this file's own
    // host_automation_in_a_non_visible_bank_lands_there_and_leaves_the_
    // operators_page_untouched comment on why that makes their
    // UIDisplayCenter not a single stable constant to target).
    constexpr std::size_t kBank = 0;
    constexpr std::size_t kSlot = 6;
    constexpr float kNonDefaultTarget = 0.8f;
    synth::Parameter& probe = processor.ApplicationForTest().Parameters().PageParameter(kBank, kSlot);
    const float defaultValue = synth_froggers::FroggersBankLayouts()[kBank].params[kSlot].defaultValue;
    REQUIRE_TRUE(std::fabs(kNonDefaultTarget - defaultValue) > 0.2f);   // distinctly non-default.
    REQUIRE_TRUE(std::fabs(kNonDefaultTarget - 0.5f) > 0.2f);           // distinctly off the background arc too.
    probe.HandleSetAbsolute(probe.Group().Manager().Scene(), kNonDefaultTarget);
    constexpr std::uint64_t kSettleSamples = 20000;
    for (std::uint64_t sample = 0; sample < kSettleSamples; ++sample) {
        probe.ProcessSample(sample);
    }
    constexpr float kTolerance = 0.01f;
    REQUIRE_TRUE(std::fabs(probe.UIDisplayCenter(0) - kNonDefaultTarget) < kTolerance);  // settled pre-audio; sanity only.

    // The only pump this test ever runs -- no processBlock() call anywhere
    // in this test. PumpMessageThreadForTest() is timerCallback() itself
    // (this file's own header comment's "Transport edges" section), which fires
    // engine_.MessageThreadTick() first, the claim-and-publish seam under
    // test here.
    processor.PumpMessageThreadForTest();

    // The rendered tree: the SAME BuildTree() call the editor's
    // PortableComponent makes every refresh (see
    // host_automation_in_a_non_visible_bank_lands_there_and_leaves_the_
    // operators_page_untouched's own comment on this).
    const synth::ui::NodeTree tree = processor.EditorSurface().BuildTree();
    const synth::ui::Node* encoder = FindNodeById(tree, synth_froggers::FroggersNodeIds::Encoder(kSlot));
    REQUIRE_TRUE(encoder != nullptr);
    // AppendEncoderCell()'s Draw lambda returns an EMPTY command list for a
    // disconnected cell (BuildEncoderDrawCommands' own early return,
    // EncoderDraw.hpp) -- i.e. exactly the blank surface a never-populated
    // UIState renders. Real content here is already evidence the cell
    // published as connected, not merely that a node with this id exists.
    REQUIRE_TRUE(!encoder->drawCommands.empty());

    // Real VALUE, not just presence: the ring's motion-indicator layers
    // (AppendMotionIndicator, EncoderDraw.hpp) each draw a thin Arc
    // SYMMETRIC around the current value via
    // EncoderGeometry::ValueToArcAngle(), a pure linear map -- so the
    // midpoint of any one layer's start/end angle is exactly
    // ValueToArcAngle(value), independent of cell size or display spread
    // (the settle loop above already drove that residual toward 0 too, the
    // same one-pole tracking UIDisplayCenter() itself converges through).
    // Counting these proves the rendered ring reflects kNonDefaultTarget
    // specifically, not a stale or blank state that happened to still
    // produce SOME arcs.
    const float expectedAngle = synth::ui::EncoderGeometry::ValueToArcAngle(kNonDefaultTarget);
    int matchingArcs = 0;
    for (const synth::ui::DrawCommand& command : encoder->drawCommands) {
        if (command.kind != synth::ui::DrawCommand::Kind::Arc) {
            continue;
        }
        const float midAngle = (command.startRadians + command.endRadians) * 0.5f;
        if (std::fabs(midAngle - expectedAngle) < 1e-3f) {
            ++matchingArcs;
        }
    }
    // Five arcs land on the value's own angle with no active modulation
    // depths (this cell's own state): the min/max range arc collapses to a
    // single point AT the value (currentMinValues_==currentMaxValues_==
    // value, EncoderDraw.hpp's own AppendArcWithSwitchGaps call for it),
    // plus AppendMotionIndicator's four layers (outline/outer/mid/core),
    // all drawn at the identical start/end angle pair. The grid's own
    // full-circle background track (0..1) never matches (its own midpoint
    // is angle(0.5), asserted distinctly off above).
    REQUIRE_TRUE(matchingArcs == 5);

    std::cout << "  [pre-audio render] bank0.slot6 set to " << kNonDefaultTarget << " (default " << defaultValue
              << ") pre-audio; one message-thread pump alone rendered " << matchingArcs
              << " ring arcs at the matching angle, with no processBlock() call.\n";

    processor.releaseResources();
}

// -- DAW session-state persistence -------------------------------------------
// Four properties, each its own TEST_CASE below:
//   1. Round trip: host-automated values survive getStateInformation() ->
//      setStateInformation() on a FRESH processor, at both the parameter
//      authority and the host-parameter readback.
//   1b. Storage growth: a restored document whose depths need more storage
//      than a fresh instance already has still comes back whole --
//      PumpStatePersistence() provisions that storage before it pushes the
//      restore, the same way PatchManager::LoadPatchVersion provisions an
//      on-disk Load.
//   2. Parameter-model growth: a stored document with fewer keys than the
//      current model leaves the missing ones at default; a stored document
//      with a key the current model does not recognize is tolerated, not
//      rejected.
//   3. No write-through: a save/restore cycle never touches the shared
//      data root's patches directory, with a positive control proving the
//      detector used below actually can see a write into that directory.

// Drives `processor` through enough message-thread pumps and audio blocks
// for a host-parameter write (or a session-state restore, which lands on
// the SAME per-block patch-bus drain, DrainPatchInputBus() inside
// engine_.ProcessBlock()) to fully apply and settle -- same budget as the
// existing host_write_round_trips_through_the_core_parameter_authority
// test above, reused rather than re-derived.
void PumpAndSettle(frogg3rs_vst::FroggersPluginProcessor& processor, juce::AudioBuffer<float>& buffer,
                   juce::MidiBuffer& midi) {
    for (int i = 0; i < 45; ++i) {
        processor.PumpMessageThreadForTest();
        for (int b = 0; b < 7; ++b) {
            buffer.clear();
            processor.processBlock(buffer, midi);
        }
    }
}

// Parses `patchJsonText` (a full "sheaf.synth.patch" document, e.g. from
// getStateInformation()) and returns a document with the SAME schema/
// patchName whose parameterValues object carries only the keys named in
// `keepNames` -- every other real parameter this build knows about is
// simply absent, standing in for "a session saved before those parameters
// existed." Each kept value is copied by reference from the original
// document (both live in the same fresh arena here), so its internal shape
// is exactly what a real save produces -- never hand-rolled.
std::string BuildPatchTextWithOnlyTheseParameterKeys(const std::string& patchJsonText,
                                                     const std::vector<std::string>& keepNames) {
    // Room for the whole saved patch, LooP included; production restores
    // grow their arena instead (PumpStatePersistence).
    synth::JsonArena arena(1024 * 1024);
    synth::JSON original = arena.Loads(patchJsonText.c_str());
    REQUIRE_TRUE(!original.IsNull());
    synth::JSON originalValues = original.Get("parameterValues");
    REQUIRE_TRUE(!originalValues.IsNull());

    synth::JSON trimmedValues = arena.Object();
    for (const std::string& name : keepNames) {
        synth::JSON value = originalValues.Get(name.c_str());
        REQUIRE_TRUE(!value.IsNull());
        trimmedValues.SetNew(name.c_str(), value);
    }

    // A fresh top-level object, not `original` with parameterValues
    // overwritten in place: JSON::SetNew() always APPENDS a member
    // (Json.hpp's own implementation -- no existing-key search), so
    // calling it again for a key `original` already has (parameterValues
    // itself) would leave TWO same-named members on one object rather than
    // replacing the first -- and JSON::Get() returns the FIRST match, so
    // the untrimmed original would keep winning silently. Every field
    // below is set exactly once, so no such duplicate can arise here.
    synth::JSON result = arena.Object();
    result.SetNew("schema", original.Get("schema"));
    result.SetNew("schemaVersion", original.Get("schemaVersion"));
    result.SetNew("patchName", original.Get("patchName"));
    result.SetNew("parameterValues", trimmedValues);

    char* dumped = result.Dumps(JSON_ENCODE_ANY);
    REQUIRE_TRUE(dumped != nullptr);
    std::string text(dumped);
    std::free(dumped);
    return text;
}

// Parses `patchJsonText` and returns a document identical to it except for
// one extra parameterValues key no real parameter is ever named --
// standing in for "a session saved by a build with a bank/slot this one
// predates." The extra value's shape does not matter: ParameterManager::
// LoadParameterValuesFromJSON (ParameterModulation.cpp) looks a key up by
// name first and, on a miss, skips straight to the next member without
// ever reading the value.
std::string BuildPatchTextWithAnExtraUnknownParameterKey(const std::string& patchJsonText) {
    // Room for the whole saved patch, LooP included; production restores
    // grow their arena instead (PumpStatePersistence).
    synth::JsonArena arena(1024 * 1024);
    synth::JSON root = arena.Loads(patchJsonText.c_str());
    REQUIRE_TRUE(!root.IsNull());
    synth::JSON values = root.Get("parameterValues");
    REQUIRE_TRUE(!values.IsNull());
    values.SetNew("Bank9000 Future Slot 99", arena.Object());

    char* dumped = root.Dumps(JSON_ENCODE_ANY);
    REQUIRE_TRUE(dumped != nullptr);
    std::string result(dumped);
    std::free(dumped);
    return result;
}

// Parses `patchJsonText` and returns an equivalent document with no
// "sessionExtras" key at all -- standing in for a session saved by a build
// that predates that key, as opposed to one that has it. Built the same
// "fresh top-level object, each field set exactly once" way as
// BuildPatchTextWithOnlyTheseParameterKeys above, for the same reason (SetNew
// always appends; overwriting an existing key in place would leave a
// duplicate rather than replacing it).
std::string BuildPatchTextWithoutSessionExtras(const std::string& patchJsonText) {
    // Room for the whole saved patch, LooP included; production restores
    // grow their arena instead (PumpStatePersistence).
    synth::JsonArena arena(1024 * 1024);
    synth::JSON original = arena.Loads(patchJsonText.c_str());
    REQUIRE_TRUE(!original.IsNull());

    synth::JSON result = arena.Object();
    result.SetNew("schema", original.Get("schema"));
    result.SetNew("schemaVersion", original.Get("schemaVersion"));
    result.SetNew("patchName", original.Get("patchName"));
    result.SetNew("parameterValues", original.Get("parameterValues"));

    char* dumped = result.Dumps(JSON_ENCODE_ANY);
    REQUIRE_TRUE(dumped != nullptr);
    std::string text(dumped);
    std::free(dumped);
    return text;
}

// Parses `patchJsonText` (a real save, carrying a midiInstrument section and
// a full sessionExtras object) and returns a document identical to it except
// that its sessionExtras carries no "controllerRows" key -- standing in for
// a plugin version that read the standalone's own controller rows into its
// own snapshot rather than setting them up itself (the defect
// unmarked_state_restores_sound_and_input_and_no_controller_rows proves a
// restore no longer falls for). freezeLatched/"visibleBankIndex"/
// inputSelection are kept, matching that earlier plugin's own snapshot
// shape; schema/schemaVersion/patchName/parameterValues/midiInstrument are
// copied by reference from `original`, the same "fresh top-level object,
// each field set exactly once" construction BuildPatchTextWithoutSessionExtras
// above uses.
std::string BuildPatchTextWithoutControllerRowsMark(const std::string& patchJsonText) {
    // Room for the whole saved patch, LooP included; production restores
    // grow their arena instead (PumpStatePersistence).
    synth::JsonArena arena(1024 * 1024);
    synth::JSON original = arena.Loads(patchJsonText.c_str());
    REQUIRE_TRUE(!original.IsNull());
    synth::JSON originalExtras = original.Get("sessionExtras");
    REQUIRE_TRUE(!originalExtras.IsNull());

    synth::JSON trimmedExtras = arena.Object();
    trimmedExtras.SetNew("freezeLatched", originalExtras.Get("freezeLatched"));
    trimmedExtras.SetNew("visibleBankIndex", originalExtras.Get("visibleBankIndex"));
    trimmedExtras.SetNew("inputSelection", originalExtras.Get("inputSelection"));

    synth::JSON result = arena.Object();
    result.SetNew("schema", original.Get("schema"));
    result.SetNew("schemaVersion", original.Get("schemaVersion"));
    result.SetNew("patchName", original.Get("patchName"));
    result.SetNew("parameterValues", original.Get("parameterValues"));
    result.SetNew("midiInstrument", original.Get("midiInstrument"));
    result.SetNew("sessionExtras", trimmedExtras);

    char* dumped = result.Dumps(JSON_ENCODE_ANY);
    REQUIRE_TRUE(dumped != nullptr);
    std::string text(dumped);
    std::free(dumped);
    return text;
}

// Builds a source processor on its own scratch root, moves one host
// parameter to `target`, settles, saves, and returns the saved state with
// "sessionExtras" stripped out -- shared setup for the two legacy-blob tests
// below, which differ only in what the RESTORE target's Freeze latch starts
// at. The caller already knows `hostParamId`/`target` (it chose them), so it
// asserts the parameter round trip itself; this only builds the blob.
std::string BuildLegacyBlobWithOneParameterMoved(const char* scratchName, const char* hostParamId, float target) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths(scratchName));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;

    juce::AudioProcessorParameter* hostParam = FindHostParamById(source, hostParamId);
    REQUIRE_TRUE(hostParam != nullptr);
    hostParam->setValue(target);
    PumpAndSettle(source, sourceBuffer, midi);

    juce::MemoryBlock fullState;
    source.getStateInformation(fullState);
    source.releaseResources();
    const std::string fullText(static_cast<const char*>(fullState.getData()), fullState.getSize());
    return BuildPatchTextWithoutSessionExtras(fullText);
}

// Every regular file under `root`, as "path:size:mtime" lines, sorted and
// joined -- two snapshots compare equal iff the tree is the same set of
// files with the same content-relevant metadata (a content change without
// a size change is not a case any code path under test here can produce:
// every write in this file is a whole-file create, never an in-place
// edit).
std::string SnapshotDirectoryTree(const std::filesystem::path& root) {
    std::vector<std::string> entries;
    if (std::filesystem::exists(root)) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
            if (!entry.is_regular_file()) {
                continue;
            }
            // static_cast to long long: file_time_type's duration rep is a
            // 128-bit integer on this platform (libc++), which has no
            // operator<< overload -- a 64-bit truncation is exactly as
            // sufficient here as the full width, since this value is only
            // ever compared for equality within one test run, never parsed
            // back or compared across runs.
            std::ostringstream oss;
            oss << entry.path().string() << ":" << entry.file_size() << ":"
                << static_cast<long long>(entry.last_write_time().time_since_epoch().count());
            entries.push_back(oss.str());
        }
    }
    std::sort(entries.begin(), entries.end());
    std::ostringstream combined;
    for (const std::string& line : entries) {
        combined << line << "\n";
    }
    return combined.str();
}

// -- 1. Round trip ------------------------------------------------------------
TEST_CASE(state_information_round_trips_through_a_fresh_processor) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_roundtrip_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;

    // Two distinct, non-default targets on two different banks, written
    // through the SAME host-automation path a DAW would use (also
    // exercises the SelectParamBank pre-step, like the existing
    // host_write_round_trips_through_the_core_parameter_authority test
    // above).
    juce::AudioProcessorParameter* targetA = FindHostParamById(source, "bank1.slot4");
    juce::AudioProcessorParameter* targetB = FindHostParamById(source, "bank4.crispy");
    REQUIRE_TRUE(targetA != nullptr && targetB != nullptr);
    constexpr float kTargetA = 0.85f;
    constexpr float kTargetB = 0.2f;
    targetA->setValue(kTargetA);
    targetB->setValue(kTargetB);
    PumpAndSettle(source, sourceBuffer, midi);

    // Assert at the authority BEFORE saving -- so the restore assertion
    // below is against a known, real value, not against the host write's
    // own target (which would pass even if getStateInformation() captured
    // something unrelated to the authority).
    synth_froggers::FroggersParameterModel& sourceModel = source.ApplicationForTest().Parameters();
    constexpr float kTolerance = 0.01f;
    REQUIRE_TRUE(std::fabs(sourceModel.PageParameter(1, 4).UIDisplayCenter(0) - kTargetA) < kTolerance);
    REQUIRE_TRUE(std::fabs(sourceModel.Crispy(4).UIDisplayCenter(0) - kTargetB) < kTolerance);

    juce::MemoryBlock state;
    source.getStateInformation(state);
    REQUIRE_TRUE(state.getSize() > 0);
    source.releaseResources();

    // A FRESH processor, its own scratch root -- a restore must not depend
    // on any process-wide state left behind by `source`.
    frogg3rs_vst::FroggersPluginProcessor fresh(ScratchDataPaths("state_roundtrip_restore"));
    fresh.setRateAndBufferSizeDetails(48000.0, 256);
    fresh.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> freshBuffer(2, 256);
    synth_froggers::FroggersParameterModel& freshModel = fresh.ApplicationForTest().Parameters();

    // Defaults confirmed different from the saved targets FIRST, so the
    // restore assertion below cannot pass by accident (e.g. a no-op
    // setStateInformation() that leaves defaults in place).
    REQUIRE_TRUE(std::fabs(freshModel.PageParameter(1, 4).UIDisplayCenter(0) - kTargetA) > 0.05f);

    fresh.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(fresh, freshBuffer, midi);

    // The authority itself restored -- not this bridge's own shadow/uiState
    // mirror (same "assert at the real Parameter, not the bridge" idiom the
    // existing host-write round-trip test above uses).
    REQUIRE_TRUE(std::fabs(freshModel.PageParameter(1, 4).UIDisplayCenter(0) - kTargetA) < kTolerance);
    REQUIRE_TRUE(std::fabs(freshModel.Crispy(4).UIDisplayCenter(0) - kTargetB) < kTolerance);

    // The host parameters read back the SAME restored values -- the bridge
    // relays the restored authority (an ordinary core-side change, from its
    // own point of view), it is never written directly (see
    // PumpStatePersistence()'s own comment, FroggersPluginProcessor.cpp).
    juce::AudioProcessorParameter* freshTargetA = FindHostParamById(fresh, "bank1.slot4");
    juce::AudioProcessorParameter* freshTargetB = FindHostParamById(fresh, "bank4.crispy");
    REQUIRE_TRUE(freshTargetA != nullptr && freshTargetB != nullptr);
    REQUIRE_TRUE(std::fabs(freshTargetA->getValue() - kTargetA) < kTolerance);
    REQUIRE_TRUE(std::fabs(freshTargetB->getValue() - kTargetB) < kTolerance);

    fresh.releaseResources();

    std::cout << "  [state] round trip: bank1.slot4=" << kTargetA << ", bank4.crispy=" << kTargetB
              << " survived getStateInformation() -> setStateInformation() on a fresh processor, at the "
                 "authority and the host readback.\n";
}

// -- 1b. Storage growth ---------------------------------------------------------
// Froggers reserves a full press's worth (kDepthParameterStorageCapacity) as
// the group's watermark, the same size as the launch batch, so a fresh
// processor's own available storage sits right at the watermark with zero
// slack: restoring a document that names any real number of modulation
// depths already leaves a fresh target short unless something provisions
// for it first. PumpStatePersistence() does, the same call
// PatchManager::LoadPatchVersion makes for an on-disk Load, before either
// one pushes the parsed document as a LoadFromJSON message.
// froggers-loop-page, "A session round-trips": every LooP knob off its
// default, with the default modulation present, reads back after a host
// saves and restores the session, and so does every other parameter.
TEST_CASE(a_session_round_trips_every_loop_knob) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("loop_roundtrip_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;
    std::array<float, 16> targets{};
    for (std::size_t slot = 0; slot < 16; ++slot) {
        targets[slot] = 0.1f + 0.05f * static_cast<float>(slot);
        juce::AudioProcessorParameter* p = FindHostParamById(source, "loop.slot" + std::to_string(slot));
        REQUIRE_TRUE(p != nullptr);
        p->setValue(targets[slot]);
    }
    juce::AudioProcessorParameter* page = FindHostParamById(source, "bank2.slot3");
    page->setValue(0.66f);
    PumpAndSettle(source, sourceBuffer, midi);
    synth_froggers::FroggersParameterModel& sourceModel = source.ApplicationForTest().Parameters();
    for (std::size_t slot = 0; slot < 16; ++slot)
        REQUIRE_TRUE(std::fabs(sourceModel.LoopParameterAtSlot(slot).UIDisplayCenter(0) - targets[slot]) < 0.01f);
    juce::MemoryBlock state;
    source.getStateInformation(state);
    source.releaseResources();

    frogg3rs_vst::FroggersPluginProcessor fresh(ScratchDataPaths("loop_roundtrip_restore"));
    fresh.setRateAndBufferSizeDetails(48000.0, 256);
    fresh.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> freshBuffer(2, 256);
    fresh.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(fresh, freshBuffer, midi);
    synth_froggers::FroggersParameterModel& freshModel = fresh.ApplicationForTest().Parameters();
    for (std::size_t slot = 0; slot < 16; ++slot) {
        REQUIRE_TRUE(std::fabs(freshModel.LoopParameterAtSlot(slot).UIDisplayCenter(0) - targets[slot]) < 0.01f);
        REQUIRE_TRUE(std::fabs(FindHostParamById(fresh, "loop.slot" + std::to_string(slot))->getValue() - targets[slot]) < 0.01f);
    }
    REQUIRE_TRUE(std::fabs(freshModel.PageParameter(2, 3).UIDisplayCenter(0) - 0.66f) < 0.01f);
    fresh.releaseResources();
}

TEST_CASE(the_plugin_always_reduces_the_engine_rate) {
    // openspec/specs/froggers-engine-rate/spec.md, "The plugin
    // always reduces" (R28): prepared at 96 kHz and then at 192 kHz, the engine
    // runs at 48 kHz both times, and the plugin has no engine-rate state to save
    // or restore -- there is nothing a saved session could set that would make a
    // later prepare match the host.
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("always_reduces"));
    for (const double hostRate : {96000.0, 192000.0}) {
        processor.setRateAndBufferSizeDetails(hostRate, 256);
        processor.prepareToPlay(hostRate, 256);
        REQUIRE_TRUE(processor.ApplicationForTest().MatrixSampleRate() == 48000.0);
    }

    juce::MemoryBlock state;
    processor.getStateInformation(state);
    const std::string saved(static_cast<const char*>(state.getData()), state.getSize());
    REQUIRE_TRUE(saved.find("engineRate") == std::string::npos);
    REQUIRE_TRUE(saved.find("EngineRate") == std::string::npos);

    // A session that says "Match device" in the runtime's own words changes nothing.
    std::string forged = saved;
    const std::size_t brace = forged.find('{');
    REQUIRE_TRUE(brace != std::string::npos);
    forged.insert(brace + 1, "\"engineRateReduced\":false,");
    processor.setStateInformation(forged.data(), static_cast<int>(forged.size()));
    processor.setRateAndBufferSizeDetails(96000.0, 256);
    processor.prepareToPlay(96000.0, 256);
    REQUIRE_TRUE(processor.ApplicationForTest().MatrixSampleRate() == 48000.0);
    processor.releaseResources();
}

TEST_CASE(state_information_restore_reopens_a_patch_grown_past_launch_storage_whole) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_grown_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlock = [&] {
        sourceBuffer.clear();
        source.processBlock(sourceBuffer, midi);
    };
    runBlock();

    synth_froggers::FroggersParameterModel& sourceModel = source.ApplicationForTest().Parameters();
    const std::size_t launchLiveDepths = sourceModel.Group().LiveLocalParameterCount();

    // Randomize All, repeated across three pages, materializes real
    // modulation depths -- the same MessageIn::AppCommand the Randomize
    // button drives (see the RandomizeAll test above). ParameterManager's
    // own random source is fixed-seeded, so the depth count this reaches is
    // deterministic, not flaky.
    for (std::size_t page = 0; page < 3; ++page) {
        source.ApplicationForTest().PortableSurface().DispatchAction(
            synth::ui::Action::WithValue(synth_froggers::FroggersActions::kPageSelect, std::to_string(page)));
        runBlock();
        for (int press = 0; press < 10; ++press) {
            source.ApplicationForTest().PortableSurface().DispatchAction(
                synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
            runBlock();
        }
    }

    const std::size_t grownLiveDepths = sourceModel.Group().LiveLocalParameterCount();
    std::cout << "  [state] source grown from " << launchLiveDepths << " to " << grownLiveDepths
              << " live depths across 3 pages of Randomize All.\n";
    REQUIRE_TRUE(grownLiveDepths >= launchLiveDepths + 20);

    // getStateInformation() only returns cachedStateJsonText_, refreshed by
    // PumpStatePersistence()'s own snapshot request/response round trip on
    // the message thread (see that method's header comment) -- it is NOT
    // rebuilt synchronously here. The growth loop above never pumped the
    // message thread, so the cache is still the construction-time seed;
    // settle it onto the grown state before reading it out.
    PumpAndSettle(source, sourceBuffer, midi);

    juce::MemoryBlock state;
    source.getStateInformation(state);
    REQUIRE_TRUE(state.getSize() > 0);

    // Not every live depth round-trips: one left at its own neutral default
    // is never written to patch JSON (Parameter::ToValueJSON's own
    // HasNonDefaultState() check -- the same "a depth left at its own
    // default is never written to patch JSON" rule
    // WriteDeepModDepthsPatchVersion's comment documents at the engine
    // level), so grownLiveDepths overcounts what a save/restore cycle
    // actually carries; a Randomize All draw leaves some depths at or near
    // their own neutral value. Restoring the SAME saved bytes back onto the
    // source itself -- through the identical parse/provision/push path a
    // fresh target uses -- gives the true reference count a whole restore
    // reaches, without needing to walk depth names by hand.
    source.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(source, sourceBuffer, midi);
    const std::size_t referenceLiveDepths = sourceModel.Group().LiveLocalParameterCount();
    std::cout << "  [state] non-default depths a save/restore cycle actually carries: " << referenceLiveDepths
              << " (of " << grownLiveDepths << " live before saving).\n";
    REQUIRE_TRUE(referenceLiveDepths >= launchLiveDepths + 20);
    source.releaseResources();

    // A FRESH processor, its own scratch root -- its own group starts at
    // the same watermark-tight headroom the source started at, before any
    // of the growth above.
    frogg3rs_vst::FroggersPluginProcessor fresh(ScratchDataPaths("state_grown_restore"));
    fresh.setRateAndBufferSizeDetails(48000.0, 256);
    fresh.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> freshBuffer(2, 256);
    fresh.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(fresh, freshBuffer, midi);

    synth_froggers::FroggersParameterModel& freshModel = fresh.ApplicationForTest().Parameters();
    const std::size_t reopenedLiveDepths = freshModel.Group().LiveLocalParameterCount();
    std::cout << "  [state] restore onto a fresh target: " << reopenedLiveDepths
              << " live depths (source's own self-restore reference: " << referenceLiveDepths << ").\n";
    REQUIRE_TRUE(reopenedLiveDepths == referenceLiveDepths);

    fresh.releaseResources();
}

// The state the constructor prepares, for a starting patch that needs more than
// the 256 KB its buffer starts with. The first check proves the patch is that
// large: built into 256 KB, it does not fit.
TEST_CASE(starting_state_larger_than_256_kb_is_not_empty) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("large_starting_state"));
    synth::ParameterManager& manager = processor.ApplicationForTest().Parameters().Group().Manager();
    synth_froggers::FroggersParameterModel& model = processor.ApplicationForTest().Parameters();
    for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount; ++bankIx) {
        for (std::size_t slotIx = 0; slotIx < 14; ++slotIx) {
            for (std::size_t gestureIx = 0; gestureIx < manager.GestureCount(); ++gestureIx) {
                model.PageParameter(bankIx, slotIx).SetGestureActive(0, gestureIx, true);
            }
        }
    }
    synth::JsonArena small(256 * 1024);
    synth::BuildPatchJSON(small, "size", manager, {}, {}, false);
    REQUIRE_TRUE(small.Failed());

    processor.SeedStateCacheForTest();
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    const std::string text(static_cast<const char*>(state.getData()), state.getSize());
    std::cout << "  [state] starting state: " << text.size() << " bytes\n";
    synth::JsonArena parsed(64u * 1024u * 1024u);
    const synth::JSON root = parsed.Loads(text.c_str());
    REQUIRE_TRUE(!root.IsNull());
    const std::string lastName = model.PageParameter(synth_froggers::kFroggersPageCount - 1, 13).Name();
    REQUIRE_TRUE(root.Get("parameterValues").Get(lastName.c_str()).Get("gestures").Size() == manager.GestureCount());
}

// -- 2. Parameter-model growth -------------------------------------------------
TEST_CASE(state_information_restore_defaults_parameters_missing_from_a_smaller_stored_model) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_smaller_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;
    PumpAndSettle(source, sourceBuffer, midi);  // let construction-time defaults fully mirror first.

    synth_froggers::FroggersParameterModel& sourceModel = source.ApplicationForTest().Parameters();
    const std::string keptName = sourceModel.PageParameter(0, 0).Name();
    const float droppedDefault = sourceModel.PageParameter(0, 1).UIDisplayCenter(0);

    juce::AudioProcessorParameter* keptHostParam = FindHostParamById(source, "bank0.slot0");
    juce::AudioProcessorParameter* droppedHostParam = FindHostParamById(source, "bank0.slot1");
    REQUIRE_TRUE(keptHostParam != nullptr && droppedHostParam != nullptr);
    constexpr float kKeptTarget = 0.9f;
    constexpr float kDroppedTarget = 0.1f;
    keptHostParam->setValue(kKeptTarget);
    droppedHostParam->setValue(kDroppedTarget);
    PumpAndSettle(source, sourceBuffer, midi);
    // Confirm the to-be-dropped parameter actually moved, so its later
    // reversion to default is a real, observable change, not a no-op.
    REQUIRE_TRUE(std::fabs(sourceModel.PageParameter(0, 1).UIDisplayCenter(0) - droppedDefault) > 0.05f);

    juce::MemoryBlock fullState;
    source.getStateInformation(fullState);
    source.releaseResources();
    const std::string fullText(static_cast<const char*>(fullState.getData()), fullState.getSize());
    const std::string trimmedText = BuildPatchTextWithOnlyTheseParameterKeys(fullText, {keptName});

    frogg3rs_vst::FroggersPluginProcessor fresh(ScratchDataPaths("state_smaller_restore"));
    fresh.setRateAndBufferSizeDetails(48000.0, 256);
    fresh.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> freshBuffer(2, 256);
    fresh.setStateInformation(trimmedText.data(), static_cast<int>(trimmedText.size()));
    PumpAndSettle(fresh, freshBuffer, midi);

    synth_froggers::FroggersParameterModel& freshModel = fresh.ApplicationForTest().Parameters();
    constexpr float kTolerance = 0.01f;
    // The key present in the trimmed document restores...
    REQUIRE_TRUE(std::fabs(freshModel.PageParameter(0, 0).UIDisplayCenter(0) - kKeptTarget) < kTolerance);
    // ...the key ABSENT from it -- simulating a parameter that did not
    // exist yet when this "session" was saved -- keeps its default rather
    // than erroring or carrying over an unrelated value.
    REQUIRE_TRUE(std::fabs(freshModel.PageParameter(0, 1).UIDisplayCenter(0) - droppedDefault) < kTolerance);

    fresh.releaseResources();

    std::cout << "  [state] stored model smaller than current: kept key restored to " << kKeptTarget
              << ", key missing from the stored document defaulted to " << droppedDefault << ".\n";
}

TEST_CASE(state_information_restore_ignores_parameter_keys_the_current_model_does_not_know) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_larger_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;

    juce::AudioProcessorParameter* hostParam = FindHostParamById(source, "bank2.slot9");
    REQUIRE_TRUE(hostParam != nullptr);
    constexpr float kTarget = 0.65f;
    hostParam->setValue(kTarget);
    PumpAndSettle(source, sourceBuffer, midi);

    juce::MemoryBlock fullState;
    source.getStateInformation(fullState);
    source.releaseResources();
    const std::string fullText(static_cast<const char*>(fullState.getData()), fullState.getSize());
    const std::string augmentedText = BuildPatchTextWithAnExtraUnknownParameterKey(fullText);

    frogg3rs_vst::FroggersPluginProcessor fresh(ScratchDataPaths("state_larger_restore"));
    fresh.setRateAndBufferSizeDetails(48000.0, 256);
    fresh.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> freshBuffer(2, 256);
    fresh.setStateInformation(augmentedText.data(), static_cast<int>(augmentedText.size()));
    PumpAndSettle(fresh, freshBuffer, midi);

    // No crash, no rejected load -- and the real key restores correctly
    // despite sitting alongside a key this build has never heard of.
    synth_froggers::FroggersParameterModel& freshModel = fresh.ApplicationForTest().Parameters();
    REQUIRE_TRUE(std::fabs(freshModel.PageParameter(2, 9).UIDisplayCenter(0) - kTarget) < 0.01f);

    fresh.releaseResources();

    std::cout << "  [state] stored model larger than current: unknown extra parameter key tolerated, known key "
                 "still restored to "
              << kTarget << ".\n";
}

// -- 3. No write-through -------------------------------------------------------
TEST_CASE(state_information_save_and_restore_never_write_the_shared_data_root) {
    const synth::RuntimeDataPaths paths = ScratchDataPaths("state_no_write_through");
    frogg3rs_vst::FroggersPluginProcessor processor(paths);
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    PumpAndSettle(processor, buffer, midi);

    const std::string before = SnapshotDirectoryTree(paths.dataRoot);

    juce::AudioProcessorParameter* target = FindHostParamById(processor, "bank3.slot6");
    REQUIRE_TRUE(target != nullptr);
    target->setValue(0.42f);
    PumpAndSettle(processor, buffer, midi);

    // Save and restore several times over, with many PumpStatePersistence()
    // pumps along the way (each issues/consumes its own SerializeToJSON/
    // LoadFromJSON round trip) -- the same repeated exercise a long DAW
    // editing session produces.
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    for (int i = 0; i < 5; ++i) {
        processor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        PumpAndSettle(processor, buffer, midi);
        processor.getStateInformation(state);
    }

    const std::string after = SnapshotDirectoryTree(paths.dataRoot);
    REQUIRE_TRUE(before == after);

    // Positive control: prove SnapshotDirectoryTree() could have detected
    // a write, by deliberately writing a file into the SAME directory this
    // test just proved untouched -- so "no difference" above is not simply
    // because this detector cannot see writes at all.
    {
        std::ofstream control(paths.patchesRoot / "control-write.json", std::ios::binary);
        control << "{}";
        REQUIRE_TRUE(static_cast<bool>(control));
    }
    const std::string afterControlWrite = SnapshotDirectoryTree(paths.dataRoot);
    REQUIRE_TRUE(afterControlWrite != after);

    processor.releaseResources();

    std::cout << "  [state] " << paths.dataRoot.string()
              << " byte-for-byte unchanged across 6 save/restore cycles; the same detector DID flag a "
                 "deliberate control write into it.\n";
}

// -- 4. Freeze latch persistence -----------------------------------------------
// The Freeze latch is not a ParameterManager parameter (BuildHostParameterInventory()'s
// own comment, FroggersPluginProcessor.cpp), so it takes no part in the three
// tests above -- it is carried separately, as a "sessionExtras" sibling key,
// restored through the Freeze host parameter and PumpHostParameterBridge()'s
// own existing comparison rather than a second dispatch path (see
// PumpStatePersistence()'s own comment). Proven here as two independent
// properties: restoring an explicit target actually moves the latch, in
// EITHER direction (a single always-true or always-false case cannot rule out
// "coincidentally landed on it anyway"); and restoring a blob with no
// sessionExtras key at all leaves whatever the latch already was alone,
// whichever way that was.
TEST_CASE(state_information_round_trips_the_freeze_latch_when_engaged) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_freeze_engaged_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;

    // Engaged via the "freeze" host parameter -- the same host-automation
    // door host_write_round_trips_through_the_core_parameter_authority above
    // uses for an ordinary parameter -- rather than DispatchAction()
    // directly, so this also proves the saved state reflects what a DAW's
    // own generic parameter view would show.
    juce::AudioProcessorParameter* sourceFreeze = FindHostParamById(source, "freeze");
    REQUIRE_TRUE(sourceFreeze != nullptr);
    sourceFreeze->setValue(1.0f);
    PumpAndSettle(source, sourceBuffer, midi);
    REQUIRE_TRUE(source.ApplicationForTest().FreezeLatched());

    juce::MemoryBlock state;
    source.getStateInformation(state);
    REQUIRE_TRUE(state.getSize() > 0);
    source.releaseResources();

    // A FRESH processor, its own scratch root -- same discipline as the
    // parameter round-trip test above.
    frogg3rs_vst::FroggersPluginProcessor fresh(ScratchDataPaths("state_freeze_engaged_restore"));
    fresh.setRateAndBufferSizeDetails(48000.0, 256);
    fresh.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> freshBuffer(2, 256);

    // Confirmed disengaged FIRST -- a fresh processor's own real default --
    // so the restore assertion below cannot pass merely because disengaged
    // happens to already be where it started.
    REQUIRE_TRUE(!fresh.ApplicationForTest().FreezeLatched());

    fresh.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(fresh, freshBuffer, midi);

    REQUIRE_TRUE(fresh.ApplicationForTest().FreezeLatched());
    juce::AudioProcessorParameter* freshFreeze = FindHostParamById(fresh, "freeze");
    REQUIRE_TRUE(freshFreeze != nullptr);
    REQUIRE_TRUE(freshFreeze->getValue() >= 0.5f);

    fresh.releaseResources();

    std::cout << "  [state] freeze latch engaged: survived getStateInformation() -> setStateInformation() on a "
                 "fresh processor, at the authority and the host readback.\n";
}

// Swing moves from the host parameter and from the surface, each side hears
// the other once, and the DAW's saved state brings it back.
TEST_CASE(swing_is_a_host_parameter_and_survives_the_saved_state) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_swing_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    juce::AudioProcessorParameter* hostSwing = FindHostParamById(source, "swing");
    REQUIRE_TRUE(hostSwing != nullptr);
    REQUIRE_TRUE(hostSwing->getValue() == 0.0f);

    // Host to app. 0.333 of the range is 16.65%, and both sides settle on 17.
    hostSwing->setValue(0.333f);
    PumpAndSettle(source, buffer, midi);
    REQUIRE_TRUE(source.ApplicationForTest().SwingPercent() == 17.0f);
    REQUIRE_TRUE(std::fabs(hostSwing->getValue() - 0.34f) < 1.0e-5f);

    // App to host.
    source.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::WithValue(synth_froggers::FroggersActions::kSwing, "40"));
    PumpAndSettle(source, buffer, midi);
    REQUIRE_TRUE(std::fabs(hostSwing->getValue() - 0.8f) < 1.0e-5f);

    juce::MemoryBlock state;
    source.getStateInformation(state);
    REQUIRE_TRUE(state.getSize() > 0);
    source.releaseResources();

    frogg3rs_vst::FroggersPluginProcessor fresh(ScratchDataPaths("state_swing_restore"));
    fresh.setRateAndBufferSizeDetails(48000.0, 256);
    fresh.prepareToPlay(48000.0, 256);
    REQUIRE_TRUE(fresh.ApplicationForTest().SwingPercent() == 0.0f);
    fresh.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(fresh, buffer, midi);
    REQUIRE_TRUE(fresh.ApplicationForTest().SwingPercent() == 40.0f);
    fresh.releaseResources();
}

TEST_CASE(state_information_restore_disengages_the_latch_on_a_target_that_started_engaged) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_freeze_disengaged_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;
    PumpAndSettle(source, sourceBuffer, midi);  // settle before saving, same discipline as the smaller-model test.
    REQUIRE_TRUE(!source.ApplicationForTest().FreezeLatched());  // disengaged -- the state this test saves.

    juce::MemoryBlock state;
    source.getStateInformation(state);
    REQUIRE_TRUE(state.getSize() > 0);
    source.releaseResources();

    frogg3rs_vst::FroggersPluginProcessor target(ScratchDataPaths("state_freeze_disengaged_restore"));
    target.setRateAndBufferSizeDetails(48000.0, 256);
    target.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> targetBuffer(2, 256);

    // Bring the TARGET to the OPPOSITE state before restoring: this is what
    // rules out "restored correctly" being indistinguishable from
    // "coincidentally already there" for the disengaged case, the same way
    // starting the target at its own true default already ruled it out for
    // the engaged case above -- a fresh processor's own default is already
    // disengaged, so proving THIS direction needs a target that starts
    // engaged instead.
    juce::AudioProcessorParameter* targetFreeze = FindHostParamById(target, "freeze");
    REQUIRE_TRUE(targetFreeze != nullptr);
    targetFreeze->setValue(1.0f);
    PumpAndSettle(target, targetBuffer, midi);
    REQUIRE_TRUE(target.ApplicationForTest().FreezeLatched());

    target.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(target, targetBuffer, midi);

    REQUIRE_TRUE(!target.ApplicationForTest().FreezeLatched());
    REQUIRE_TRUE(targetFreeze->getValue() < 0.5f);

    target.releaseResources();

    std::cout << "  [state] freeze latch disengaged: restoring into a processor whose latch was engaged actually "
                 "moved it to disengaged, at the authority and the host readback.\n";
}

TEST_CASE(state_information_legacy_blob_without_session_extras_leaves_a_disengaged_latch_disengaged) {
    constexpr float kTarget = 0.55f;
    const std::string legacyText =
        BuildLegacyBlobWithOneParameterMoved("state_freeze_legacy_source_a", "bank0.slot2", kTarget);
    REQUIRE_TRUE(legacyText.find("sessionExtras") == std::string::npos);

    frogg3rs_vst::FroggersPluginProcessor target(ScratchDataPaths("state_freeze_legacy_restore_a"));
    target.setRateAndBufferSizeDetails(48000.0, 256);
    target.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> targetBuffer(2, 256);
    juce::MidiBuffer midi;

    REQUIRE_TRUE(!target.ApplicationForTest().FreezeLatched());  // fresh processor's own default: disengaged.
    target.setStateInformation(legacyText.data(), static_cast<int>(legacyText.size()));
    PumpAndSettle(target, targetBuffer, midi);

    // Still disengaged -- a blob with no sessionExtras key does not force it
    // either way.
    REQUIRE_TRUE(!target.ApplicationForTest().FreezeLatched());
    // The parameter portion of a legacy blob still restores normally.
    REQUIRE_TRUE(std::fabs(target.ApplicationForTest().Parameters().PageParameter(0, 2).UIDisplayCenter(0) - kTarget)
                 < 0.01f);
    target.releaseResources();

    std::cout << "  [state] legacy blob (no sessionExtras), latch started disengaged: parameter restored to "
              << kTarget << ", latch left disengaged.\n";
}

TEST_CASE(state_information_legacy_blob_without_session_extras_leaves_an_engaged_latch_engaged) {
    constexpr float kTarget = 0.35f;
    const std::string legacyText =
        BuildLegacyBlobWithOneParameterMoved("state_freeze_legacy_source_b", "bank0.slot3", kTarget);
    REQUIRE_TRUE(legacyText.find("sessionExtras") == std::string::npos);

    frogg3rs_vst::FroggersPluginProcessor target(ScratchDataPaths("state_freeze_legacy_restore_b"));
    target.setRateAndBufferSizeDetails(48000.0, 256);
    target.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> targetBuffer(2, 256);
    juce::MidiBuffer midi;

    // Engage the latch on the TARGET first -- the case a naive "absent key
    // means disengage" bug would get wrong while the test above (already
    // disengaged) could not catch, since disengaged-stays-disengaged looks
    // the same whether the restore truly does nothing or silently forces
    // false.
    juce::AudioProcessorParameter* targetFreeze = FindHostParamById(target, "freeze");
    REQUIRE_TRUE(targetFreeze != nullptr);
    targetFreeze->setValue(1.0f);
    PumpAndSettle(target, targetBuffer, midi);
    REQUIRE_TRUE(target.ApplicationForTest().FreezeLatched());

    target.setStateInformation(legacyText.data(), static_cast<int>(legacyText.size()));
    PumpAndSettle(target, targetBuffer, midi);

    REQUIRE_TRUE(target.ApplicationForTest().FreezeLatched());  // still engaged -- undisturbed, not forced off.
    REQUIRE_TRUE(std::fabs(target.ApplicationForTest().Parameters().PageParameter(0, 3).UIDisplayCenter(0) - kTarget)
                 < 0.01f);
    target.releaseResources();

    std::cout << "  [state] legacy blob (no sessionExtras), latch started engaged: parameter restored to " << kTarget
              << ", latch left engaged (not forced off).\n";
}

// Parses `patchJsonText` and returns an equivalent document whose
// sessionExtras object has its "visibleBankIndex" member replaced with
// `bankIndexValue`, keeping "freezeLatched" untouched -- standing in for a
// host project file naming a bank this build's restore path must
// bounds-check rather than trust. Same "fresh top-level object, each field
// set exactly once" construction as the other Build...() helpers above, for
// the same SetNew-always-appends reason.
std::string BuildPatchTextWithVisibleBankIndexOverridden(const std::string& patchJsonText,
                                                          std::int64_t bankIndexValue) {
    // Room for the whole saved patch, LooP included; production restores
    // grow their arena instead (PumpStatePersistence).
    synth::JsonArena arena(1024 * 1024);
    synth::JSON original = arena.Loads(patchJsonText.c_str());
    REQUIRE_TRUE(!original.IsNull());
    synth::JSON originalExtras = original.Get("sessionExtras");
    REQUIRE_TRUE(!originalExtras.IsNull());
    synth::JSON freezeLatched = originalExtras.Get("freezeLatched");
    REQUIRE_TRUE(!freezeLatched.IsNull());

    synth::JSON newExtras = arena.Object();
    newExtras.SetNew("freezeLatched", freezeLatched);
    newExtras.SetNew("visibleBankIndex", arena.Integer(bankIndexValue));

    synth::JSON result = arena.Object();
    result.SetNew("schema", original.Get("schema"));
    result.SetNew("schemaVersion", original.Get("schemaVersion"));
    result.SetNew("patchName", original.Get("patchName"));
    result.SetNew("parameterValues", original.Get("parameterValues"));
    result.SetNew("sessionExtras", newExtras);

    char* dumped = result.Dumps(JSON_ENCODE_ANY);
    REQUIRE_TRUE(dumped != nullptr);
    std::string text(dumped);
    std::free(dumped);
    return text;
}

// Parses `patchJsonText` and returns an equivalent document whose
// sessionExtras object keeps ONLY "freezeLatched", dropping
// "visibleBankIndex" entirely -- standing in for a session saved by a build
// that has the Freeze-latch sibling key but predates the bank-index one
// (sessionExtras exists, but this specific key does not), as opposed to
// BuildPatchTextWithoutSessionExtras above, which drops the whole object.
std::string BuildPatchTextWithSessionExtrasKeepingOnlyFreezeLatched(const std::string& patchJsonText) {
    // Room for the whole saved patch, LooP included; production restores
    // grow their arena instead (PumpStatePersistence).
    synth::JsonArena arena(1024 * 1024);
    synth::JSON original = arena.Loads(patchJsonText.c_str());
    REQUIRE_TRUE(!original.IsNull());
    synth::JSON originalExtras = original.Get("sessionExtras");
    REQUIRE_TRUE(!originalExtras.IsNull());
    synth::JSON freezeLatched = originalExtras.Get("freezeLatched");
    REQUIRE_TRUE(!freezeLatched.IsNull());

    synth::JSON trimmedExtras = arena.Object();
    trimmedExtras.SetNew("freezeLatched", freezeLatched);

    synth::JSON result = arena.Object();
    result.SetNew("schema", original.Get("schema"));
    result.SetNew("schemaVersion", original.Get("schemaVersion"));
    result.SetNew("patchName", original.Get("patchName"));
    result.SetNew("parameterValues", original.Get("parameterValues"));
    result.SetNew("sessionExtras", trimmedExtras);

    char* dumped = result.Dumps(JSON_ENCODE_ANY);
    REQUIRE_TRUE(dumped != nullptr);
    std::string text(dumped);
    std::free(dumped);
    return text;
}

// -- Visible bank persistence --------------------------------------------
// Same sessionExtras sibling-key round trip as the Freeze latch tests
// above, for the "visibleBankIndex" key (FroggersPluginProcessor.cpp's own
// PumpStatePersistence() comment).

// POSITIVE CONTROL folded into this test itself (not a separate case, same
// as the Freeze latch round trip above already assumes its OWN positive
// control from operator_selecting_a_page_does_move_the_visible_page):
// the restored bank is asserted to DIFFER from the default (0) before it is
// asserted to equal the operator's actual target, so a restore that quietly
// no-ops (leaving the fresh processor at its own default) cannot pass this
// test by coincidence.
TEST_CASE(state_information_round_trips_the_visible_bank_when_non_default) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_bank_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;

    constexpr std::size_t kOperatorPage = 4;
    REQUIRE_TRUE(source.ApplicationForTest().ActivePageIndex() == 0);
    // The exact same public seam FroggersUiSurface.hpp's own page buttons
    // call (app/FroggersUiSurface.hpp's `HandleAction`) -- the OPERATOR
    // selecting a page, not a direct MessageIn::SelectParamBank push.
    source.ApplicationForTest().PortableSurface().DispatchAction(synth::ui::Action::WithValue(
        synth_froggers::FroggersActions::kPageSelect, std::to_string(kOperatorPage)));
    PumpAndSettle(source, sourceBuffer, midi);
    REQUIRE_TRUE(source.ApplicationForTest().ActivePageIndex() == kOperatorPage);

    juce::MemoryBlock state;
    source.getStateInformation(state);
    REQUIRE_TRUE(state.getSize() > 0);
    source.releaseResources();

    // A FRESH processor, its own scratch root -- same discipline as the
    // parameter/freeze-latch round-trip tests above.
    frogg3rs_vst::FroggersPluginProcessor fresh(ScratchDataPaths("state_bank_restore"));
    fresh.setRateAndBufferSizeDetails(48000.0, 256);
    fresh.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> freshBuffer(2, 256);

    // Confirmed at the default FIRST -- a fresh processor's own real
    // default -- so the restore assertion below cannot pass merely because
    // the target bank happens to already be where it started.
    REQUIRE_TRUE(fresh.ApplicationForTest().ActivePageIndex() == 0);

    fresh.setStateInformation(state.getData(), static_cast<int>(state.getSize()));

    // One restore tick -- PumpStatePersistence() (FroggersPluginProcessor.cpp)
    // pushes the patch load and dispatches the page-select action in the
    // same pump -- then just enough blocks for the FIRST uiState publish
    // (Engine::ProcessBlock throttles ParameterManager::PopulateUIState to
    // once every uiPublishInterval_ blocks, at most 7 at this sample
    // rate/block size), read from the published state the operator's own
    // view renders (FroggersUiSurface::CurrentPageIndex(), never
    // ActivePageIndex()) rather than the full pump-and-settle budget the
    // parameter/freeze-latch round-trip tests use, since this checks the
    // restored page reaches that view promptly, not merely eventually.
    fresh.PumpMessageThreadForTest();
    for (int b = 0; b < 7; ++b) {
        freshBuffer.clear();
        fresh.processBlock(freshBuffer, midi);
    }

    const synth::ui::NodeTree restoredTree = fresh.ApplicationForTest().PortableSurface().BuildTree();
    const synth::ui::Node* defaultPageTab =
        FindNodeById(restoredTree, synth_froggers::FroggersNodeIds::PageButton(0));
    REQUIRE_TRUE(defaultPageTab != nullptr);
    REQUIRE_TRUE(!defaultPageTab->selected);  // positive control -- see this test's own header comment.
    const synth::ui::Node* restoredPageTab =
        FindNodeById(restoredTree, synth_froggers::FroggersNodeIds::PageButton(kOperatorPage));
    REQUIRE_TRUE(restoredPageTab != nullptr);
    REQUIRE_TRUE(restoredPageTab->selected);

    fresh.releaseResources();

    std::cout << "  [state] visible page round trip: operator selected page " << kOperatorPage
              << " -> survived getStateInformation() -> setStateInformation() on a fresh processor, "
                 "published page tab selected within one publish of the restore tick.\n";
}

// A host may put state back into an instance that is open, as its undo does.
// With Random Hold on, the page select that ends a restore must still show the
// saved page, and not randomize what was just restored on it.
TEST_CASE(state_information_restore_with_random_hold_on_keeps_the_saved_page) {
    frogg3rs_vst::FroggersPluginProcessor plugin(ScratchDataPaths("state_random_hold"));
    plugin.setRateAndBufferSizeDetails(48000.0, 256);
    plugin.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto& app = plugin.ApplicationForTest();
    const auto press = [&](synth::ui::Action action) {
        app.PortableSurface().DispatchAction(std::move(action));
        PumpAndSettle(plugin, buffer, midi);
    };
    const auto knobs = [&] {
        std::vector<float> values;
        for (std::size_t slot = 0; slot < synth_froggers::kFroggersParamsPerBank; ++slot)
            values.push_back(app.Parameters().PageParameter(4, slot).SceneCenter(0));
        return values;
    };
    const auto randomHeld = [&] { return app.Parameters().Group().Manager().RandomHeld(); };
    press(synth::ui::Action::WithValue(synth_froggers::FroggersActions::kPageSelect, "4"));
    const std::vector<float> saved = knobs();
    juce::MemoryBlock state;
    plugin.getStateInformation(state);

    press(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizePage));
    press(synth::ui::Action::WithValue(synth_froggers::FroggersActions::kPageSelect, "0"));
    press(synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomHold));
    REQUIRE_TRUE(knobs() != saved);
    REQUIRE_TRUE(randomHeld());

    plugin.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(plugin, buffer, midi);
    REQUIRE_TRUE(knobs() == saved);
    REQUIRE_TRUE(app.ActivePageIndex() == 4);
    REQUIRE_TRUE(!randomHeld());
    plugin.releaseResources();
}

TEST_CASE(state_information_restore_clamps_an_out_of_range_saved_bank_to_the_default_page) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_bank_oob_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;
    PumpAndSettle(source, sourceBuffer, midi);  // settle before saving, same discipline as the smaller-model test.

    juce::MemoryBlock fullState;
    source.getStateInformation(fullState);
    REQUIRE_TRUE(fullState.getSize() > 0);
    source.releaseResources();
    const std::string fullText(static_cast<const char*>(fullState.getData()), fullState.getSize());

    // Far past kFroggersPageCount (6) -- a host project file naming a bank
    // this build (or any plausible future one) does not have.
    constexpr std::int64_t kOutOfRangeBank = 999;
    const std::string tamperedText = BuildPatchTextWithVisibleBankIndexOverridden(fullText, kOutOfRangeBank);

    frogg3rs_vst::FroggersPluginProcessor target(ScratchDataPaths("state_bank_oob_restore"));
    target.setRateAndBufferSizeDetails(48000.0, 256);
    target.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> targetBuffer(2, 256);

    target.setStateInformation(tamperedText.data(), static_cast<int>(tamperedText.size()));
    PumpAndSettle(target, targetBuffer, midi);  // must not crash.

    REQUIRE_TRUE(target.ApplicationForTest().ActivePageIndex() == 0);  // falls back to the default page.

    target.releaseResources();

    std::cout << "  [state] out-of-range saved bank index " << kOutOfRangeBank
              << " did not crash and landed on the default page (ActivePageIndex()=0).\n";
}

TEST_CASE(state_information_session_extras_without_bank_key_restores_freeze_latch_and_leaves_the_page_at_default) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_bank_missing_key_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;

    // Engage the freeze latch AND move to a non-default bank on the
    // SOURCE, so the trimmed blob below carries a real engaged-freeze value
    // while still lacking a bank key entirely -- proving the missing key,
    // not merely an absent/false freeze value, is what this test exercises.
    juce::AudioProcessorParameter* sourceFreeze = FindHostParamById(source, "freeze");
    REQUIRE_TRUE(sourceFreeze != nullptr);
    sourceFreeze->setValue(1.0f);
    constexpr std::size_t kSourceBank = 3;
    source.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::WithValue(synth_froggers::FroggersActions::kPageSelect, std::to_string(kSourceBank)));
    PumpAndSettle(source, sourceBuffer, midi);
    REQUIRE_TRUE(source.ApplicationForTest().FreezeLatched());
    REQUIRE_TRUE(source.ApplicationForTest().ActivePageIndex() == kSourceBank);

    juce::MemoryBlock fullState;
    source.getStateInformation(fullState);
    REQUIRE_TRUE(fullState.getSize() > 0);
    source.releaseResources();
    const std::string fullText(static_cast<const char*>(fullState.getData()), fullState.getSize());
    const std::string trimmedText = BuildPatchTextWithSessionExtrasKeepingOnlyFreezeLatched(fullText);
    REQUIRE_TRUE(trimmedText.find("sessionExtras") != std::string::npos);
    REQUIRE_TRUE(trimmedText.find("visibleBankIndex") == std::string::npos);

    frogg3rs_vst::FroggersPluginProcessor target(ScratchDataPaths("state_bank_missing_key_restore"));
    target.setRateAndBufferSizeDetails(48000.0, 256);
    target.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> targetBuffer(2, 256);

    REQUIRE_TRUE(!target.ApplicationForTest().FreezeLatched());
    REQUIRE_TRUE(target.ApplicationForTest().ActivePageIndex() == 0);

    target.setStateInformation(trimmedText.data(), static_cast<int>(trimmedText.size()));
    PumpAndSettle(target, targetBuffer, midi);

    // The Freeze latch restores exactly as it did before this key existed.
    REQUIRE_TRUE(target.ApplicationForTest().FreezeLatched());
    // A blob with sessionExtras but no bank key is a no-op for the page --
    // left at its default, never forced there by some OTHER path either.
    REQUIRE_TRUE(target.ApplicationForTest().ActivePageIndex() == 0);

    target.releaseResources();

    std::cout << "  [state] sessionExtras present, bank key absent: freeze latch restored to engaged, page left at "
                 "its default (ActivePageIndex()=0).\n";
}

// -- 7. Optional audio input bus and its input-channel selection ------------
// Same -60dBFS silence floor and ~1s settle budget every other audio-
// producing test in this file uses (see the Freeze section's own citation
// of FroggersVstSmokeTest.cpp's kSilenceFloorLinear). Each TEST_CASE below
// gets its own fresh processor/scratch root (ScratchDataPaths(), this
// file's own convention) rather than sharing one across cases.
TEST_CASE(input_bus_absent_by_default_and_the_plugin_still_produces_audio) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("input_bus_absent"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    // Bus posture straight out of construction (isBusesLayoutSupported()'s
    // own comment, FroggersPluginProcessor.cpp): the optional input bus is
    // declared but disabled until a host opts in.
    const juce::AudioProcessor::Bus* inputBus = processor.getBus(true, 0);
    REQUIRE_TRUE(inputBus != nullptr);
    REQUIRE_TRUE(!inputBus->isEnabled());

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlocksMeasuringPeak = [&](int blocks) {
        float peak = 0.0f;
        for (int i = 0; i < blocks; ++i) {
            buffer.clear();
            processor.processBlock(buffer, midi);
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch) {
                const float* samples = buffer.getReadPointer(ch);
                for (int s = 0; s < buffer.getNumSamples(); ++s) {
                    peak = std::max(peak, std::fabs(samples[s]));
                }
            }
        }
        return peak;
    };

    processor.TestStartTransport();
    const float settledPeak = runBlocksMeasuringPeak(188);
    constexpr float kSilenceFloorLinear = 1.0e-3f;
    REQUIRE_TRUE(settledPeak >= kSilenceFloorLinear);  // "optional" -- disabled input never silences the instrument.

    // Left exactly as it started: producing audio never implicitly enables
    // the bus.
    REQUIRE_TRUE(!inputBus->isEnabled());

    processor.releaseResources();
    std::cout << "  [input bus] absent by default, settledPeak=" << settledPeak << " (>= silence floor "
              << kSilenceFloorLinear << ").\n";
}

TEST_CASE(input_bus_present_when_a_host_enables_it_and_the_plugin_still_produces_audio) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("input_bus_present"));
    juce::AudioProcessor::Bus* inputBus = processor.getBus(true, 0);
    REQUIRE_TRUE(inputBus != nullptr);
    REQUIRE_TRUE(inputBus->enable(true));  // host connects the optional bus before negotiating the session.
    REQUIRE_TRUE(inputBus->isEnabled());
    REQUIRE_TRUE(inputBus->getNumberOfChannels() == 2);  // stereo -- the bus's own declared default layout.

    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    auto runBlocksMeasuringPeak = [&](int blocks) {
        float peak = 0.0f;
        for (int i = 0; i < blocks; ++i) {
            buffer.clear();
            processor.processBlock(buffer, midi);
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch) {
                const float* samples = buffer.getReadPointer(ch);
                for (int s = 0; s < buffer.getNumSamples(); ++s) {
                    peak = std::max(peak, std::fabs(samples[s]));
                }
            }
        }
        return peak;
    };

    processor.TestStartTransport();
    const float settledPeak = runBlocksMeasuringPeak(188);
    constexpr float kSilenceFloorLinear = 1.0e-3f;
    REQUIRE_TRUE(settledPeak >= kSilenceFloorLinear);  // the instrument still makes sound with the bus connected.

    processor.releaseResources();
    std::cout << "  [input bus] present (host-enabled), settledPeak=" << settledPeak << " (>= silence floor "
              << kSilenceFloorLinear << ").\n";
}

// Dispatches the exact same kInputSelect action the rendered control
// dispatches on a tap (FroggersUiSurface.hpp's own HandleAction branch),
// through the SAME production seam TestStartTransport()/TestStopTransport()
// use (EditorSurface().DispatchAction()) -- never a hand-mirrored write to
// inputSelection_, which this file has no access to anyway (private).
void DispatchInputSelect(frogg3rs_vst::FroggersPluginProcessor& processor) {
    processor.EditorSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kInputSelect));
}

TEST_CASE(input_bus_selecting_a_channel_connects_the_external_sources) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("input_bus_select_channel"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    // Positive control: the sources must NOT already read connected before
    // this test does anything -- otherwise the assertion below would pass
    // even if the whole derivation were dead code.
    REQUIRE_TRUE(!processor.ApplicationForTest().Modulation().ExternalAudioConnected());
    REQUIRE_TRUE(processor.InputSelectionForTest() == 0);  // "None" -- the default.

    // The host connects the bus (processorLayoutsChanged() fires
    // synchronously off enable(), re-deriving the option list to
    // ["None", <channel>] -- see that method's own comment) -- bus
    // enablement ALONE is not consent, so connected must still read false
    // here.
    juce::AudioProcessor::Bus* inputBus = processor.getBus(true, 0);
    REQUIRE_TRUE(inputBus != nullptr);
    REQUIRE_TRUE(inputBus->enable(true));
    REQUIRE_TRUE(!processor.ApplicationForTest().Modulation().ExternalAudioConnected());

    // The OPERATOR's own affirmative act: a tap on the rendered
    // input-select control, cycling None -> Mod.
    DispatchInputSelect(processor);
    REQUIRE_TRUE(processor.InputSelectionForTest() == 1);

    // One block: ApplyInputSelection() already published the change
    // (invoked synchronously by the dispatched action's callback, above);
    // this block is what FroggersAppCore::ProcessFrame() (audio thread,
    // once per block) uses to apply the queued transition -- see that
    // method's own comment.
    buffer.clear();
    processor.processBlock(buffer, midi);

    REQUIRE_TRUE(processor.ApplicationForTest().Modulation().ExternalAudioConnected());

    processor.releaseResources();
    std::cout << "  [input bus] selecting Mod: external sources report connected (was NOT "
                 "connected beforehand).\n";
}

TEST_CASE(input_bus_returning_to_none_makes_the_external_sources_inert_again) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("input_bus_return_to_none"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    // Enabled at mono() specifically (rather than the bus's own stereo
    // default) so the option list is exactly ["None", <channel>] and a
    // single further tap cycles straight back to "None" -- the property
    // this test is actually about; the fuller stereo option cycle (None,
    // both channels, Sum) is covered separately by the stereo-bus tests
    // below.
    juce::AudioProcessor::Bus* inputBus = processor.getBus(true, 0);
    REQUIRE_TRUE(inputBus != nullptr);
    REQUIRE_TRUE(inputBus->setCurrentLayout(juce::AudioChannelSet::mono()));
    DispatchInputSelect(processor);  // None -> Mod.
    REQUIRE_TRUE(processor.InputSelectionForTest() == 1);
    buffer.clear();
    processor.processBlock(buffer, midi);

    // Positive control: must actually BE connected before returning to
    // None means anything -- otherwise the final assertion below would
    // pass even if the None branch were never wired at all.
    REQUIRE_TRUE(processor.ApplicationForTest().Modulation().ExternalAudioConnected());

    // IN: cycles None -> Mod -> Pass -> None: a second tap is Pass, which also
    // leaves the sources inert, and a third returns to None.
    DispatchInputSelect(processor);
    REQUIRE_TRUE(processor.InputSelectionForTest() == 2);
    buffer.clear();
    processor.processBlock(buffer, midi);
    REQUIRE_TRUE(!processor.ApplicationForTest().Modulation().ExternalAudioConnected());
    REQUIRE_TRUE(processor.ApplicationForTest().PassActive());
    DispatchInputSelect(processor);
    REQUIRE_TRUE(processor.InputSelectionForTest() == 0);
    buffer.clear();
    processor.processBlock(buffer, midi);

    REQUIRE_TRUE(!processor.ApplicationForTest().Modulation().ExternalAudioConnected());

    processor.releaseResources();
    std::cout << "  [input bus] returning to None: external sources are inert again (WERE connected "
                 "beforehand).\n";
}

// The defect this whole design exists to prevent
// ("Connected is consent, never channel presence"): a host may enable the
// optional input bus on its own, with nothing routed in and no operator
// selection -- e.g. a DAW that activates every optional bus on
// instantiation. Deriving "connected" from bus-enabled-with-channels
// (rather than from the selection) would report connected here anyway and
// let the external-audio sources start taking randomization from silence.
TEST_CASE(input_bus_host_enabled_with_no_selection_leaves_external_sources_inert) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("input_bus_enabled_no_selection"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    // The host enables the bus -- and delivers real, nonzero samples into
    // it, so a passing assertion below cannot be credited to "there was
    // never anything to read" instead of to the connected gate actually
    // holding.
    juce::AudioProcessor::Bus* inputBus = processor.getBus(true, 0);
    REQUIRE_TRUE(inputBus != nullptr);
    REQUIRE_TRUE(inputBus->enable(true));
    REQUIRE_TRUE(processor.InputSelectionForTest() == 0);  // the operator selected nothing.

    buffer.clear();
    juce::AudioBuffer<float> hostInputView = processor.getBusBuffer(buffer, true, 0);
    REQUIRE_TRUE(hostInputView.getNumChannels() == 2);  // stereo -- the bus's own declared default layout.
    hostInputView.setSample(0, 0, 0.25f);
    processor.processBlock(buffer, midi);

    REQUIRE_TRUE(!processor.ApplicationForTest().Modulation().ExternalAudioConnected());
    REQUIRE_TRUE(processor.InputSelectionForTest() == 0);  // still None -- enablement alone never moves it.

    processor.releaseResources();
    std::cout << "  [input bus] host-enabled bus, no operator selection: external sources stayed inert.\n";
}

TEST_CASE(input_bus_layout_change_removing_the_selected_channel_falls_back_to_none) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("input_bus_layout_change_removes_channel"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    juce::AudioProcessor::Bus* inputBus = processor.getBus(true, 0);
    REQUIRE_TRUE(inputBus != nullptr);
    REQUIRE_TRUE(inputBus->enable(true));
    DispatchInputSelect(processor);  // None -> Mod.
    REQUIRE_TRUE(processor.InputSelectionForTest() == 1);
    buffer.clear();
    processor.processBlock(buffer, midi);
    REQUIRE_TRUE(processor.ApplicationForTest().Modulation().ExternalAudioConnected());  // positive control.

    // The host changes the layout mid-session, disabling the bus outright
    // -- the channel index 1 named is now gone. processorLayoutsChanged()
    // (fired synchronously by enable(): "Re-validate against the current
    // bus on every layout change") re-derives the
    // option list (now just "None") and re-validates the selection against
    // it.
    REQUIRE_TRUE(inputBus->enable(false));
    REQUIRE_TRUE(processor.InputSelectionForTest() == 0);  // fell back, never left pointing at a gone channel.

    buffer.clear();
    processor.processBlock(buffer, midi);
    REQUIRE_TRUE(!processor.ApplicationForTest().Modulation().ExternalAudioConnected());

    processor.releaseResources();
    std::cout << "  [input bus] layout change removed the selected channel: selection fell back to None.\n";
}

// IN:'s Pass survives a save and restore, and a state saved before IN: had a mode restores as Mod even
// when its old selection index (2 = the second channel, 3 = Sum) is the
// index Pass now has.
namespace input_mode_state {

std::string SavedState(frogg3rs_vst::FroggersPluginProcessor& processor) {
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    REQUIRE_TRUE(state.getSize() > 0);
    return std::string(static_cast<const char*>(state.getData()), state.getSize());
}

// The same document with no inputMode key and `legacySelection` as its
// inputSelection: a state written before inputMode existed.
std::string AsLegacyState(const std::string& text, std::int64_t legacySelection) {
    // Room for the whole saved patch, LooP included; production restores
    // grow their arena instead (PumpStatePersistence).
    synth::JsonArena arena(1024 * 1024);
    synth::JSON original = arena.Loads(text.c_str());
    REQUIRE_TRUE(!original.IsNull());
    synth::JSON originalExtras = original.Get("sessionExtras");
    REQUIRE_TRUE(!originalExtras.IsNull());
    REQUIRE_TRUE(!originalExtras.Get("inputMode").IsNull());  // the key this strips really was written.
    synth::JSON extras = arena.Object();
    for (const char* key : {"freezeLatched", "visibleBankIndex", "controllerRows", "currentPatch"}) {
        if (!originalExtras.Get(key).IsNull()) extras.SetNew(key, originalExtras.Get(key));
    }
    extras.SetNew("inputSelection", arena.Integer(legacySelection));
    synth::JSON result = arena.Object();
    for (const char* key : {"schema", "schemaVersion", "patchName", "parameterValues", "midiInstrument"}) {
        if (!original.Get(key).IsNull()) result.SetNew(key, original.Get(key));
    }
    result.SetNew("sessionExtras", extras);
    char* dumped = result.Dumps(JSON_ENCODE_ANY);
    REQUIRE_TRUE(dumped != nullptr);
    std::string out(dumped);
    std::free(dumped);
    return out;
}

// A fresh processor with its input bus enabled, restored from `text`.
void Restore(frogg3rs_vst::FroggersPluginProcessor& fresh, const std::string& text) {
    REQUIRE_TRUE(fresh.getBus(true, 0) != nullptr && fresh.getBus(true, 0)->enable(true));
    fresh.setRateAndBufferSizeDetails(48000.0, 256);
    fresh.prepareToPlay(48000.0, 256);
    REQUIRE_TRUE(fresh.InputSelectionForTest() == 0);
    fresh.setStateInformation(text.data(), static_cast<int>(text.size()));
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    PumpAndSettle(fresh, buffer, midi);
}

}  // namespace input_mode_state

TEST_CASE(state_information_round_trips_pass_and_restores_a_legacy_selection_as_mod) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_input_mode_source"));
    REQUIRE_TRUE(source.getBus(true, 0) != nullptr && source.getBus(true, 0)->enable(true));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    DispatchInputSelect(source);  // None -> Mod
    DispatchInputSelect(source);  // Mod -> Pass
    REQUIRE_TRUE(source.InputSelectionForTest() == 2);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    PumpAndSettle(source, buffer, midi);
    REQUIRE_TRUE(source.ApplicationForTest().PassActive());
    const std::string saved = input_mode_state::SavedState(source);
    source.releaseResources();

    frogg3rs_vst::FroggersPluginProcessor passTarget(ScratchDataPaths("state_input_mode_pass_target"));
    input_mode_state::Restore(passTarget, saved);
    REQUIRE_TRUE(passTarget.InputSelectionForTest() == 2);
    REQUIRE_TRUE(passTarget.ApplicationForTest().PassActive());
    REQUIRE_TRUE(!passTarget.ApplicationForTest().Modulation().ExternalAudioConnected());
    passTarget.releaseResources();

    for (const std::int64_t legacy : {std::int64_t{1}, std::int64_t{2}, std::int64_t{3}}) {
        frogg3rs_vst::FroggersPluginProcessor legacyTarget(ScratchDataPaths("state_input_mode_legacy_target"));
        input_mode_state::Restore(legacyTarget, input_mode_state::AsLegacyState(saved, legacy));
        REQUIRE_TRUE(legacyTarget.InputSelectionForTest() == 1);
        REQUIRE_TRUE(!legacyTarget.ApplicationForTest().PassActive());
        REQUIRE_TRUE(legacyTarget.ApplicationForTest().Modulation().ExternalAudioConnected());
        legacyTarget.releaseResources();
    }
}

TEST_CASE(state_information_round_trips_the_input_selection_when_a_channel_is_chosen) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_input_selection_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;

    juce::AudioProcessor::Bus* sourceInputBus = source.getBus(true, 0);
    REQUIRE_TRUE(sourceInputBus != nullptr);
    REQUIRE_TRUE(sourceInputBus->enable(true));
    DispatchInputSelect(source);  // None -> Mod.
    REQUIRE_TRUE(source.InputSelectionForTest() == 1);
    PumpAndSettle(source, sourceBuffer, midi);
    REQUIRE_TRUE(source.ApplicationForTest().Modulation().ExternalAudioConnected());

    juce::MemoryBlock state;
    source.getStateInformation(state);
    REQUIRE_TRUE(state.getSize() > 0);
    source.releaseResources();

    // A FRESH processor, its own scratch root -- same discipline as the
    // parameter/freeze-latch/bank-index round-trip tests above. Its bus is
    // enabled to the SAME shape the source's was: a restore only ever
    // re-validates against the CURRENT bus (ApplyInputSelection()'s own
    // comment), so a target whose bus does not yet match cannot exercise a
    // successful restore -- that is state_information_restore_clamps_an_
    // out_of_range_saved_bank_to_the_default_page's own shape of case
    // (a mismatched target), covered for the analogous bank key already.
    frogg3rs_vst::FroggersPluginProcessor fresh(ScratchDataPaths("state_input_selection_restore"));
    juce::AudioProcessor::Bus* freshInputBus = fresh.getBus(true, 0);
    REQUIRE_TRUE(freshInputBus != nullptr);
    REQUIRE_TRUE(freshInputBus->enable(true));
    fresh.setRateAndBufferSizeDetails(48000.0, 256);
    fresh.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> freshBuffer(2, 256);

    // Confirmed at "None" FIRST -- a fresh processor's own real default --
    // so the restore assertion below cannot pass merely because the
    // selected channel happens to already be where it started.
    REQUIRE_TRUE(fresh.InputSelectionForTest() == 0);
    REQUIRE_TRUE(!fresh.ApplicationForTest().Modulation().ExternalAudioConnected());

    fresh.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(fresh, freshBuffer, midi);

    REQUIRE_TRUE(fresh.InputSelectionForTest() == 1);
    REQUIRE_TRUE(fresh.ApplicationForTest().Modulation().ExternalAudioConnected());

    fresh.releaseResources();

    std::cout << "  [state] input selection round trip: operator selected the bus's first channel -> survived "
                 "getStateInformation() -> setStateInformation() on a fresh processor, InputSelectionForTest()="
              << fresh.InputSelectionForTest() << ".\n";
}

TEST_CASE(state_information_legacy_blob_without_input_selection_key_restores_to_none) {
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("state_input_selection_missing_key_source"));
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;
    PumpAndSettle(source, sourceBuffer, midi);  // settle before saving, same discipline as the freeze/bank tests.

    juce::MemoryBlock fullState;
    source.getStateInformation(fullState);
    REQUIRE_TRUE(fullState.getSize() > 0);
    source.releaseResources();
    const std::string fullText(static_cast<const char*>(fullState.getData()), fullState.getSize());
    // Reuses the SAME trimming helper the bank-index "missing key" test
    // above uses: it keeps only "freezeLatched" in sessionExtras, so the
    // trimmed blob has no "inputSelection" key either -- exactly a blob
    // saved before the "inputSelection" key existed.
    const std::string trimmedText = BuildPatchTextWithSessionExtrasKeepingOnlyFreezeLatched(fullText);
    REQUIRE_TRUE(trimmedText.find("sessionExtras") != std::string::npos);
    REQUIRE_TRUE(trimmedText.find("inputSelection") == std::string::npos);

    // The target's bus is enabled (unlike a fresh processor's own default)
    // so a MISTAKEN read of some other key as a selection, or a bug that
    // defaulted to "select whatever exists," would have a real channel to
    // land on and be caught here -- the missing key must produce "None" on
    // its own, not merely because there was nothing else it could have
    // been.
    frogg3rs_vst::FroggersPluginProcessor target(ScratchDataPaths("state_input_selection_missing_key_restore"));
    juce::AudioProcessor::Bus* targetInputBus = target.getBus(true, 0);
    REQUIRE_TRUE(targetInputBus != nullptr);
    REQUIRE_TRUE(targetInputBus->enable(true));
    target.setRateAndBufferSizeDetails(48000.0, 256);
    target.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> targetBuffer(2, 256);

    target.setStateInformation(trimmedText.data(), static_cast<int>(trimmedText.size()));
    PumpAndSettle(target, targetBuffer, midi);

    REQUIRE_TRUE(target.InputSelectionForTest() == 0);
    REQUIRE_TRUE(!target.ApplicationForTest().Modulation().ExternalAudioConnected());

    target.releaseResources();

    std::cout << "  [state] sessionExtras present, inputSelection key absent: restored to None on a bus that DID "
                 "have a channel available.\n";
}

// A signal on the bus's own one channel, with that channel selected, must
// actually reach the external-audio source -- not just flip `connected`
// (already covered above). Constant across the whole block so the block's
// LAST sample (what Step() leaves the source holding once the block ends)
// is a known, stateable quantity: NormalizeBipolarToUnit(0.6f) == 0.8f
// exactly (both 0.6f and 0.8f are exactly representable in float).
TEST_CASE(input_bus_selected_channel_signal_reaches_the_external_audio_source) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("input_bus_selected_channel_signal"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioProcessor::Bus* inputBus = processor.getBus(true, 0);
    REQUIRE_TRUE(inputBus != nullptr);
    REQUIRE_TRUE(inputBus->enable(true));
    DispatchInputSelect(processor);  // None -> Mod.
    REQUIRE_TRUE(processor.InputSelectionForTest() == 1);

    // Step() only runs while the transport is running (FroggersAppCore::
    // ProcessBlock()'s own transportRunningNow gate) -- without this, the
    // source would never move off its inert default and this test would
    // prove nothing.
    processor.TestStartTransport();

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    buffer.clear();
    juce::AudioBuffer<float> hostInputView = processor.getBusBuffer(buffer, true, 0);
    REQUIRE_TRUE(hostInputView.getNumChannels() == 2);  // stereo -- the bus's own declared default layout.
    constexpr float kDrivenSample = 0.6f;
    for (int s = 0; s < hostInputView.getNumSamples(); ++s) {
        hostInputView.setSample(0, s, kDrivenSample);  // the same signal on both sides: the
        hostInputView.setSample(1, s, kDrivenSample);  // mono downmix is that signal itself.
    }
    processor.processBlock(buffer, midi);

    REQUIRE_TRUE(processor.ApplicationForTest().Modulation().ExternalAudioConnected());  // positive control.
    const float sourceValue = processor.ApplicationForTest().Modulation().ExternalAudioSourceForTest();
    REQUIRE_TRUE(std::fabs(sourceValue - 0.8f) < 1.0e-4f);

    processor.releaseResources();
    std::cout << "  [input bus] selected channel: driven sample=" << kDrivenSample
              << " -> external-audio source=" << sourceValue << " (expected 0.8).\n";
}

// The bus was widened from mono-only to mono-or-stereo (isBusesLayoutSupported()'s
// own comment, FroggersPluginProcessor.cpp) precisely so the selection
// machinery above stops being unreachable code past index 1. The four
// TEST_CASEs below exercise that width directly: (a)/(b) the bus's own
// layout negotiation, (c) the option list a real stereo bus produces, (d)
// the second-channel and Sum reads driven through a real processBlock().
TEST_CASE(input_bus_can_be_enabled_as_stereo_and_the_plugin_accepts_it) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("input_bus_stereo_accept"));
    juce::AudioProcessor::Bus* inputBus = processor.getBus(true, 0);
    REQUIRE_TRUE(inputBus != nullptr);

    REQUIRE_TRUE(inputBus->setCurrentLayout(juce::AudioChannelSet::stereo()));
    REQUIRE_TRUE(inputBus->isEnabled());
    REQUIRE_TRUE(inputBus->getNumberOfChannels() == 2);

    // A layout isBusesLayoutSupported() must still reject: wider than
    // stereo, even with the output left at its own required stereo --
    // proves the widening stopped at stereo rather than opening the bus to
    // anything.
    juce::AudioProcessor::BusesLayout quadInputRejected;
    quadInputRejected.inputBuses.add(juce::AudioChannelSet::quadraphonic());
    quadInputRejected.outputBuses.add(juce::AudioChannelSet::stereo());
    REQUIRE_TRUE(!processor.checkBusesLayoutSupported(quadInputRejected));

    std::cout << "  [input bus] setCurrentLayout(stereo()) accepted, getNumberOfChannels()="
              << inputBus->getNumberOfChannels() << "; quadraphonic input still rejected.\n";
}

TEST_CASE(input_bus_mono_and_disabled_are_still_accepted) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("input_bus_mono_and_disabled_accept"));
    juce::AudioProcessor::Bus* inputBus = processor.getBus(true, 0);
    REQUIRE_TRUE(inputBus != nullptr);

    REQUIRE_TRUE(inputBus->setCurrentLayout(juce::AudioChannelSet::mono()));
    REQUIRE_TRUE(inputBus->isEnabled());
    REQUIRE_TRUE(inputBus->getNumberOfChannels() == 1);

    REQUIRE_TRUE(inputBus->setCurrentLayout(juce::AudioChannelSet::disabled()));
    REQUIRE_TRUE(!inputBus->isEnabled());

    std::cout << "  [input bus] mono() and disabled() both still accepted after the stereo widening.\n";
}

TEST_CASE(input_bus_stereo_options_are_none_mod_and_pass) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("input_bus_stereo_options"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioProcessor::Bus* inputBus = processor.getBus(true, 0);
    REQUIRE_TRUE(inputBus != nullptr);
    REQUIRE_TRUE(inputBus->setCurrentLayout(juce::AudioChannelSet::stereo()));
    REQUIRE_TRUE(inputBus->getNumberOfChannels() == 2);

    // External Audio is one mono signal: a stereo bus offers no per-channel
    // choice, only what the downmix does: None, Mod or Pass.
    const std::vector<std::string> labels = processor.InputOptionLabelsForTest();
    REQUIRE_TRUE(labels.size() == 3);
    REQUIRE_TRUE(labels[0] == "None");
    REQUIRE_TRUE(labels[1] == "Mod");
    REQUIRE_TRUE(labels[2] == "Pass");

    processor.releaseResources();
    std::cout << "  [input bus] stereo option labels: [" << labels[0] << ", " << labels[1] << ", " << labels[2]
              << "].\n";
}

TEST_CASE(input_bus_stereo_mod_reads_the_mono_downmix_and_the_cycle_returns_to_none) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("input_bus_stereo_on_downmix"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    juce::AudioProcessor::Bus* inputBus = processor.getBus(true, 0);
    REQUIRE_TRUE(inputBus != nullptr);
    REQUIRE_TRUE(inputBus->setCurrentLayout(juce::AudioChannelSet::stereo()));
    REQUIRE_TRUE(inputBus->getNumberOfChannels() == 2);

    processor.TestStartTransport();  // Step() only runs while the transport is running.

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    // Unequal sides, so reading either one alone (0.8 or 0.4 normalized)
    // cannot pass for the mean: (0.6 + -0.2) / 2 == 0.2, normalized 0.6.
    constexpr float kChannel0Sample = 0.6f;
    constexpr float kChannel1Sample = -0.2f;
    auto runDrivenBlock = [&] {
        buffer.clear();
        juce::AudioBuffer<float> view = processor.getBusBuffer(buffer, true, 0);
        for (int s = 0; s < view.getNumSamples(); ++s) {
            view.setSample(0, s, kChannel0Sample);
            view.setSample(1, s, kChannel1Sample);
        }
        processor.processBlock(buffer, midi);
    };

    DispatchInputSelect(processor);  // None -> Mod.
    REQUIRE_TRUE(processor.InputSelectionForTest() == 1);
    runDrivenBlock();
    REQUIRE_TRUE(processor.ApplicationForTest().Modulation().ExternalAudioConnected());
    const float onValue = processor.ApplicationForTest().Modulation().ExternalAudioSourceForTest();
    REQUIRE_TRUE(std::fabs(onValue - 0.6f) < 1.0e-4f);

    DispatchInputSelect(processor);  // Mod -> Pass.
    REQUIRE_TRUE(processor.InputSelectionForTest() == 2);
    runDrivenBlock();
    REQUIRE_TRUE(!processor.ApplicationForTest().Modulation().ExternalAudioConnected());
    REQUIRE_TRUE(processor.ApplicationForTest().PassActive());
    DispatchInputSelect(processor);  // Pass -> None.
    REQUIRE_TRUE(processor.InputSelectionForTest() == 0);
    runDrivenBlock();
    REQUIRE_TRUE(!processor.ApplicationForTest().Modulation().ExternalAudioConnected());

    processor.releaseResources();
    std::cout << "  [input bus] stereo Mod: mean of 0.6 and -0.2 -> " << onValue
              << " (expected 0.6); Pass then None complete the cycle.\n";
}

// -- 7. Plugin data paths -----------------------------------------------
// PluginDataPaths() clears configFile: a plugin instance must read and write
// none of the standalone's own runtime configuration or recorded patch
// version, however far off its defaults the standalone's own saved data is.

std::string ReadFileBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE_TRUE(static_cast<bool>(in));
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

TEST_CASE(new_instance_reads_and_writes_none_of_the_standalones_data) {
    const std::filesystem::path dataRoot =
        std::filesystem::temp_directory_path() / "froggers-vst-host-tests" / "new_instance_data_paths";
    std::filesystem::remove_all(dataRoot);

    const synth::RuntimeDataPaths pluginPaths = frogg3rs_vst::FroggersPluginProcessor::PluginDataPaths(dataRoot);
    std::filesystem::create_directories(pluginPaths.patchesRoot);

    // A saved patch off its default, with a Twister row of its own -- the
    // same shape a standalone-saved patch has.
    synth::MidiInstrumentConfig patchInstrument;
    synth::MidiControllerSlot twisterSlot;
    twisterSlot.name = "Twister";
    twisterSlot.kind = synth::MidiProfileKind::MfTwister;
    twisterSlot.config = synth::MfTwisterDefaultProfileConfig();
    twisterSlot.input = synth::MidiEndpointRef{"twister.in", "Midi Fighter Twister"};
    twisterSlot.output = synth::MidiEndpointRef{"twister.out", "Midi Fighter Twister"};
    REQUIRE_TRUE(patchInstrument.AddController(std::move(twisterSlot)));

    // A throwaway engine, over no data paths of its own, purely to reach the
    // real FroggersParameterModel and build a genuine patch document off its
    // default -- never the instance under test.
    synth::Engine<synth_froggers::FroggersApp> setupEngine([] { return std::uint64_t{0}; });
    setupEngine.Initialize();
    setupEngine.Manager().ComputeAllParameters();

    synth::JsonArena arena(64 * 1024);
    synth::JSON patchRoot = synth::BuildPatchJSON(arena, "standalone-patch", setupEngine.Manager(), patchInstrument,
                                                  /*audioDevice=*/{}, /*carryInstrument=*/true);
    REQUIRE_TRUE(!patchRoot.IsNull());
    char* dumpedPatch = patchRoot.Dumps(JSON_ENCODE_ANY);
    REQUIRE_TRUE(dumpedPatch != nullptr);
    const std::string patchJsonText(dumpedPatch);
    std::free(dumpedPatch);

    const std::filesystem::path patchDir = pluginPaths.patchesRoot / "OnDisk";
    const std::filesystem::path versionFile =
        synth::SavePatchVersionInDirectory(patchDir, patchJsonText, std::chrono::system_clock::now());
    REQUIRE_TRUE(!versionFile.empty());

    // The standalone's own configuration: records that version and holds the
    // same Twister row. Read only by a host that keeps a configuration file
    // -- this plugin instance never does (pluginPaths.configFile is empty).
    const std::filesystem::path standaloneConfigFile =
        synth::SheafPatchDataPathsForApp(dataRoot, synth_froggers::FroggersManifest().appId).configFile;
    const std::string lastPatchVersion =
        std::filesystem::relative(versionFile, pluginPaths.patchesRoot).generic_string();
    REQUIRE_TRUE(synth::SaveRuntimeConfigFile(standaloneConfigFile, patchInstrument, synth::AudioDeviceState{},
                                              synth::SyncConfig{}, lastPatchVersion) ==
                 synth::RuntimeConfigFileStatus::Ok);

    const std::string configBytesBefore = ReadFileBytes(standaloneConfigFile);
    const std::string treeBefore = SnapshotDirectoryTree(dataRoot);

    frogg3rs_vst::FroggersPluginProcessor processor(pluginPaths);

    REQUIRE_TRUE(processor.MidiControllerCountForTest() == 0);
    REQUIRE_TRUE(!processor.CurrentPatchRelativePathForTest().has_value());

    REQUIRE_TRUE(ReadFileBytes(standaloneConfigFile) == configBytesBefore);
    REQUIRE_TRUE(SnapshotDirectoryTree(dataRoot) == treeBefore);

    processor.releaseResources();
    std::cout << "  [plugin data paths] MidiControllerCount=" << processor.MidiControllerCountForTest()
              << " (expected 0), standalone's config and data tree unchanged.\n";
}

// -- 8. Controller rows open their own ports -----------------------------
// The processor's own MidiConnectionManager opens and closes each row's
// ports exactly as the standalone's does; every case below drives a fake
// MidiDeviceAccess so no real hardware is touched (mirrors
// External/Sheaf/projects/synth/juce/MidiConnectionManagerTests.cpp's own
// FakeDeviceAccess, extended to more than one device pair at once).

// The observable state of one fake endpoint, owned by FakeMidiDeviceAccess
// itself rather than by the endpoint object: MidiConnectionManager (and
// therefore every endpoint it built) is destroyed with the processor under
// test, but several cases below (the destructor case especially) need to
// read what an endpoint recorded AFTER that processor is gone. A log
// outliving the endpoint that writes into it is what makes that safe.
struct FakeInputLog {
    std::vector<std::string> opens;
    int closes = 0;
    bool isOpen = false;
};

struct FakeOutputLog {
    std::vector<std::string> opens;
    std::vector<bool> senderRunningAtClose;
    std::vector<synth::BasicMidi> sent;
    bool isOpen = false;
};

class FakeMidiInputEndpoint final : public synth_runtime::MidiInputEndpoint {
public:
    explicit FakeMidiInputEndpoint(FakeInputLog* log) : log_(log) {}
    bool Open(const juce::String& identifier) override {
        log_->opens.push_back(identifier.toStdString());
        log_->isOpen = true;
        return true;
    }
    void Close() override {
        ++log_->closes;
        log_->isOpen = false;
    }
    void SetProcessor(std::unique_ptr<synth::MidiInProcessor> processor) override {
        std::lock_guard<std::mutex> lock(mutex_);
        processor_ = std::move(processor);
    }
    // Delivers straight to whatever processor MidiConnectionManager last
    // installed here -- the same call a real JUCE MIDI callback makes
    // (MidiInHandler::handleIncomingMidiMessage, juce/MidiHandlers.hpp). A
    // real JUCE input delivers nothing while its device is not open; this
    // fake matches that -- log_->isOpen is the same flag Open()/Close()
    // above maintain, so a port this test never opened (or already closed)
    // delivers nothing here either.
    void Deliver(const synth::BasicMidi& midi) {
        if (!log_->isOpen) {
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        if (processor_) {
            processor_->Process(midi);
        }
    }

private:
    FakeInputLog* log_;
    std::mutex mutex_;
    std::unique_ptr<synth::MidiInProcessor> processor_;
};

class FakeMidiOutputEndpoint final : public synth_runtime::MidiOutputEndpoint {
public:
    // `senderSlot` points at a field the test fills in once the real
    // MidiSender exists (ContextForTest().midiSender, valid only after the
    // processor's constructor returns) -- read lazily, at Close() time, not
    // captured up front: this endpoint is built from inside that same
    // constructor's own StartupReconcile() call, before the field is set.
    FakeMidiOutputEndpoint(FakeOutputLog* log, synth::MidiSender* const* senderSlot)
        : log_(log), senderSlot_(senderSlot) {}
    bool Open(const juce::String& identifier) override {
        log_->opens.push_back(identifier.toStdString());
        log_->isOpen = true;
        return true;
    }
    void Close() override {
        log_->senderRunningAtClose.push_back(senderSlot_ != nullptr && *senderSlot_ != nullptr &&
                                             (*senderSlot_)->IsRunning());
        log_->isOpen = false;
    }
    void Send(const synth::BasicMidi& midi) override { log_->sent.push_back(midi); }

private:
    FakeOutputLog* log_;
    synth::MidiSender* const* senderSlot_ = nullptr;
};

// One or more named device pairs, each independently toggled present or
// absent, and the log for every controller slot's fake endpoints, in
// construction order -- ResizeToControllerCount() builds one input and one
// output per growing slot index, in index order, matching the order
// controller rows are added in every case below. Logs live in `std::deque`s
// (never reallocated on growth, unlike a vector) so a pointer handed to an
// endpoint at construction stays valid for that endpoint's whole lifetime.
class FakeMidiDeviceAccess {
public:
    std::size_t AddPair(std::string name, std::string inputIdentifier, std::string outputIdentifier) {
        pairs_.push_back(Pair{std::move(inputIdentifier), name, std::move(outputIdentifier), name, true});
        return pairs_.size() - 1;
    }

    synth::MidiEndpointRef InputRef(std::size_t pairIx) const {
        return synth::MidiEndpointRef{pairs_[pairIx].inputIdentifier, pairs_[pairIx].inputName};
    }
    synth::MidiEndpointRef OutputRef(std::size_t pairIx) const {
        return synth::MidiEndpointRef{pairs_[pairIx].outputIdentifier, pairs_[pairIx].outputName};
    }
    void SetPresent(std::size_t pairIx, bool present) { pairs_[pairIx].present = present; }

    synth::MidiDeviceList Enumerate() const {
        synth::MidiDeviceList list;
        for (const Pair& pair : pairs_) {
            if (pair.present) {
                list.inputs.push_back({pair.inputIdentifier, pair.inputName});
                list.outputs.push_back({pair.outputIdentifier, pair.outputName});
            }
        }
        return list;
    }

    synth_runtime::MidiDeviceAccess Access() {
        synth_runtime::MidiDeviceAccess access;
        access.enumerate = [this] { return Enumerate(); };
        access.makeInput = [this](synth_juce::RuntimeMidiEpoch) -> std::unique_ptr<synth_runtime::MidiInputEndpoint> {
            FakeInputLog& log = inputs.emplace_back();
            auto endpoint = std::make_unique<FakeMidiInputEndpoint>(&log);
            // Deliver() must reach the LIVE endpoint (it forwards into
            // whatever synth::MidiInProcessor is currently installed), so a
            // test drives it through this pointer -- valid only while the
            // processor under test is alive, unlike the logs above.
            inputEndpoints.push_back(endpoint.get());
            return endpoint;
        };
        access.makeOutput =
            [this](synth_juce::RuntimeMidiEpoch) -> std::unique_ptr<synth_runtime::MidiOutputEndpoint> {
            FakeOutputLog& log = outputs.emplace_back();
            return std::make_unique<FakeMidiOutputEndpoint>(&log, &sender);
        };
        access.pollInterval = pollInterval;
        return access;
    }

    std::chrono::milliseconds pollInterval{std::chrono::seconds(5)};
    std::deque<FakeInputLog> inputs;
    std::deque<FakeOutputLog> outputs;
    // Live endpoint pointers, index-aligned with `inputs` above -- see
    // makeInput's own comment for why Deliver() needs these instead of the
    // logs.
    std::vector<FakeMidiInputEndpoint*> inputEndpoints;
    // Filled in by the test right after constructing the processor
    // (ContextForTest().midiSender) -- FakeMidiOutputEndpoint reads through
    // this pointer lazily, since it is built before the sender exists (see
    // its own comment).
    synth::MidiSender* sender = nullptr;

private:
    struct Pair {
        std::string inputIdentifier;
        std::string inputName;
        std::string outputIdentifier;
        std::string outputName;
        bool present = true;
    };
    std::vector<Pair> pairs_;
};

// One real, wizard-generated MidiControllerSlot for `wizardId`, bound to
// `input`/`output` -- the same ConfigForm()/GenerateProfile() path the
// Controllers page's add row uses for a catalog default (mirrors
// FroggersControllersPageTests.cpp's own GenerateCatalogSlots), never a
// hand-built config.
synth::MidiControllerSlot MakeCatalogControllerSlot(const std::string& wizardId, const std::string& name,
                                                    const synth::MidiEndpointRef& input,
                                                    const synth::MidiEndpointRef& output) {
    static const synth::MidiAppCatalog kCatalog = synth_froggers::FroggersMidiCatalog();
    static const std::vector<synth::ControllerWizardDescriptor> kRegistry =
        synth::MakeControllerWizardRegistry(kCatalog);
    std::unique_ptr<synth::ControllerWizard> wizard = synth::MakeControllerWizard(kRegistry, wizardId);
    REQUIRE_TRUE(wizard != nullptr);
    std::unique_ptr<synth::ControllerConfigForm> form = wizard->ConfigForm();
    REQUIRE_TRUE(form != nullptr);
    const synth::WizardGenerationContext context{.name = name, .input = input, .output = output};
    synth::WizardGenerationResult result = wizard->GenerateProfile(*form, context);
    REQUIRE_TRUE(static_cast<bool>(result));
    return std::move(*result.controller);
}

// Adds a row generated from `wizardId`, bound to fake pair `pairIx`, to
// `processor`'s live instrument -- commits through Engine::EditInstrument,
// the same seam the Controllers page's own Add row uses, which rebuilds MIDI
// processors and runs one reconcile pass synchronously, so the row's ports
// are already open (its pair being present) by the time this returns.
void AddControllerRow(frogg3rs_vst::FroggersPluginProcessor& processor, FakeMidiDeviceAccess& access,
                      std::size_t pairIx, const std::string& wizardId, const std::string& name) {
    processor.GetEngine().EditInstrument([&](synth::MidiInstrumentConfig& instrument) {
        REQUIRE_TRUE(instrument.AddController(
            MakeCatalogControllerSlot(wizardId, name, access.InputRef(pairIx), access.OutputRef(pairIx))));
    });
}

TEST_CASE(twister_row_turn_moves_the_shown_pages_slot_zero) {
    FakeMidiDeviceAccess access;
    const std::size_t twisterPair = access.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("twister_turn_slot_zero"), access.Access());
    access.sender = processor.ContextForTest().midiSender;
    AddControllerRow(processor, access, twisterPair, "froggers.twister", "Twister");
    REQUIRE_TRUE(access.inputs.size() == 1);
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    juce::AudioProcessorParameter* audioSlot0 = FindHostParamById(processor, "bank0.slot0");
    juce::AudioProcessorParameter* envelopeSlot0 = FindHostParamById(processor, "bank1.slot0");
    REQUIRE_TRUE(audioSlot0 != nullptr && envelopeSlot0 != nullptr);
    const float audioDefault = audioSlot0->getValue();
    const float envelopeDefault = envelopeSlot0->getValue();

    // Channel 1, CC 0 (encoder 1, clockwise) while Audio is the shown page.
    access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 0, 0, 65));
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(audioSlot0->getValue() > audioDefault);
    const float audioAfterFirstTurn = audioSlot0->getValue();

    // Move to the Envelope page (bank 1) -- the same seam the operator's own
    // page button dispatches.
    processor.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::WithValue(synth_froggers::FroggersActions::kPageSelect, "1"));
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == 1);

    // The same turn now moves Envelope's slot 0, not Audio's.
    access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 0, 0, 65));
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(envelopeSlot0->getValue() > envelopeDefault);
    REQUIRE_TRUE(std::fabs(audioSlot0->getValue() - audioAfterFirstTurn) < 1.0e-4f);

    processor.releaseResources();
    std::cout << "  [controller ports] Twister turn: Audio slot0 " << audioDefault << " -> " << audioAfterFirstTurn
              << "; after page select, Envelope slot0 " << envelopeDefault << " -> " << envelopeSlot0->getValue()
              << " (Audio unchanged).\n";
}

TEST_CASE(twister_side_button_moves_to_the_next_page) {
    FakeMidiDeviceAccess access;
    const std::size_t twisterPair = access.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("twister_side_button_next_page"),
                                                    access.Access());
    access.sender = processor.ContextForTest().midiSender;
    AddControllerRow(processor, access, twisterPair, "froggers.twister", "Twister");
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == 0);
    // Channel 4, CC 8 (the left side button, Page Next), press then release.
    access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 3, 8, 127));
    access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 3, 8, 0));
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(processor.ApplicationForTest().ActivePageIndex() == 1);

    processor.releaseResources();
    std::cout << "  [controller ports] Twister side button: page moved from Audio to Envelope.\n";
}

TEST_CASE(twister_row_feedback_reaches_its_output_port) {
    FakeMidiDeviceAccess access;
    const std::size_t twisterPair = access.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("twister_feedback"), access.Access());
    access.sender = processor.ContextForTest().midiSender;
    AddControllerRow(processor, access, twisterPair, "froggers.twister", "Twister");
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    REQUIRE_TRUE(access.outputs.size() == 1);
    REQUIRE_TRUE(access.sender != nullptr);
    REQUIRE_TRUE(access.sender->FlushForTests(std::chrono::milliseconds(500)));
    const std::size_t sentBeforeTurn = access.outputs[0].sent.size();

    access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 0, 0, 65));
    buffer.clear();
    processor.processBlock(buffer, midi);
    processor.PumpMessageThreadForTest();
    REQUIRE_TRUE(access.sender->FlushForTests(std::chrono::milliseconds(500)));

    bool foundRingFeedback = false;
    for (std::size_t i = sentBeforeTurn; i < access.outputs[0].sent.size(); ++i) {
        const synth::BasicMidi& msg = access.outputs[0].sent[i];
        if (msg.IsCC() && msg.Channel() == 0 && msg.GetCC() == 0) {
            foundRingFeedback = true;
            break;
        }
    }
    REQUIRE_TRUE(foundRingFeedback);

    processor.releaseResources();
    std::cout << "  [controller ports] Twister turn: output recorded " << access.outputs[0].sent.size()
              << " message(s) total, including ring feedback on channel 1 CC 0.\n";
}

TEST_CASE(replugged_twister_reconnects_and_resends_feedback) {
    FakeMidiDeviceAccess access;
    access.pollInterval = std::chrono::milliseconds(1);
    const std::size_t twisterPair = access.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("twister_replug"), access.Access());
    access.sender = processor.ContextForTest().midiSender;
    AddControllerRow(processor, access, twisterPair, "froggers.twister", "Twister");
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    REQUIRE_TRUE(access.sender->FlushForTests(std::chrono::milliseconds(500)));
    const std::size_t sentBeforeUnplug = access.outputs[0].sent.size();

    access.SetPresent(twisterPair, false);
    bool bothOffline = false;
    for (int attempt = 0; attempt < 100 && !bothOffline; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        processor.PumpMessageThreadForTest();
        const synth::MidiConnectionState& state = processor.MidiConnections().State();
        bothOffline = !state.controllers.empty() &&
                     state.controllers[0].input.status == synth::MidiEndpointStatus::Offline &&
                     state.controllers[0].output.status == synth::MidiEndpointStatus::Offline;
    }
    REQUIRE_TRUE(bothOffline);

    access.SetPresent(twisterPair, true);
    bool bothOnline = false;
    for (int attempt = 0; attempt < 100 && !bothOnline; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        processor.PumpMessageThreadForTest();
        const synth::MidiConnectionState& state = processor.MidiConnections().State();
        bothOnline = !state.controllers.empty() &&
                    state.controllers[0].input.status == synth::MidiEndpointStatus::Online &&
                    state.controllers[0].output.status == synth::MidiEndpointStatus::Online;
    }
    REQUIRE_TRUE(bothOnline);

    // Reopening the output only clears its feedback processors' caches
    // (MidiConnectionManager's Resync -> Engine::ResetMidiOutputProcessors ->
    // MidiOutProcessor::Reset()) inside the SAME pump whose OnTimerTick()
    // reconcile pass just marked the port Online -- that pump's own
    // MessageThreadTick() already ran every output processor's Process()
    // (the call that actually enqueues MIDI) before OnTimerTick() runs, on
    // this class's own binding order (MessageThreadTick() then
    // midiConnections_->OnTimerTick(), FroggersPluginProcessor::
    // timerCallback()). So the resend those cleared caches produce is only
    // enqueued on the NEXT pump's Process() call, not the one that first
    // observes Online. Keep pumping (and flushing) until it shows up,
    // bounded the same way the Online poll above is.
    bool feedbackResent = access.sender->FlushForTests(std::chrono::milliseconds(500)) &&
                         access.outputs[0].sent.size() > sentBeforeUnplug;
    for (int attempt = 0; attempt < 100 && !feedbackResent; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        processor.PumpMessageThreadForTest();
        feedbackResent = access.sender->FlushForTests(std::chrono::milliseconds(500)) &&
                        access.outputs[0].sent.size() > sentBeforeUnplug;
    }
    REQUIRE_TRUE(feedbackResent);

    processor.releaseResources();
    std::cout << "  [controller ports] Twister replug: both ports went offline then back online, and feedback ("
              << access.outputs[0].sent.size() - sentBeforeUnplug << " new message(s)) followed.\n";
}

TEST_CASE(connect_messages_go_to_each_rows_output_when_it_opens) {
    FakeMidiDeviceAccess access;
    const std::size_t apcPair = access.AddPair("APC40", "apc40.in", "apc40.out");
    const std::size_t launchpadPair = access.AddPair("Launchpad X", "launchpad.in", "launchpad.out");

    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("connect_messages"), access.Access());
    access.sender = processor.ContextForTest().midiSender;
    AddControllerRow(processor, access, apcPair, "froggers.apc40.ableton", "APC40");
    AddControllerRow(processor, access, launchpadPair, "froggers.launchpad.x", "Launchpad X");
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(access.sender->FlushForTests(std::chrono::milliseconds(500)));

    REQUIRE_TRUE(access.outputs.size() == 2);
    const std::vector<std::uint8_t> kApcConnect = {0xF0, 0x47, 0x7F, 0x29, 0x60, 0x00,
                                                   0x04, 0x41, 0x09, 0x07, 0x01, 0xF7};
    const std::vector<std::uint8_t> kLaunchpadXConnect = {0xF0, 0x00, 0x20, 0x29, 0x02, 0x0C, 0x0E, 0x01, 0xF7};
    // OpenSysExMidiOutProcessor sends its connect message once, the first
    // time its own Process() runs -- interleaved with, not necessarily
    // before, the other output processors a row installs (an absolute-mode
    // encoder's own ring/LED feedback keeps re-sending every pump), so this
    // looks for the connect message anywhere in what the row sent, rather
    // than assuming it is literally the first entry.
    const auto containsMessage = [](const std::vector<synth::BasicMidi>& sent, const std::vector<std::uint8_t>& raw) {
        return std::any_of(sent.begin(), sent.end(),
                           [&raw](const synth::BasicMidi& msg) { return msg.raw == raw; });
    };
    REQUIRE_TRUE(!access.outputs[0].sent.empty());
    REQUIRE_TRUE(containsMessage(access.outputs[0].sent, kApcConnect));
    REQUIRE_TRUE(!access.outputs[1].sent.empty());
    REQUIRE_TRUE(containsMessage(access.outputs[1].sent, kLaunchpadXConnect));

    processor.releaseResources();
    std::cout << "  [controller ports] connect messages: APC40 (" << access.outputs[0].sent.size()
              << " sent) and Launchpad X (" << access.outputs[1].sent.size()
              << " sent) each recorded their own connect message.\n";
}

TEST_CASE(two_rows_each_read_only_their_own_port) {
    FakeMidiDeviceAccess access;
    const std::size_t twisterPair = access.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    const std::size_t apcPair = access.AddPair("APC40 Generic", "apc40g.in", "apc40g.out");

    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("two_rows_own_port"), access.Access());
    access.sender = processor.ContextForTest().midiSender;
    AddControllerRow(processor, access, twisterPair, "froggers.twister", "Twister");
    AddControllerRow(processor, access, apcPair, "froggers.apc40.generic", "APC40 Generic");
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    REQUIRE_TRUE(access.inputs.size() == 2);

    juce::AudioProcessorParameter* crispy0 = FindHostParamById(processor, "bank0.crispy");
    REQUIRE_TRUE(crispy0 != nullptr);
    const float crispyBefore = crispy0->getValue();
    const double bpmBefore = processor.ContextForTest().clockDiagnostics->Snapshot().currentBpm;

    // Channel 1, CC 14 -- an address both presets map, delivered only on the
    // Twister's own input.
    access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 0, 14, 65));
    buffer.clear();
    processor.processBlock(buffer, midi);
    processor.PumpMessageThreadForTest();

    REQUIRE_TRUE(crispy0->getValue() > crispyBefore);
    REQUIRE_TRUE(std::fabs(processor.ContextForTest().clockDiagnostics->Snapshot().currentBpm - bpmBefore) < 1.0e-6);

    processor.releaseResources();
    std::cout << "  [controller ports] two rows: Twister's own CC14 moved Crispy (" << crispyBefore << " -> "
              << crispy0->getValue() << ") and left BPM at " << bpmBefore << ".\n";
}

TEST_CASE(destroying_the_processor_stops_the_sender_before_closing_outputs) {
    FakeMidiDeviceAccess access;
    const std::size_t twisterPair = access.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    {
        frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("destroy_stops_sender"), access.Access());
        access.sender = processor.ContextForTest().midiSender;
        AddControllerRow(processor, access, twisterPair, "froggers.twister", "Twister");
        processor.setRateAndBufferSizeDetails(48000.0, 256);
        processor.prepareToPlay(48000.0, 256);
        juce::AudioBuffer<float> buffer(2, 256);
        juce::MidiBuffer midi;

        // Queue feedback right before teardown.
        access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 0, 0, 65));
        buffer.clear();
        processor.processBlock(buffer, midi);
        processor.PumpMessageThreadForTest();

        processor.releaseResources();
    }  // ~FroggersPluginProcessor runs here: stopTimer(), sender->Stop(), then midiConnections_.reset().

    REQUIRE_TRUE(!access.outputs.empty());
    REQUIRE_TRUE(!access.outputs[0].senderRunningAtClose.empty());
    for (bool wasRunning : access.outputs[0].senderRunningAtClose) {
        REQUIRE_TRUE(!wasRunning);
    }
    const std::size_t sentAtTeardown = access.outputs[0].sent.size();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    REQUIRE_TRUE(access.outputs[0].sent.size() == sentAtTeardown);

    std::cout << "  [controller ports] destroying the processor: the sender had stopped before Close(), and "
                 "nothing sent afterward.\n";
}

// -- 9. Controllers and File pages, through the plugin's own services -----
// Drives a real synth::runtime_ui::RuntimeMainComponent over
// frogg3rs_vst::FroggersPluginServices directly, with no editor and no
// juce::Component beyond what RuntimeMainComponent itself needs (none --
// see FroggersVstEditorTest.cpp's own header comment for why a real editor
// needs its own isolated binary; this one does not, because
// RuntimeMainComponent is JUCE-free). Proves the services glue
// (FroggersPluginServices.hpp) actually reaches the engine end to end: the
// Controllers page's real Add flow binds a row to the same fake device
// access every controller-port test above uses, and the File page's real
// New/Save As/Load actions round-trip through the standalone's own patch
// format onto a scratch patches root.

// Reads the editor's own page declaration (FroggersPluginServices::
// PluginSidebarPages(), the one definition FroggersPluginEditor.cpp itself
// builds mainComponent_ from) rather than reproducing it here, so this file
// can never drive a page set production does not declare.
synth::runtime_ui::RuntimeSidebarPages PluginPages() {
    return frogg3rs_vst::FroggersPluginServices::PluginSidebarPages();
}

TEST_CASE(controllers_page_add_twister_binds_the_fake_device) {
    FakeMidiDeviceAccess access;
    access.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("controllers_add_twister"), access.Access());
    access.sender = processor.ContextForTest().midiSender;
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    frogg3rs_vst::FroggersPluginServices services(processor);
    synth::runtime_ui::RuntimeMainComponent<synth_froggers::FroggersApp, frogg3rs_vst::FroggersPluginServices>
        mainComponent(processor.GetEngine().Application(), services, PluginPages());

    mainComponent.DispatchAction(synth::ui::Action::Named(synth::runtime_ui::Actions::kSidebarControllers));
    // Seeds the discovery cache from the fake Twister pair -- the real Add
    // flow resolves its device candidate from THIS cache
    // (ControllersLayout::HandleAddController's own DiscoverControllerWizards
    // call), never from the fake access directly.
    mainComponent.Refresh();

    mainComponent.DispatchAction(
        synth::ui::Action::WithValue(synth::runtime_ui::Actions::kAddPresetDraft, "froggers.twister"));
    mainComponent.DispatchAction(synth::ui::Action::Named(synth::runtime_ui::Actions::kAddController));

    REQUIRE_TRUE(processor.MidiControllerCountForTest() == 1);
    REQUIRE_TRUE(access.inputs.size() == 1);
    REQUIRE_TRUE(access.outputs.size() == 1);
    REQUIRE_TRUE(access.inputs[0].isOpen);
    REQUIRE_TRUE(access.outputs[0].isOpen);

    processor.releaseResources();
    std::cout << "  [controllers page] Add installed one row, bound to the fake Twister's own input and output.\n";
}

TEST_CASE(file_page_save_as_writes_a_version_under_the_patches_root) {
    const synth::RuntimeDataPaths paths = ScratchDataPaths("file_page_save_as");
    frogg3rs_vst::FroggersPluginProcessor processor(paths);
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    frogg3rs_vst::FroggersPluginServices services(processor);
    synth::runtime_ui::RuntimeMainComponent<synth_froggers::FroggersApp, frogg3rs_vst::FroggersPluginServices>
        mainComponent(processor.GetEngine().Application(), services, PluginPages());

    // kFileConfirmedSaveAs carries the FULL target directory
    // (PatchBrowserViewModel::Confirm's own dispatch, RuntimePages.hpp:
    // "newPath->string()"), not the bare patch name -- the same value a
    // real Save As confirm dispatches once the browser has resolved it.
    mainComponent.DispatchAction(synth::ui::Action::WithValue(synth::runtime_ui::Actions::kFileConfirmedSaveAs,
                                                              (paths.patchesRoot / "p").string()));
    PumpAndSettle(processor, buffer, midi);

    bool wroteAVersion = false;
    const std::filesystem::path patchDir = paths.patchesRoot / "p";
    if (std::filesystem::is_directory(patchDir)) {
        for (const auto& entry : std::filesystem::directory_iterator(patchDir)) {
            if (entry.is_regular_file()) {
                wroteAVersion = true;
                break;
            }
        }
    }
    REQUIRE_TRUE(wroteAVersion);

    synth::runtime_ui::FilePageSnapshot snapshot;
    services.RefreshFile(snapshot);
    REQUIRE_TRUE(snapshot.patchNameText == "p");

    processor.releaseResources();
    std::cout << "  [file page] Save As \"p\" wrote a version under the patches root, and the header reads \"p\".\n";
}

TEST_CASE(file_page_load_applies_sound_and_rows_and_writes_no_configuration) {
    const std::filesystem::path dataRoot =
        std::filesystem::temp_directory_path() / "froggers-vst-host-tests" / "file_page_load";
    std::filesystem::remove_all(dataRoot);
    const synth::RuntimeDataPaths paths = frogg3rs_vst::FroggersPluginProcessor::PluginDataPaths(dataRoot);
    std::filesystem::create_directories(paths.patchesRoot);

    constexpr float kAudioSlot0Value = 0.9f;
    std::filesystem::path versionFile;
    {
        // Build the on-disk patch through a REAL source processor's own
        // Save As -- the standalone's own write path, never a hand-built
        // JSON document -- so its host-parameter value is the SAME
        // production round trip host_write_round_trips_through_the_core_parameter_authority
        // already proves, not a second, independent notion of what "0.9"
        // means.
        FakeMidiDeviceAccess sourceAccess;
        const std::size_t apcPair = sourceAccess.AddPair("APC40", "apc40.in", "apc40.out");
        frogg3rs_vst::FroggersPluginProcessor source(paths, sourceAccess.Access());
        sourceAccess.sender = source.ContextForTest().midiSender;
        AddControllerRow(source, sourceAccess, apcPair, "froggers.apc40.generic", "APC40");
        source.setRateAndBufferSizeDetails(48000.0, 256);
        source.prepareToPlay(48000.0, 256);
        juce::AudioBuffer<float> sourceBuffer(2, 256);
        juce::MidiBuffer sourceMidi;

        juce::AudioProcessorParameter* sourceAudioSlot0 = FindHostParamById(source, "bank0.slot0");
        REQUIRE_TRUE(sourceAudioSlot0 != nullptr);
        sourceAudioSlot0->setValueNotifyingHost(kAudioSlot0Value);
        PumpAndSettle(source, sourceBuffer, sourceMidi);

        REQUIRE_TRUE(source.GetEngine().Patches().SavePatchAs(paths.patchesRoot / "p").status ==
                     synth::PatchCommandStatus::Pending);
        PumpAndSettle(source, sourceBuffer, sourceMidi);
        source.releaseResources();
    }

    const std::filesystem::path patchDir = paths.patchesRoot / "p";
    REQUIRE_TRUE(std::filesystem::is_directory(patchDir));
    for (const auto& entry : std::filesystem::directory_iterator(patchDir)) {
        if (entry.is_regular_file()) {
            versionFile = entry.path();
            break;
        }
    }
    REQUIRE_TRUE(!versionFile.empty());

    // The target instance under test -- no fake pair of its own; Load
    // applies the row and value regardless of whether its own ports are
    // ever found (an absent device stays offline, never a startup failure).
    frogg3rs_vst::FroggersPluginProcessor processor(paths);
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    frogg3rs_vst::FroggersPluginServices services(processor);
    synth::runtime_ui::RuntimeMainComponent<synth_froggers::FroggersApp, frogg3rs_vst::FroggersPluginServices>
        mainComponent(processor.GetEngine().Application(), services, PluginPages());

    const std::string treeBeforeLoad = SnapshotDirectoryTree(dataRoot);

    mainComponent.DispatchAction(
        synth::ui::Action::WithValue(synth::runtime_ui::Actions::kFileConfirmedLoad, versionFile.string()));
    PumpAndSettle(processor, buffer, midi);

    juce::AudioProcessorParameter* audioSlot0 = FindHostParamById(processor, "bank0.slot0");
    REQUIRE_TRUE(audioSlot0 != nullptr);
    // Same tolerance state_information_round_trips_through_a_fresh_processor
    // and its siblings use for a value that crossed the patch JSON's own
    // text serialization, not the tighter host-write-only bound
    // host_write_round_trips_through_the_core_parameter_authority uses.
    constexpr float kTolerance = 0.01f;
    REQUIRE_TRUE(std::fabs(audioSlot0->getValue() - kAudioSlot0Value) < kTolerance);
    REQUIRE_TRUE(processor.MidiControllerCountForTest() == 1);

    // No configuration was written, and nothing outside patches/ changed --
    // the patch this Load just read is the ONLY thing on disk either
    // snapshot can see moving, and it did not move.
    const std::string treeAfterLoad = SnapshotDirectoryTree(dataRoot);
    REQUIRE_TRUE(treeAfterLoad == treeBeforeLoad);

    processor.releaseResources();
    std::cout << "  [file page] Load applied the APC40 row and Audio slot0=" << audioSlot0->getValue()
              << " to this instance, writing nothing outside patches/.\n";
}

// The open Controllers page draws the rows a restored project brings, and an
// edit there starts from them. Both rows' ports are connected, so neither the
// row count nor any port's status gives the change away.
TEST_CASE(open_controllers_page_follows_a_restored_row) {
    FakeMidiDeviceAccess sourceAccess;
    const std::size_t sourcePair = sourceAccess.AddPair("APC40", "apc40.in", "apc40.out");
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("page_follows_source"), sourceAccess.Access());
    sourceAccess.sender = source.ContextForTest().midiSender;
    AddControllerRow(source, sourceAccess, sourcePair, "froggers.apc40.generic", "Restored");
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    PumpAndSettle(source, buffer, midi);
    juce::MemoryBlock state;
    source.getStateInformation(state);
    source.releaseResources();

    FakeMidiDeviceAccess access;
    const std::size_t twisterPair = access.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    access.AddPair("APC40", "apc40.in", "apc40.out");
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("page_follows_target"), access.Access());
    access.sender = processor.ContextForTest().midiSender;
    AddControllerRow(processor, access, twisterPair, "froggers.twister", "Before");
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);

    frogg3rs_vst::FroggersPluginServices services(processor);
    synth::runtime_ui::RuntimeMainComponent<synth_froggers::FroggersApp, frogg3rs_vst::FroggersPluginServices>
        mainComponent(processor.GetEngine().Application(), services, PluginPages());
    mainComponent.DispatchAction(synth::ui::Action::Named(synth::runtime_ui::Actions::kSidebarControllers));
    const auto firstRow = [&mainComponent] {
        mainComponent.Refresh();
        const synth::ui::NodeTree tree = mainComponent.BuildTree();
        for (const synth::ui::Node& node : tree.nodes) {
            if (node.id.value == synth::runtime_ui::NodeIds::ControllerName(0)) {
                return node.text;
            }
        }
        return std::string();
    };
    REQUIRE_TRUE(firstRow() == "Before");

    processor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(firstRow() == "Restored");

    mainComponent.DispatchAction(
        synth::ui::Action::WithValue(synth::runtime_ui::Actions::kEndpointSelect, "0:output:none"));
    const synth::MidiInstrumentConfig after = processor.GetEngine().InstrumentSnapshot();
    REQUIRE_TRUE(after.controllers.size() == 1);
    REQUIRE_TRUE(after.controllers[0].name == "Restored");
    REQUIRE_TRUE(!after.controllers[0].output.IsConfigured());

    processor.releaseResources();
    std::cout << "  [controllers page] the open page followed the restored row, and the edit kept it.\n";
}

TEST_CASE(file_page_new_returns_every_parameter_to_default) {
    // Baseline: a fresh processor's own default values, one per host
    // parameter, in construction order.
    std::vector<float> defaults;
    {
        frogg3rs_vst::FroggersPluginProcessor baseline(ScratchDataPaths("file_page_new_baseline"));
        baseline.setRateAndBufferSizeDetails(48000.0, 256);
        baseline.prepareToPlay(48000.0, 256);
        juce::AudioBuffer<float> buffer(2, 256);
        juce::MidiBuffer midi;
        PumpAndSettle(baseline, buffer, midi);
        defaults.resize(static_cast<std::size_t>(baseline.getParameters().size()));
        for (int i = 0; i < baseline.getParameters().size(); ++i) {
            defaults[static_cast<std::size_t>(i)] = baseline.getParameters()[i]->getValue();
        }
        baseline.releaseResources();
    }

    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("file_page_new"));
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    PumpAndSettle(processor, buffer, midi);

    // Move every parameter this Randomize All actually reaches off its
    // default, the same real production seam
    // core_side_randomize_is_reflected_to_every_host_parameter uses above.
    processor.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
    PumpAndSettle(processor, buffer, midi);

    int changedCount = 0;
    for (int i = 0; i < processor.getParameters().size(); ++i) {
        if (std::fabs(processor.getParameters()[i]->getValue() - defaults[static_cast<std::size_t>(i)]) > 0.01f) {
            ++changedCount;
        }
    }
    REQUIRE_TRUE(changedCount > 0);  // Randomize actually moved something, so New has something to undo.

    frogg3rs_vst::FroggersPluginServices services(processor);
    synth::runtime_ui::RuntimeMainComponent<synth_froggers::FroggersApp, frogg3rs_vst::FroggersPluginServices>
        mainComponent(processor.GetEngine().Application(), services, PluginPages());

    mainComponent.DispatchAction(synth::ui::Action::Named(synth::runtime_ui::Actions::kFileNew));
    PumpAndSettle(processor, buffer, midi);

    int stillOffDefault = 0;
    for (int i = 0; i < processor.getParameters().size(); ++i) {
        if (std::fabs(processor.getParameters()[i]->getValue() - defaults[static_cast<std::size_t>(i)]) > 0.01f) {
            ++stillOffDefault;
        }
    }
    REQUIRE_TRUE(stillOffDefault == 0);

    processor.releaseResources();
    std::cout << "  [file page] New returned all " << processor.getParameters().size()
              << " host parameters to default (" << changedCount << " had moved after Randomize All).\n";
}

// -- 10. A controller cannot run the plugin's transport ---------------------
// FroggersUiSurface::HandleAction gates kPlay/kStop/kRecord on
// pluginHostMode_ (this class's own surface is always in plugin host mode,
// FroggersPluginProcessor's constructor); Freeze is not gated. Drives a real
// Twister row (channel 4 CC 9 Play/shifted Stop, CC 10 Freeze, CC 13 Shift)
// and a real APC40 mkII (Generic) row (note 93 Record) through the same fake
// device harness the controller-port tests above use, with a fake playhead
// standing in for the DAW's own transport.
TEST_CASE(controller_play_stop_record_do_nothing_and_freeze_latches) {
    FakeMidiDeviceAccess access;
    const std::size_t twisterPair = access.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    const std::size_t apcPair = access.AddPair("APC40 Generic", "apc40g.in", "apc40g.out");
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("controller_transport_gate"), access.Access());
    access.sender = processor.ContextForTest().midiSender;
    AddControllerRow(processor, access, twisterPair, "froggers.twister", "Twister");
    AddControllerRow(processor, access, apcPair, "froggers.apc40.generic", "APC40 Generic");

    FakePlayHead playHead;
    processor.setPlayHead(&playHead);
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    // Baseline: the fake playhead reports stopped, established before any
    // edge is measured (mirrors transport_edges_run_stop_run_produce_exactly_one_message_per_transition's
    // own first observation).
    playHead.SetPlaying(false);
    buffer.clear();
    processor.processBlock(buffer, midi);
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&processor.ContextForTest()));

    // Channel 4 CC 9 (Play) on the Twister does nothing while hosted.
    access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 3, 9, 127));
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(!synth_froggers::FroggersTransportIsRunning(&processor.ContextForTest()));

    // The host's own playhead still runs it.
    playHead.SetPlaying(true);
    buffer.clear();
    processor.processBlock(buffer, midi);
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&processor.ContextForTest()));

    // With Shift held, the same button's shifted job (Stop) also does
    // nothing: the transport stays running.
    access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 3, 13, 127));  // Shift press.
    access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 3, 9, 127));   // Shifted -> Stop.
    access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 3, 13, 0));    // Shift release.
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(synth_froggers::FroggersTransportIsRunning(&processor.ContextForTest()));

    // An APC40 mkII (Generic) RECORD press arms no recording while hosted,
    // with the transport running -- the one condition ArmRecording() would
    // otherwise accept.
    REQUIRE_TRUE(!processor.ApplicationForTest().RecordArmed());
    access.inputEndpoints[1]->Deliver(synth::BasicMidi::Note(0, 0, 93, 127));
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(!processor.ApplicationForTest().RecordArmed());

    // Freeze is not gated: the Twister's Freeze button still latches.
    REQUIRE_TRUE(!processor.ApplicationForTest().FreezeLatched());
    access.inputEndpoints[0]->Deliver(synth::BasicMidi::CC(0, 3, 10, 127));
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(processor.ApplicationForTest().FreezeLatched());

    processor.releaseResources();
    processor.setPlayHead(nullptr);
    std::cout << "  [transport gate] controller Play/Stop/Record do nothing while hosted; Freeze still latches.\n";
}

// -- DAW session-state persistence: controller rows and the current patch ---
// Three properties, each its own TEST_CASE below:
//   1. A saved project's controller rows and current patch return through a
//      restore, and Save afterwards adds a version to the SAME patch.
//   2. A Save requested while the state snapshot is outstanding is held and
//      still lands, and the next snapshot reflects the value set just
//      before it.
//   3. State whose sessionExtras carries no controllerRows mark restores
//      sound, input and page but no controller rows -- with a control
//      proving the same document, marked, DOES restore the row.

TEST_CASE(project_restores_controller_rows_and_the_current_patch) {
    // A and B are two instances of the SAME plugin sharing the standalone's
    // own data root (PluginDataPaths(), the same layout production uses,
    // mirrors file_page_load_applies_sound_and_rows_and_writes_no_configuration's
    // own setup above) -- Save on either one reaches the SAME patches root,
    // exactly as two DAW tracks running Frogg3rs would.
    const std::filesystem::path dataRoot =
        std::filesystem::temp_directory_path() / "froggers-vst-host-tests" / "project_restore";
    std::filesystem::remove_all(dataRoot);
    const synth::RuntimeDataPaths paths = frogg3rs_vst::FroggersPluginProcessor::PluginDataPaths(dataRoot);
    std::filesystem::create_directories(paths.patchesRoot);

    FakeMidiDeviceAccess sourceAccess;
    const std::size_t twisterPair = sourceAccess.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    frogg3rs_vst::FroggersPluginProcessor source(paths, sourceAccess.Access());
    sourceAccess.sender = source.ContextForTest().midiSender;
    AddControllerRow(source, sourceAccess, twisterPair, "froggers.twister", "Twister");
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;

    REQUIRE_TRUE(source.GetEngine().Patches().SavePatchAs(paths.patchesRoot / "p").status ==
                 synth::PatchCommandStatus::Pending);
    PumpAndSettle(source, sourceBuffer, midi);
    REQUIRE_TRUE(source.CurrentPatchRelativePathForTest().has_value());
    REQUIRE_TRUE(*source.CurrentPatchRelativePathForTest() == "p");

    juce::AudioProcessorParameter* sourceAudioSlot0 = FindHostParamById(source, "bank0.slot0");
    REQUIRE_TRUE(sourceAudioSlot0 != nullptr);
    constexpr float kTarget = 0.77f;
    sourceAudioSlot0->setValueNotifyingHost(kTarget);
    PumpAndSettle(source, sourceBuffer, midi);

    juce::MemoryBlock state;
    source.getStateInformation(state);
    REQUIRE_TRUE(state.getSize() > 0);
    source.releaseResources();

    // Instance B: the SAME shared paths, its own fake pair for the SAME
    // Twister identifiers -- the restore reopens the row's ports by
    // identifier, not by object identity.
    FakeMidiDeviceAccess targetAccess;
    targetAccess.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    frogg3rs_vst::FroggersPluginProcessor target(paths, targetAccess.Access());
    targetAccess.sender = target.ContextForTest().midiSender;
    target.setRateAndBufferSizeDetails(48000.0, 256);
    target.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> targetBuffer(2, 256);

    target.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(target, targetBuffer, midi);

    REQUIRE_TRUE(target.MidiControllerCountForTest() == 1);
    REQUIRE_TRUE(targetAccess.outputs.size() == 1);
    REQUIRE_TRUE(targetAccess.outputs[0].isOpen);
    REQUIRE_TRUE(target.CurrentPatchRelativePathForTest().has_value());
    REQUIRE_TRUE(*target.CurrentPatchRelativePathForTest() == "p");
    juce::AudioProcessorParameter* targetAudioSlot0 = FindHostParamById(target, "bank0.slot0");
    REQUIRE_TRUE(targetAudioSlot0 != nullptr);
    constexpr float kTolerance = 0.01f;
    REQUIRE_TRUE(std::fabs(targetAudioSlot0->getValue() - kTarget) < kTolerance);

    // Save on B adds a SECOND version into the same shared patch directory.
    REQUIRE_TRUE(target.GetEngine().Patches().SavePatch().status == synth::PatchCommandStatus::Pending);
    PumpAndSettle(target, targetBuffer, midi);
    std::size_t versionCount = 0;
    for (const auto& entry : std::filesystem::directory_iterator(paths.patchesRoot / "p")) {
        if (entry.is_regular_file()) {
            ++versionCount;
        }
    }
    REQUIRE_TRUE(versionCount == 2);
    target.releaseResources();

    // State whose sessionExtras has no currentPatch restores with no current
    // patch -- a fresh instance's own construction-time seed never names one.
    frogg3rs_vst::FroggersPluginProcessor noPatchSource(ScratchDataPaths("project_restore_no_patch_source"));
    noPatchSource.setRateAndBufferSizeDetails(48000.0, 256);
    noPatchSource.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> noPatchBuffer(2, 256);
    PumpAndSettle(noPatchSource, noPatchBuffer, midi);
    juce::MemoryBlock noPatchState;
    noPatchSource.getStateInformation(noPatchState);
    noPatchSource.releaseResources();

    frogg3rs_vst::FroggersPluginProcessor noPatchTarget(ScratchDataPaths("project_restore_no_patch_target"));
    noPatchTarget.setRateAndBufferSizeDetails(48000.0, 256);
    noPatchTarget.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> noPatchTargetBuffer(2, 256);
    noPatchTarget.setStateInformation(noPatchState.getData(), static_cast<int>(noPatchState.getSize()));
    PumpAndSettle(noPatchTarget, noPatchTargetBuffer, midi);
    REQUIRE_TRUE(!noPatchTarget.CurrentPatchRelativePathForTest().has_value());
    noPatchTarget.releaseResources();

    std::cout << "  [state] B got the Twister row (open), current patch \"p\", the parameter, and its own Save "
                 "added a second version; a document naming no patch restores with none.\n";
}

TEST_CASE(save_during_a_snapshot_writes_a_version_and_refreshes_the_state) {
    const synth::RuntimeDataPaths paths = ScratchDataPaths("save_during_snapshot");
    frogg3rs_vst::FroggersPluginProcessor processor(paths);
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    REQUIRE_TRUE(processor.GetEngine().Patches().SavePatchAs(paths.patchesRoot / "p").status ==
                 synth::PatchCommandStatus::Pending);
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(processor.CurrentPatchRelativePathForTest().has_value());

    juce::AudioProcessorParameter* audioSlot0 = FindHostParamById(processor, "bank0.slot0");
    REQUIRE_TRUE(audioSlot0 != nullptr);

    // One pump requests a fresh snapshot; nothing has drained it onto
    // patchOutputBus yet, so a snapshot is outstanding and unanswered.
    processor.PumpMessageThreadForTest();

    // The value that must reach the eventual snapshot is set AFTER that
    // request goes out and BEFORE Save: a second requester answering the
    // outstanding request early, from a snapshot already taken before this
    // write lands, would miss it.
    constexpr float kTarget = 0.63f;
    audioSlot0->setValueNotifyingHost(kTarget);

    REQUIRE_TRUE(processor.GetEngine().Patches().SavePatch().status == synth::PatchCommandStatus::Pending);

    // Settle: the host write lands on the core parameter, the outstanding
    // snapshot's response reaches the consumer carrying it, PatchManager
    // dispatches the held save right after, and the save's own response
    // reaches ProcessResponses on a later pump.
    PumpAndSettle(processor, buffer, midi);

    std::size_t versionCount = 0;
    for (const auto& entry : std::filesystem::directory_iterator(paths.patchesRoot / "p")) {
        if (entry.is_regular_file()) {
            ++versionCount;
        }
    }
    REQUIRE_TRUE(versionCount == 2);

    // The state the host reads afterwards carries the value set just before
    // Save -- read back through a fresh processor's own restore, the same
    // round-trip idiom every other state test in this file uses, rather than
    // reaching into the JSON by an assumed key name.
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    frogg3rs_vst::FroggersPluginProcessor verify(ScratchDataPaths("save_during_snapshot_verify"));
    verify.setRateAndBufferSizeDetails(48000.0, 256);
    verify.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> verifyBuffer(2, 256);
    verify.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(verify, verifyBuffer, midi);
    juce::AudioProcessorParameter* verifySlot0 = FindHostParamById(verify, "bank0.slot0");
    REQUIRE_TRUE(verifySlot0 != nullptr);
    constexpr float kTolerance = 0.01f;
    REQUIRE_TRUE(std::fabs(verifySlot0->getValue() - kTarget) < kTolerance);
    verify.releaseResources();

    processor.releaseResources();
    std::cout << "  [state] Save requested during an outstanding snapshot still wrote a second version, and the "
                 "next snapshot carried the value set just before it.\n";
}

TEST_CASE(unmarked_state_restores_sound_and_input_and_no_controller_rows) {
    // A document laid out as an earlier plugin (one that copied the
    // standalone's controller rows into its own snapshot) would have
    // written: a real save carrying a Twister row and sessionExtras with no
    // controllerRows mark.
    FakeMidiDeviceAccess sourceAccess;
    const std::size_t twisterPair = sourceAccess.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    frogg3rs_vst::FroggersPluginProcessor source(ScratchDataPaths("unmarked_restore_source"), sourceAccess.Access());
    sourceAccess.sender = source.ContextForTest().midiSender;
    AddControllerRow(source, sourceAccess, twisterPair, "froggers.twister", "Twister");
    source.setRateAndBufferSizeDetails(48000.0, 256);
    source.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> sourceBuffer(2, 256);
    juce::MidiBuffer midi;

    juce::AudioProcessorParameter* sourceAudioSlot0 = FindHostParamById(source, "bank0.slot0");
    REQUIRE_TRUE(sourceAudioSlot0 != nullptr);
    constexpr float kTarget = 0.42f;
    sourceAudioSlot0->setValueNotifyingHost(kTarget);
    source.ApplicationForTest().PortableSurface().DispatchAction(
        synth::ui::Action::WithValue(synth_froggers::FroggersActions::kPageSelect, "2"));
    PumpAndSettle(source, sourceBuffer, midi);

    juce::MemoryBlock state;
    source.getStateInformation(state);
    REQUIRE_TRUE(state.getSize() > 0);
    source.releaseResources();
    const std::string fullText(static_cast<const char*>(state.getData()), state.getSize());
    const std::string markedText = fullText;  // the control: same document, mark intact.
    const std::string unmarkedText = BuildPatchTextWithoutControllerRowsMark(fullText);

    // Target: input bus enabled (stereo, the bus's own default layout),
    // holding an APC40 mkII (Generic) row on its own fake pair, PLUS a
    // Twister pair the restored document's row could reach if the mark were
    // ignored -- both must be reset/left alone by the unmarked restore
    // below.
    FakeMidiDeviceAccess targetAccess;
    const std::size_t apcPair = targetAccess.AddPair("APC40 Generic", "apc40g.in", "apc40g.out");
    targetAccess.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    frogg3rs_vst::FroggersPluginProcessor target(ScratchDataPaths("unmarked_restore_target"), targetAccess.Access());
    targetAccess.sender = target.ContextForTest().midiSender;
    AddControllerRow(target, targetAccess, apcPair, "froggers.apc40.generic", "APC40 Generic");
    juce::AudioProcessor::Bus* targetInputBus = target.getBus(true, 0);
    REQUIRE_TRUE(targetInputBus != nullptr);
    REQUIRE_TRUE(targetInputBus->enable(true));
    target.setRateAndBufferSizeDetails(48000.0, 256);
    target.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> targetBuffer(2, 256);
    PumpAndSettle(target, targetBuffer, midi);
    REQUIRE_TRUE(target.MidiControllerCountForTest() == 1);  // the APC40 row, before the restore.
    REQUIRE_TRUE(targetAccess.inputs.size() == 1);  // only the APC40 row has ever opened an endpoint.

    target.setStateInformation(unmarkedText.data(), static_cast<int>(unmarkedText.size()));
    PumpAndSettle(target, targetBuffer, midi);

    juce::AudioProcessorParameter* targetAudioSlot0 = FindHostParamById(target, "bank0.slot0");
    REQUIRE_TRUE(targetAudioSlot0 != nullptr);
    constexpr float kTolerance = 0.01f;
    REQUIRE_TRUE(std::fabs(targetAudioSlot0->getValue() - kTarget) < kTolerance);
    REQUIRE_TRUE(target.ApplicationForTest().ActivePageIndex() == 2);
    REQUIRE_TRUE(target.MidiControllerCountForTest() == 0);
    // No new endpoint was ever built for the document's own Twister row
    // (still exactly one log, the APC40's), and that one is now closed --
    // the fake Twister pair, though present and reachable, never recorded
    // an Open.
    REQUIRE_TRUE(targetAccess.inputs.size() == 1);
    REQUIRE_TRUE(!targetAccess.inputs[0].isOpen);

    target.releaseResources();

    // Control: the SAME document, but with the controllerRows mark intact,
    // DOES bring the Twister row back -- proving the rows were there to
    // apply, not simply unreachable in this document shape.
    FakeMidiDeviceAccess controlAccess;
    controlAccess.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    frogg3rs_vst::FroggersPluginProcessor control(ScratchDataPaths("unmarked_restore_control"),
                                                  controlAccess.Access());
    controlAccess.sender = control.ContextForTest().midiSender;
    control.setRateAndBufferSizeDetails(48000.0, 256);
    control.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> controlBuffer(2, 256);
    control.setStateInformation(markedText.data(), static_cast<int>(markedText.size()));
    PumpAndSettle(control, controlBuffer, midi);
    REQUIRE_TRUE(control.MidiControllerCountForTest() == 1);
    REQUIRE_TRUE(controlAccess.outputs.size() == 1 && controlAccess.outputs[0].isOpen);
    control.releaseResources();

    std::cout << "  [state] an unmarked document restored sound/page and closed the pre-existing APC40 row with no "
                 "Twister row added; the same document marked restores the Twister row (control).\n";
}

// A juce::AudioProcessorListener test double: counts every audioProcessorChanged
// call that carries nonParameterStateChanged, ignoring the rest -- the whole
// property a hosting DAW's "needs saving" flag depends on
// (FroggersPluginProcessor::NotifyHostOfNonParameterChange's own comment).
class NonParameterChangeListener final : public juce::AudioProcessorListener {
public:
    void audioProcessorParameterChanged(juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails& details) override {
        if (details.nonParameterStateChanged) {
            ++count;
        }
    }

    int count = 0;
};

TEST_CASE(controller_commit_and_file_actions_mark_non_parameter_state_changed) {
    const synth::RuntimeDataPaths paths = ScratchDataPaths("notify_non_parameter_state");
    FakeMidiDeviceAccess access;
    access.AddPair("Midi Fighter Twister", "twister.in", "twister.out");
    frogg3rs_vst::FroggersPluginProcessor processor(paths, access.Access());
    access.sender = processor.ContextForTest().midiSender;
    processor.setRateAndBufferSizeDetails(48000.0, 256);
    processor.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    frogg3rs_vst::FroggersPluginServices services(processor);
    synth::runtime_ui::RuntimeMainComponent<synth_froggers::FroggersApp, frogg3rs_vst::FroggersPluginServices>
        mainComponent(processor.GetEngine().Application(), services, PluginPages());

    NonParameterChangeListener listener;
    processor.addListener(&listener);

    // Add a controller row: one notification.
    mainComponent.DispatchAction(synth::ui::Action::Named(synth::runtime_ui::Actions::kSidebarControllers));
    mainComponent.Refresh();
    mainComponent.DispatchAction(
        synth::ui::Action::WithValue(synth::runtime_ui::Actions::kAddPresetDraft, "froggers.twister"));
    mainComponent.DispatchAction(synth::ui::Action::Named(synth::runtime_ui::Actions::kAddController));
    REQUIRE_TRUE(listener.count == 1);

    // New answers Ok: one more.
    mainComponent.DispatchAction(synth::ui::Action::Named(synth::runtime_ui::Actions::kFileNew));
    REQUIRE_TRUE(listener.count == 2);

    // Save As answers Pending: one more.
    mainComponent.DispatchAction(synth::ui::Action::WithValue(synth::runtime_ui::Actions::kFileConfirmedSaveAs,
                                                              (paths.patchesRoot / "p").string()));
    REQUIRE_TRUE(listener.count == 3);
    PumpAndSettle(processor, buffer, midi);  // let the write land before Save/Load read it back.

    // A plain Save does not notify.
    mainComponent.DispatchAction(synth::ui::Action::Named(synth::runtime_ui::Actions::kFileSave));
    REQUIRE_TRUE(listener.count == 3);
    PumpAndSettle(processor, buffer, midi);

    // Load answers Ok: one more.
    std::filesystem::path versionFile;
    for (const auto& entry : std::filesystem::directory_iterator(paths.patchesRoot / "p")) {
        if (entry.is_regular_file()) {
            versionFile = entry.path();
        }
    }
    REQUIRE_TRUE(!versionFile.empty());
    mainComponent.DispatchAction(
        synth::ui::Action::WithValue(synth::runtime_ui::Actions::kFileConfirmedLoad, versionFile.string()));
    REQUIRE_TRUE(listener.count == 4);

    // A state restore does not notify.
    PumpAndSettle(processor, buffer, midi);
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    processor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    PumpAndSettle(processor, buffer, midi);
    REQUIRE_TRUE(listener.count == 4);

    processor.removeListener(&listener);
    processor.releaseResources();
    std::cout << "  [notify] Add/New/SaveAs/Load each marked non-parameter state changed exactly once; Save and a "
                 "restore marked nothing.\n";
}

// -- 7. VST3 bus posture ------------------------------------------------------
// The processor must supply VST3 client extensions reporting no main input,
// so JUCE's VST3 wrapper designates the input bus aux (sidechain) instead of
// main (see FroggersPluginProcessor.hpp's getVST3ClientExtensions() comment
// for the full trace to juce_audio_plugin_client_VST3.cpp's getBusInfo()).
// Break: remove the override (or flip Vst3ClientExtensions::
// getPluginHasMainInput() back to true, the juce::VST3ClientExtensions base
// class's own default) and either assertion below goes red -- not run here;
// a verifier runs that break separately.
TEST_CASE(processor_reports_the_input_bus_as_aux_not_main) {
    frogg3rs_vst::FroggersPluginProcessor processor(ScratchDataPaths("vst3_bus_posture"));

    juce::VST3ClientExtensions* extensions = processor.getVST3ClientExtensions();
    REQUIRE_TRUE(extensions != nullptr);
    REQUIRE_TRUE(!extensions->getPluginHasMainInput());

    processor.releaseResources();
    std::cout << "  [7] getVST3ClientExtensions() is non-null and getPluginHasMainInput() reads false.\n";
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
    return failed == 0 ? 0 : 1;
}
