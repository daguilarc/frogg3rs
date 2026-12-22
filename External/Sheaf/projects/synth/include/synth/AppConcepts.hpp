#pragma once
#include "synth/AppContext.hpp"
#include "synth/MidiAppCatalog.hpp"
#include "synth/PortableUI.hpp"
#include "synth/PortableUIBuilders.hpp"
#include <concepts>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace synth {

// JUCE-free application core contract (sar-4). The engine and the test rig
// require only this; the JUCE runtime additionally requires SynthApplication.
template <typename T>
concept SynthApplicationCore = requires(T app, AppContext* context, AudioBlock& block) {
    { T::Config() } -> std::convertible_to<RuntimeConfig>;
    { app.Init(context) } -> std::same_as<void>;
    { app.ProcessBlock(block) } -> std::same_as<void>;
};

// Full application contract: core plus the portable UI surface hook.
template <typename T>
concept SynthApplication = SynthApplicationCore<T> && requires(T app) {
    { app.PortableSurface() } -> std::same_as<synth::ui::Surface&>;
};

// Optional hooks, detected at compile time and skipped when absent.
template <typename T>
concept HasPrepareToPlay = requires(T app, double sampleRate, int blockSize) {
    { app.PrepareToPlay(sampleRate, blockSize) } -> std::same_as<void>;
};

// Optional once-per-block control-rate hook. When present, synth::Engine's
// ProcessBlock invokes app.ProcessFrame() exactly once per block, after
// message drains and before the app's own ProcessBlock(block) call (so any
// control-rate state ProcessFrame updates is visible there). Intended for
// application-level work that only needs to run once per block rather than
// once per sample, e.g. control-rate modulation bookkeeping.
template <typename T>
concept HasProcessFrame = requires(T app) {
    { app.ProcessFrame() } -> std::same_as<void>;
};

// Optional app-command hook: an app that declares it gets every
// MessageIn::AppCommand handed to ApplyAppCommand(command, value) on the
// audio thread, from Engine::DrainMessageBus's own drain, in the same FIFO
// order as the ordinary (non-realtime) messages it applies alongside --
// before app.ProcessFrame() runs. Detected at compile time, same as the
// hooks above; an app without it never sees one (MessageInBus::Apply drops
// it instead).
template <typename T>
concept HasAppCommands = requires(T app, std::size_t command, float value) {
    { app.ApplyAppCommand(command, value) } -> std::same_as<void>;
};

// Optional revert hook. When present, synth::Engine invokes
// app.RestoreStartupState() immediately after a patch message reverts the
// parameter manager to defaults, on whichever thread applied that message.
//
// A revert rebuilds every parameter from its REGISTERED default
// (ParameterConfig::defaultValue). That is the whole of what registration can
// express, and it cannot express a modulation DEPTH, which is a relationship
// between a target parameter and a source slot rather than a value on one
// parameter. An app whose startup state includes such depths -- materialized
// in its own Init() -- therefore does not get them back from a revert, and
// this hook is where it re-applies them.
//
// Named for the state it restores rather than for the revert that triggers it,
// because Parameter::RevertToDefault(SceneState) already means something else
// in this codebase -- reverting ONE parameter -- and a second concept under
// that name would make either of them harder to trace by grep.
//
// Apps that establish nothing beyond registered defaults need not implement
// it: for them a revert already reproduces startup exactly, and the absence of
// the hook is the correct answer rather than an omission.
//
// The hook re-invokes the app's own definition of its startup state rather
// than restoring a snapshot of it, so launch and revert cannot drift apart.
template <typename T>
concept HasRestoreStartupState = requires(T app) {
    { app.RestoreStartupState() } -> std::same_as<void>;
};

// Optional MIDI catalog: an app that declares one is offering the
// Controllers page its actions, library kinds, and device defaults.
// Detected at compile time, same as the hooks above. The catalog is data,
// read once at start-up; the engine dispatches its actions to the app's own
// PortableSurface().
template <typename T>
concept HasMidiCatalog = requires(const T app) {
    { app.MidiCatalog() } -> std::same_as<MidiAppCatalog>;
};

// A file an app hands to its host: name, media type, the contents and a note
// the host may show beside the saved file. The contents are either `bytes` or,
// when `filePath` is not empty, the file it names, for a take too long to hold
// in memory. A host that is handed a file owns it from then on: it moves the
// file to where the user chose (MoveFileExport) or deletes it when the user
// cancels (DiscardFileExport). Produced on the message thread and never
// touched by the audio thread.
struct FileExport {
    std::string fileName;
    std::string mediaType;
    std::vector<std::uint8_t> bytes;
    std::string note;
    std::filesystem::path filePath;
};

// Moves the file a FileExport names to `destination`, replacing what is
// there. It renames when it can and otherwise copies (the destination is on
// another volume). A copy is made to a temporary name beside the destination
// and renamed over it once whole, so a copy that fails partway leaves an
// existing destination as it was. The named file is gone on success and left
// where it was on failure; a take that is in place but cannot be removed
// afterwards is still a success, the save having happened. `rename` is the
// rename to try first and `copy` the copy to fall back on, parameters so a test
// can stand in for a refusal across volumes and for a copy that fails partway.
template <typename Rename, typename Copy>
inline std::error_code MoveFileExport(const FileExport& fileExport, const std::filesystem::path& destination,
                                      Rename rename, Copy copy) {
    std::error_code ec;
    rename(fileExport.filePath, destination, ec);
    if (!ec) {
        return {};
    }
    std::filesystem::path partial = destination;
    partial += ".saving";
    std::error_code ignored;
    copy(fileExport.filePath, partial, ec);
    if (!ec) {
        std::filesystem::rename(partial, destination, ec);
    }
    if (ec) {
        std::filesystem::remove(partial, ignored);
        return ec;
    }
    std::filesystem::remove(fileExport.filePath, ignored);
    return {};
}

template <typename Rename>
inline std::error_code MoveFileExport(const FileExport& fileExport, const std::filesystem::path& destination,
                                      Rename rename) {
    return MoveFileExport(fileExport, destination, rename,
                          [](const std::filesystem::path& from, const std::filesystem::path& to,
                             std::error_code& ec) {
                              std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing,
                                                         ec);
                          });
}

inline std::error_code MoveFileExport(const FileExport& fileExport, const std::filesystem::path& destination) {
    return MoveFileExport(fileExport, destination,
                          [](const std::filesystem::path& from, const std::filesystem::path& to,
                             std::error_code& ec) { std::filesystem::rename(from, to, ec); });
}

// Deletes the file a FileExport names; a no-op for an export carried by bytes.
inline void DiscardFileExport(const FileExport& fileExport) {
    if (fileExport.filePath.empty()) {
        return;
    }
    std::error_code ignored;
    std::filesystem::remove(fileExport.filePath, ignored);
}

// What became of a FileExport once the user had decided: saved at the chosen
// place, discarded because they cancelled, or kept where it was because the save
// failed (`error` says why and `keptAt` where the file is).
enum class FileExportOutcome { Saved, Discarded, Kept };
struct FileExportCompletion {
    FileExportOutcome outcome = FileExportOutcome::Discarded;
    std::error_code error;
    std::filesystem::path keptAt;
};

// Carries out the user's decision on a FileExport: `destination` saves it
// there, none (the dialog was cancelled) deletes it. The work, which for a
// multi-gigabyte take is a copy, runs on its own thread, so this returns at
// once, and `done` is called on that thread when it has finished; a host that
// needs the result on its UI thread posts it there. JUCE-free so the decision
// can be tested without a dialog.
inline void CompleteFileExport(FileExport fileExport, std::optional<std::filesystem::path> destination,
                               std::function<void(FileExportCompletion)> done) {
    std::thread([fileExport = std::move(fileExport), destination = std::move(destination),
                 done = std::move(done)]() mutable {
        FileExportCompletion result;
        if (!destination.has_value()) {
            DiscardFileExport(fileExport);
        } else if (!fileExport.filePath.empty()) {
            result.error = MoveFileExport(fileExport, *destination);
            result.outcome = result.error ? FileExportOutcome::Kept : FileExportOutcome::Saved;
            if (result.error) {
                result.keptAt = fileExport.filePath;
            }
        } else {
            std::filesystem::path partial = *destination;
            partial += ".saving";
            {
                std::ofstream out(partial, std::ios::binary);
                out.write(reinterpret_cast<const char*>(fileExport.bytes.data()),
                          static_cast<std::streamsize>(fileExport.bytes.size()));
                if (!out) {
                    result.error = std::make_error_code(std::errc::io_error);
                }
            }
            if (!result.error) {
                std::filesystem::rename(partial, *destination, result.error);
            }
            if (result.error) {
                std::error_code ignored;
                std::filesystem::remove(partial, ignored);
                result.outcome = FileExportOutcome::Kept;
            } else {
                result.outcome = FileExportOutcome::Saved;
            }
        }
        if (done) {
            done(std::move(result));
        }
    }).detach();
}

// Optional file-export hook: an app that declares it queues exports and
// the engine takes each one once per message-thread tick and hands it to
// the handler the host installed (Engine::SetFileExportHandler). Detected
// at compile time, same as the hooks above; an app without it sees
// nothing.
template <typename T>
concept HasFileExports = requires(T app) {
    { app.TakePendingFileExport() } -> std::same_as<std::optional<FileExport>>;
};

// Optional per-tick message-thread hook: an app that declares it gets one
// call to MessageThreadTick() on every Engine::MessageThreadTick, after the
// file exports are drained, on the thread that runs Engine::MessageThreadTick
// (the JUCE runtime's and the plugin's timer, the browser runtime's
// main-thread tick, and SynthRig after each block). Detected at compile
// time, same as the hooks above; an app without it sees nothing.
template <typename T>
concept HasMessageThreadTick = requires(T app) {
    { app.MessageThreadTick() } -> std::same_as<void>;
};

// Optional UI capability (sprs-17): an app may register exactly one
// additional sidebar page -- id, title, and a layout-preserving tree
// builder using the std::function<ui::Subtree(ui::Bounds)> graft idiom Task
// 9 established for AudioPageSnapshot::appSection (RuntimePages.hpp) and its
// design amendment (Splice(Subtree), not Splice(NodeTree), so a nested
// container's declared LayoutOptions survive the splice instead of
// re-resolving with defaults).
struct RegisteredPage {
    // Currently unused by Sheaf: routing and mounting go through Sheaf's own
    // structural NodeIds (NodeIds::kAppRoot etc., RuntimePages.hpp), never
    // through this id. It is the app's own bookkeeping -- reserved for
    // whatever cross-referencing the app itself wants to do with its
    // registered page.
    std::string id;
    std::string title;
    std::function<ui::Subtree(ui::Bounds)> buildTree;
};

// Detected the same way as HasPrepareToPlay/HasProcessFrame above: every
// call site that needs this (RuntimeMainComponent<App, Services> holds
// `App&` directly) has App as a concrete, non-erased template parameter,
// exactly like Engine<App> does for the hooks above -- so the same
// compile-time optional-method concept applies here as cleanly as it does
// to those audio-thread hooks. Two other existing conventions were
// considered and rejected: ui::ExtentAwareSurface's runtime dynamic_cast
// idiom (PortableUI.hpp) exists only because THAT seam's accessor
// (SynthApplication::PortableSurface()) is constrained to return the
// already-erased `ui::Surface&`, which this seam never does, so the
// dynamic_cast machinery would add nothing; a RuntimeConfig field
// (AppContext.hpp) was rejected because the tree builder is a std::function
// that typically closes over live app state (the app instance itself), not
// a plain data value a static `App::Config()` accessor can hold.
template <typename T>
concept HasRegisteredPage = requires(T app) {
    { app.RegisteredPage() } -> std::same_as<RegisteredPage>;
};

// Optional UI capability (sru-70): an app may add its own section to the
// Audio page, beneath the device rows -- the AudioPageSnapshot::appSection
// graft, populated by RuntimeMainComponent after every audio refresh. Its
// actions reach the app's own surface like any action not named
// `runtime.*`. Detected like HasRegisteredPage above.
template <typename T>
concept HasAudioPageSection = requires(T app, ui::Bounds bounds) {
    { app.AudioPageSection(bounds) } -> std::same_as<ui::Subtree>;
};

}  // namespace synth
