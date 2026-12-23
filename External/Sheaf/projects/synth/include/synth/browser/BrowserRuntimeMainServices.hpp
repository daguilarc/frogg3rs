#pragma once

#include "synth/ControllersPageBinding.hpp"
#include "synth/ControllersPageUI.hpp"
#include "synth/Engine.hpp"
#include "synth/RuntimeFileService.hpp"
#include "synth/RuntimePages.hpp"
#include "synth/browser/BrowserAudioDevices.hpp"
#include "synth/browser/BrowserMidiBridge.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace synth_browser {

template <synth::SynthApplication App>
class BrowserRuntimeMainServices final
{
public:
    using EngineType = synth::Engine<App>;
    using MidiBridge = BrowserMidiBridge<EngineType>;

    BrowserRuntimeMainServices(EngineType& engine,
                               MidiBridge& midiBridge,
                               std::vector<BrowserAudioDevice>& audioDevices,
                               std::function<float()> deadlineSampleProvider = {},
                               std::function<BrowserAudioInputState()> audioInputStateProvider = {})
        : engine_(engine)
        , midiBridge_(midiBridge)
        , audioDevices_(audioDevices)
        , controllersBinding_(engine_)
        , fileService_(synth::runtime_ui::MakeEngineFileCallbacks(engine_))
        , deadlineSampleProvider_(std::move(deadlineSampleProvider))
        , audioInputStateProvider_(std::move(audioInputStateProvider))
    {
    }

    BrowserRuntimeMainServices(const BrowserRuntimeMainServices&) = delete;
    BrowserRuntimeMainServices& operator=(const BrowserRuntimeMainServices&) = delete;
    BrowserRuntimeMainServices(BrowserRuntimeMainServices&&) = delete;
    BrowserRuntimeMainServices& operator=(BrowserRuntimeMainServices&&) = delete;

    synth::runtime_ui::ControllersPageCallbacks MakeControllersCallbacks(
        std::function<void()> onBack)
    {
        return controllersBinding_.MakeCallbacks(
            std::move(onBack),
            [this] { return midiBridge_.ConnectionState(); },
            [this] {
                return engine_.SaveRuntimeConfiguration() ==
                       synth::RuntimeConfigFileStatus::Ok;
            });
    }

    void RecordAudioNegotiation(double sampleRate, std::size_t blockSize)
    {
        negotiatedSampleRate_ = sampleRate;
        negotiatedBlockSize_ = static_cast<int>(blockSize);
    }

    void RefreshAudio(synth::runtime_ui::AudioPageSnapshot& snapshot)
    {
        const BrowserAudioInputState input = AudioInputState();
        snapshot = BuildBrowserAudioSnapshot(engine_.AudioDeviceSnapshot(), input, audioDevices_);
        if (negotiatedSampleRate_.has_value() && negotiatedBlockSize_.has_value())
        {
            // An output's option id is its name, so the selection names the
            // device in use.
            snapshot.deviceLineText = synth::runtime_ui::Layout::BuildNegotiatedDeviceLine(
                snapshot.selectedOutputId == synth::runtime_ui::kSystemDefaultOptionId
                    ? std::string(synth::runtime_ui::kSystemDefaultOptionLabel)
                    : snapshot.selectedOutputId,
                *negotiatedSampleRate_,
                *negotiatedBlockSize_);
        }
        else
        {
            snapshot.deviceLineText = "No audio device";
        }
        // A live capture diagnostic outranks the last selection acknowledgement:
        // the acknowledgement is what the user just did, the diagnostic is what
        // the host can currently deliver. Neither displaces the requested/active
        // counts -- both compose after them.
        std::string detail = BrowserAudioInputDetail(input);
        const std::string outputName = engine_.AudioDeviceSnapshot().outputDeviceName;
        const bool outputMissing = !outputRoutingUnsupported_ && BrowserOutputMissing(audioDevices_, outputName);
        // An output that has since gone is only named as missing.
        const bool acknowledgesMissingOutput =
            outputMissing && audioStatus_ == synth::runtime_ui::Layout::AudioChoiceDetail(
                                                 synth::runtime_ui::Layout::AudioDeviceRole::Output, outputName);
        if (detail.empty() && audioStatus_.has_value() && !acknowledgesMissingOutput)
        {
            detail = *audioStatus_;
        }
        // An unroutable output control and a missing chosen output are standing
        // facts, not one-shot acknowledgements, so each appends to whatever
        // detail is already showing rather than competing with it for the one
        // slot.
        const auto append = [&detail](const std::string& fact) {
            detail = detail.empty() ? fact : detail + ", " + fact;
        };
        if (outputRoutingUnsupported_)
        {
            append(kOutputRoutingUnsupportedText);
        }
        else if (outputMissing)
        {
            append(synth::runtime_ui::Layout::AudioDeviceMissingDetail(
                synth::runtime_ui::Layout::AudioDeviceRole::Output, outputName));
        }
        snapshot.statusLineText = synth::runtime_ui::Layout::BuildAudioStatusLine(
            input.requestedChannels, input.activeChannels, input.mixesToMono, detail);
    }

    void DispatchAudio(const synth::ui::Action& action)
    {
        // Reacquiring is the launcher realm's work: it needs DOM/media APIs
        // this side never touches, and it must not be initiated by anything
        // but the user. Retry re-requests whatever is currently
        // selected, so it arms from the persisted input name rather than an
        // action value. There is no output equivalent of retry: an output
        // selection arms immediately below, and System Default is always
        // reachable without a stream to lose.
        if (action.name == synth::runtime_ui::Actions::kAudioInputRetry)
        {
            ArmPendingAudioRequest(BrowserAudioDeviceKind::Input,
                                   engine_.AudioDeviceSnapshot().inputDeviceName);
            return;
        }

        // Retry re-requests the current selection, so on a page holding no
        // permission -- where no input can be named, so the list offers only
        // No Input -- it arms the release sentinel and prompts for
        // nothing. This action is the way out of that state: it names no
        // device, so it does not go through ArmPendingAudioRequest's
        // name-to-index resolution at all.
        if (action.name == synth::runtime_ui::Actions::kAudioInputPermission)
        {
            pendingAudioRequestControl_ = BrowserAudioDeviceKind::Input;
            pendingAudioRequestIndex_ = kRequestPermissionAudioRequest;
            return;
        }

        // JS reports a rejected setSinkId here rather than leaving the failed
        // device selected with nothing routed to it: the selection reverts to
        // System Default, the one output that is always actually reachable.
        // This is a display correction only -- the route was never claimed
        // (JS's own setSinkId call is what would route it), so nothing here
        // arms a new pending request. A report naming a device the operator
        // has since replaced with a newer selection is stale and dropped,
        // since outputDeviceName no longer matches it.
        if (action.name == synth::runtime_ui::Actions::kAudioOutputRouteFailed)
        {
            synth::AudioDeviceState state = engine_.AudioDeviceSnapshot();
            if (state.outputDeviceName == action.value)
            {
                state.outputDeviceName.clear();
                engine_.SetAudioDeviceFromHost(state);
                audioStatus_ = synth::runtime_ui::Layout::AudioChoiceDetail(
                    synth::runtime_ui::Layout::AudioDeviceRole::Output, state.outputDeviceName);
            }
            return;
        }

        // JS reports this once it discovers the browser exposes no way to
        // route to a specific output device at all; RefreshAudio folds it
        // into the status line so the reason reaches the operator instead of
        // the output combo just quietly offering nothing but System Default.
        if (action.name == synth::runtime_ui::Actions::kAudioOutputRoutingUnsupported)
        {
            outputRoutingUnsupported_ = true;
            return;
        }

        // The "Engine rate" selector. Only the choice is recorded here (and
        // saved, so a reload keeps it); the Runtime owning the audio worklet
        // sees the changed state straight after this dispatch and re-prepares
        // the engine off the audio thread (BrowserRuntime.hpp,
        // ReprepareForEngineRateChoice).
        if (action.name == synth::runtime_ui::Actions::kAudioEngineRateSelect)
        {
            synth::AudioDeviceState state = engine_.AudioDeviceSnapshot();
            const bool reduced = action.value == synth::runtime_ui::kEngineRateReducedOptionId;
            if (state.engineRateReduced != reduced)
            {
                state.engineRateReduced = reduced;
                engine_.SetAudioDeviceFromHost(state);
                engine_.SaveRuntimeConfiguration();
            }
            return;
        }

        const bool selectsOutput = action.name == synth::runtime_ui::Actions::kAudioOutputSelect;
        if (!selectsOutput && action.name != synth::runtime_ui::Actions::kAudioInputSelect)
        {
            return;
        }
        synth::AudioDeviceState state = engine_.AudioDeviceSnapshot();
        if (selectsOutput)
        {
            state.outputDeviceName = BrowserOutputDeviceName(action.value, audioDevices_);
            // Selecting an output device arms the same pending request an
            // input selection does, generalized by control: "route what was
            // just selected" is one mechanism with different arguments (only
            // JS can call setSinkId, so the actual routing happens there).
            ArmPendingAudioRequest(BrowserAudioDeviceKind::Output, state.outputDeviceName);
            audioStatus_ = synth::runtime_ui::Layout::AudioChoiceDetail(
                synth::runtime_ui::Layout::AudioDeviceRole::Output, state.outputDeviceName);
            // The player's choice replaces the saved one still to be routed.
            outputNeedsRouting_ = false;
            outputWasListed_ = BrowserOutputListed(audioDevices_, state.outputDeviceName);
        }
        else
        {
            state.inputDeviceName = BrowserInputDeviceName(action.value, audioDevices_);
            inputNeedsOpening_ = false;
            // Selecting arms the same pending request retry does: "acquire
            // what was just selected" and "reacquire what is selected" are one
            // operation with different arguments (only JS can call
            // getUserMedia, so the actual acquisition/release happens there).
            ArmPendingAudioRequest(BrowserAudioDeviceKind::Input, state.inputDeviceName);
            audioStatus_ = synth::runtime_ui::Layout::AudioChoiceDetail(
                synth::runtime_ui::Layout::AudioDeviceRole::Input, state.inputDeviceName);
        }
        engine_.SetAudioDeviceFromHost(state);
    }

    // Call after each device list the page submits. The saved output is routed
    // the first time it is listed by name, which is at launch when the browser
    // already names its devices, and again whenever it comes back after being
    // unplugged. The saved input is opened here only when the player has just
    // said what input is for and the browser had not named its devices yet.
    void NoteAudioDeviceListChanged()
    {
        const std::string savedInput = engine_.AudioDeviceSnapshot().inputDeviceName;
        if (inputNeedsOpening_ && BrowserInputListed(audioDevices_, savedInput))
        {
            inputNeedsOpening_ = false;
            ArmPendingAudioRequest(BrowserAudioDeviceKind::Input, savedInput);
        }
        const std::string saved = engine_.AudioDeviceSnapshot().outputDeviceName;
        const bool listed = !saved.empty() && BrowserOutputListed(audioDevices_, saved);
        outputNeedsRouting_ = listed && (outputNeedsRouting_ || !outputWasListed_);
        outputWasListed_ = listed;
    }

    // The app started or ceased to want input. Starting opens the device chosen
    // last, first asking for access if the browser will not name its inputs;
    // ceasing closes it and keeps the choice.
    void NoteInputWanted(bool wanted)
    {
        inputNeedsOpening_ = false;
        if (!wanted)
        {
            audioStatus_.reset();
            ArmPendingAudioRequest(BrowserAudioDeviceKind::Input, {});
            return;
        }
        const std::string saved = engine_.AudioDeviceSnapshot().inputDeviceName;
        if (BrowserInputListed(audioDevices_, saved))
        {
            ArmPendingAudioRequest(BrowserAudioDeviceKind::Input, saved);
        }
        else if (BrowserInputsUnnamed(audioDevices_))
        {
            inputNeedsOpening_ = !saved.empty();
            pendingAudioRequestControl_ = BrowserAudioDeviceKind::Input;
            pendingAudioRequestIndex_ = kRequestPermissionAudioRequest;
        }
    }

    // Reports the pending index together with which control (input or
    // output) it was armed for -- see BrowserAudioDevices.hpp for the
    // sentinel values this index may hold. A saved output still to be routed
    // is reported only when the player has asked for nothing.
    std::int32_t ConsumePendingAudioRequest(BrowserAudioDeviceKind& outControl)
    {
        if (pendingAudioRequestIndex_ == kNoPendingAudioRequest && outputNeedsRouting_)
        {
            outputNeedsRouting_ = false;
            ArmPendingAudioRequest(BrowserAudioDeviceKind::Output, engine_.AudioDeviceSnapshot().outputDeviceName);
        }
        outControl = pendingAudioRequestControl_;
        const std::int32_t pending = pendingAudioRequestIndex_;
        pendingAudioRequestIndex_ = kNoPendingAudioRequest;
        return pending;
    }

    void RefreshFile(synth::runtime_ui::FilePageSnapshot& snapshot)
    {
        fileService_.Refresh(snapshot);
    }

    void DispatchFile(const synth::ui::Action& action)
    {
        fileService_.Dispatch(action);
    }

    // Recompute the cached classification as soon as the host learns the device
    // list changed, instead of waiting for the next frame build. Submit
    // rechecks its candidate through the enumerateDevices callback, so a
    // controller unplugged between two frames must already be gone from the
    // cache by the time that recheck runs. An unchanged list is a no-op, and
    // this neither enumerates devices nor reconciles endpoints.
    void NoteMidiDeviceListChanged()
    {
        const std::uint64_t deviceListRevision = midiBridge_.DeviceListRevision();
        if (controllersBinding_.HasDeviceList() && deviceListRevision == cachedDeviceListRevision_)
        {
            return;
        }
        controllersBinding_.UpdateDeviceList(midiBridge_.LatestDeviceList());
        cachedDeviceListRevision_ = deviceListRevision;
    }

    void RefreshControllers(synth::runtime_ui::ControllersPageSurface& surface)
    {
        NoteMidiDeviceListChanged();
        controllersBinding_.Refresh(surface);
    }

    synth::SyncConfig SnapshotSyncConfiguration()
    {
        return engine_.SyncConfigurationSnapshot();
    }

    void RefreshSyncStatus(synth::runtime_ui::SyncPageStatus& status)
    {
        status = synth::runtime_ui::BuildSyncPageStatus(
            engine_.ClockDiagnosticsSnapshot(), engine_.InstrumentSnapshot());
    }

    bool CommitSyncConfiguration(const synth::SyncConfig& config)
    {
        return engine_.RequestSyncConfiguration(config);
    }

    float DeadlineSamplePercent() const
    {
        return deadlineSampleProvider_ ? deadlineSampleProvider_() : 0.0f;
    }

    void SaveRuntimeConfiguration()
    {
        engine_.SaveRuntimeConfiguration();
    }

private:
    BrowserAudioInputState AudioInputState() const
    {
        return audioInputStateProvider_ ? audioInputStateProvider_() : BrowserAudioInputState{};
    }

    // Resolves the wanted device name (empty means No Input / System Default)
    // against the most recently submitted list, filtered to the armed
    // control's kind, and arms the single pending request with its index, or
    // with kReleaseAudioRequest if the name is empty or no longer present in
    // that list -- an absent device falls back to release rather than
    // claiming a device this host cannot currently name. One slot is shared
    // by every control; arming one control's request implicitly supersedes
    // whatever the other control last armed and never consumed.
    void ArmPendingAudioRequest(BrowserAudioDeviceKind control, const std::string& deviceName)
    {
        pendingAudioRequestControl_ = control;
        if (!deviceName.empty())
        {
            for (std::size_t ix = 0; ix < audioDevices_.size(); ++ix)
            {
                if (audioDevices_[ix].kind == control && audioDevices_[ix].label == deviceName)
                {
                    pendingAudioRequestIndex_ = static_cast<std::int32_t>(ix);
                    return;
                }
            }
        }
        pendingAudioRequestIndex_ = kReleaseAudioRequest;
    }

    EngineType& engine_;
    MidiBridge& midiBridge_;
    // The devices JS most recently submitted, owned by the enclosing Runtime
    // beside its midiBridge_ (BrowserRuntime.hpp); referenced here the same
    // way midiBridge_ is.
    std::vector<BrowserAudioDevice>& audioDevices_;
    synth::runtime_ui::ControllersPageBinding<EngineType> controllersBinding_;
    synth::runtime_ui::RuntimeFileService fileService_;
    std::function<float()> deadlineSampleProvider_;
    std::function<BrowserAudioInputState()> audioInputStateProvider_;
    std::optional<double> negotiatedSampleRate_;
    std::optional<int> negotiatedBlockSize_;
    std::optional<std::string> audioStatus_;
    // Latches true once JS reports this browser has no way to route to a
    // specific output device at all (kAudioOutputRoutingUnsupported); never
    // reset, since the capability a page-lifetime AudioContext exposes does
    // not change back within that lifetime.
    bool outputRoutingUnsupported_ = false;
    // One pending request slot shared by input retry, input selection, and
    // output selection: BrowserAudioDevices.hpp's kNoPendingAudioRequest /
    // kReleaseAudioRequest, or a nonnegative index into audioDevices_, plus
    // which control that index was armed for. Meaningless when the index is
    // kNoPendingAudioRequest.
    std::int32_t pendingAudioRequestIndex_ = kNoPendingAudioRequest;
    BrowserAudioDeviceKind pendingAudioRequestControl_ = BrowserAudioDeviceKind::Input;
    // See NoteAudioDeviceListChanged.
    bool outputWasListed_ = false;
    bool outputNeedsRouting_ = false;
    // See NoteInputWanted.
    bool inputNeedsOpening_ = false;
    std::uint64_t cachedDeviceListRevision_ = 0;
};

}  // namespace synth_browser
