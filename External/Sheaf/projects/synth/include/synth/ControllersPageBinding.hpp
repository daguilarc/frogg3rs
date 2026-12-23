#pragma once

// The Controllers page's engine-derived callbacks, discovery cache and check
// for changed controller rows, shared by JuceRuntimeMainServices, BrowserRuntimeMainServices and a
// plugin host. EngineType is a template parameter, never Engine<App> spelled
// out, so this header stays free of the concrete engine's own dependencies.

#include "synth/ControllerWizard.hpp"
#include "synth/ControllerWizardDiscoveryCache.hpp"
#include "synth/ControllersPageUI.hpp"
#include "synth/MidiConfigViewModel.hpp"
#include "synth/MidiReconcile.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace synth::runtime_ui {

template <typename EngineType>
class ControllersPageBinding final
{
public:
    explicit ControllersPageBinding(EngineType& engine) : engine_(engine) {}

    ControllersPageBinding(const ControllersPageBinding&) = delete;
    ControllersPageBinding& operator=(const ControllersPageBinding&) = delete;

    // Fills every field of ControllersPageCallbacks the engine can answer on
    // its own; the three the engine cannot (leaving the page, the host's own
    // connection state, and whether the host's runtime configuration write
    // succeeded) are the caller's.
    ControllersPageCallbacks MakeCallbacks(std::function<void()> onBack,
                                           std::function<MidiConnectionState()> connectionState,
                                           std::function<bool()> saveRuntimeConfiguration)
    {
        ControllersPageCallbacks callbacks;
        callbacks.instrumentSnapshot = [this] { return engine_.InstrumentSnapshot(); };
        callbacks.connectionState = std::move(connectionState);
        callbacks.enumerateDevices = [this] { return discoveryCache_.DeviceList(); };
        callbacks.commitInstrument = [this](MidiInstrumentConfig instrument) {
            engine_.EditInstrument([&instrument](MidiInstrumentConfig& current) {
                current = std::move(instrument);
            });
            return true;
        };
        callbacks.saveRuntimeConfiguration = std::move(saveRuntimeConfiguration);
        callbacks.setStatus = [](std::string) {};
        callbacks.onBack = std::move(onBack);
        callbacks.messageCatalog = MakeUISystemMessageChoices(engine_.MidiCatalog());
        callbacks.analogActionCatalog = MakeAnalogAppActionChoices(engine_.MidiCatalog());
        callbacks.layouts = MakeControllerWizardRegistry(engine_.MidiCatalog());
        callbacks.gestureCount = engine_.Manager().GestureCount();
        discoveryCache_.SetRegistry(callbacks.layouts);
        return callbacks;
    }

    bool HasDeviceList() const
    {
        return discoveryCache_.HasDeviceList();
    }

    void UpdateDeviceList(MidiDeviceList devices)
    {
        discoveryCache_.UpdateDeviceList(std::move(devices));
    }

    // Any change to the live rows since the last call -- this page's own
    // commit, a loaded patch, a restored project, a port reference the
    // reconcile rewrote -- is read here from the engine's revision, so no host
    // has to report it. Keyboard focus does not hold such a change back: every
    // edit on the page starts from the rows it last read, so editing rows the
    // engine has replaced would put the old ones back. Focus still holds back
    // a refresh that only a port's status asks for.
    void Refresh(ControllersPageSurface& surface)
    {
        const std::uint64_t revision = engine_.InstrumentRevision();
        const bool rowsChanged = seenRevision_ != revision;
        surface.SetEnumerateDevices(discoveryCache_.DeviceList());
        if (rowsChanged)
        {
            seenRevision_ = revision;
            discoveryCache_.UpdateInstrumentSnapshot(engine_.InstrumentSnapshot());
            surface.MarkDirty();
        }
        surface.SetDiscovery(discoveryCache_.Discovery());
        surface.RefreshOnTick(/*respectFocusGuard=*/!rowsChanged);
    }

private:
    EngineType& engine_;
    ControllerWizardDiscoveryCache discoveryCache_;
    // The Engine::InstrumentRevision() last read; empty until the first Refresh().
    std::optional<std::uint64_t> seenRevision_;
};

}  // namespace synth::runtime_ui
