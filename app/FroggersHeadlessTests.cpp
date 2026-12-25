// FroggersHeadlessTests.cpp -- headless Init -> ProcessBlock
// test proving FroggersApp produces finite stereo output. Runs via
// synth_rig::SynthRig<FroggersApp> (External/Sheaf's
// tests/support/SynthRig.hpp), the same JUCE-free headless harness Sheaf's
// own miniapp/braid-4 system tests use (tests/miniapp_system_tests.cpp);
// wired into app/Makefile's `test` target (nice make -j2 test).
//
// This TU is part of the app core's build path (it only includes
// Froggers.hpp and Sheaf's JUCE-free rig/engine headers), so it doubles as a
// belt-and-suspenders JUCE guard alongside check_no_juce.cpp.

#include "Froggers.hpp"
#include "support/SynthRig.hpp"
#include "synth/Engine.hpp"
#include "synth/EngineRateHost.hpp"

#ifdef JUCE_MAJOR_VERSION
#error "Froggers headless tests must not see JUCE headers -- the app core must stay JUCE-free"
#endif

#include <cmath>
#include <cstring>
#include <memory>
#include <exception>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>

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
    Register(const char* name, void (*fn)()) {
        Registry().push_back({name, fn});
    }
};

#define TEST_CASE(name)     \
    void name();            \
    Register reg_##name(#name, &name); \
    void name()

#define REQUIRE_TRUE(expr)                                                 \
    do {                                                                   \
        if (!(expr)) {                                                    \
            std::ostringstream oss;                                       \
            oss << __FILE__ << ":" << __LINE__ << " requirement failed: " #expr; \
            throw std::runtime_error(oss.str());                          \
        }                                                                  \
    } while (false)

// Fresh scratch runtime data paths per test, mirroring
// tests/miniapp_system_tests.cpp's UseScratchRuntimeDataPaths, so startup
// patch loading never observes a shared production location or another
// test's data.
synth::RuntimeDataPaths UseScratchRuntimeDataPaths(const char* testName) {
    const std::filesystem::path dataRoot =
        std::filesystem::temp_directory_path() / "froggers-headless-tests" / testName;
    std::filesystem::remove_all(dataRoot);
    synth::RuntimeDataPaths paths = synth::RuntimeDataPaths::FromDataRoot(dataRoot);
    std::filesystem::create_directories(paths.patchesRoot);
    return paths;
}

TEST_CASE(froggers_init_process_block_produces_finite_stereo_output) {
    synth_rig::SynthRig<synth_froggers::FroggersApp> rig(
        /*patchPumpBudgetBlocks=*/64,
        UseScratchRuntimeDataPaths("init_process_block_finite"));

    // SynthRig's constructor already runs App::Config()/Init(&context_) via
    // Engine::Initialize()+Prepare(); pump several blocks of ProcessBlock and
    // inspect every captured sample. Config() requests one input channel, so
    // SynthRig allocates a real input buffer for it and passes a real
    // (silent, since nothing feeds it) `block.inputs` into every ProcessBlock
    // call below (tests/support/SynthRig.hpp: `numInputChannels_` is
    // `config.numAudioInputs`). SynthRig wires no routed-input signal into
    // its AppContext, so the external-audio modulation sources stay
    // disconnected throughout regardless (see the sibling test below) --
    // what this test proves is narrower: ProcessBlock produces finite stereo
    // output end-to-end through Init()/PrepareToPlay(), with a real input
    // channel present.
    rig.RunBlocks(4);

    REQUIRE_TRUE(!rig.SawNaN());

    const auto& output = rig.Output();
    REQUIRE_TRUE(!output.empty());
    for (const auto& frame : output) {
        REQUIRE_TRUE(frame.channels.size() == 2);  // Config() requests stereo out.
        for (const float sample : frame.channels) {
            REQUIRE_TRUE(std::isfinite(sample));
        }
    }
}

// A fixed-seed render with Randomize All pressed partway, called the way the
// hosts call the engine (through the engine-rate converter) or directly.
std::vector<float> RenderForEngineRate(const char* testName, double rate, bool viaConverter) {
    synth_froggers::FroggersModulationSlate::SetLaunchSaltForTests(0x5EED);
    std::uint64_t timestamp = 0;
    auto engine = std::make_unique<synth::Engine<synth_froggers::FroggersApp>>([&timestamp] { return timestamp; });
    engine->SetRuntimeDataPaths(UseScratchRuntimeDataPaths(testName));
    engine->Initialize();
    constexpr std::size_t kFrames = 256;
    synth::EngineRateConverter converter;
    if (viaConverter) {
        // The "Up to 48 kHz" path, asked for explicitly: the default is Match device.
        converter.Prepare(rate, kFrames, true);
        engine->Prepare(converter.EngineRate(), static_cast<int>(converter.MaxEngineFrames()));
    } else {
        engine->Prepare(rate, static_cast<int>(kFrames));
    }
    std::vector<float> input(kFrames), left(kFrames), right(kFrames), all;
    const float* inputs[] = {input.data()};
    float* outputs[] = {left.data(), right.data()};
    engine->UiBus().Push(synth::MessageIn::Start(timestamp));
    for (std::size_t block = 0; block < 600; ++block) {
        for (std::size_t i = 0; i < kFrames; ++i) {
            input[i] = 0.3f * std::sin(0.01f * static_cast<float>(block * kFrames + i));
        }
        if (block == 200) {
            engine->Application().PortableSurface().DispatchAction(
                synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
        }
        synth::AudioBlock audio;
        audio.inputs = inputs;
        audio.outputs = outputs;
        audio.numInputChannels = 1;
        audio.numOutputChannels = 2;
        audio.numFrames = kFrames;
        audio.numRequestedInputChannels = synth_froggers::FroggersApp::Config().numAudioInputs;
        timestamp += static_cast<std::uint64_t>(1.0e6 * static_cast<double>(kFrames) / rate);
        if (viaConverter) {
            synth::ProcessAtEngineRate(converter, *engine, audio, timestamp);
        } else {
            engine->ProcessBlock(audio, timestamp);
        }
        engine->MessageThreadTick();
        all.insert(all.end(), left.begin(), left.end());
        all.insert(all.end(), right.begin(), right.end());
    }
    return all;
}

// R24 to R26 in openspec/changes/loop-page/proposal.md: at 48 kHz and below
// the engine-rate converter changes nothing.
TEST_CASE(froggers_engine_rate_converter_is_byte_identical_at_48k_and_below) {
    REQUIRE_TRUE(synth_froggers::FroggersApp::Config().offerEngineRateReduction);
    for (const double rate : {44100.0, 48000.0}) {
        const auto converted = RenderForEngineRate("engine_rate_converted", rate, true);
        const auto direct = RenderForEngineRate("engine_rate_direct", rate, false);
        REQUIRE_TRUE(converted.size() == direct.size());
        REQUIRE_TRUE(std::memcmp(converted.data(), direct.data(), converted.size() * sizeof(float)) == 0);
        double energy = 0.0;
        for (const float sample : converted) {
            energy += static_cast<double>(sample) * sample;
        }
        REQUIRE_TRUE(energy > 1.0);  // the render is not silence
    }
}

// Above 48 kHz the output stays finite, sounding and within full scale.
TEST_CASE(froggers_engine_rate_converter_output_is_sound_above_48k) {
    for (const double rate : {96000.0, 192000.0}) {
        const auto converted = RenderForEngineRate("engine_rate_high", rate, true);
        double energy = 0.0;
        for (const float sample : converted) {
            REQUIRE_TRUE(std::isfinite(sample));
            REQUIRE_TRUE(std::fabs(sample) <= 1.0f);
            energy += static_cast<double>(sample) * sample;
        }
        REQUIRE_TRUE(energy > 1.0);
    }
}

TEST_CASE(froggers_config_requests_two_input_channels_and_mixes_them) {
    const synth::RuntimeConfig config = synth_froggers::FroggersApp::Config();
    REQUIRE_TRUE(config.numAudioInputs == 2);
    REQUIRE_TRUE(config.mixesInputsToMono);
}

// Proves the external-audio modulation sources' connected state does not
// follow channel presence, through the REAL Config()->Init()->ProcessBlock
// path (SynthRig), which FroggersModulationTests.cpp's own external-audio
// tests (e.g. external_audio_cells_present_and_inert_with_no_input) do not
// reach: that file drives FroggersModulationSlate::Step() directly against a
// bare Fixture, and never touches FroggersApp::Config() or ProcessBlock at
// all. This test checks three distinct things a single "not connected"
// assertion would blur together: (1) the app requests a real audio input
// channel -- so this is not vacuously true for lack of anything to be
// mistaken for routing; (2) both external-audio sources are still
// REGISTERED and PRESENT in the slate -- proven by their registered `name`,
// not merely a `false` `connected` bit, because a slot silently dropped from
// RegisterSources() instead of disconnected would ALSO read a
// default-constructed `connected == false` (synth::ModulatorMetadata's own
// default, ParameterModulation.hpp) and pass a connected-only check while
// actually being absent; and (3) both report connected == false, because
// SynthRig wires no routed-input signal into its AppContext at all --
// AppContext::InputRouted() reads false unconditionally under this rig, so
// this is the privacy property's degenerate case: a channel exists (this
// test's own (1) above) but nothing the app can read ever calls that
// routing, and the pair stays inert.
//
// Positive control (mandatory before trusting any "not connected"
// result): a rig that populates nothing would ALSO read every source as
// disconnected, so "false" alone proves nothing. Prints the total
// registered source count and reads a DIFFERENT, unconditionally-connected
// source (Random S&H 1, slot 0 -- registered `connected = true` in
// RegisterSources(), FroggersModulation.hpp) as `connected == true` in this
// SAME rig, SAME run, before the disconnected checks below -- demonstrating
// the metadata-reading mechanism itself is live, not uniformly false.
TEST_CASE(external_audio_sources_stay_registered_and_disconnected_with_a_channel_present_but_not_routed) {
    synth_rig::SynthRig<synth_froggers::FroggersApp> rig(
        /*patchPumpBudgetBlocks=*/64,
        UseScratchRuntimeDataPaths("external_audio_registered_disconnected"));

    // (1) A real channel is requested, re-asserted here alongside its
    // slate-level consequence rather than trusted from the sibling test
    // above.
    const synth::RuntimeConfig config = synth_froggers::FroggersApp::Config();
    REQUIRE_TRUE(config.numAudioInputs == 2);

    // Transport RUNNING, real blocks pumped: this exercises the REAL
    // FroggersAppCore::PrepareToPlay()/ProcessBlock() wiring end-to-end, not
    // just RegisterSources()'s one-time Init() default in isolation. It also
    // proves externalAudioSource_/externalAudioEfSource_ (frozen at their
    // NSDMI defaults, FroggersModulation.hpp) stay defined and finite over
    // actual per-sample execution (SawNaN() below), which is exactly what
    // Modulators::UpdateModValues() needs every sample regardless of
    // connectedness.
    rig.StartAt(0);
    rig.RunBlocks(8);
    REQUIRE_TRUE(!rig.SawNaN());

    synth_froggers::FroggersModulationSlate& modulation = rig.Application().Modulation();

    // Positive control FIRST.
    std::cout << "external_audio_sources_stay_registered_and_disconnected_with_a_channel_present_but_not_routed: "
                 "total registered sources = "
              << synth_froggers::FroggersParameterModel::kNumModulators << "\n";
    REQUIRE_TRUE(synth_froggers::FroggersParameterModel::kNumModulators == 15);
    const synth::ModulatorMetadata& controlSource =
        modulation.Metadata(synth_froggers::kModSlotRandomSh1);
    std::cout << "  positive control -- slot " << synth_froggers::kModSlotRandomSh1 << " (\""
              << controlSource.name << "\") connected = " << std::boolalpha
              << controlSource.connected << "\n";
    REQUIRE_TRUE(controlSource.connected);  // proves the rig/metadata path can read true.

    // (2) Present: both external-audio slots were actually registered by
    // RegisterSources() -- their `name` is the exact string only that call
    // sets -- not silently dropped from the slate.
    const synth::ModulatorMetadata& externalAudio =
        modulation.Metadata(synth_froggers::kModSlotExternalAudio);
    const synth::ModulatorMetadata& externalAudioEf =
        modulation.Metadata(synth_froggers::kModSlotExternalAudioEf);
    REQUIRE_TRUE(externalAudio.name == "External Audio");
    REQUIRE_TRUE(externalAudioEf.name == "External Audio EF");

    // (3) Inert: both report connected == false -- a state the presence
    // checks above already established is not the same thing as absence.
    std::cout << "  external audio (slot " << synth_froggers::kModSlotExternalAudio
              << ") connected = " << std::boolalpha << externalAudio.connected << "\n";
    std::cout << "  external audio EF (slot " << synth_froggers::kModSlotExternalAudioEf
              << ") connected = " << std::boolalpha << externalAudioEf.connected << "\n";
    REQUIRE_TRUE(!externalAudio.connected);
    REQUIRE_TRUE(!externalAudioEf.connected);
}

// ============================================================================
// External-audio connected state follows the host's routed-input signal,
// never channel presence alone
// ============================================================================
// synth_rig::SynthRig does not wire a synth::InputRoutingSignal into the
// AppContext it builds (tests/support/SynthRig.hpp assigns nothing to
// `inputRoutingSignal`), so AppContext::InputRouted() reads false
// unconditionally under every SynthRig-based test above -- adequate for
// proving a channel's mere presence never flips connected (the sibling test
// above), but not for exercising a real routed transition. The two tests
// below construct FroggersAppCore directly against a hand-built AppContext
// that DOES wire a real, controllable synth::InputRoutingSignal -- the same
// class the JUCE and browser hosts publish through (AppContext.hpp) --
// bypassing SynthRig/Engine entirely: FroggersAppCore::Init() only
// dereferences `context->parameterManager`, and ProcessFrame() only touches
// `context->masterClock`/`uiBus` behind guards neither test below trips
// (both stay null here).

// Positive control across four states in one run: connected from
// Init()'s own read (already-routed-before-startup), still connected immediately after
// a transition is queued but before it is applied, disconnected once applied,
// and connected again after a second transition -- the same two assertions
// (immediately-after-Publish vs. after-ProcessFrame) flip each time.
TEST_CASE(external_audio_connected_follows_the_routed_signal_read_at_startup_and_on_transition) {
    synth::ParameterManager manager;
    synth::InputRoutingSignal signal;
    signal.Publish(true);  // already routed before Init() runs -- proves the startup read.

    synth::AppContext context;
    context.parameterManager = &manager;
    context.inputRoutingSignal = &signal;

    synth_froggers::FroggersAppCore app;
    app.Init(&context);
    // Mod connects a routed input. Nothing is published after Init(), so what
    // connects here is the value Init() read.
    app.SetExternalInputMode(synth_froggers::ExternalInputMode::Mod);
    app.ProcessFrame();

    REQUIRE_TRUE(app.Modulation().Metadata(synth_froggers::kModSlotExternalAudio).connected);
    REQUIRE_TRUE(app.Modulation().Metadata(synth_froggers::kModSlotExternalAudioEf).connected);

    // A later transition is queued on Publish() (the message thread in
    // production) but must NOT reach `connected` until ProcessFrame() (the
    // audio thread) drains it -- Modulators::UpdateModValues() reads
    // `connected` every sample, so an immediate write from the callback
    // would race it (see FroggersAppCore.hpp's Init()/ProcessFrame()
    // comments for the full trace).
    signal.Publish(false);
    REQUIRE_TRUE(app.Modulation().Metadata(synth_froggers::kModSlotExternalAudio).connected);  // not yet applied
    app.ProcessFrame();
    REQUIRE_TRUE(!app.Modulation().Metadata(synth_froggers::kModSlotExternalAudio).connected);
    REQUIRE_TRUE(!app.Modulation().Metadata(synth_froggers::kModSlotExternalAudioEf).connected);

    // And back -- the same assertion goes the other way a second time.
    signal.Publish(true);
    REQUIRE_TRUE(!app.Modulation().Metadata(synth_froggers::kModSlotExternalAudio).connected);  // still not yet applied
    app.ProcessFrame();
    REQUIRE_TRUE(app.Modulation().Metadata(synth_froggers::kModSlotExternalAudio).connected);
    REQUIRE_TRUE(app.Modulation().Metadata(synth_froggers::kModSlotExternalAudioEf).connected);
}

// Pass turns up every input but a phone's own microphone. The page says that it
// is a phone, and the host names the device, in either order.
TEST_CASE(only_a_phones_own_microphone_is_not_boosted) {
    synth::ParameterManager manager;
    synth::InputRoutingSignal signal;
    synth::AppContext context;
    context.parameterManager = &manager;
    context.inputRoutingSignal = &signal;
    synth_froggers::FroggersAppCore app;
    app.Init(&context);

    signal.Publish(true, "MacBook Pro Microphone");
    REQUIRE_TRUE(app.InputBoosted());
    app.SetOnPhone(true);
    for (const char* own : {"Speakerphone", "Headset earpiece", "iPhone Microphone", "Default", ""}) {
        signal.Publish(true, own);
        REQUIRE_TRUE(!app.InputBoosted());
        signal.Publish(true, "USB audio");
        REQUIRE_TRUE(app.InputBoosted());
    }
    for (const char* external : {"Wired headset", "Bluetooth headset"}) {
        signal.Publish(true, external);
        REQUIRE_TRUE(app.InputBoosted());
    }
    signal.Publish(false);
    REQUIRE_TRUE(!app.InputBoosted());
    app.SetOnPhone(false);
    REQUIRE_TRUE(app.InputBoosted());
}

// The external-input mode (R3, D6): with an input
// routed, the mode decides the two external sources' connected state. Mod
// connects them; Pass and None leave them disconnected, which is what keeps
// them inert, drawn as disconnected and out of Randomize All
// (disconnected_external_audio_never_receives_randomized_depth,
// FroggersModulationTests.cpp, covers that last part for any disconnected
// source). A mode change, like a routing change, lands at the next
// ProcessFrame(), not before.
TEST_CASE(external_input_mode_decides_connected_and_pass_while_routed) {
    synth::ParameterManager manager;
    synth::InputRoutingSignal signal;
    signal.Publish(true);

    synth::AppContext context;
    context.parameterManager = &manager;
    context.inputRoutingSignal = &signal;

    synth_froggers::FroggersAppCore app;
    app.Init(&context);
    const auto connected = [&app] {
        const bool audio = app.Modulation().Metadata(synth_froggers::kModSlotExternalAudio).connected;
        REQUIRE_TRUE(audio == app.Modulation().Metadata(synth_froggers::kModSlotExternalAudioEf).connected);
        return audio;
    };

    // Starts at None: routed is not enough.
    REQUIRE_TRUE(!connected());
    REQUIRE_TRUE(!app.PassActive());

    app.SetExternalInputMode(synth_froggers::ExternalInputMode::Mod);
    app.ProcessFrame();
    REQUIRE_TRUE(connected());
    REQUIRE_TRUE(!app.PassActive());

    app.SetExternalInputMode(synth_froggers::ExternalInputMode::Pass);
    REQUIRE_TRUE(connected());  // not yet applied
    app.ProcessFrame();
    REQUIRE_TRUE(!connected());
    REQUIRE_TRUE(app.PassActive());

    app.SetExternalInputMode(synth_froggers::ExternalInputMode::Mod);
    app.ProcessFrame();
    REQUIRE_TRUE(connected());
    REQUIRE_TRUE(!app.PassActive());

    app.SetExternalInputMode(synth_froggers::ExternalInputMode::None);
    app.ProcessFrame();
    REQUIRE_TRUE(!connected());
    REQUIRE_TRUE(!app.PassActive());

    // Pass with the input unrouted is not Pass: nothing to put in the chain.
    app.SetExternalInputMode(synth_froggers::ExternalInputMode::Pass);
    signal.Publish(false);
    app.ProcessFrame();
    REQUIRE_TRUE(!connected());
    REQUIRE_TRUE(!app.PassActive());
}

// The Audio page's
// "Use input as" row starts at None, and choosing Pass in it puts the engine in
// Pass for a routed input -- the same mode the plugin's IN: sets.
TEST_CASE(audio_page_input_mode_row_selects_the_engine_mode) {
    synth_rig::SynthRig<synth_froggers::FroggersApp> rig(
        /*patchPumpBudgetBlocks=*/64, UseScratchRuntimeDataPaths("audio_page_input_mode_row"));
    synth_froggers::FroggersApp& app = rig.Application();
    app.TestQueueExternalAudioRouted(true);
    rig.RunBlocks(1);
    const auto selectedOption = [&app] {
        const synth::ui::Subtree section = app.AudioPageSection(synth::ui::Bounds{0.0f, 0.0f, 600.0f, 200.0f});
        for (const synth::ui::Node& node : section.tree.nodes) {
            if (node.id == synth::ui::NodeId(synth_froggers::FroggersActions::kInputMode)) return node.selectedOption;
        }
        throw std::runtime_error("the Audio page section has no input-mode selector");
    };
    REQUIRE_TRUE(selectedOption() == "none");
    REQUIRE_TRUE(!app.PassActive());
    REQUIRE_TRUE(!app.Modulation().ExternalAudioConnected());

    app.PortableSurface().DispatchAction(synth::ui::Action::WithValue(synth_froggers::FroggersActions::kInputMode, "pass"));
    rig.RunBlocks(1);
    REQUIRE_TRUE(app.PassActive());
    REQUIRE_TRUE(selectedOption() == "pass");

    app.PortableSurface().DispatchAction(synth::ui::Action::WithValue(synth_froggers::FroggersActions::kInputMode, "none"));
    rig.RunBlocks(1);
    REQUIRE_TRUE(!app.PassActive());
    REQUIRE_TRUE(!app.Modulation().ExternalAudioConnected());
}

// The host asks for and opens a microphone only while input is wanted, and this
// row is what says so: not at launch, not in None.
TEST_CASE(use_input_as_decides_whether_input_is_wanted) {
    synth::InputRoutingSignal signal;
    // Wired and started as a host does it.
    synth::Engine<synth_froggers::FroggersApp> engine([] { return std::uint64_t{0}; });
    engine.SetRuntimeDataPaths(UseScratchRuntimeDataPaths("use_input_as_wanted"));
    engine.Context().inputRoutingSignal = &signal;
    REQUIRE_TRUE(signal.Wanted());  // an app that has said nothing
    engine.Initialize();
    REQUIRE_TRUE(!signal.Wanted());
    synth_froggers::FroggersApp& app = engine.Application();

    const auto choose = [&app](const char* option) {
        app.PortableSurface().DispatchAction(
            synth::ui::Action::WithValue(synth_froggers::FroggersActions::kInputMode, option));
    };
    for (const char* option : {"pass", "mod"}) {
        choose(option);
        REQUIRE_TRUE(signal.Wanted());
        choose("none");
        REQUIRE_TRUE(!signal.Wanted());
    }
}

// The privacy property itself: a signal that has never been told "routed"
// -- exactly what a platform-default-opened device with an empty persisted
// selection derives (Runtime.hpp's RefreshInputRoutedState, JUCE-side and
// out of reach of this JUCE-free test, but its boolean contract is this
// synth::InputRoutingSignal) -- leaves the pair disconnected even though a
// real AppContext::inputRoutingSignal is wired (unlike the SynthRig-based
// test above, where no signal object exists at all).
TEST_CASE(external_audio_stays_disconnected_when_the_routed_signal_is_never_published_true) {
    synth::ParameterManager manager;
    synth::InputRoutingSignal signal;  // default-constructed: never told "routed".

    synth::AppContext context;
    context.parameterManager = &manager;
    context.inputRoutingSignal = &signal;

    synth_froggers::FroggersAppCore app;
    app.Init(&context);
    app.ProcessFrame();

    REQUIRE_TRUE(!app.Modulation().Metadata(synth_froggers::kModSlotExternalAudio).connected);
    REQUIRE_TRUE(!app.Modulation().Metadata(synth_froggers::kModSlotExternalAudioEf).connected);
}

// End-to-end proof that the
// ComputeAllParameters() reseed, which FroggersAppCore::ProcessFrame()
// (FroggersAppCore.hpp) runs whenever ApplyAppCommand() set
// recomputeNeeded_, actually reaches the display through the REAL
// production path: a dispatched Randomize All (message thread) -> a pushed
// MessageIn::AppCommand -> ApplyAppCommand() (audio thread, applied by
// synth::Engine's drain, marks recomputeNeeded_) -> ProcessFrame()'s own
// recompute -> the reseed. FroggersModulationTests.cpp's own randomize tests call
// FroggersModulation.hpp's RandomizeAll()/RandomizePage() directly against a
// bare ParameterManager, which never exercises FroggersAppCore::
// ApplyAppCommand() at all -- this is the one place in the suite that proves
// the fix is wired into the real press-command path, not just correct in
// isolation.
TEST_CASE(randomize_all_command_through_apply_app_command_updates_the_display) {
    synth_rig::SynthRig<synth_froggers::FroggersApp> rig(
        /*patchPumpBudgetBlocks=*/64,
        UseScratchRuntimeDataPaths("randomize_all_updates_display"));
    rig.RunBlocks(2);  // let Init()'s default patch / first ProcessFrame settle.

    rig.Application().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
    rig.RunBlocks(1);  // ApplyAppCommand() applies the press; ProcessFrame() reseeds, same block.

    // Randomize All (drill-in level 0) touches every top-level parameter
    // across all six banks -- find any depth it materialized
    // and confirm the DISPLAY (not just the commanded value) moved.
    constexpr float kNeutral = 0.5f;
    constexpr float kTolerance = 1e-4f;
    bool foundMovedDisplay = false;
    for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount && !foundMovedDisplay; ++bankIx) {
        const auto bankId = static_cast<synth_froggers::FroggersBankId>(bankIx);
        for (std::size_t paramIx = 0; paramIx < synth_froggers::kFroggersParamsPerBank; ++paramIx) {
            synth::Parameter& parameter = rig.Application().Parameters().PageParameter(bankId, paramIx);
            for (std::size_t modIx = 0; modIx < synth_froggers::FroggersParameterModel::kNumModulators; ++modIx) {
                synth::Parameter* depth = parameter.ModulationDepthParameter(modIx);
                if (depth != nullptr && std::fabs(depth->UIDisplayCenter(0) - kNeutral) > kTolerance) {
                    foundMovedDisplay = true;
                    break;
                }
            }
            if (foundMovedDisplay) {
                break;
            }
        }
    }
    REQUIRE_TRUE(foundMovedDisplay);
}

// LastRandomizePartial() defaults false and stays false across an
// ordinary Randomize All press with ample storage headroom (the default
// FroggersModulationSlate::kDepthParameterStorageCapacity is 1440),
// proving the accessor is wired and does not false-positive on a
// healthy randomize.
TEST_CASE(randomize_all_with_ample_capacity_reports_not_partial) {
    synth_rig::SynthRig<synth_froggers::FroggersApp> rig(
        /*patchPumpBudgetBlocks=*/64,
        UseScratchRuntimeDataPaths("randomize_all_not_partial"));
    rig.RunBlocks(2);

    REQUIRE_TRUE(!rig.Application().LastRandomizePartial());
    rig.Application().PortableSurface().DispatchAction(
        synth::ui::Action::Named(synth_froggers::FroggersActions::kRandomizeAll));
    rig.RunBlocks(1);
    REQUIRE_TRUE(!rig.Application().LastRandomizePartial());
}

// A minimal repro of the loud-stuck regime, kept as a suite test so
// the regression it guards against cannot silently come back. Curve
// (Envelope slot 12) at exactly 1.0, Grace (slot 13) active, VCO1's own
// Decay/Sustain set so the crawl the bound guards sits near the target,
// where the exponential approach flattens and the floor takes over
// (the loud-stuck regime) -- everything else default. Without a progress
// floor in ComputeRampStep, this configuration
// held output flat at 0.939 at t+10s post-Stop,
// AllIdle()==0 at every checkpoint through t+5s -- the voice never reached
// Idle, so FroggersAppCore's delay/reverb clear (gated on AllIdle()) never
// fired, and the instrument never actually stopped after Stop. This test
// pins the fix: AllIdle() within 2.0s of Stop, and output peak below 1e-4
// within 2.5s of Stop.
TEST_CASE(stop_silences_curve_one_grace_active_voice_within_bound) {
    synth_rig::SynthRig<synth_froggers::FroggersApp> rig(
        /*patchPumpBudgetBlocks=*/64,
        UseScratchRuntimeDataPaths("stop_silences_curve_one_grace_active"));
    synth_froggers::FroggersParameterModel& model = rig.Application().Parameters();
    using synth_froggers::FroggersBankId;

    model.PageParameter(FroggersBankId::Audio, 0).SceneCenter(0) = 0.5f;   // VCO1 pitch.
    model.PageParameter(FroggersBankId::Drive, 1).SceneCenter(0) = 0.8f;   // Gain.
    // Same recipe as the loud-stuck regime above:
    // mid Decay + audible Sustain on VCO1 (the crawl the bound guards sits
    // near the target, where the exponential approach flattens and the
    // floor takes over -- default fast Decay or silent Sustain
    // would fail to reproduce the bug for the WRONG reason), Curve at
    // exactly 1.0 (the value that would leave ComputeRampStep's per-sample
    // progress unbounded without its progress floor), Grace active (a pending release defers
    // through Attack/Decay instead of forcing Release immediately -- the
    // condition needed to expose the stuck-mid-Decay regime).
    // Attack/Release/VCO2/VCO3 stay at their registered defaults, exactly
    // as the repro leaves them.
    model.PageParameter(FroggersBankId::Envelope, 1).SceneCenter(0) = 0.5f;   // Decay VCO1: mid.
    model.PageParameter(FroggersBankId::Envelope, 2).SceneCenter(0) = 0.7f;   // Sustain VCO1: audible.
    model.PageParameter(FroggersBankId::Envelope, 12).SceneCenter(0) = 1.0f;  // Curve: exactly 1.0.
    model.PageParameter(FroggersBankId::Envelope, 13).SceneCenter(0) = 0.5f;  // Grace: active.
    rig.Application().TestParameterManager().ComputeAllParameters();

    rig.StartAt(0);
    std::uint64_t timestamp = 0;
    const std::size_t blockSize = 256;
    constexpr double kSampleRateHz = 48000.0;
    const auto secondsToBlocks = [&](double seconds) -> std::size_t {
        return static_cast<std::size_t>(std::ceil((seconds * kSampleRateHz) / static_cast<double>(blockSize)));
    };

    rig.RunBlocks(secondsToBlocks(2.0));
    timestamp += secondsToBlocks(2.0);

    rig.ClearOutput();
    rig.RunBlocks(secondsToBlocks(0.1));
    timestamp += secondsToBlocks(0.1);
    float prestopPeak = 0.0f;
    for (const auto& frame : rig.Output()) {
        for (float sample : frame.channels) prestopPeak = std::max(prestopPeak, std::fabs(sample));
    }
    // Liveness gate (a positive control): the arm must actually
    // be audible before Stop, or a silent-by-accident run would make the
    // post-Stop assertions below vacuous.
    std::cout << "  pre-Stop peak=" << prestopPeak << "\n";
    REQUIRE_TRUE(prestopPeak > 0.05f);

    rig.StopAt(timestamp);

    // AllIdle() within 2.0s of Stop -- the ADSR side of the fix: every
    // voice actually reaches Stage::Idle (was: stuck mid-Decay forever,
    // AllIdle()==0 through t+5s pre-fix).
    rig.RunBlocks(secondsToBlocks(2.0));
    REQUIRE_TRUE(rig.Application().TestAudioAdsr().AllIdle());

    // Silence within 2.5s of Stop -- the audible consequence: once AllIdle()
    // fires, FroggersAppCore's delay/reverb clear can run and the wet tail
    // finishes decaying (was: output held flat at 0.939 at t+10s pre-fix).
    rig.ClearOutput();
    rig.RunBlocks(secondsToBlocks(0.5));
    float postStopPeak = 0.0f;
    for (const auto& frame : rig.Output()) {
        for (float sample : frame.channels) postStopPeak = std::max(postStopPeak, std::fabs(sample));
    }
    REQUIRE_TRUE(!rig.SawNaN());
    std::cout << "  post-release peak=" << postStopPeak << "\n";
    REQUIRE_TRUE(postStopPeak < 1.0e-4f);
}

// Non-power-of-two blocks exercise cadence across callback boundaries.
#if defined(FROGGERS_BROWSER_HOST_RATE)
TEST_CASE(browser_engine_and_matrix_run_once_per_host_frame_and_record_at_host_rate) {
    for (const double sampleRate : {48000.0, 96000.0}) {
        synth_rig::SynthRig<synth_froggers::FroggersApp> rig(
            64, UseScratchRuntimeDataPaths("browser_host_rate"),
            {.sampleRate = sampleRate, .blockSize = 37});
        auto& app = rig.Application();
        const auto engineBefore = app.EngineSamplesProcessed();
        const auto matrixBefore = app.MatrixFramesProcessed();
        rig.RunBlocks(3);
        const auto engineFrames = app.EngineSamplesProcessed() - engineBefore;
        const auto matrixFrames = app.MatrixFramesProcessed() - matrixBefore;
        std::cout << "  host rate=" << sampleRate << " engine frames=" << engineFrames
                  << " matrix frames=" << matrixFrames << std::endl;
        REQUIRE_TRUE(engineFrames == 111);
        REQUIRE_TRUE(matrixFrames == 111);
        REQUIRE_TRUE(app.EngineSampleRate() == sampleRate);
        REQUIRE_TRUE(app.MatrixSampleRate() == sampleRate);
        REQUIRE_TRUE(app.RecordSampleRate() == sampleRate);
        REQUIRE_TRUE(!rig.SawNaN());
    }
}
#else
TEST_CASE(engine_runs_four_samples_per_host_matrix_frame_and_records_at_host_rate) {
    synth_rig::SynthRig<synth_froggers::FroggersApp> rig(
        64, UseScratchRuntimeDataPaths("rate_split"),
        {.sampleRate = 48000.0, .blockSize = 37});
    auto& app = rig.Application();
    const auto engineBefore = app.EngineSamplesProcessed();
    const auto matrixBefore = app.MatrixFramesProcessed();
    rig.RunBlocks(3);
    REQUIRE_TRUE(app.EngineSampleRate() == 192000.0);
    REQUIRE_TRUE(app.MatrixSampleRate() == 48000.0);
    REQUIRE_TRUE(app.EngineSamplesProcessed() - engineBefore == 3 * 37 * 4);
    REQUIRE_TRUE(app.MatrixFramesProcessed() - matrixBefore == 3 * 37);
    REQUIRE_TRUE(app.RecordSampleRate() == 48000.0f);
    REQUIRE_TRUE(!rig.SawNaN());
}
#endif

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
