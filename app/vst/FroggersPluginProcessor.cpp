#include "FroggersPluginProcessor.hpp"

// The real editor createEditor() below constructs, and the
// FroggersUiSurface downcast the constructor uses to call
// SetPluginHostMode() (see that call site's own comment).
#include "FroggersPluginEditor.hpp"
#include "FroggersUiSurface.hpp"
// Only FroggersManifest() (the app's own single-sourced identity, appId
// "frogg3rs") -- see PluginDataPaths() below for why. JUCE-free itself
// (that file's own header comment), so this adds no new dependency weight.
#include "FroggersRegistration.hpp"
// BuildPatchJSON/LoadPatchJSON, PatchMessageIn/MessageOut, JsonArena --
// already transitively visible via synth/Engine.hpp's own include chain
// (Engine.hpp includes synth/ParameterModulation.hpp, which includes
// synth/Json.hpp, before its own synth/PatchPersistence.hpp include), named
// explicitly here since PumpStatePersistence() below names these types
// directly. See that method's own comment for why DAW session-state
// persistence reuses this format rather than inventing one.
#include "synth/PatchPersistence.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace frogg3rs_vst {

namespace {

// -- stable host-parameter IDs --------------------------------------
// Derived ONLY from structural facts of FroggersParameterModel that are
// fixed by design and documented as such in app/FroggersParameters.hpp,
// never from iteration order, display strings, or anything that shifts
// when the model grows:
//   - bankIx: FroggersBankId's own enum value (Audio=0 .. Reverb=5,
//     FroggersParameters.hpp) -- a named, documented identity per bank, not
//     an incidental loop index (it IS a loop index here too, but one that
//     is guaranteed to match FroggersBankId's own fixed assignment, since
//     FroggersParameterModel::Init() creates banks in exactly that order
//     and nothing else creates banks on this manager).
//   - position: the parameter's fixed 0-13 slot within its bank's
//     14-parameter row (kFroggersParamsPerBank -- a structural layout fact,
//     independent of that slot's current display name; the file's own
//     header comment cites a real precedent for this exact stability
//     requirement -- "Ph.mod 1" was renamed from "Phase mod N" with its
//     slot/default left unchanged), or the named kFroggersCrispySlot (14) /
//     kFroggersCrunchySlot (15) constants already used throughout that file
//     for exactly this purpose.
// A bank/slot rename, or a defaultValue/color tweak, changes none of these
// three inputs -- exactly the "stable across sessions and releases"
// requirement the governing spec states. Freeze is not part of the model at
// all (see HostParamEntry::Kind::kFreeze's own comment); "crunchy" needs no
// bank/slot qualifier since exactly one exists, globally, in the whole
// model (FroggersParameters.hpp).
juce::String HostParamStableId(std::size_t bankIx, std::size_t paramIx) {
    return "bank" + juce::String(static_cast<int>(bankIx)) + ".slot" + juce::String(static_cast<int>(paramIx));
}

juce::String HostParamStableIdCrispy(std::size_t bankIx) {
    return "bank" + juce::String(static_cast<int>(bankIx)) + ".crispy";
}

// The LooP page's 16 knobs, by their slot on its grid (row * 4 + column).
// Added after every earlier parameter, so none of their ids or version
// hints move (openspec/specs/froggers-loop-page).
juce::String HostParamStableIdLoop(std::size_t slot) {
    return "loop.slot" + juce::String(static_cast<int>(slot));
}

constexpr const char* kHostParamStableIdCrunchy = "crunchy";
constexpr const char* kHostParamStableIdFreeze = "freeze";
constexpr const char* kHostParamStableIdSwing = "swing";

// DAW session-state persistence (PumpStatePersistence()): the patchName
// field of the shared "sheaf.synth.patch" envelope (BuildPatchJSON,
// synth/PatchPersistence.hpp). LoadPatchJSON only requires this field to be
// a string -- its content plays no role in whether a document loads -- so
// one fixed, descriptive name is enough; it never becomes a filename (this
// class never writes the snapshot to disk).
constexpr const char* kSessionStatePatchName = "daw-session";

// DAW session-state persistence: the Freeze latch sibling key (see
// getStateInformation()'s own header comment, FroggersPluginProcessor.hpp,
// for why it lives outside "parameterValues"). Named once here and reused
// at every read/write site so the two never drift apart.
constexpr const char* kSessionExtrasKey = "sessionExtras";
constexpr const char* kFreezeLatchedKey = "freezeLatched";
// The Swing amount, a whole percentage, beside the Freeze latch for the same
// reason: it is not part of a patch.
constexpr const char* kSwingPercentKey = "swingPercent";
// Second sessionExtras sibling key: the operator's visible page (the page
// FroggersUiSurface::CurrentPageIndex() reports as selected), so reopening
// a saved DAW project restores the page the operator was last on. Same
// object, same round trip, no new mechanism -- see this key's own read/
// write sites (PumpStatePersistence()) for the accessor/authority each
// direction uses. The string value is a stored wire identifier -- a saved
// DAW project's JSON key -- and does not follow the symbol's "Page" name.
constexpr const char* kVisiblePageIndexKey = "visibleBankIndex";
// Third sessionExtras sibling key: the operator's input-channel
// selection -- an index into FroggersPluginProcessor::
// ComputeInputOptionLabels()'s own return value (0 == "None"). Same object,
// same round trip, no new mechanism -- see this key's own read/write sites
// (PumpStatePersistence()) for the accessor/authority each direction uses,
// and ApplyInputSelection()'s own comment for why the restore side
// bounds-checks against the CURRENT bus rather than trusting the stored
// index. Missing key (a blob saved before this key existed) restores to
// 0 ("None"), the same default a fresh session already starts at -- opt-in
// audio is off until the operator affirmatively selects a channel again.
constexpr const char* kInputSelectionKey = "inputSelection";
// IN:'s three-way external-input mode:
// 0 None, 1 Mod, 2 Pass. Its own key, because inputSelection's 2 and 3 once
// meant a single channel and Sum and must restore as Mod, never Pass.
// inputSelection is still written (0 or 1) so an older plugin reading this
// state restores On for Mod and Pass alike.
constexpr const char* kInputModeKey = "inputMode";
// Fifth sessionExtras sibling key: whether this snapshot carries the
// instance's own controller rows, always written true by AttachSessionExtras
// (see that method's own comment). A restore reads this to tell its own
// setup apart from rows an earlier plugin version copied from the
// standalone's runtime configuration (see PumpStatePersistence()'s own
// comment).
constexpr const char* kControllerRowsKey = "controllerRows";
// Sixth sessionExtras sibling key: the current patch, as
// Engine::CurrentPatchRelativePath() returns it (relative to the patches
// root, '/' separators), absent when there is no current patch. A restore
// names it back through Engine::NameCurrentPatch (see PumpStatePersistence()'s
// own comment).
constexpr const char* kCurrentPatchKey = "currentPatch";

// A present-but-wrong-typed value is treated the same as an absent one
// (left alone) rather than silently coerced to false -- IsNull() alone
// cannot tell the two apart, since JSON::BooleanValue() already folds
// "wrong type" into its own false fallback. Mirrors the strict, type-first
// checking synth::PatchPersistence.cpp's own IsBoolean() does for the rest
// of a patch document.
bool IsJsonBoolean(synth::JSON json) { return json.m_node != nullptr && json.m_node->m_type == synth::JsonType::Boolean; }
// Same strict, type-first treatment as IsJsonBoolean() above, for the
// bank-index sibling key: a missing or wrong-typed value is left alone
// rather than coerced to 0 via JSON::IntegerValue()'s own fallback.
bool IsJsonInteger(synth::JSON json) { return json.m_node != nullptr && json.m_node->m_type == synth::JsonType::Integer; }
// Same strict, type-first treatment, for the current-patch sibling key: a
// missing or wrong-typed value is treated as "name no patch" rather than
// coerced through JSON::StringValue()'s own nullptr fallback.
bool IsJsonString(synth::JSON json) { return json.m_node != nullptr && json.m_node->m_type == synth::JsonType::String; }

// A restore whose sessionExtras carries no controllerRows mark (or a
// falsy/wrong-typed one) applies its sound and setup but not its controller
// rows (see PumpStatePersistence()'s own comment on why): this builds the
// document that restore actually pushes, a fresh root in the SAME arena
// holding `parsedRoot`'s own schema, patchName and parameterValues nodes
// (aliased, not copied -- JSON::SetNew() just links an existing node into a
// new object, Json.hpp's own JSON handle comment) under schemaVersion 1, the
// same shape a parameter-only patch has always had. LoadPatchJSON therefore
// never sees a midiInstrument section for this push, whatever schema version
// `parsedRoot` itself carried.
synth::JSON ParametersOnlyRestoreDocument(synth::JsonArena& arena, synth::JSON parsedRoot) {
    synth::JSON root = arena.Object();
    root.SetNew("schema", parsedRoot.Get("schema"));
    root.SetNew("schemaVersion", arena.Integer(1));
    root.SetNew("patchName", parsedRoot.Get("patchName"));
    root.SetNew("parameterValues", parsedRoot.Get("parameterValues"));
    return root;
}

}  // namespace

// Mirrors app/FroggersMain.cpp's `FroggersMainApplication::initialise`'s
// dataRoot_/SheafPatchDataPathsForApp pair (same stable app id -- see that
// file's own header comment on why: "so existing saved patches ... are not
// orphaned"), so a patch saved from the standalone Frogg3rs app and one
// saved from this plugin land in, and load from, the same
// ~/Library/Sheaf/synth/sheaf-patch/patches/frogg3rs/ directory. Reads the
// id from FroggersRegistration.hpp's own FroggersManifest().appId -- the
// app's existing single-sourced identity, already how FroggersApp registers
// with the launcher -- rather than restating "frogg3rs" as a second,
// independent literal here. app/FroggersMain.cpp's own pairing still
// carries its own separate literal (pre-existing, out of scope for this
// app/vst file to touch).
//
// Clears the resulting `configFile`: a plugin instance keeps no runtime
// configuration of its own (the standalone's audio device, sync settings and
// reopen record belong to the standalone alone, and two writers of the same
// file would clobber each other's saves). With `configFile` empty,
// Engine::Initialize opens no startup patch and writes no configuration
// (its own doc comment) -- a new instance starts at the default patch with
// no controller rows and no current patch, whatever the standalone has
// saved, while patches saved or loaded here still go through the same
// shared `patchesRoot` the standalone reads.
synth::RuntimeDataPaths FroggersPluginProcessor::PluginDataPaths(const std::filesystem::path& dataRoot) {
    synth::RuntimeDataPaths paths = synth::SheafPatchDataPathsForApp(dataRoot, synth_froggers::FroggersManifest().appId);
    paths.configFile.clear();
    return paths;
}

FroggersPluginProcessor::FroggersPluginProcessor()
    // Production always wires the real JUCE MIDI handlers (MidiDeviceAccess's
    // own member defaults, synth_runtime::MidiConnectionManager.hpp) --
    // NoDeviceAccess() below is the test constructor's own default, never
    // production's.
    : FroggersPluginProcessor(PluginDataPaths(synth_runtime::SheafUserApplicationDataRoot()),
                              synth_runtime::MidiDeviceAccess{}) {}

FroggersPluginProcessor::FroggersPluginProcessor(synth::RuntimeDataPaths dataPathsForTest,
                                                 synth_runtime::MidiDeviceAccess deviceAccess)
    // One OPTIONAL stereo input bus alongside the existing stereo output.
    // The third `withInput` argument (`isActivatedByDefault =
    // false`) declares the bus present but disabled until a host
    // explicitly enables it -- JUCE's own mechanism for a bus an
    // instrument still instantiates and still makes sound with left
    // disconnected. isBusesLayoutSupported() (below) accepts disabled(),
    // mono(), or stereo() for this bus, so a host may enable it at either
    // width; ComputeInputOptionLabels()/ResolveSelectedInputChannel() read
    // whatever the negotiated layout actually provides.
    : juce::AudioProcessor(BusesProperties()
                               .withInput("Input", juce::AudioChannelSet::stereo(), false)
                               .withOutput("Output", juce::AudioChannelSet::stereo(), true))
    , startTime_(std::chrono::steady_clock::now())
    , engine_([this] { return NowMicros(); })
    // Built here, in the member-init list, the same place Runtime<App>'s own
    // constructor builds its midiConnections_ -- engine_ and startTime_ are
    // already constructed by this point (both declared earlier in this
    // class), so the construct's engine reference and captured epoch are
    // both valid immediately. EngineMidiConnections's own constructor wires
    // the will-rebuild/rebuilt callbacks (see its class comment), so this
    // constructor's body no longer needs to.
    , midiConnections_(std::make_unique<synth_runtime::EngineMidiConnections<synth_froggers::FroggersApp>>(
          engine_, synth_juce::RuntimeMidiEpoch::Capture(startTime_), std::move(deviceAccess))) {
    // `Runtime::Start()`'s order (External/Sheaf/projects/synth/runtime/Runtime.hpp,
    // this file's header comment):
    // SetRuntimeDataPaths() BEFORE Initialize() -- startup patch/config
    // discovery reads dataPaths_ during `Engine::Initialize`
    // (External/Sheaf/projects/synth/include/synth/Engine.hpp's
    // own doc comment on step 8).
    engine_.SetRuntimeDataPaths(std::move(dataPathsForTest));
    // Wires this plugin's own InputRoutingSignal into the AppContext
    // BEFORE engine_.Initialize() below ever runs App::Init() -- mirrors
    // Runtime.hpp's constructor (`engine_.Context().inputRoutingSignal =
    // &inputRoutingSignal_;`, set before Start()/Initialize() can run
    // App::Init()), so FroggersAppCore::Init()'s context_->InputRouted()
    // read and context_->SetInputRoutedChangedCallback() registration see
    // this same live signal -- the one processorLayoutsChanged() (below)
    // publishes into -- rather than a null pointer (AppContext::
    // InputRouted() reads false when unset). inputRoutingSignal_ is
    // declared before engine_ in this class's header (see that member's
    // own comment) so it is already constructed here and outlives engine_
    // through teardown, including FroggersAppCore::~FroggersAppCore()'s
    // own unregistration through this same pointer.
    engine_.Context().inputRoutingSignal = &inputRoutingSignal_;

    // midiConnections_'s own constructor (above, in the member-init list)
    // already wired the engine's MIDI-processor rebuild callbacks BEFORE
    // engine_.Initialize() below ever runs the first (silent)
    // RebuildMidiProcessors() pass -- the exact ordering Runtime<App>'s own
    // constructor uses (EngineMidiConnections.hpp), and required by
    // MidiConnectionManager's own forwarding-processor-swap contract
    // (MidiConnectionManager.hpp's class comment): the will-rebuild callback
    // detaches every row's forwarding processor before the engine destroys
    // midiProcessors_, and the rebuilt callback resizes/reinstalls it
    // afterward, then notifies the Controllers-page binding a host installs
    // through SetMidiProcessorsRebuiltHook().

    // PatchManager is the only requester of a serialized snapshot (Save,
    // Save As and this class's own DAW session-state snapshot all flow
    // through it -- see PumpStatePersistence()'s own comment): installed
    // BEFORE engine_.Initialize() below, so it is already in place for the
    // very first pump that could ever call RequestHostSnapshot(). Runs on
    // whichever thread calls engine_.Patches().ProcessResponses() --
    // engine_.MessageThreadTick(), always the message thread -- with the
    // document valid only for the duration of this call, so it is turned
    // into text and stored before returning.
    engine_.Patches().SetHostSnapshotConsumer([this](synth::JsonDocument& document) {
        AttachSessionExtras(*document.arena, document.root);
        if (char* dumped = document.root.Dumps(JSON_ENCODE_ANY)) {
            std::string text(dumped);
            std::free(dumped);
            const std::lock_guard<std::mutex> lock(stateBlockMutex_);
            cachedStateJsonText_ = std::move(text);
        }
    });

    // Called ONCE, in the constructor -- not in prepareToPlay(), which JUCE
    // may call repeatedly (sample-rate/block-size renegotiation). Mirrors
    // Runtime::Start() calling engine_.Initialize() once, before any audio
    // device exists, separately from the per-negotiation engine_.Prepare()
    // in `Runtime::audioDeviceAboutToStart`
    // (External/Sheaf/projects/synth/runtime/Runtime.hpp).
    engine_.Initialize();

    // Startup order (binding, mirrors Runtime::Start(), stated once in
    // EngineMidiConnections's own header comment): the MIDI sender starts
    // before any row's output port opens, so every producer this call is
    // about to create already has a live consumer; it then resizes
    // midiConnections_ to the current controller count and runs one
    // synchronous reconcile against the actually-enumerated device list,
    // opening each row's configured ports (absent -> offline, never a
    // startup failure), before starting its background poller.
    midiConnections_->Start();

    // This is SetPluginHostMode()'s first PRODUCTION
    // call site (app/FroggersUiSurface.hpp's own comment on that method
    // names this exact call: "The plugin host (the VST editor) calls
    // SetPluginHostMode(true) before/at attach time" -- previously
    // test-only, FroggersVstHostTests.cpp's BuildFroggersTree()). Called
    // here, right after engine_.Initialize() (i.e. as early as the surface
    // object exists at all), on the SAME instance EditorSurface() exposes
    // to the editor and PortableSurface() exposes to DispatchAction()
    // elsewhere in this class -- so every rebuild (BuildTree() reruns every
    // frame, that method's own comment) renders plugin mode from the very
    // first frame, with no separate opt-in the editor itself has to
    // remember to perform.
    //
    // SetPluginHostMode() is FroggersUiSurface-specific (a runtime flag
    // AppendTransportRow() reads, not part of the generic synth::ui::
    // Surface interface PortableSurface()/EditorSurface() expose) --
    // reaching it needs exactly one downcast. static_cast, not
    // dynamic_cast: engine_ is concretely synth::Engine<synth_froggers::
    // FroggersApp> (this class's own member type above), so
    // engine_.Application() is concretely FroggersApp&, and
    // FroggersApp::PortableSurface() (Froggers.hpp's `PortableSurface`) is defined as
    // `return ui_;` over its own declared-concrete-type member
    // (`FroggersUiSurface ui_;`, Froggers.hpp's `ui_`) -- so the object
    // PortableSurface() returns a reference to is ALWAYS, provably, a
    // FroggersUiSurface; a runtime check here would guard a branch that
    // cannot exist without an edit to Froggers.hpp itself -- protect only
    // against real edge cases; a proven-safe static relationship is this
    // codebase's own established idiom for exactly this shape, e.g.
    // app/FroggersMain.cpp's own comment on activeSession_'s concrete
    // type).
    FroggersSurface().SetPluginHostMode(true);

    // The operator's input-channel selector, same downcast
    // reasoning and same instance as SetPluginHostMode() immediately above.
    // The callback is the surface's only write path back to this class
    // (the operator's tap, HandleAction's kInputSelect branch,
    // FroggersUiSurface.hpp): it hands back the NEXT option index the
    // surface just cycled to, and ApplyInputSelection() below is what
    // re-validates it, applies it, and publishes the resulting connected
    // state -- the surface itself never decides connectedness, only which
    // index the operator asked for next. Registered before the seed call
    // below so that call's own SetInputOptions() push has somewhere to land
    // (SetInputSelectionChangedCallback() itself never fires from a plain
    // registration).
    FroggersSurface().SetInputSelectionChangedCallback([this](int selectionIndex) { ApplyInputSelection(selectionIndex); });
    // Seeds the surface with the bus's initial (disabled, per the
    // constructor's own BusesProperties comment above) option list -- just
    // "None" -- and publishes the matching connected=false into
    // inputRoutingSignal_, so the very first BuildTree() the editor ever
    // renders already shows the real bus shape rather than an empty
    // default. inputSelection_ is already 0 (its NSDMI) at this point, so
    // this call changes nothing about consent -- it only makes the already-
    // true "not connected" state visible to the surface and explicit in
    // inputRoutingSignal_ rather than assumed.
    ApplyInputSelection(inputSelection_);

    // FroggersParameterModel's Parameters (and
    // FroggersApp's production DispatchAction seam, for Freeze) only exist
    // once engine_.Initialize() has returned (app_.Init() runs inside it,
    // this file's header comment) -- so the host parameter inventory is
    // built HERE, once, immediately after, and nowhere else.
    BuildHostParameterInventory();

    // Seed the session-state cache synchronously so getStateInformation()
    // never returns empty state, even if a host calls it before this
    // class's timer has pumped even once. Safe ONLY here: no audio thread
    // is running yet at this point in construction, the same pre-audio,
    // single-threaded window engine_.Initialize() itself already relies on
    // for its own synchronous startup-patch drain (Engine.hpp's own
    // Initialize() comment, step 8) -- PumpStatePersistence()'s own comment
    // covers the steady-state, host-snapshot-mediated refresh path this
    // seed bypasses here. Uses engine_.InstrumentSnapshot() (a locked copy
    // of the live instrument, no controller rows yet at this point) and
    // engine_.MidiCatalog().patchCarriesMappings, the same instrument and
    // carry-instrument arguments every later snapshot uses (see the
    // host-snapshot consumer above and PumpStatePersistence()'s own
    // comment) -- a fresh instance's cache is shaped exactly like every
    // snapshot that follows it, never a special-cased first one.
    {
        constexpr std::size_t kInitialArenaCapacity = synth::PatchSerializationContext{}.initialArenaCapacity;
        synth::JsonArena arena(kInitialArenaCapacity);
        synth::JSON root = synth::BuildPatchJSON(arena, kSessionStatePatchName, engine_.Manager(),
                                                 engine_.InstrumentSnapshot(), {},
                                                 engine_.MidiCatalog().patchCarriesMappings);
        if (!root.IsNull() && !arena.Failed()) {
            AttachSessionExtras(arena, root);
            if (char* dumped = root.Dumps(JSON_ENCODE_ANY)) {
                cachedStateJsonText_ = dumped;
                std::free(dumped);
            }
        }
    }

    // Pump engine_.MessageThreadTick() from a message-thread juce::Timer,
    // same as Sheaf Runtime.hpp (`Runtime::Start()`,
    // External/Sheaf/projects/synth/runtime/Runtime.hpp, starts it at
    // `config.uiFrameHz > 0 ? ... : 30`; this plugin has no equivalent
    // config knob, so 30Hz directly). Started once, here, in the
    // constructor -- mirrors `Runtime::Start()` calling startTimerHz() once,
    // not per prepareToPlay().
    //
    // juce::Timer::startTimer() (which startTimerHz() calls) itself asserts
    // JUCE_ASSERT_MESSAGE_MANAGER_EXISTS in Debug builds
    // (JUCE's own juce_Timer.cpp, "If you're calling this before (or after)
    // the MessageManager is running, then you're not going to get any
    // timer callbacks!") -- true for every headless CTest binary in this
    // app/vst/ test suite (FroggersVstSmokeTest.cpp/
    // FroggersVstHostTests.cpp construct this class directly, no host, no
    // juce::MessageManager ever created). Guarded rather than left to trip:
    // a real host is guaranteed to have a MessageManager running before it
    // constructs any juce::AudioProcessor (every plugin-client entry point
    // runs on the message thread), so this guard is a no-op in production;
    // those same headless tests never need the REAL timer to fire anyway,
    // since PumpMessageThreadForTest() (this file's own header comment)
    // drives timerCallback() directly and deterministically.
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr) {
        startTimerHz(30);
    }
}

FroggersPluginProcessor::~FroggersPluginProcessor() {
    // juce::Timer::stopTimer()'s own doc comment: "No more timer callbacks
    // will be triggered after this method returns" -- true unconditionally
    // when called from the message thread (the expected case for plugin
    // teardown, and the same thread every timerCallback() runs on, so there
    // is no concurrent in-flight call to race here). Called explicitly,
    // before any member (in particular engine_ and midiConnections_, which
    // timerCallback() touches) begins tearing down.
    stopTimer();
    // Shutdown ordering (binding, mirrors Runtime<App>'s own destructor,
    // stated once in EngineMidiConnections's own header comment): its
    // destructor stops the MIDI sender before destroying the manager, so no
    // in-flight enqueued MIDI is delivered to a sink about to be torn down.
    midiConnections_.reset();
}

// One FroggersPluginEditor per call, exactly the
// juce::AudioProcessor::createEditor() contract (a fresh juce::Component the
// HOST owns and destroys -- see juce_AudioProcessor.h's own doc comment).
// Defined here rather than inline in the header so the header itself never
// needs to include FroggersPluginEditor.hpp's own JUCE-GUI chain
// (PortableJuceBackend.hpp et al.) -- every OTHER app/vst/ translation unit
// that only needs FroggersPluginProcessor.hpp (FroggersVstSmokeTest.cpp,
// most of FroggersVstHostTests.cpp) stays exactly as GUI-free to compile as
// before.
juce::AudioProcessorEditor* FroggersPluginProcessor::createEditor() { return new FroggersPluginEditor(*this); }

void FroggersPluginProcessor::getStateInformation(juce::MemoryBlock& destData) {
    std::string text;
    {
        const std::lock_guard<std::mutex> lock(stateBlockMutex_);
        text = cachedStateJsonText_;
    }
    // Replaces destData wholesale rather than appending: JUCE's own
    // getStateInformation() doc comment does not promise the host passes
    // an empty block, and MemoryBlock::append() would silently corrupt any
    // pre-existing content into invalid JSON instead of overwriting it.
    destData = juce::MemoryBlock(text.data(), text.size());
}

void FroggersPluginProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (data == nullptr || sizeInBytes <= 0) {
        return;
    }
    std::string text(static_cast<const char*>(data), static_cast<std::size_t>(sizeInBytes));
    const std::lock_guard<std::mutex> lock(stateBlockMutex_);
    pendingRestoreJsonText_ = std::move(text);
}

std::uint64_t FroggersPluginProcessor::NowMicros() const {
    // Same derivation as Runtime.hpp's own `NowMicros()`
    // (External/Sheaf/projects/synth/runtime/Runtime.hpp): a
    // monotonic microsecond counter relative to construction time, not
    // wall-clock time -- MasterClock/message-batching only need monotonic
    // ordering and real elapsed duration between calls, not an absolute
    // epoch.
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - startTime_).count());
}

void FroggersPluginProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    // Runtime.hpp's `audioDeviceAboutToStart`
    // (External/Sheaf/projects/synth/runtime/Runtime.hpp): engine_.Prepare() is
    // called on EVERY negotiation, not just the first -- see
    // FroggersAppCore::PrepareToPlay()'s own comment on why re-preparing
    // mid-session is a real, expected event (and why it re-asserts a
    // previously-started transport via desiredTransportRunning_).
    // Above 48 kHz the engine runs at a reduced rate, always (R28 in
    // openspec/changes/loop-page/proposal.md): the plugin has no setting.
    engineRate_.Prepare(sampleRate, static_cast<std::size_t>(std::max(0, samplesPerBlock)), true);
    engine_.Prepare(engineRate_.EngineRate(), static_cast<int>(engineRate_.MaxEngineFrames()));
    // The app's own output decimator delays by a number of engine-rate
    // samples; each is engineRate_.Divider() host samples.
    setLatencySamples(static_cast<int>(
        synth_froggers::FroggersAppCore::OutputLatencyHostSamples() * engineRate_.Divider() +
        engineRate_.OutputLatencyHostSamples()));

    // resolvedInputScratch_'s own comment (header): sized to the host's
    // negotiated block size here; processBlock() still re-checks its own
    // size defensively, since JUCE does not guarantee processBlock() never
    // exceeds it.
    resolvedInputScratch_.assign(static_cast<std::size_t>(std::max(0, samplesPerBlock)), 0.0f);
}

void FroggersPluginProcessor::releaseResources() {
    // No traced teardown for audio state itself: Runtime.hpp's
    // `audioDeviceStopped()` override
    // (External/Sheaf/projects/synth/runtime/Runtime.hpp) only clears a diagnostic counter
    // (activeInputChannels_) that this plugin has no equivalent of (its
    // input bus is optional and disabled by default, not absent -- the
    // constructor declares a stereo input bus a host may enable).
    // synth::Engine/FroggersAppCore
    // expose no stop/release-type hook at all -- ProcessBlock's own
    // transport-gated ASR (FroggersAppCore.hpp) is what silences output on
    // transport stop, not a host-driven teardown call.
    //
    // This must not write hostClockEngaged_/hostTempoValid_ directly: JUCE
    // gives releaseResources() no thread guarantee at all
    // (juce_AudioProcessor.h's own declaration carries no thread
    // annotation, unlike processBlock()'s explicit audio-thread contract),
    // while this class's 30Hz Timer fires independently on the message
    // thread -- two plain writers on two possibly-different, unsynchronized
    // threads racing to decide the SAME engage/disengage state is a real
    // bug (could leave the clock re-engaged immediately after this call
    // thought it had disengaged it), not just an untidy one. Instead, this
    // call sets ONLY its own dedicated atomic request
    // (releaseResourcesSeen_) -- timerCallback() (message thread) remains
    // the sole reader/writer of hostClockEngaged_/nextHostClockTickMicros_/
    // hostTempoValid_, exactly like every other piece of transport/tempo
    // state that crosses threads in this class (see this file's own header
    // comment on the audio-thread/message-thread split).
    releaseResourcesSeen_.store(true, std::memory_order_release);
}

bool FroggersPluginProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    // Bus posture: stereo output, plus ONE OPTIONAL input bus (the
    // constructor's BusesProperties above declares it, disabled by
    // default -- see that comment). A host may leave the input bus at
    // disabled() (the plugin still instantiates and makes sound), or
    // enable it at mono() or stereo(); anything wider, or a non-stereo
    // output, is rejected.
    const juce::AudioChannelSet mainInput = layouts.getMainInputChannelSet();
    if (mainInput != juce::AudioChannelSet::disabled() && mainInput != juce::AudioChannelSet::mono()
        && mainInput != juce::AudioChannelSet::stereo()) {
        return false;
    }
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

std::vector<std::string> FroggersPluginProcessor::ComputeInputOptionLabels() const {
    // None, then On whenever the host's input bus is enabled and carries at
    // least one channel. External Audio is one mono signal, so there is no
    // per-channel choice to make: On mixes every channel the bus provides
    // down to mono (ResolveSelectedInputChannel()).
    std::vector<std::string> labels{"None"};
    const juce::AudioProcessor::Bus* inputBus = getBus(true, 0);
    if (inputBus == nullptr || !inputBus->isEnabled() || inputBus->getNumberOfChannels() <= 0) {
        return labels;
    }
    labels.push_back("Mod");
    labels.push_back("Pass");
    return labels;
}

void FroggersPluginProcessor::ApplyInputSelection(int selectionIndex) {
    const std::vector<std::string> labels = ComputeInputOptionLabels();
    const int optionCount = static_cast<int>(labels.size());
    // Re-validated against the CURRENT bus every time this runs -- a
    // selection the host has invalidated (a layout change removed the
    // channel it named, or a restored session named one this bus never
    // had) falls back to index 0 ("None") rather than reading a channel
    // that is gone. Never trusts `selectionIndex` merely because a caller
    // (the surface's tap handler, or a restored session blob) named it.
    // A selection the current option list does not offer falls back to
    // None. Legacy saved values are mapped before they get here (see the
    // restore in PumpStatePersistence()).
    inputSelection_ = (selectionIndex > 0 && selectionIndex < optionCount) ? selectionIndex : 0;
    // Pushes the freshly-derived option list and the (possibly just
    // fallen-back) selection into the portable surface -- the ONLY writer
    // of the surface's rendered copy, so what the operator sees can never
    // lag what this method just validated.
    FroggersSurface().SetInputOptions(labels, inputSelection_);
    // "Connected is consent, never channel presence": true only when the
    // OPERATOR has selected something other than
    // "None" -- never merely because the host left the bus enabled with
    // channels. The SAME seam the standalone host uses to report its own
    // routed-input state (Runtime.hpp's RefreshInputRoutedState()/
    // inputRoutingSignal_.Publish(bool)), not a second, plugin-private
    // mechanism. Publish() itself only invokes the registered changed-
    // callback when the value actually differs from its last-published one
    // (InputRoutingSignal::Publish(), AppContext.hpp) -- FroggersAppCore::
    // Init()'s context_->SetInputRoutedChangedCallback() registration
    // (app/FroggersAppCore.hpp) is what actually applies a real change,
    // once, on the next audio block (ProcessFrame(), that file's own
    // comment on why the apply is deferred off this, message-thread,
    // call).
    inputRoutingSignal_.Publish(inputSelection_ != 0);
    // Mod or Pass for a routed input; None also unroutes it above.
    engine_.Application().SetExternalInputMode(inputSelection_ == 2   ? synth_froggers::ExternalInputMode::Pass
                                               : inputSelection_ == 1 ? synth_froggers::ExternalInputMode::Mod
                                                                      : synth_froggers::ExternalInputMode::None);
}

bool FroggersPluginProcessor::ResolveSelectedInputChannel(const float* const* channels, int numChannels,
                                                            int selection, int numSamples, float* out) {
    if (selection <= 0 || numChannels <= 0 || numSamples <= 0) {
        return false;  // "None," or nothing to read from.
    }
    // On: the mono downmix of every channel the bus provides, (L+R)/2 for a
    // stereo bus, so a track carrying the same signal on both sides arrives
    // at its own level.
    const float scale = 1.0f / static_cast<float>(numChannels);
    for (int s = 0; s < numSamples; ++s) {
        float sum = 0.0f;
        for (int ch = 0; ch < numChannels; ++ch) {
            if (channels[ch] != nullptr) {
                sum += channels[ch][s];
            }
        }
        out[s] = sum * scale;
    }
    return true;
}

void FroggersPluginProcessor::processorLayoutsChanged() {
    // Fires once per ACTUAL bus-layout change (JUCE's own AudioProcessor::
    // applyBusLayouts()/audioIOChanged() path calls this unconditionally
    // whenever the committed layout differs from the previous one -- a
    // no-op request, e.g. re-requesting the layout already in effect,
    // short-circuits before reaching here) -- never once per processBlock()
    // call, unlike isBusesLayoutSupported() (queried during negotiation,
    // before any layout is committed) or processBlock() itself (audio
    // thread, called every callback regardless of whether the layout
    // changed since the previous one). This is therefore the right, and
    // only, place to re-derive the option set and re-validate the current
    // selection against it: re-validate against the current bus on every
    // layout change and fall back to None.
    // Re-applying the SAME index the operator (or a restore) last chose is
    // deliberate: ApplyInputSelection() re-derives the option list fresh
    // from the bus every call, so a channel that no longer exists falls
    // back to None here even though the index itself did not change.
    ApplyInputSelection(inputSelection_);
}

void FroggersPluginProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    // The plugin does NOT consume notes: the buffer is accepted and
    // ignored. No note/MIDI wiring exists in FroggersAppCore's ProcessBlock
    // at all -- draining nothing out of `midiMessages` here is deliberate,
    // not an oversight.
    juce::ignoreUnused(midiMessages);

    // Teardown gap: a pure liveness heartbeat for
    // timerCallback()'s staleness detection -- incremented unconditionally,
    // every call, regardless of whether a playhead is present this block
    // (see processBlockCounter_'s own header comment for why this exists:
    // without it, a host that stops calling processBlock() at all -- no
    // releaseResources(), no more blocks, just silence -- would leave
    // hostTempoValid_/hostClockEngaged_ stuck at their last values forever).
    // Relaxed on both ends: this counter synchronizes no other data, it is
    // read only for inequality against a previously observed value.
    processBlockCounter_.fetch_add(1, std::memory_order_relaxed);

    // Read the host playhead HERE, and only here --
    // juce::AudioPlayHead::getPosition()'s own doc comment: "You can ONLY
    // call this from your processBlock() method! Calling it at other times
    // will produce undefined behaviour ... some hosts will almost certainly
    // have multithreading issues if it's not called on the audio thread."
    // This method therefore never pushes anything onto engine_.UiBus() or
    // calls engine_.RequestSyncConfiguration() itself -- it only republishes
    // what it observed into the lock-free atomics timerCallback() (message
    // thread) reads and acts on. See this file's header comment for the
    // full audio-thread-safety trace on why the split is drawn exactly
    // here.
    if (juce::AudioPlayHead* playHead = getPlayHead()) {
        if (const auto position = playHead->getPosition()) {
            // -- transport edge-trigger ---------------------------------
            const bool isPlayingNow = position->getIsPlaying();
            if (!haveHostPlayingBaseline_) {
                // The FIRST observation establishes the baseline rather than
                // firing: there is no prior state to TRANSITION from yet
                // (only on host play-state TRANSITIONS), so a plugin
                // instantiated mid-playback stays silent (matches this
                // class's own "silent by construction" default) until the
                // host's transport next actually toggles.
                haveHostPlayingBaseline_ = true;
                lastHostIsPlaying_ = isPlayingNow;
            } else if (isPlayingNow != lastHostIsPlaying_) {
                // Single-slot, coalescing store -- a control-rate,
                // human-paced action, applied here because pushing directly
                // from this thread is not an option (see this file's header
                // comment).
                pendingTransportEdge_.store(
                    static_cast<int>(isPlayingNow ? PendingTransportEdge::kStart : PendingTransportEdge::kStop),
                    std::memory_order_relaxed);
                lastHostIsPlaying_ = isPlayingNow;
            }

            // -- republish the host's reported tempo, if any -----------
            if (const auto bpm = position->getBpm()) {
                hostTempoBpm_.store(*bpm, std::memory_order_relaxed);
                hostTempoValid_.store(true, std::memory_order_release);
            } else {
                // Playhead present, but this block's position carries no
                // bpm -- collapse to the same "nothing usable" signal an
                // absent playhead produces below (timerCallback() cannot
                // and should not tell the two apart: either way there is no
                // host tempo to slave to right now).
                hostTempoValid_.store(false, std::memory_order_release);
            }
        } else {
            hostTempoValid_.store(false, std::memory_order_release);
        }
    } else {
        // No playhead at all (standalone hosting, or this file's own
        // no-host test constructions): handled gracefully -- no messages.
        // The transport baseline is deliberately left untouched (nothing to
        // compare against changed this block); tempo is marked not-usable,
        // which is also what drives the teardown disengage in
        // timerCallback() below.
        hostTempoValid_.store(false, std::memory_order_release);
    }

    const int numSamples = buffer.getNumSamples();

    // The optional input bus (see isBusesLayoutSupported()'s own comment,
    // above): getBusBuffer() reads the bus's ACTUAL negotiated channel
    // count directly from JUCE -- a zero-channel view when the host has
    // left the bus disabled, a one- or two-channel view when the host has
    // enabled it at mono() or stereo() -- rather than re-deriving it from
    // BusesProperties, since a host is free to (dis)connect the bus at any
    // point between construction and this call. Obtained BEFORE the
    // output write pointers below: this
    // bus and the output bus may share the same underlying buffer channels
    // (JUCE's standard in-place convention for buses of equal-or-narrower
    // input width), so the read pointers captured here must be taken while
    // they still point at genuine input samples, not samples this same
    // call has already overwritten with synth output.
    juce::AudioBuffer<float> inputBusBuffer = getBusBuffer(buffer, true, 0);
    const int numInputChannelsThisBlock = inputBusBuffer.getNumChannels();
    const float* const* inputPointers =
        numInputChannelsThisBlock > 0 ? inputBusBuffer.getArrayOfReadPointers() : nullptr;

    // Resolves the operator's own channel/Sum selection (inputSelection_,
    // ApplyInputSelection()'s own comment) down to exactly ONE logical
    // channel BEFORE `block` is built -- FroggersAppCore's own
    // numAudioInputs==1 config, so the core reads only channel 0 and must
    // never see, let alone choose among, the raw bus's own channels itself
    // (ResolveSelectedInputChannel()'s own header comment has the full
    // index-scheme trace). resolvedInputScratch_ is re-sized here rather
    // than trusted at its prepareToPlay()-time size, in case this callback
    // ever delivers more samples than that (that member's own comment).
    if (static_cast<std::size_t>(numSamples) > resolvedInputScratch_.size()) {
        resolvedInputScratch_.assign(static_cast<std::size_t>(numSamples), 0.0f);
    }
    const bool haveResolvedInput = ResolveSelectedInputChannel(
        inputPointers, numInputChannelsThisBlock, inputSelection_, numSamples, resolvedInputScratch_.data());
    const std::array<const float*, 1> resolvedInputChannelPointers{
        haveResolvedInput ? resolvedInputScratch_.data() : nullptr};

    std::array<float*, 2> outputPointers{buffer.getWritePointer(0), buffer.getWritePointer(1)};

    // Same AudioBlock shape the standalone host's real audio-device
    // callback builds (Runtime.hpp's audioDeviceIOCallbackWithContext):
    // `inputs` null-gated on an all-or-nothing zero-channel check rather
    // than an array of per-channel nulls. Unlike the raw bus above,
    // `inputs`/`numInputChannels` here describe the ALREADY-RESOLVED single
    // logical channel, not the bus's own channel count -- FroggersAppCore::
    // ProcessBlock() (see that method's own comment) reads this block's
    // input purely as the external-audio modulation sources' signal, at
    // channel 0, never to re-derive which host channel it came from.
    // numRequestedInputChannels is a different field: AppContext.hpp
    // documents it as "hosts set this explicitly from immutable
    // RuntimeConfig" -- the requested CEILING, independent of how many
    // channels this callback actually delivers -- and Engine::ProcessBlock
    // asserts it equals config_.numAudioInputs exactly, inside `Engine::ProcessBlock`
    // (External/Sheaf/projects/synth/include/synth/Engine.hpp), so
    // it is read from the engine's own already-negotiated config rather
    // than a second, independent literal that could drift out of sync with
    // it. startSample/clockPlan are OUT params the engine sets itself
    // during `Engine::ProcessBlock`
    // (External/Sheaf/projects/synth/include/synth/Engine.hpp) -- left default-constructed
    // here, exactly as SynthRig does.
    synth::AudioBlock block;
    block.inputs = haveResolvedInput ? resolvedInputChannelPointers.data() : nullptr;
    block.outputs = outputPointers.data();
    block.numInputChannels = haveResolvedInput ? 1 : 0;
    block.numOutputChannels = static_cast<int>(outputPointers.size());
    block.numFrames = static_cast<std::size_t>(numSamples);
    block.numRequestedInputChannels = engine_.Config().numAudioInputs;

    synth::ProcessAtEngineRate(engineRate_, engine_, block, NowMicros());

    // Publish every host-exposed parameter's current state -- display
    // value AND raw knob value, PumpHostParameterBridge()'s own comment on
    // which one its core -> host branch reads -- into its own atomic
    // UIState snapshot, for PumpHostParameterBridge() (message thread) to
    // read. AFTER
    // engine_.ProcessBlock() (so this block's own ProcessSamplePhase1/2
    // slewing has already run), on THIS thread (the audio thread owns every
    // Parameter's internal uiDisplayCenters_/uiDisplaySpreadEnergies_ etc,
    // the non-atomic storage Parameter::PopulateUIState() reads -- exactly
    // the same audio-thread requirement synth::Engine's own ProcessBlock
    // already honors for its OWN throttled `manager_.PopulateUIState(...)`
    // call, Engine.hpp's own "7. throttled PopulateUIState every
    // uiPublishInterval_ blocks" step). This class calls
    // Parameter::PopulateUIState() directly, per parameter, UNTHROTTLED and
    // page-selection-independent, rather than reusing that one: Engine's
    // own publish only reaches ParameterManager::UIState's
    // slots[0].cells[position], which reflects Bank::VisibleParameter(ix)
    // of whichever page the shared BankSlot currently has SELECTED (traced
    // via BankSlot::HandleSetAbsolute/Bank::FindVisibleCell,
    // ParameterModulation.cpp) -- with one physical BankSlot shared by all
    // six banks, that path can only ever see ONE bank's 16 parameters at a
    // time, never all 91 simultaneously. Calling PopulateUIState()
    // per-Parameter instead sidesteps BankSlot/Bank entirely (every
    // Parameter in this group gets its ProcessSamplePhase1/2 slewing every
    // sample regardless of page selection -- FroggersParameterModel::
    // ProcessSample() drives group_->ProcessSamplePhase1/2 for the WHOLE
    // group, not just the visible page), so host readback for a page that
    // is not currently "selected" stays live and correct. Cost is
    // negligible: a handful of relaxed atomic stores per parameter, once
    // per audio callback, no allocation -- see HostParamEntry::uiState's
    // own comment.
    for (HostParamEntry& entry : hostParams_) {
        if (entry.coreParam != nullptr) {
            entry.coreParam->PopulateUIState(*entry.uiState);
        }
    }

    // Engine::MessageThreadTick() (patch-response draining, serialization
    // arena growth, MIDI output processor pumps) is deliberately NOT called
    // from here -- it performs non-realtime-safe work (patch IO, heap
    // growth), exactly like Runtime.hpp, which drives it from a
    // message-thread juce::Timer, in its own `timerCallback()`, never the audio
    // callback. This plugin wires the same pump: see timerCallback() below
    // (started in the constructor via startTimerHz(30)).
}

void FroggersPluginProcessor::timerCallback() {
    // Tick order mirrors Sheaf Runtime.hpp's own `timerCallback()`
    // (External/Sheaf/projects/synth/runtime/Runtime.hpp): the engine's message-thread tick runs first.
    engine_.MessageThreadTick();

    // The self-healing poll-driven reconcile path (Runtime.hpp's own
    // timerCallback() runs this right after MessageThreadTick() too, for the
    // same reason: MessageThreadTick() already drained any pending
    // instrument-rebuild and run OnInstrumentRebuilt()'s own reconcile pass
    // synchronously by the time this runs, so a device-list change is what
    // OnTimerTick() alone can still catch this pump).
    midiConnections_->OnTimerTick();

    // -- drain the pending host transport edge, if any -----------------
    // Calls the surface's own public StartTransport()/StopTransport()
    // directly (FroggersUiSurface.hpp) -- the one definition of
    // starting/stopping the transport, including the LatchThenTransport call
    // that disarms the Freeze latch and pushes the transport message in
    // happens-before order -- rather than DispatchAction(kPlay/kStop): this
    // instance is always in plugin host mode (the constructor's own
    // SetPluginHostMode(true) call, above), so HandleAction's kPlay/kStop
    // branches gate out a controller's own Play/Stop and would gate out the
    // host's playhead edge too if this went through DispatchAction. The
    // FroggersSurface() accessor (see its own comment in the header) is the
    // same one SetPluginHostMode()/SetInputSelectionChangedCallback() call
    // above. No editor is required for this: neither method touches
    // anything editor-owned.
    const int pendingEdge = pendingTransportEdge_.exchange(
        static_cast<int>(PendingTransportEdge::kNone), std::memory_order_relaxed);
    if (pendingEdge == static_cast<int>(PendingTransportEdge::kStart)) {
        FroggersSurface().StartTransport();
    } else if (pendingEdge == static_cast<int>(PendingTransportEdge::kStop)) {
        FroggersSurface().StopTransport();
    }

    // -- host tempo via the existing external-clock slave path ---------
    // Trace: MasterClock::SetTempoBpm no-ops unconditionally
    // while `syncConfig_.receiveClock` is true, inside `MasterClock::SetTempoBpm`
    // (External/Sheaf/projects/synth/src/MasterClock.cpp) -- that suppression is a property of the flag, not of HOW
    // the tempo estimate itself gets updated. `MasterClock::
    // HandleExternalClock` (External/Sheaf/projects/synth/src/MasterClock.cpp) is the only path
    // that updates `activeBpm_` while slaved, and it derives that estimate
    // from the MEASURED INTERVAL between successive external-origin
    // MessageIn::Clock ticks (recoveredBpm = 60e6 / (ppqn *
    // filteredPeriodMicros), still inside `HandleExternalClock`). So reaching "host tempo changes
    // reach the clock" AND "requests suppressed" through the SAME existing
    // mechanism requires SYNTHESIZING that tick stream -- pushing
    // MessageIn::SetTempoBpmNormalized(hostBpm) directly instead would
    // funnel into the very SetTempoBpm that no-ops while slaved, so it
    // cannot be what updates the tempo once slaved; the two candidate
    // approaches are not actually interchangeable once receiveClock is
    // engaged, which is why this class synthesizes ticks rather than
    // pushing the tempo message directly.
    //
    // Zero core edits either way: RouteRealtimeBatch already routes any
    // Origin::ExternalMidi MessageIn::Clock to
    // `MasterClock::HandleExternalClock`, inside `Engine::RouteRealtimeBatch`
    // (External/Sheaf/projects/synth/include/synth/Engine.hpp), and
    // Engine::RequestSyncConfiguration is an existing lock-free atomic
    // request already applied once per block by ProcessBlock's own
    // ApplySyncConfig call, inside `Engine::ProcessBlock`
    // (External/Sheaf/projects/synth/include/synth/Engine.hpp) -- both pre-date
    // this class. grep across app/ and the runtime shell turned up no
    // OTHER production caller of RequestSyncConfiguration at all: this
    // plugin is the first thing that ever engages external-clock slaving
    // outside a test rig (FroggersSurfaceTests.cpp's
    // `bpm_slider_is_read_only_and_shows_recovered_tempo_while_externally_clocked`'s SetSyncConfig is
    // a synchronous test-only bypass), so there is no existing "how
    // MIDI-clock slaving engages" production call site to defer to beyond
    // this mechanism itself.
    // Teardown gap: hostTempoValid_ on its own
    // only tells us what processBlock() last PUBLISHED -- if processBlock()
    // stops being called at all (host suspends/disables this track without
    // ever calling releaseResources()), that published value simply freezes
    // at whatever it last was and never goes false on its own. Detected via
    // processBlockCounter_ (a pure liveness heartbeat, see its own header
    // comment): if the counter has not moved since the last pump, this pump
    // measures how long it has been since it last DID move
    // (lastActivityMicros_, using the same NowMicros() clock as everywhere
    // else in this class); once that elapsed time reaches
    // kStaleActivityWindowMicros (~1 second -- see that constant's own
    // comment for why this uses a time-based window rather than a fixed
    // 3-pump count), the host is treated as
    // gone. At this class's own 30Hz pump rate (~33ms/pump) and a typical
    // real-world audio block far shorter than that (e.g. 256 samples @
    // 48kHz ~= 5.3ms), processBlock() ordinarily fires several times BETWEEN
    // two consecutive pumps whenever the host is genuinely still calling
    // it -- observing literally zero calls for a full second is far outside
    // normal scheduling jitter and reliably means processBlock() has
    // stopped being called at all.
    //
    // releaseResourcesSeen_ (see its own header
    // comment) is folded into the SAME staleness signal rather than
    // handled as a separate branch -- releaseResources() is simply a
    // stronger, immediate version of "the host is gone," so it forces
    // activityStale true on this pump without waiting out the window.
    const std::uint64_t nowMicros = NowMicros();
    const std::uint64_t observedBlockCounter = processBlockCounter_.load(std::memory_order_relaxed);
    bool activityStale = false;
    if (observedBlockCounter != lastObservedProcessBlockCounter_) {
        lastObservedProcessBlockCounter_ = observedBlockCounter;
        lastActivityMicros_ = nowMicros;
    } else {
        activityStale = (nowMicros - lastActivityMicros_) >= kStaleActivityWindowMicros;
    }
    if (releaseResourcesSeen_.exchange(false, std::memory_order_acq_rel)) {
        activityStale = true;
    }

    const bool hostTempoValid = hostTempoValid_.load(std::memory_order_acquire);
    const double hostTempoBpm = hostTempoBpm_.load(std::memory_order_relaxed);
    const bool hostTempoUsable = !activityStale && hostTempoValid && std::isfinite(hostTempoBpm) && hostTempoBpm > 0.0;

    if (hostTempoUsable) {
        // Reuses the SAME nowMicros captured above for the activity-staleness
        // check -- one NowMicros() call per pump, not two.
        if (!hostClockEngaged_) {
            // Engage. receiveTransport is deliberately left false (its
            // SyncConfig default): the host transport producer above pushes
            // plain Origin::Internal Start/Stop -- exactly the Play/Stop buttons' own messages --
            // not Origin::ExternalMidi transport commands, so the
            // transport-arming state machine HandleExternalTransport would
            // add (ArmedStart/ArmedContinue, splice-crossing enumeration) is
            // neither wanted nor engaged here; only tempo is slaved.
            engine_.RequestSyncConfiguration(synth::SyncConfig{.receiveClock = true});
            hostClockEngaged_ = true;
            nextHostClockTickMicros_ = nowMicros;
        }

        // Standard MIDI clock rate: SyncConfig::ppqn's own default (24
        // pulses per quarter note, synth/MasterClock.hpp), READ rather than
        // restated as a literal so this can never silently drift from
        // Sheaf's own default if it ever changes. Ticks are timestamped
        // this-many-micros apart using the CURRENT host tempo, so
        // HandleExternalClock's interval-based estimator recovers the right
        // bpm even though every tick pushed in a given pump actually
        // arrives in one batch -- `MessageInBus::Pop` gates on the message's
        // OWN timestamp field, not wall-clock delivery time
        // (External/Sheaf/projects/synth/src/ParameterModulation.cpp), so a burst of correctly-
        // spaced-by-timestamp ticks estimates tempo exactly as a real,
        // evenly-spaced hardware clock would.
        constexpr int kHostClockPpqn = synth::SyncConfig{}.ppqn;
        const double tickIntervalMicros = 60'000'000.0 / (static_cast<double>(kHostClockPpqn) * hostTempoBpm);
        if (std::isfinite(tickIntervalMicros) && tickIntervalMicros > 0.0) {
            // Capped: if this timer went an unusually long time between
            // pumps (e.g. the host suspended the plugin), do not replay an
            // unbounded backlog of ticks in one call.
            constexpr int kMaxTicksPerPump = 64;
            int ticksPushed = 0;
            while (nextHostClockTickMicros_ <= nowMicros && ticksPushed < kMaxTicksPerPump) {
                engine_.UiBus().Push(synth::MessageIn::Clock(
                    nextHostClockTickMicros_, synth::MessageIn::Origin::ExternalMidi, /*externalControllerSlot=*/0));
                nextHostClockTickMicros_ += static_cast<std::uint64_t>(tickIntervalMicros);
                ++ticksPushed;
            }
            if (ticksPushed == kMaxTicksPerPump) {
                // Resynchronize to "now" rather than keep falling further
                // behind on the next pump too.
                nextHostClockTickMicros_ = nowMicros + static_cast<std::uint64_t>(tickIntervalMicros);
            }
        }
    } else if (hostClockEngaged_) {
        // -- Teardown -------------------------------------------------------
        // MasterClock's OWN external-source staleness check
        // (`ExpireExternalSource`/`ClearExternalSource`,
        // External/Sheaf/projects/synth/src/MasterClock.cpp) is reactive, not ambient: it only runs from inside
        // `AcceptExternalSource`, itself only reached when ANOTHER clock/
        // transport message arrives (also in External/Sheaf/projects/synth/src/MasterClock.cpp) -- if the
        // host truly vanishes, no such message ever arrives again, so that
        // path alone would never fire. And even when it DOES fire, it only
        // resets `acquisitionState_`/`source_`, never `syncConfig_.
        // receiveClock` itself (`ClearExternalSource`) -- so
        // `context_->syncConfiguration().receiveClock` (the surface's own
        // BPM-slider guard, FroggersUiSurface.hpp) would stay stuck true,
        // permanently suppressing the BPM slider with no live source
        // driving it. There is no existing production disengage call site
        // to mirror (this plugin is the first production caller of
        // RequestSyncConfiguration at all) -- so this IS the disengage,
        // reached by EITHER of two independent triggers folded into
        // hostTempoUsable above (both handled entirely on this, the message
        // thread -- see hostClockEngaged_'s own header comment on why that
        // matters): (1) processBlock() itself observes the host reporting
        // no usable playhead/bpm any more, or (2) processBlockCounter_'s
        // staleness streak proves processBlock() has stopped being called
        // at all, whether or not releaseResources() ever runs.
        // releaseResourcesSeen_ additionally forces this branch immediately
        // rather than waiting out the staleness window, for the ordinary
        // "host cleanly tore the track down" case.
        engine_.RequestSyncConfiguration(synth::SyncConfig{});
        hostClockEngaged_ = false;
    }

    // -- Stable-ID host parameter surface, both directions -------------
    // Message-thread-only, same discipline as the transport/tempo handling
    // above: this is the ONLY place that pushes
    // MessageIn::ParamSetAbsoluteOnBank or calls DispatchAction(kFreeze) for
    // a host-driven write, and the ONLY place that reads the per-parameter
    // UIState snapshots processBlock() (audio thread) publishes into
    // hostParams_[i].uiState -- see PumpHostParameterBridge()'s own comment
    // for the full bidirectional trace.
    PumpHostParameterBridge();

    // DAW session-state persistence: independent of the host-parameter
    // bridge above (a different pair of buses, drained independently
    // inside engine_.ProcessBlock() -- see PumpStatePersistence()'s own
    // comment), so its position here relative to PumpHostParameterBridge()
    // does not affect correctness.
    PumpStatePersistence();

    // Repaint the editor, if one is open, LAST -- after every other
    // state mutation this pump makes above (message tick, transport, tempo,
    // parameter bridge) -- so a live editor's RefreshFromSurface() rebuilds
    // its tree from THIS pump's freshest state, never a stale mid-pump
    // snapshot. Zero cost when no editor is open (editorRepaintHook_ is
    // empty, SetEditorRepaintHook()'s own comment).
    if (editorRepaintHook_) {
        editorRepaintHook_();
    }
}

void FroggersPluginProcessor::TestStartTransport() {
    // Calls the surface's own public StartTransport() (the production seam,
    // see timerCallback()'s own comment) rather than pushing
    // MessageIn::Start/SetDesiredTransportRunning directly: a direct push
    // would miss the Freeze-latch disarm the real Play button's
    // LatchThenTransport call performs, and hand-mirroring that fix a second
    // time would let this seam and the real transport-edge-trigger producer
    // independently drift from it. Not DispatchAction(kPlay): this instance
    // is always in plugin host mode, so HandleAction's kPlay branch would
    // gate this out (see timerCallback()'s own comment on why it calls
    // FroggersSurface() directly instead).
    FroggersSurface().StartTransport();
}

void FroggersPluginProcessor::TestStopTransport() {
    // See TestStartTransport()'s own comment.
    FroggersSurface().StopTransport();
}

// -- stable-ID host parameter surface -----------------------------------
void FroggersPluginProcessor::BuildHostParameterInventory() {
    synth_froggers::FroggersParameterModel& model = engine_.Application().Parameters();
    const auto& layouts = synth_froggers::FroggersBankLayouts();

    // Sized from the model's OWN enumeration constants, never a hardcoded
    // literal (the governing spec's own "Count" requirement) -- 6
    // banks * 14 page parameters + 6 per-bank Crispy + 1 shared Crunchy + 1
    // Freeze + 1 Swing.
    hostParams_.reserve(synth_froggers::kFroggersPageCount * synth_froggers::kFroggersParamsPerBank
                         + synth_froggers::kFroggersPageCount + 1 + 1 + 1 + synth_froggers::kFroggersSlotsPerBank);

    // JUCE's own versionHint doc comment (juce_ParameterID.h): "Influences
    // parameter ordering in Audio Unit plugins" -- a monotonically
    // increasing hint over this SAME stable construction order is the JUCE
    // convention for it; it plays no role in this class's own identity or
    // addressing (parameterID/bankIx/position do that), so it is not part
    // of the stability contract HostParamStableId()'s own comment makes.
    int versionHint = 1;

    for (std::size_t bankIx = 0; bankIx < synth_froggers::kFroggersPageCount; ++bankIx) {
        const synth_froggers::FroggersBankLayout& layout = layouts[bankIx];

        for (std::size_t paramIx = 0; paramIx < synth_froggers::kFroggersParamsPerBank; ++paramIx) {
            synth::Parameter& coreParam = model.PageParameter(bankIx, paramIx);

            HostParamEntry entry;
            entry.kind = HostParamEntry::Kind::kPageParam;
            entry.coreParam = &coreParam;
            entry.bankIx = bankIx;
            entry.position = paramIx;
            entry.uiState = std::make_unique<synth::Parameter::UIState>();
            // voiceCapacity=1 (FroggersParameterModel::kNumVoices; this is a
            // mono model); this bridge needs no modulator/gesture color info, so
            // both those capacities are 0 -- Parameter::UIState::Configure()
            // (ParameterModulation.cpp) accepts 0 for either with no error,
            // it simply allocates zero-length arrays for them.
            entry.uiState->Configure(/*voiceCapacity=*/1, /*modulatorColorCapacity=*/0, /*gestureColorCapacity=*/0);
            // Matches the REAL starting value FroggersParameterModel::Init()
            // seeds this exact Parameter with (RegisterParameter's own
            // `.defaultValue = spec.defaultValue`, FroggersParameters.hpp)
            // -- read from the SAME FroggersParamSpec that call reads, not
            // re-guessed.
            const float defaultValue = layout.params[paramIx].defaultValue;
            entry.shadowNormalized = defaultValue;

            // name = coreParam.Name(): the qualified "<Bank> <Param>"
            // display name FroggersParameterModel::Init() itself computes
            // and registers (`qualifiedName = layout.name + " " +
            // spec.name`, FroggersParameters.hpp) -- read directly from the
            // live Parameter, not re-derived, so it can never drift from
            // the model's own display-name authority.
            auto* juceParam = new juce::AudioParameterFloat(
                juce::ParameterID(HostParamStableId(bankIx, paramIx), versionHint++), juce::String(coreParam.Name()),
                juce::NormalisableRange<float>(0.0f, 1.0f), defaultValue);
            entry.juceParam = juceParam;
            addParameter(juceParam);
            hostParams_.push_back(std::move(entry));
        }

        // Crispy (position kFroggersCrispySlot==14): per-bank, so
        // still needs bank selection like an ordinary page parameter.
        {
            synth::Parameter& coreParam = model.Crispy(bankIx);

            HostParamEntry entry;
            entry.kind = HostParamEntry::Kind::kCrispy;
            entry.coreParam = &coreParam;
            entry.bankIx = bankIx;
            entry.position = synth_froggers::kFroggersCrispySlot;
            entry.uiState = std::make_unique<synth::Parameter::UIState>();
            entry.uiState->Configure(1, 0, 0);
            // Crispy's own RegisterParameter call never sets `.defaultValue`
            // (FroggersParameters.hpp), leaving ParameterConfig's own
            // default (0.0f) -- matched here, not re-guessed.
            constexpr float kCrispyDefaultValue = 0.0f;
            entry.shadowNormalized = kCrispyDefaultValue;

            auto* juceParam = new juce::AudioParameterFloat(
                juce::ParameterID(HostParamStableIdCrispy(bankIx), versionHint++), juce::String(coreParam.Name()),
                juce::NormalisableRange<float>(0.0f, 1.0f), kCrispyDefaultValue);
            entry.juceParam = juceParam;
            addParameter(juceParam);
            hostParams_.push_back(std::move(entry));
        }
    }

    // Crunchy (position kFroggersCrunchySlot==15): ONE Parameter object,
    // the SAME pointer registered at slot 15 in every bank
    // (FroggersParameters.hpp) -- so unlike page parameters/Crispy, writing
    // it needs no bank selection at all: whichever bank the shared BankSlot
    // currently has selected, position 15 always resolves to this same
    // Parameter*.
    {
        synth::Parameter& coreParam = model.Crunchy();

        HostParamEntry entry;
        entry.kind = HostParamEntry::Kind::kCrunchy;
        entry.coreParam = &coreParam;
        entry.bankIx = 0;  // Arbitrary: this Parameter* is at position 15 in every bank's own top-level mapping.
        entry.position = synth_froggers::kFroggersCrunchySlot;
        entry.uiState = std::make_unique<synth::Parameter::UIState>();
        entry.uiState->Configure(1, 0, 0);
        // Crunchy's own RegisterParameter call never sets `.defaultValue`
        // either (FroggersParameters.hpp) -- same 0.0f default as Crispy.
        constexpr float kCrunchyDefaultValue = 0.0f;
        entry.shadowNormalized = kCrunchyDefaultValue;

        auto* juceParam = new juce::AudioParameterFloat(
            juce::ParameterID(kHostParamStableIdCrunchy, versionHint++), juce::String(coreParam.Name()),
            juce::NormalisableRange<float>(0.0f, 1.0f), kCrunchyDefaultValue);
        entry.juceParam = juceParam;
        addParameter(juceParam);
        hostParams_.push_back(std::move(entry));
    }

    // Freeze: NOT a ParameterManager parameter -- kFreeze is wired via
    // DispatchAction, so the host parameter must drive the same production
    // seam and preserve SetFreezeLatched semantics. coreParam/uiState stay
    // null; PumpHostParameterBridge()'s Freeze branch reads
    // FroggersAppCore::FreezeLatched() (already an atomic, acquire-load
    // getter -- FroggersAppCore.hpp -- safe cross-thread with no
    // PopulateUIState snapshot needed) and writes via
    // PortableSurface().DispatchAction(kFreeze), the EXACT seam the
    // transport edge-trigger and this file's own TestStartTransport()
    // already use, and the exact seam the real Freeze button itself uses
    // (FroggersUiSurface.hpp's kFreeze branch). This host-parameter exposure
    // adds no MIDI mapping of its own -- Freeze becomes automatable/
    // host-MIDI-mappable purely by being an ordinary
    // juce::AudioProcessorParameter, exactly like every other parameter
    // above. A controller row can still map Freeze itself, the same way it
    // maps any other button, through midiConnections_ below, not through
    // this bridge.
    {
        HostParamEntry entry;
        entry.kind = HostParamEntry::Kind::kFreeze;
        // FreezeLatched() defaults false (FroggersAppCore.hpp) -- matched
        // here, not re-guessed.
        entry.shadowNormalized = 0.0f;

        auto* juceParam = new juce::AudioParameterBool(
            juce::ParameterID(kHostParamStableIdFreeze, versionHint++), "Freeze", /*defaultValue=*/false);
        entry.juceParam = juceParam;
        addParameter(juceParam);
        hostParams_.push_back(std::move(entry));
    }

    // Swing: driven through DispatchAction and read back from
    // FroggersAppCore::SwingPercent(), for the reasons Freeze is above.
    {
        HostParamEntry entry;
        entry.kind = HostParamEntry::Kind::kSwing;
        entry.shadowNormalized = 0.0f;

        auto* juceParam = new juce::AudioParameterFloat(
            juce::ParameterID(kHostParamStableIdSwing, versionHint++), "Swing",
            juce::NormalisableRange<float>(synth_froggers::kFroggersSwingMin, synth_froggers::kFroggersSwingMax,
                                           synth_froggers::kFroggersSwingPerDetent),
            synth_froggers::kFroggersSwingMin);
        entry.juceParam = juceParam;
        addParameter(juceParam);
        hostParams_.push_back(std::move(entry));
    }

    // LooP's knobs write through the LooP bank's own top-level mapping, like
    // a page parameter through its bank.
    for (std::size_t slot = 0; slot < synth_froggers::kFroggersSlotsPerBank; ++slot) {
        synth::Parameter& coreParam = model.LoopParameterAtSlot(slot);

        HostParamEntry entry;
        entry.kind = HostParamEntry::Kind::kPageParam;
        entry.coreParam = &coreParam;
        entry.bankIx = synth_froggers::kFroggersLoopPageIndex;
        entry.position = slot;
        entry.uiState = std::make_unique<synth::Parameter::UIState>();
        entry.uiState->Configure(1, 0, 0);
        const float defaultValue = synth_froggers::dsp::kLoopRowDefaults[slot / synth_froggers::dsp::kLoopColumns];
        entry.shadowNormalized = defaultValue;

        auto* juceParam = new juce::AudioParameterFloat(
            juce::ParameterID(HostParamStableIdLoop(slot), versionHint++), juce::String(coreParam.Name()),
            juce::NormalisableRange<float>(0.0f, 1.0f), defaultValue);
        entry.juceParam = juceParam;
        addParameter(juceParam);
        hostParams_.push_back(std::move(entry));
    }

    // Seed every entry's rawKnobValue with the value it was just registered
    // at (entry.shadowNormalized, set per-branch above), so the FIRST
    // PumpHostParameterBridge() pump -- which can land before ProcessBlock()
    // has ever run entry.coreParam->PopulateUIState(*entry.uiState) (see that
    // publish loop's own comment) -- reads the real starting value instead of
    // UIState's zero-initialisation. Freeze and Swing have no uiState (this
    // loop's own null check skips them); their branches read FroggersAppCore
    // directly and need no seed.
    for (HostParamEntry& entry : hostParams_) {
        if (entry.uiState != nullptr) {
            entry.uiState->rawKnobValue.store(entry.shadowNormalized, std::memory_order_relaxed);
        }
    }
}

// PumpHostParameterBridge() -- message-thread-only (called from
// timerCallback(), never processBlock() -- see this file's header comment
// on the audio-thread/message-thread split). One pass over hostParams_ per
// pump, both directions, per entry:
//
//   host -> core: if the host has moved this parameter since the shadow
//   last agreed with it (`juceParam->getValue() != entry.shadowNormalized`
//   beyond a small float epsilon), push exactly the write a real host
//   automation event or MIDI-mapped-by-the-DAW controller move would
//   produce -- MessageIn::ParamSetAbsoluteOnBank at this entry's
//   (bankIx, slotIx=0, position). This resolves directly against bankIx's
//   own top-level parameter mapping (synth::Bank::HandleSetAbsoluteOnTopLevel,
//   via ParameterManager::HandleSetAbsoluteOnBank) -- it never touches the
//   shared BankSlot's selection, and never depends on which bank is
//   currently selected or how deep that bank is drilled into a modulation
//   view. A host write therefore always lands on the entry's own
//   parameter, whether or not that entry's bank happens to be the one an
//   operator is currently looking at, and never moves the visible bank or
//   disturbs an open drilldown.
//
//   This is pushed onto engine_.UiBus() (the message bus), the same route
//   every FroggersCommand and MessageIn::SetTempoBpmNormalized push takes,
//   applied on the audio thread in the block that pops it -- immediately,
//   not one block late.
//
//   Crunchy's bankIx is arbitrary (HostParamEntry::bankIx's own comment):
//   the same Parameter object is registered at position 15 in every bank's
//   top-level mapping, so any bankIx resolves it correctly.
//
//   core -> host: reached only when the host did NOT just write this
//   parameter THIS pump (host writes always win a same-pump race, and
//   `continue` past the core-check below, in the per-entry branches above,
//   deliberately skip it -- the message this pump just pushed has not been
//   applied to the core yet, so reading uiState/FreezeLatched() THIS pump
//   would still see the OLD value and could otherwise echo it straight
//   back over the host's fresh write). If the core's published value
//   (entry.uiState->rawKnobValue, or FreezeLatched() for kFreeze) differs
//   from the shadow, this is a genuine core-side change (randomize, a scene
//   change, an incoming controller move) -- setValueNotifyingHost() relays
//   it and the shadow is updated to match. rawKnobValue is
//   ClampToRange(ComputeRawCenter(scene), range) (ParameterModulation.hpp's
//   Parameter::PopulateUIState()) -- the same scene-blend HandleSetAbsolute
//   (the host -> core branch above) writes into directly, with no one-pole
//   slew stage between them. A host write's own round trip therefore lands
//   on exactly the value the shadow was just set to: this branch never
//   re-reports a write this bridge itself just made.
//
//   Feedback-guard: the single shadowNormalized per entry is what makes
//   this safe from an endless notify loop. The moment this method itself
//   calls setValueNotifyingHost(coreValue), it also sets
//   shadowNormalized = coreValue -- so on the VERY NEXT pump,
//   juceParam->getValue() (unchanged since nothing else wrote it) still
//   equals shadowNormalized, the host-check finds no diff, and only the
//   core-check runs; that check only fires again once the core's ACTUAL
//   published value has moved again. Because rawKnobValue carries no slew
//   of its own (the paragraph above), a host write settles in exactly one
//   step: the pump that pushes the write also sets the shadow to that same
//   value, so the very next pump's core-check already finds coreValue ==
//   shadowNormalized, with no further notify at all. A genuine core-side
//   change still notifies -- once, for the step HandleIncDec/
//   HandleSetAbsolute made to sceneCenters_ -- and then goes flat the same
//   way, since nothing keeps moving it. FroggersVstHostTests.cpp's
//   host_write_produces_a_bounded_number_of_notifications_not_an_endless_loop
//   proves this: a host write settles with zero further notifications, and
//   a positive control (a genuine core-side change DOES still notify, then
//   also goes flat) proves the guard discriminates rather than just
//   suppressing everything.
void FroggersPluginProcessor::PumpHostParameterBridge() {
    constexpr float kEpsilon = 1.0e-5f;

    for (HostParamEntry& entry : hostParams_) {
        if (entry.kind == HostParamEntry::Kind::kFreeze) {
            // Not only the host writes entry.juceParam between one pass of
            // this loop and the next: PumpStatePersistence() also writes it
            // directly, to feed a DAW session restore through this exact
            // comparison instead of dispatching a second time on its own --
            // see that method's own comment.
            const bool hostTarget = entry.juceParam->getValue() >= 0.5f;
            const bool shadowBool = entry.shadowNormalized >= 0.5f;
            if (hostTarget != shadowBool) {
                // host -> core: DispatchAction(kFreeze) TOGGLES
                // (FroggersUiSurface.hpp's own kFreeze branch: `engaging =
                // !app_->FreezeLatched(); engaging ?
                // LatchThenTransport(true, ...) : (freezeEngagedWhileTransportRunning_
                // ? StartTransport() : app_->SetFreezeLatched(false))`) --
                // converted here into "set to this absolute target" by only
                // dispatching when the toggle would actually move the latch
                // to match what the host asked for.
                if (hostTarget != engine_.Application().FreezeLatched()) {
                    engine_.Application().PortableSurface().DispatchAction(
                        synth::ui::Action::Named(synth_froggers::FroggersActions::kFreeze));
                }
                entry.shadowNormalized = hostTarget ? 1.0f : 0.0f;
                continue;
            }

            const bool coreValue = engine_.Application().FreezeLatched();
            if (coreValue != shadowBool) {
                entry.juceParam->setValueNotifyingHost(coreValue ? 1.0f : 0.0f);
                entry.shadowNormalized = coreValue ? 1.0f : 0.0f;
            }
            continue;
        }

        if (entry.kind == HostParamEntry::Kind::kSwing) {
            // Swing holds whole percentages, so the two sides are compared
            // in those.
            const auto percent = [&entry](float normalized) {
                return std::round(entry.juceParam->convertFrom0to1(normalized));
            };
            const float shadowPercent = percent(entry.shadowNormalized);
            const float hostPercent = percent(entry.juceParam->getValue());
            const float corePercent = engine_.Application().SwingPercent();
            if (hostPercent != shadowPercent) {
                engine_.Application().PortableSurface().DispatchAction(synth::ui::Action::WithValue(
                    synth_froggers::FroggersActions::kSwing, std::to_string(hostPercent)));
                entry.shadowNormalized = entry.juceParam->convertTo0to1(hostPercent);
            } else if (corePercent != shadowPercent) {
                entry.shadowNormalized = entry.juceParam->convertTo0to1(corePercent);
                entry.juceParam->setValueNotifyingHost(entry.shadowNormalized);
            }
            continue;
        }

        const float hostValue = entry.juceParam->getValue();
        if (std::fabs(hostValue - entry.shadowNormalized) > kEpsilon) {
            // host -> core: resolves directly against entry.bankIx's own
            // top-level mapping (see this method's own header comment) --
            // never touches the shared BankSlot's selection.
            engine_.UiBus().Push(synth::MessageIn::ParamSetAbsoluteOnBank(
                NowMicros(), entry.bankIx, /*slotIx=*/0, entry.position, hostValue));
            entry.shadowNormalized = hostValue;
            continue;
        }

        // core -> host (only reached when the host did not just write this
        // parameter this same pump -- see this method's own header
        // comment).
        const float coreValue = entry.uiState->rawKnobValue.load(std::memory_order_relaxed);
        if (std::fabs(coreValue - entry.shadowNormalized) > kEpsilon) {
            entry.juceParam->setValueNotifyingHost(coreValue);
            entry.shadowNormalized = coreValue;
        }
    }
}

// AttachSessionExtras() -- the one place every "sessionExtras" sibling
// object is built: the constructor's own synchronous seed and the
// host-snapshot consumer it installs on engine_.Patches() (both above) call
// this rather than each building the object by hand, so the two can never
// carry different keys. Every value is read fresh at attach time from the
// same live state its steady-state write always read (FreezeLatched(),
// FroggersVisiblePageIndex(), inputSelection_, CurrentPatchRelativePath()),
// never threaded through a request/response round trip -- the cache's
// staleness bound comes from how often a caller attaches a fresh one (see
// the callers' own comments), not from this method. controllerRows is
// always written true: every snapshot this build writes carries this
// instance's own controller setup, the mark PumpStatePersistence()'s
// restore reads to tell that apart from rows an earlier plugin version
// copied from the standalone's runtime configuration (see that method's own
// comment). currentPatch is omitted entirely when there is no current
// patch, matching Engine::CurrentPatchRelativePath()'s own nullopt.
void FroggersPluginProcessor::AttachSessionExtras(synth::JsonArena& arena, synth::JSON& root) {
    synth::JSON sessionExtras = arena.Object();
    sessionExtras.SetNew(kFreezeLatchedKey, arena.Boolean(engine_.Application().FreezeLatched()));
    sessionExtras.SetNew(kSwingPercentKey,
                         arena.Integer(static_cast<std::int64_t>(engine_.Application().SwingPercent())));
    sessionExtras.SetNew(
        kVisiblePageIndexKey,
        arena.Integer(static_cast<std::int64_t>(synth_froggers::FroggersVisiblePageIndex(engine_.Context()))));
    sessionExtras.SetNew(kInputSelectionKey, arena.Integer(inputSelection_ != 0 ? 1 : 0));
    sessionExtras.SetNew(kInputModeKey, arena.Integer(static_cast<std::int64_t>(inputSelection_)));
    sessionExtras.SetNew(kControllerRowsKey, arena.Boolean(true));
    if (const std::optional<std::string> currentPatch = engine_.CurrentPatchRelativePath();
        currentPatch.has_value()) {
        sessionExtras.SetNew(kCurrentPatchKey, arena.String(currentPatch->c_str()));
    }
    root.SetNew(kSessionExtrasKey, sessionExtras);
}

// PumpStatePersistence() -- message-thread-only (called from
// timerCallback(), same discipline as PumpHostParameterBridge() above --
// see this file's header comment on the audio-thread/message-thread
// split). Two independent halves: applying a deposited setStateInformation()
// blob, and keeping cachedStateJsonText_ fresh through a snapshot
// PatchManager (engine_.Patches()) requests and delivers.
//
// The message thread is engine_.Context().patchInputBus's only producer:
// this restore push and PatchManager's own commands (a host snapshot
// request, and the File page's Save/Save As/Load) both run there, so
// neither ever races the other for the right to push it. PatchManager is
// also the only serialize requester -- this class never pushes
// SerializeToJSON itself, so the single-outstanding-request bookkeeping a
// direct bus producer would otherwise need is PatchManager's own
// (PatchSerializationContext::arena's own doc comment): RequestHostSnapshot
// answers Busy and pushes nothing while a snapshot, a save, or a save held
// behind one, is already outstanding, so asking for one every pump this
// method runs costs nothing extra on a pump where one already is.
//
// Restore: a JUCE host may call setStateInformation() from any thread (no
// thread annotation on that declaration, juce_AudioProcessor.h -- the same
// asymmetry releaseResources() has, see this file's header comment on
// stateBlockMutex_), so it cannot safely push onto patchInputBus itself
// (the single-producer contract above). It deposits the raw bytes into
// pendingRestoreJsonText_ instead; this method claims that deposit, parses
// it, provisions storage for it (engine_.Manager().ProvisionStorageForPatchValues(),
// so a restored document whose depths need more storage than this fresh
// instance already has never applies short), and pushes it as a
// LoadFromJSON patch message -- applied by DrainPatchInputBus() inside the
// next engine_.ProcessBlock() (audio thread), exactly like every other
// host-driven core write in this class (MessageIn::ParamSetAbsolute et al.,
// PumpHostParameterBridge()). Applying the restored values directly to the
// authority this way, rather than writing this class's host-parameter
// juce::AudioProcessorParameters/shadowNormalized shadows, is what keeps
// this from fighting PumpHostParameterBridge()'s feedback guard: the
// restored values simply look like an ordinary core-side change on a later
// pump (the exact case that guard already discriminates and relays, see
// that method's own comment) rather than a second, competing write path. A
// malformed deposit (fails to parse) is dropped -- re-parsing the identical
// bytes next pump could not succeed either; an incompatible-but-parseable
// one (fails LoadPatchJSON's own schema/shape check, ValidPatchRoot in
// PatchPersistence.cpp) is still pushed and applied by ApplyPatchMessage,
// which reports InvalidJSON and leaves the authority untouched -- the same
// "invalid document is a no-op" contract LoadPatchJSON documents. A push
// that fails only because patchInputBus is momentarily full is transient,
// so the deposit is put back for the next pump to retry rather than lost.
//
// The controllerRows mark decides what gets pushed. A document whose
// sessionExtras.controllerRows is the boolean true is this plugin's own
// snapshot, carrying its own controller setup in a midiInstrument section
// (when the catalog sets patchCarriesMappings) -- pushed as parsed, so
// DrainPatchInputBus()'s own loadedInstrument staging applies it through
// Engine::EditInstrument exactly as any other carried-instrument load does.
// Anything else -- no sessionExtras object at all, or a present but
// falsy/wrong-typed value -- was written by a plugin version that read the
// standalone's own controller rows into its own snapshot rather than
// setting them up itself: ParametersOnlyRestoreDocument() builds the
// document that gets pushed instead, carrying only schema/patchName/
// parameterValues (so LoadPatchJSON never reads a midiInstrument section
// for it), and this method separately resets the live instrument to
// Engine::DefaultInstrument() through Engine::EditInstrument, synchronously,
// in the same pump -- the instance restores its sound, IN:, page and Freeze
// latch (read below from the ORIGINAL parsed root, which still carries
// them, never the parameters-only copy) and ends up with no controller
// rows, never whatever the standalone happened to have configured when that
// earlier snapshot was taken.
//
// Freeze, page, input selection and the current patch restore the same way
// regardless of the mark. Freeze writes the Freeze host parameter's own
// JUCE value directly (setValueNotifyingHost(), the same call
// PumpHostParameterBridge()'s own core->host direction uses to reflect a
// non-host-originated change) without touching that entry's
// shadowNormalized, so PumpHostParameterBridge()'s own kFreeze branch sees
// an ordinary unrelayed host write on its next pass and dispatches it for
// real -- one extra pump of latency versus dispatching here directly,
// traded for not needing a second place that decides when Freeze should
// toggle. Page dispatches through the same PortableSurface().DispatchAction()
// seam FroggersUiSurface.hpp's own page buttons use, so SelectPage()
// reconstructs drillIn_ the same way a real page press does, and is
// bounds-checked before dispatching (a saved index this build no longer has
// is dropped, not trusted blind). Input selection is bounds-checked against
// a FRESH ComputeInputOptionLabels() (the CURRENT bus, which a project
// reopened on a different host/layout may not match) before ever reaching
// ApplyInputSelection(). The current patch names itself through
// Engine::NameCurrentPatch(), which re-validates the stored path against the
// CURRENT patches root and refuses anything outside it. Every one of these
// four keys treats a missing or wrong-typed value the same as an absent
// one: a blob saved before that key existed changes nothing about it.
//
// Snapshot: cachedStateJsonText_ is refreshed by the consumer installed on
// engine_.Patches() in the constructor, called synchronously from inside
// PatchManager::ProcessResponses() (engine_.MessageThreadTick(), above, so
// always the message thread) as soon as a snapshot this method asked for
// comes back -- see AttachSessionExtras()'s own comment for what the
// consumer attaches before dumping. This method itself only asks, every
// pump, and never touches the response.
void FroggersPluginProcessor::PumpStatePersistence() {
    std::optional<std::string> restoreText;
    {
        const std::lock_guard<std::mutex> lock(stateBlockMutex_);
        restoreText = std::move(pendingRestoreJsonText_);
        pendingRestoreJsonText_.reset();
    }
    if (restoreText.has_value()) {
        constexpr std::size_t kInitialArenaCapacity = synth::PatchSerializationContext{}.initialArenaCapacity;
        auto arena = std::make_shared<synth::JsonArena>(kInitialArenaCapacity);
        synth::JSON root = arena->Loads(restoreText->c_str());
        while (root.IsNull() && arena->Failed()) {
            arena->GrowAndReset();
            root = arena->Loads(restoreText->c_str());
        }
        if (!root.IsNull()) {
            // Provisions storage for every group the restored document's
            // depths would leave short, the same call PatchManager::
            // LoadPatchVersion makes for an on-disk Load, before the
            // message exists to push -- so the restore below never finds a
            // group short of the storage its own depths need. Reaches the
            // ParameterManager through engine_.Manager(), the same
            // accessor this class already uses to build the
            // state-snapshot patch (see the snapshot half of this
            // comment), rather than through PatchManager: this class's bus
            // ownership (patchInputBus/patchOutputBus never shared with
            // PatchManager) is unchanged.
            engine_.Manager().ProvisionStorageForPatchValues(root.Get("parameterValues"));
            // See this method's own header comment on the controllerRows
            // mark: a marked document pushes as parsed; anything else pushes
            // a parameters-only copy instead.
            const synth::JSON controllerRowsJson = root.Get(kSessionExtrasKey).Get(kControllerRowsKey);
            const bool carriesOwnControllerRows =
                IsJsonBoolean(controllerRowsJson) && controllerRowsJson.BooleanValue();
            const synth::JSON documentToPush =
                carriesOwnControllerRows ? root : ParametersOnlyRestoreDocument(*arena, root);
            const bool pushed = engine_.Context().patchInputBus->Push(
                synth::PatchMessageIn::LoadFromJSON(synth::JsonDocument{.arena = arena, .root = documentToPush}));
            if (pushed) {
                // Paired with the parameter-authority restore above rather
                // than applied independently: if the push above had failed
                // instead, this would retry next pump alongside it (the
                // else branch below), so the two halves of one restore
                // never land on different pumps. Reading root below, after
                // handing a document built from it to the bus, is safe
                // unconditionally (not just while the bus happens to still
                // be unconsumed): Get()/BooleanValue() never write to the
                // arena, and nothing else ever will either -- the audio
                // thread only ever reads whichever document it was handed
                // too (LoadPatchJSON copies values out into ParameterManager,
                // it never mutates the JSON tree it was handed) -- so this
                // is two readers over already-built, henceforth-immutable
                // nodes, never a reader racing a writer. Every key below is
                // read from root (never documentToPush, which carries no
                // sessionExtras at all for an unmarked restore) -- a blob
                // saved before a key existed has no "sessionExtras" object
                // at all, Get() on a missing key returns a null JSON, and
                // the strict type checks below reject it the same as a
                // present-but-wrong-typed one, leaving that piece of state
                // exactly as it was.
                const synth::JSON freezeLatchedJson = root.Get(kSessionExtrasKey).Get(kFreezeLatchedKey);
                if (IsJsonBoolean(freezeLatchedJson)) {
                    const bool targetFreezeLatched = freezeLatchedJson.BooleanValue();
                    for (HostParamEntry& entry : hostParams_) {
                        if (entry.kind == HostParamEntry::Kind::kFreeze) {
                            entry.juceParam->setValueNotifyingHost(targetFreezeLatched ? 1.0f : 0.0f);
                            break;
                        }
                    }
                }
                // Swing restores the way Freeze does, through its own host
                // parameter. The surface clamps whatever the blob names.
                const synth::JSON swingPercentJson = root.Get(kSessionExtrasKey).Get(kSwingPercentKey);
                if (IsJsonInteger(swingPercentJson)) {
                    for (HostParamEntry& entry : hostParams_) {
                        if (entry.kind == HostParamEntry::Kind::kSwing) {
                            entry.juceParam->setValueNotifyingHost(
                                entry.juceParam->convertTo0to1(static_cast<float>(swingPercentJson.IntegerValue())));
                            break;
                        }
                    }
                }
                // Same missing-or-wrong-typed-is-a-no-op treatment as the
                // Freeze latch above -- a blob saved before this key existed
                // (or with sessionExtras but no page key) leaves the visible
                // page exactly where FroggersParameterModel::Init() already
                // put it (page 0). Unlike the Freeze latch, this does NOT
                // write a host parameter's JUCE value directly: the visible
                // page is not a host-automatable parameter, and this
                // dispatches through the exact seam FroggersUiSurface.hpp's
                // own page buttons use -- PortableSurface().DispatchAction()
                // with a page-select action carrying the target page as its
                // value, the same call timerCallback()'s Play/Stop
                // restore already makes. That reaches
                // FroggersAppCore::ApplyAppCommand on the audio thread (via
                // MessageIn::AppCommand), the sole authority that also
                // reconstructs drillIn_ for the restored page through
                // SelectPage() -- writing activePageIx_/drillIn_ directly
                // here would bypass that reconstruction. A saved index a
                // host project can name that this build no longer has
                // (kFroggersPageCount shrank, or the blob is corrupt/hostile)
                // is bounds-checked HERE, before ever dispatching, rather
                // than trusted blind: ApplyAppCommand's own bankIx bound
                // (FroggersAppCore.hpp) only guards a std::size_t already
                // truncated from the float this action's value round-trips
                // through, which a negative int64_t here could already have
                // aliased into a large positive value before ever reaching
                // that check.
                const synth::JSON visiblePageIndexJson = root.Get(kSessionExtrasKey).Get(kVisiblePageIndexKey);
                if (IsJsonInteger(visiblePageIndexJson)) {
                    const std::int64_t requestedPageIx = visiblePageIndexJson.IntegerValue();
                    if (requestedPageIx >= 0 &&
                        static_cast<std::uint64_t>(requestedPageIx) < synth_froggers::kFroggersPageCount) {
                        engine_.Application().PortableSurface().DispatchAction(synth::ui::Action::WithValue(
                            synth_froggers::FroggersActions::kPageSelect,
                            std::to_string(requestedPageIx)));
                    }
                }
                // Same missing-or-wrong-typed-is-a-no-op treatment as the two
                // keys above -- a blob saved before this key existed (or
                // with sessionExtras but no input-selection key) leaves
                // inputSelection_ exactly where it already is (0, "None" --
                // its NSDMI, unchanged by construction unless the operator
                // or a valid restore sets it), which is exactly the "opt-in
                // audio defaults off" contract requires. Bounds-checked HERE, against a FRESH
                // ComputeInputOptionLabels() (the CURRENT bus, which a
                // project reopened on a different host/layout may not
                // match), before ever reaching ApplyInputSelection() --
                // same discipline as the visible-page-index check just
                // above, and the same reason: a value this document names
                // is a claim from a document, never a fact about the
                // currently running host, and a claim that does not fit is
                // dropped rather than trusted.
                const synth::JSON inputModeJson = root.Get(kSessionExtrasKey).Get(kInputModeKey);
                const synth::JSON inputSelectionJson = root.Get(kSessionExtrasKey).Get(kInputSelectionKey);
                if (IsJsonInteger(inputModeJson)) {
                    const std::int64_t requestedMode = inputModeJson.IntegerValue();
                    if (requestedMode >= 0 && requestedMode <= 2) {
                        ApplyInputSelection(static_cast<int>(requestedMode));
                    }
                } else if (IsJsonInteger(inputSelectionJson)) {
                    // State saved before inputMode existed: any channel, Sum
                    // or On restores as Mod, the behaviour it had then.
                    const std::int64_t requestedInputSelection = inputSelectionJson.IntegerValue();
                    if (requestedInputSelection >= 0) {
                        ApplyInputSelection(requestedInputSelection > 0 ? 1 : 0);
                    }
                }
                // The current patch names itself the same way regardless of
                // the controllerRows mark -- see this method's own header
                // comment. Engine::NameCurrentPatch() re-resolves and
                // re-validates the stored path itself; a missing, non-string,
                // or refused value leaves no current patch.
                const synth::JSON currentPatchJson = root.Get(kSessionExtrasKey).Get(kCurrentPatchKey);
                engine_.NameCurrentPatch(IsJsonString(currentPatchJson)
                                             ? std::optional<std::filesystem::path>(currentPatchJson.StringValue())
                                             : std::nullopt);
                // An unmarked restore's document carried none of this
                // instance's own controller setup (see this method's own
                // header comment) -- reset the live instrument to the
                // default here, synchronously, in the same pump that pushed
                // the parameters-only document above.
                if (!carriesOwnControllerRows) {
                    engine_.EditInstrument(
                        [this](synth::MidiInstrumentConfig& live) { live = engine_.DefaultInstrument(); });
                }
            } else {
                const std::lock_guard<std::mutex> lock(stateBlockMutex_);
                pendingRestoreJsonText_ = std::move(*restoreText);
            }
        }
    }

    // See this method's own header comment: PatchManager owns the
    // single-outstanding-request gate, so asking every pump costs nothing
    // extra on a pump where a snapshot, a save, or a held save already is.
    // The response (when one has come back) reaches AttachSessionExtras()
    // through the consumer this class installed on engine_.Patches() in the
    // constructor, before this call ever runs.
    engine_.Patches().RequestHostSnapshot(kSessionStatePatchName);
}

}  // namespace frogg3rs_vst

// JUCE plugin-client entry point (juce_audio_plugin_client, every format
// wrapper calls createPluginFilterOfType() -> this): production processor
// only, never the test constructor overload.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new frogg3rs_vst::FroggersPluginProcessor();
}
