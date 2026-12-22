#include "synth/AppConcepts.hpp"
#include "synth/RuntimeFileService.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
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

}  // namespace

int main()
{
    TestRefreshProjectsPatchState();
    TestDispatchMapsDirectAndConfirmedActions();
    TestRawBrowserActionsRemainSurfaceOwned();
    TestFileExportNamingAFileMovesOnSaveAndDeletesOnCancel();
    return 0;
}
