#include "synth/AppConcepts.hpp"
#include "synth/RuntimeFileService.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

void Require(bool condition, const char* label)
{
    if (!condition)
    {
        throw std::runtime_error(label);
    }
}

class Harness
{
public:
    synth::runtime_ui::RuntimeFileService MakeService()
    {
        synth::runtime_ui::RuntimeFileCallbacks callbacks;
        callbacks.currentPatchDirectory = [this] { return currentPatchDirectory; };
        callbacks.patchesRoot = [this] { return root; };
        callbacks.newPatch = [this] { calls.push_back("new"); };
        callbacks.savePatch = [this] { calls.push_back("save"); };
        callbacks.savePatchAs = [this](const std::filesystem::path& path) {
            calls.push_back("save_as:" + path.string());
        };
        callbacks.savePatchAsOverwrite = [this](const std::filesystem::path& path) {
            calls.push_back("overwrite_save_as:" + path.string());
        };
        callbacks.loadPatch = [this](const std::filesystem::path& path) {
            calls.push_back("load:" + path.string());
        };
        return synth::runtime_ui::RuntimeFileService(std::move(callbacks));
    }

    std::filesystem::path root = "/tmp/sheaf-patches";
    std::optional<std::filesystem::path> currentPatchDirectory;
    std::vector<std::string> calls;
};

void TestRefreshProjectsPatchState()
{
    Harness harness;
    synth::runtime_ui::RuntimeFileService service = harness.MakeService();

    synth::runtime_ui::FilePageSnapshot snapshot;
    service.Refresh(snapshot);
    Require(!snapshot.hasCurrentPatch, "initial snapshot has no patch");
    Require(snapshot.patchNameText == "(no patch)", "initial patch name");
    Require(snapshot.patchesRoot == "/tmp/sheaf-patches", "patches root projected");

    harness.currentPatchDirectory = harness.root / "Patch A";
    service.Refresh(snapshot);
    Require(snapshot.hasCurrentPatch, "current patch is projected");
    Require(snapshot.patchNameText == "Patch A", "current patch name projected");
}

void TestDispatchMapsDirectAndConfirmedActions()
{
    Harness harness;
    synth::runtime_ui::RuntimeFileService service = harness.MakeService();
    synth::runtime_ui::FilePageSnapshot snapshot;

    service.Dispatch(synth::ui::Action::Named(synth::runtime_ui::Actions::kFileNew));
    service.Refresh(snapshot);
    Require(harness.calls.back() == "new", "new patch operation");
    Require(snapshot.statusText == "New patch created", "new status");

    service.Dispatch(synth::ui::Action::Named(synth::runtime_ui::Actions::kFileSave));
    service.Refresh(snapshot);
    Require(harness.calls.back() == "save", "save patch operation");
    Require(snapshot.statusText == "Save requested", "save status");

    service.Dispatch(synth::ui::Action::WithValue(
        synth::runtime_ui::Actions::kFileConfirmedSaveAs,
        "/tmp/sheaf-patches/Patch B"));
    service.Refresh(snapshot);
    Require(harness.calls.back() == "save_as:/tmp/sheaf-patches/Patch B",
            "save as patch operation");
    Require(snapshot.statusText == "Save As requested: /tmp/sheaf-patches/Patch B",
            "save as status");

    service.Dispatch(synth::ui::Action::WithValue(
        synth::runtime_ui::Actions::kFileConfirmedOverwriteSaveAs,
        "/tmp/sheaf-patches/Patch C"));
    service.Refresh(snapshot);
    Require(harness.calls.back() == "overwrite_save_as:/tmp/sheaf-patches/Patch C",
            "overwrite save as patch operation");
    Require(snapshot.statusText == "Save As requested: /tmp/sheaf-patches/Patch C",
            "overwrite save as status");

    service.Dispatch(synth::ui::Action::WithValue(
        synth::runtime_ui::Actions::kFileConfirmedLoad,
        "/tmp/sheaf-patches/Patch D"));
    service.Refresh(snapshot);
    Require(harness.calls.back() == "load:/tmp/sheaf-patches/Patch D",
            "load patch operation");
    Require(snapshot.statusText == "Load requested: /tmp/sheaf-patches/Patch D",
            "load status");
}

void TestRawBrowserActionsRemainSurfaceOwned()
{
    Harness harness;
    synth::runtime_ui::RuntimeFileService service = harness.MakeService();

    service.Dispatch(synth::ui::Action::Named(synth::runtime_ui::Actions::kFileSaveAs));
    service.Dispatch(synth::ui::Action::Named(synth::runtime_ui::Actions::kFileLoad));

    Require(harness.calls.empty(), "raw Save As and Load do not invoke patch operations");
}

std::filesystem::path WriteTake(const std::filesystem::path& folder, const std::string& name, const std::string& contents)
{
    std::filesystem::create_directories(folder);
    const std::filesystem::path path = folder / name;
    std::ofstream(path, std::ios::binary) << contents;
    return path;
}

std::string ReadAll(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void TestFileExportNamingAFileMovesOnSaveAndDeletesOnCancel()
{
    const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "sheaf-file-export-tests";
    std::filesystem::remove_all(scratch);
    const std::filesystem::path takes = scratch / "takes";
    const std::filesystem::path chosen = scratch / "chosen";
    std::filesystem::create_directories(chosen);

    // Saved: the file is at the chosen place with its contents, gone from takes/.
    synth::FileExport saved;
    saved.fileName = "2026-12-21.wav";
    saved.filePath = WriteTake(takes, "saved-take.wav", "saved-contents");
    const std::filesystem::path savedTo = chosen / saved.fileName;
    Require(!synth::MoveFileExport(saved, savedTo), "a saved take moves without an error");
    Require(ReadAll(savedTo) == "saved-contents", "the saved take is at the chosen place with its contents");
    Require(!std::filesystem::exists(saved.filePath), "the saved take is gone from takes/");

    // Saved over an existing file: replaced, as the dialog's overwrite warning allows.
    synth::FileExport replacing;
    replacing.filePath = WriteTake(takes, "replacing-take.wav", "newer-contents");
    Require(!synth::MoveFileExport(replacing, savedTo), "a take replaces a file already at the chosen place");
    Require(ReadAll(savedTo) == "newer-contents", "the replaced file holds the new take");
    Require(!std::filesystem::exists(replacing.filePath), "the replacing take is gone from takes/");

    // Saved to another volume: the rename is refused, so it is copied then deleted.
    synth::FileExport crossVolume;
    crossVolume.filePath = WriteTake(takes, "cross-volume-take.wav", "cross-volume-contents");
    const std::filesystem::path crossTo = chosen / "cross.wav";
    const auto refuseRename = [](const std::filesystem::path&, const std::filesystem::path&, std::error_code& ec) {
        ec = std::make_error_code(std::errc::cross_device_link);
    };
    Require(!synth::MoveFileExport(crossVolume, crossTo, refuseRename), "a take moves across volumes without an error");
    Require(ReadAll(crossTo) == "cross-volume-contents", "the take copied across volumes holds its contents");
    Require(!std::filesystem::exists(crossVolume.filePath), "the take copied across volumes is gone from takes/");

    // A save that cannot happen leaves the take where it was.
    synth::FileExport unsaveable;
    unsaveable.filePath = WriteTake(takes, "unsaveable-take.wav", "kept-contents");
    Require(static_cast<bool>(synth::MoveFileExport(unsaveable, chosen / "no-such-folder" / "x.wav", refuseRename)),
            "a save into a missing folder reports an error");
    Require(ReadAll(unsaveable.filePath) == "kept-contents", "a failed save keeps the take");

    // Cancelled: the file is gone.
    synth::FileExport cancelled;
    cancelled.filePath = WriteTake(takes, "cancelled-take.wav", "cancelled-contents");
    synth::DiscardFileExport(cancelled);
    Require(!std::filesystem::exists(cancelled.filePath), "a cancelled take is deleted");

    // An export carried by bytes names no file: discarding it touches nothing.
    synth::FileExport byBytes;
    byBytes.bytes = {1, 2, 3};
    synth::DiscardFileExport(byBytes);

    std::filesystem::remove_all(scratch);
}

// The refusal a copy across volumes needs: the rename fails, so the file is
// copied and the original removed.
void RefuseRename(const std::filesystem::path&, const std::filesystem::path&, std::error_code& ec)
{
    ec = std::make_error_code(std::errc::cross_device_link);
}

// Runs CompleteFileExport and waits for its completion, recording which thread
// reported it and whether the caller had already returned by then.
struct Completion
{
    synth::FileExportCompletion result;
    std::thread::id reportedOn;
    bool callerHadReturned = false;
};

Completion CompleteAndWait(synth::FileExport fileExport, std::optional<std::filesystem::path> destination)
{
    std::promise<Completion> promise;
    std::future<Completion> future = promise.get_future();
    std::atomic<bool> callerReturned{false};
    synth::CompleteFileExport(std::move(fileExport), std::move(destination),
                              [&promise, &callerReturned](synth::FileExportCompletion result) {
                                  Completion completion;
                                  completion.result = std::move(result);
                                  completion.reportedOn = std::this_thread::get_id();
                                  // Give the caller the chance to return first: a
                                  // synchronous completion cannot see this flag set.
                                  for (int attempt = 0; attempt < 2000 && !callerReturned; ++attempt)
                                  {
                                      std::this_thread::sleep_for(std::chrono::milliseconds(1));
                                  }
                                  completion.callerHadReturned = callerReturned;
                                  promise.set_value(std::move(completion));
                              });
    callerReturned = true;
    Require(future.wait_for(std::chrono::seconds(10)) == std::future_status::ready, "the completion is reported");
    return future.get();
}

void TestCompleteFileExportMovesDeletesOrKeepsOffTheCallingThread()
{
    const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "sheaf-complete-export-tests";
    std::filesystem::remove_all(scratch);
    const std::filesystem::path takes = scratch / "takes";
    const std::filesystem::path chosen = scratch / "chosen";
    std::filesystem::create_directories(chosen);

    // A destination: the take is moved there.
    synth::FileExport saved;
    saved.filePath = WriteTake(takes, "saved.wav", "saved-contents");
    const Completion savedResult = CompleteAndWait(saved, chosen / "saved.wav");
    Require(savedResult.result.outcome == synth::FileExportOutcome::Saved, "a destination saves");
    Require(ReadAll(chosen / "saved.wav") == "saved-contents", "the saved take is at the destination");
    Require(!std::filesystem::exists(saved.filePath), "the saved take is gone from takes/");
    Require(savedResult.reportedOn != std::this_thread::get_id(), "a save is reported off the calling thread");
    Require(savedResult.callerHadReturned, "the caller returned before the save finished");

    // No destination: cancelled, the take is deleted.
    synth::FileExport cancelled;
    cancelled.filePath = WriteTake(takes, "cancelled.wav", "cancelled-contents");
    const Completion cancelledResult = CompleteAndWait(cancelled, std::nullopt);
    Require(cancelledResult.result.outcome == synth::FileExportOutcome::Discarded, "no destination discards");
    Require(!std::filesystem::exists(cancelled.filePath), "the cancelled take is deleted");
    Require(cancelledResult.reportedOn != std::this_thread::get_id(), "a cancel is reported off the calling thread");
    Require(cancelledResult.callerHadReturned, "the caller returned before the cancel finished");

    // A destination whose save fails: kept, with its path reported.
    synth::FileExport unsaveable;
    unsaveable.filePath = WriteTake(takes, "unsaveable.wav", "kept-contents");
    const Completion keptResult = CompleteAndWait(unsaveable, chosen / "no-such-folder" / "x.wav");
    Require(keptResult.result.outcome == synth::FileExportOutcome::Kept, "a failed save keeps the take");
    Require(static_cast<bool>(keptResult.result.error), "a failed save reports its error");
    Require(keptResult.result.keptAt == unsaveable.filePath, "a failed save reports where the take is");
    Require(ReadAll(unsaveable.filePath) == "kept-contents", "the kept take is untouched");
    Require(keptResult.reportedOn != std::this_thread::get_id(), "a failure is reported off the calling thread");
    Require(keptResult.callerHadReturned, "the caller returned before the failure was reported");

    std::filesystem::remove_all(scratch);
}

void TestFileExportCopyNeverDamagesTheDestination()
{
    const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "sheaf-copy-damage-tests";
    std::filesystem::remove_all(scratch);
    const std::filesystem::path takes = scratch / "takes";
    const std::filesystem::path chosen = scratch / "chosen";
    std::filesystem::create_directories(chosen);

    const std::filesystem::path destination = WriteTake(chosen, "existing.wav", "the user's existing recording");
    synth::FileExport fileExport;
    fileExport.filePath = WriteTake(takes, "take.wav", "a new take that is long enough to be cut off partway");

    // A copy that writes part of the take into whatever it is given and then fails.
    std::vector<std::filesystem::path> copiedInto;
    const auto failingCopy = [&copiedInto](const std::filesystem::path& from, const std::filesystem::path& to,
                                           std::error_code& ec) {
        copiedInto.push_back(to);
        std::string whole = ReadAll(from);
        std::ofstream(to, std::ios::binary) << whole.substr(0, whole.size() / 2);
        ec = std::make_error_code(std::errc::no_space_on_device);
    };
    const std::error_code ec = synth::MoveFileExport(fileExport, destination, RefuseRename, failingCopy);
    Require(static_cast<bool>(ec), "a copy that fails reports the failure");
    Require(!copiedInto.empty() && copiedInto.front() != destination, "the copy is made beside the destination, not onto it");
    Require(ReadAll(destination) == "the user's existing recording", "a failed copy leaves the destination's bytes unchanged");
    Require(ReadAll(fileExport.filePath) == "a new take that is long enough to be cut off partway",
            "a failed copy keeps the take");
    std::size_t filesBesideDestination = 0;
    for (const auto& entry : std::filesystem::directory_iterator(chosen))
    {
        (void)entry;
        ++filesBesideDestination;
    }
    Require(filesBesideDestination == 1, "a failed copy leaves no partial file beside the destination");

    // A copy that succeeds replaces the destination whole.
    const std::error_code replaced = synth::MoveFileExport(fileExport, destination, RefuseRename);
    Require(!replaced, "a copy that succeeds reports success");
    Require(ReadAll(destination) == "a new take that is long enough to be cut off partway", "the destination holds the whole take");

    std::filesystem::remove_all(scratch);
}

void TestFileExportCopyThatCannotRemoveTheTakeStillSucceeds()
{
    const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "sheaf-copy-remove-tests";
    std::filesystem::remove_all(scratch);
    const std::filesystem::path takes = scratch / "takes";
    const std::filesystem::path chosen = scratch / "chosen";
    std::filesystem::create_directories(chosen);

    synth::FileExport fileExport;
    fileExport.filePath = WriteTake(takes, "take.wav", "take-contents");
    // A folder that cannot be written to: the take cannot be removed from it.
    std::filesystem::permissions(takes, std::filesystem::perms::owner_write | std::filesystem::perms::group_write |
                                            std::filesystem::perms::others_write,
                                 std::filesystem::perm_options::remove);
    const std::error_code ec = synth::MoveFileExport(fileExport, chosen / "saved.wav", RefuseRename);
    const bool takeStillThere = std::filesystem::exists(fileExport.filePath);
    std::filesystem::permissions(takes, std::filesystem::perms::owner_write, std::filesystem::perm_options::add);
    Require(takeStillThere, "the take could not be removed, so the case is exercised");
    Require(ReadAll(chosen / "saved.wav") == "take-contents", "the copy is at the destination");
    Require(!ec, "a copy that cannot remove the take still reports success");

    std::filesystem::remove_all(scratch);
}

}  // namespace

int main()
{
    struct Case
    {
        const char* name;
        void (*run)();
    };
    const Case cases[] = {
        {"TestRefreshProjectsPatchState", TestRefreshProjectsPatchState},
        {"TestDispatchMapsDirectAndConfirmedActions", TestDispatchMapsDirectAndConfirmedActions},
        {"TestRawBrowserActionsRemainSurfaceOwned", TestRawBrowserActionsRemainSurfaceOwned},
        {"TestFileExportNamingAFileMovesOnSaveAndDeletesOnCancel", TestFileExportNamingAFileMovesOnSaveAndDeletesOnCancel},
        {"TestCompleteFileExportMovesDeletesOrKeepsOffTheCallingThread",
         TestCompleteFileExportMovesDeletesOrKeepsOffTheCallingThread},
        {"TestFileExportCopyNeverDamagesTheDestination", TestFileExportCopyNeverDamagesTheDestination},
        {"TestFileExportCopyThatCannotRemoveTheTakeStillSucceeds", TestFileExportCopyThatCannotRemoveTheTakeStillSucceeds},
    };
    int failed = 0;
    for (const Case& test : cases)
    {
        try
        {
            test.run();
            std::cout << "[PASS] " << test.name << "\n";
        }
        catch (const std::exception& ex)
        {
            ++failed;
            std::cerr << "[FAIL] " << test.name << ": " << ex.what() << "\n";
        }
    }
    return failed == 0 ? 0 : 1;
}
