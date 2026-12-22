// FroggersRecordToDiskTests.cpp -- a desktop take is written to a file as it
// records, with no time limit; the browser keeps a 30-minute in-memory take.
//
// The recorder is driven directly (frames pushed the way the audio thread
// pushes them) into sinks the tests control: one that counts, one that keeps
// only a header, one that refuses as a full disk does, one that blocks as a
// stalled disk does. The one case that needs the whole app (quitting
// mid-take) drives FroggersApp through synth_rig::SynthRig.

#include "Froggers.hpp"
#include "FroggersTakeRecorder.hpp"
#include "support/SynthRig.hpp"

#ifdef JUCE_MAJOR_VERSION
#error "Froggers record-to-disk tests must not see JUCE headers"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

// Every byte the process asks operator new for, so a test can show that
// recording asks for none once it has started. Only the allocating forms are
// replaced; the delete forms must match them.
std::atomic<std::uint64_t> g_bytesRequested{0};

}  // namespace

void* operator new(std::size_t size) {
    g_bytesRequested.fetch_add(size, std::memory_order_relaxed);
    if (void* memory = std::malloc(size == 0 ? 1 : size)) {
        return memory;
    }
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return operator new(size); }
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }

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
    Register(const char* name, void (*fn)()) { Registry().push_back({name, fn}); }
};

#define TEST_CASE(name)                \
    void name();                       \
    Register reg_##name(#name, &name); \
    void name()

#define REQUIRE_TRUE(expr)                                                       \
    do {                                                                         \
        if (!(expr)) {                                                           \
            std::ostringstream oss;                                              \
            oss << __FILE__ << ":" << __LINE__ << " requirement failed: " #expr; \
            throw std::runtime_error(oss.str());                                 \
        }                                                                        \
    } while (false)

using synth_froggers::FroggersTakeRecorder;
using synth_froggers::TakeSink;
using synth_froggers::TakeSinkStatus;

constexpr float kRate = 48000.0f;

synth::RuntimeDataPaths UseScratchRuntimeDataPaths(const char* testName) {
    const std::filesystem::path dataRoot =
        std::filesystem::temp_directory_path() / "froggers-record-to-disk-tests" / testName;
    std::filesystem::remove_all(dataRoot);
    synth::RuntimeDataPaths paths = synth::RuntimeDataPaths::FromDataRoot(dataRoot);
    std::filesystem::create_directories(paths.patchesRoot);
    return paths;
}

std::filesystem::path ScratchTakes(const char* testName) {
    return UseScratchRuntimeDataPaths(testName).dataRoot / "takes";
}

std::vector<std::uint8_t> ReadFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::uint64_t LittleEndian(const std::vector<std::uint8_t>& bytes, std::size_t offset, int width) {
    std::uint64_t value = 0;
    for (int ix = width - 1; ix >= 0; --ix) {
        value = (value << 8) | bytes[offset + static_cast<std::size_t>(ix)];
    }
    return value;
}

std::string Tag(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
    return std::string(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                       bytes.begin() + static_cast<std::ptrdiff_t>(offset) + 4);
}

// Reads a WAV the way a player does: it walks the chunks, so a header that
// keeps a placeholder chunk before `fmt ` still parses.
struct ParsedWav {
    std::string riffTag;
    std::uint64_t riffSize = 0;
    std::vector<std::string> chunkTags;
    std::uint64_t channels = 0;
    std::uint64_t sampleRate = 0;
    std::uint64_t bits = 0;
    std::uint64_t dataSizeField = 0;
    std::size_t dataOffset = 0;
    bool valid = false;
};

ParsedWav ParseWav(const std::vector<std::uint8_t>& bytes) {
    ParsedWav wav;
    if (bytes.size() < 12 || Tag(bytes, 8) != "WAVE") {
        return wav;
    }
    wav.riffTag = Tag(bytes, 0);
    wav.riffSize = LittleEndian(bytes, 4, 4);
    std::size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const std::string tag = Tag(bytes, pos);
        const std::uint64_t size = LittleEndian(bytes, pos + 4, 4);
        wav.chunkTags.push_back(tag);
        if (tag == "fmt ") {
            wav.channels = LittleEndian(bytes, pos + 10, 2);
            wav.sampleRate = LittleEndian(bytes, pos + 12, 4);
            wav.bits = LittleEndian(bytes, pos + 22, 2);
        } else if (tag == "data") {
            wav.dataSizeField = size;
            wav.dataOffset = pos + 8;
            wav.valid = true;
            return wav;
        }
        pos += 8 + size;
    }
    return wav;
}

// What a CountingSink was asked to do. Shared, because the recorder destroys
// its sink once it has handed the take over.
struct SinkCounts {
    std::atomic<std::uint64_t> appendedBytes{0};
    std::vector<std::uint8_t> header;  // the last bytes written at offset 0; read after the take finished
    std::atomic<bool> closed{false};
};

// A sink that reports only what it was asked to do. Kept apart from the
// recorder so the tests read what the recorder wrote, not what it believes.
class CountingSink final : public TakeSink {
public:
    explicit CountingSink(std::shared_ptr<SinkCounts> counts) : counts_(std::move(counts)) {}
    TakeSinkStatus Append(const std::uint8_t*, std::size_t size, std::size_t& accepted) override {
        counts_->appendedBytes += size;
        accepted = size;
        return TakeSinkStatus::Ok;
    }
    TakeSinkStatus WriteAt(std::uint64_t offset, const std::uint8_t* data, std::size_t size) override {
        if (offset == 0) {
            counts_->header.assign(data, data + size);
        }
        return TakeSinkStatus::Ok;
    }
    TakeSinkStatus Close() override {
        counts_->closed = true;
        return TakeSinkStatus::Ok;
    }

private:
    std::shared_ptr<SinkCounts> counts_;
};

// Wraps the real file sink and refuses once `limitBytes` have been accepted,
// as a full disk does: the bytes up to the limit are taken, the rest are not.
class FullDiskSink final : public TakeSink {
public:
    FullDiskSink(std::unique_ptr<TakeSink> inner, std::uint64_t limitBytes)
        : inner_(std::move(inner)), limitBytes_(limitBytes) {}
    TakeSinkStatus Append(const std::uint8_t* data, std::size_t size, std::size_t& accepted) override {
        const std::uint64_t room = limitBytes_ - std::min(limitBytes_, taken_);
        if (size <= room) {
            taken_ += size;
            return inner_->Append(data, size, accepted);
        }
        std::size_t partial = 0;
        inner_->Append(data, static_cast<std::size_t>(room), partial);
        taken_ += partial;
        accepted = partial;
        return TakeSinkStatus::DiskFull;
    }
    TakeSinkStatus WriteAt(std::uint64_t offset, const std::uint8_t* data, std::size_t size) override {
        return inner_->WriteAt(offset, data, size);
    }
    TakeSinkStatus Close() override { return inner_->Close(); }

private:
    std::unique_ptr<TakeSink> inner_;
    std::uint64_t limitBytes_;
    std::uint64_t taken_ = 0;
};

// Wraps the real file sink and holds every Append until released, as a disk
// that has stalled does.
class BlockingSink final : public TakeSink {
public:
    struct Gate {
        std::mutex mutex;
        std::condition_variable cv;
        bool released = false;
        bool entered = false;
        void Release() {
            {
                const std::lock_guard<std::mutex> lock(mutex);
                released = true;
            }
            cv.notify_all();
        }
    };
    BlockingSink(std::unique_ptr<TakeSink> inner, std::shared_ptr<Gate> gate)
        : inner_(std::move(inner)), gate_(std::move(gate)) {}
    TakeSinkStatus Append(const std::uint8_t* data, std::size_t size, std::size_t& accepted) override {
        {
            std::unique_lock<std::mutex> lock(gate_->mutex);
            gate_->entered = true;
            gate_->cv.notify_all();
            gate_->cv.wait(lock, [this] { return gate_->released; });
        }
        return inner_->Append(data, size, accepted);
    }
    TakeSinkStatus WriteAt(std::uint64_t offset, const std::uint8_t* data, std::size_t size) override {
        return inner_->WriteAt(offset, data, size);
    }
    TakeSinkStatus Close() override { return inner_->Close(); }

private:
    std::unique_ptr<TakeSink> inner_;
    std::shared_ptr<Gate> gate_;
};

// A repeating, non-constant stereo block, so a converter or an ordering
// mistake changes the bytes.
struct Block {
    explicit Block(std::size_t frames) : left(frames), right(frames) {
        for (std::size_t ix = 0; ix < frames; ++ix) {
            left[ix] = static_cast<float>(static_cast<int>(ix % 200) - 100) / 100.0f;
            right[ix] = -left[ix] * 0.5f;
        }
    }
    std::vector<float> left;
    std::vector<float> right;
};

// Pushes `frames` frames in blocks of `Block`'s size, as the audio thread
// does, letting the writer keep up the way real time lets a disk keep up: it
// waits for the ring to drain below half before each block. Returns the
// frames the recorder accepted.
std::uint64_t PushPaced(FroggersTakeRecorder& recorder, const Block& block, std::uint64_t frames) {
    std::uint64_t accepted = 0;
    const std::size_t half = recorder.RingCapacityFrames() / 2;
    while (accepted < frames) {
        while (recorder.RingFramesQueued() > half && recorder.GetEnding() == FroggersTakeRecorder::Ending::None) {
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        const std::size_t want = static_cast<std::size_t>(
            std::min<std::uint64_t>(block.left.size(), frames - accepted));
        const std::size_t took = recorder.PushFrames(block.left.data(), block.right.data(), want);
        accepted += took;
        if (took < want) {
            break;
        }
    }
    return accepted;
}

std::optional<synth::FileExport> PollForExport(FroggersTakeRecorder& recorder) {
    for (int attempt = 0; attempt < 5000; ++attempt) {
        if (std::optional<synth::FileExport> fileExport = recorder.TakeExport()) {
            return fileExport;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return std::nullopt;
}

TEST_CASE(a_desktop_take_runs_past_thirty_minutes_in_constant_memory) {
    FroggersTakeRecorder recorder;
    recorder.SetMode(FroggersTakeRecorder::Mode::Disk);
    auto counts = std::make_shared<SinkCounts>();
    recorder.SetSinkFactory([counts](const std::filesystem::path&) {
        return std::unique_ptr<TakeSink>(std::make_unique<CountingSink>(counts));
    });
    REQUIRE_TRUE(recorder.Begin(kRate, ScratchTakes("past_thirty_minutes")) ==
                 FroggersTakeRecorder::BeginResult::Ok);

    const Block block(256);
    constexpr std::uint64_t kMinute = 60 * 48000;
    std::uint64_t pushed = PushPaced(recorder, block, kMinute);
    REQUIRE_TRUE(pushed == kMinute);
    const std::size_t allocatedAfterOneMinute = recorder.AllocatedBytes();
    const std::uint64_t requestedAfterOneMinute = g_bytesRequested.load();

    pushed += PushPaced(recorder, block, 30 * kMinute);
    const std::uint64_t requestedAfterThirtyOne = g_bytesRequested.load();
    const std::size_t allocatedAfterThirtyOne = recorder.AllocatedBytes();

    constexpr std::uint64_t kThirtyOneMinutes = 31 * kMinute;
    std::cout << "  [31 minutes] frames=" << pushed << " allocated at 1 min=" << allocatedAfterOneMinute
              << " at 31 min=" << allocatedAfterThirtyOne
              << " operator new bytes between=" << (requestedAfterThirtyOne - requestedAfterOneMinute) << "\n";
    REQUIRE_TRUE(pushed == kThirtyOneMinutes);
    REQUIRE_TRUE(recorder.GetEnding() == FroggersTakeRecorder::Ending::None);
    REQUIRE_TRUE(recorder.Frames() == kThirtyOneMinutes);
    REQUIRE_TRUE(allocatedAfterThirtyOne == allocatedAfterOneMinute);
    REQUIRE_TRUE(allocatedAfterThirtyOne <= std::size_t{10} * 48000 * 2 * 4 + 64 * 1024);
    // The same claim measured outside the recorder's own bookkeeping: nothing
    // in the process asked for memory while 30 more minutes recorded.
    REQUIRE_TRUE(requestedAfterThirtyOne == requestedAfterOneMinute);

    recorder.Finish();
    std::optional<synth::FileExport> fileExport = PollForExport(recorder);
    REQUIRE_TRUE(fileExport.has_value());
    REQUIRE_TRUE(counts->closed);
    REQUIRE_TRUE(counts->appendedBytes == kThirtyOneMinutes * 4);
    REQUIRE_TRUE(fileExport->note.empty());
}

TEST_CASE(a_take_under_4_gb_is_a_plain_wav) {
    const std::filesystem::path takes = ScratchTakes("plain_wav");
    FroggersTakeRecorder recorder;
    recorder.SetMode(FroggersTakeRecorder::Mode::Disk);
    REQUIRE_TRUE(recorder.Begin(kRate, takes) == FroggersTakeRecorder::BeginResult::Ok);

    const Block block(1000);
    REQUIRE_TRUE(recorder.PushFrames(block.left.data(), block.right.data(), 1000) == 1000);
    recorder.Finish();
    const std::optional<synth::FileExport> fileExport = PollForExport(recorder);
    REQUIRE_TRUE(fileExport.has_value());
    REQUIRE_TRUE(fileExport->bytes.empty());
    REQUIRE_TRUE(!fileExport->filePath.empty());

    const std::vector<std::uint8_t> file = ReadFile(fileExport->filePath);
    const ParsedWav wav = ParseWav(file);
    REQUIRE_TRUE(wav.valid);
    REQUIRE_TRUE(wav.riffTag == "RIFF");
    REQUIRE_TRUE(wav.channels == 2 && wav.bits == 16 && wav.sampleRate == 48000);
    REQUIRE_TRUE(wav.dataSizeField == 4000);
    REQUIRE_TRUE(file.size() == wav.dataOffset + 4000);
    REQUIRE_TRUE(wav.riffSize == file.size() - 8);
    for (const std::string& tag : wav.chunkTags) {
        REQUIRE_TRUE(tag != "ds64");
    }
    // The samples are the pushed ones, left then right, converted as the
    // encoder converts them.
    for (std::size_t frame = 0; frame < 1000; ++frame) {
        const std::size_t at = wav.dataOffset + frame * 4;
        REQUIRE_TRUE(static_cast<std::int16_t>(LittleEndian(file, at, 2)) ==
                     synth_froggers::FloatToPcm16(block.left[frame]));
        REQUIRE_TRUE(static_cast<std::int16_t>(LittleEndian(file, at + 2, 2)) ==
                     synth_froggers::FloatToPcm16(block.right[frame]));
    }
}

TEST_CASE(a_take_past_4_gb_is_written_as_rf64_with_its_true_length) {
    constexpr std::uint64_t kFrames = (std::uint64_t{1} << 30) + 7;
    FroggersTakeRecorder recorder;
    recorder.SetMode(FroggersTakeRecorder::Mode::Disk);
    auto counts = std::make_shared<SinkCounts>();
    recorder.SetSinkFactory([counts](const std::filesystem::path&) {
        return std::unique_ptr<TakeSink>(std::make_unique<CountingSink>(counts));
    });
    REQUIRE_TRUE(recorder.Begin(kRate, ScratchTakes("rf64")) == FroggersTakeRecorder::BeginResult::Ok);

    const Block block(4096);
    REQUIRE_TRUE(PushPaced(recorder, block, kFrames) == kFrames);
    recorder.Finish();
    const std::optional<synth::FileExport> fileExport = PollForExport(recorder);
    REQUIRE_TRUE(fileExport.has_value());
    REQUIRE_TRUE(counts->closed);

    // 4 GiB and 28 bytes of data went to the sink, and only its header is kept.
    REQUIRE_TRUE(counts->appendedBytes == kFrames * 4);
    REQUIRE_TRUE(kFrames * 4 == (std::uint64_t{1} << 32) + 28);
    const std::vector<std::uint8_t>& header = counts->header;
    REQUIRE_TRUE(header.size() >= 80);
    REQUIRE_TRUE(Tag(header, 0) == "RF64");
    REQUIRE_TRUE(LittleEndian(header, 4, 4) == 0xFFFFFFFFull);
    REQUIRE_TRUE(Tag(header, 8) == "WAVE");
    REQUIRE_TRUE(Tag(header, 12) == "ds64");
    REQUIRE_TRUE(LittleEndian(header, 16, 4) == 28);
    REQUIRE_TRUE(LittleEndian(header, 28, 8) == kFrames * 4);  // data size
    REQUIRE_TRUE(LittleEndian(header, 36, 8) == kFrames);      // sample count
    const ParsedWav wav = ParseWav(header);
    REQUIRE_TRUE(wav.valid);
    REQUIRE_TRUE(wav.dataSizeField == 0xFFFFFFFFull);
    REQUIRE_TRUE(wav.channels == 2 && wav.bits == 16);
}

// Where a 32-bit size would wrap: the largest header that is still a plain
// WAV and the smallest that is not, by the arithmetic of the header alone.
TEST_CASE(the_rf64_switch_sits_exactly_where_a_32_bit_size_would_wrap) {
    constexpr std::uint64_t kHeaderBytesAfterRiffSize = 72;  // everything the RIFF size counts besides the data
    constexpr std::uint64_t kLargestPlainDataBytes = 0xFFFFFFFFull - kHeaderBytesAfterRiffSize;
    const std::uint64_t largestPlainFrames = kLargestPlainDataBytes / 4;
    const std::vector<std::uint8_t> plain = synth_froggers::BuildWavHeader(48000.0f, largestPlainFrames, true);
    REQUIRE_TRUE(Tag(plain, 0) == "RIFF");
    REQUIRE_TRUE(LittleEndian(plain, 4, 4) == kHeaderBytesAfterRiffSize + largestPlainFrames * 4);
    REQUIRE_TRUE(Tag(plain, 12) != "ds64");
    const std::vector<std::uint8_t> large = synth_froggers::BuildWavHeader(48000.0f, largestPlainFrames + 1, true);
    REQUIRE_TRUE(Tag(large, 0) == "RF64");
    REQUIRE_TRUE(Tag(large, 12) == "ds64");
    REQUIRE_TRUE(LittleEndian(large, 36, 8) == largestPlainFrames + 1);
}

TEST_CASE(a_full_disk_stops_the_take_and_keeps_every_frame_written) {
    const std::filesystem::path takes = ScratchTakes("full_disk");
    constexpr std::uint64_t kAcceptedFrames = 30001;  // not a multiple of the writer's chunk
    FroggersTakeRecorder recorder;
    recorder.SetMode(FroggersTakeRecorder::Mode::Disk);
    recorder.SetSinkFactory([](const std::filesystem::path& path) {
        std::unique_ptr<TakeSink> file = synth_froggers::OpenFileTakeSink(path);
        return std::unique_ptr<TakeSink>(std::make_unique<FullDiskSink>(std::move(file), kAcceptedFrames * 4));
    });
    REQUIRE_TRUE(recorder.Begin(kRate, takes) == FroggersTakeRecorder::BeginResult::Ok);

    const Block block(256);
    const std::uint64_t pushed = PushPaced(recorder, block, 100000);
    // The take went on past what the disk took, so the refusal is what ended it.
    for (int attempt = 0; attempt < 2000 && !recorder.EndedByItself(); ++attempt) {
        recorder.PushFrames(block.left.data(), block.right.data(), 256);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE_TRUE(pushed >= kAcceptedFrames);
    REQUIRE_TRUE(recorder.EndedByItself());
    REQUIRE_TRUE(recorder.GetEnding() == FroggersTakeRecorder::Ending::DiskFull);

    recorder.Finish();
    const std::optional<synth::FileExport> fileExport = PollForExport(recorder);
    REQUIRE_TRUE(fileExport.has_value());
    REQUIRE_TRUE(fileExport->note == "Recording stopped: the disk is full.");

    const std::vector<std::uint8_t> file = ReadFile(fileExport->filePath);
    const ParsedWav wav = ParseWav(file);
    REQUIRE_TRUE(wav.valid);
    REQUIRE_TRUE(wav.dataSizeField == kAcceptedFrames * 4);
    REQUIRE_TRUE(wav.riffSize == wav.dataOffset - 8 + wav.dataSizeField);
    REQUIRE_TRUE(file.size() == wav.dataOffset + kAcceptedFrames * 4);
    std::cout << "  [disk full] frames the sink accepted=" << kAcceptedFrames
              << " header states=" << wav.dataSizeField / 4 << "\n";
}

TEST_CASE(a_disk_that_falls_behind_stops_the_take_without_blocking_the_audio_thread) {
    const std::filesystem::path takes = ScratchTakes("disk_behind");
    auto gate = std::make_shared<BlockingSink::Gate>();
    FroggersTakeRecorder recorder;
    recorder.SetMode(FroggersTakeRecorder::Mode::Disk);
    recorder.SetSinkFactory([gate](const std::filesystem::path& path) {
        return std::unique_ptr<TakeSink>(
            std::make_unique<BlockingSink>(synth_froggers::OpenFileTakeSink(path), gate));
    });
    REQUIRE_TRUE(recorder.Begin(kRate, takes) == FroggersTakeRecorder::BeginResult::Ok);

    // The audio thread: eleven seconds of audio in 256-frame blocks, as fast
    // as it can, while the sink holds the writer. It must finish without the
    // sink being released, so a push that waited on the disk fails this.
    const Block block(256);
    constexpr std::uint64_t kAttemptedFrames = 11 * 48000;
    std::uint64_t accepted = 0;
    double slowestPushSeconds = 0.0;
    std::future<void> audioThread = std::async(std::launch::async, [&] {
        for (std::uint64_t pushedFrames = 0; pushedFrames < kAttemptedFrames; pushedFrames += 256) {
            const auto before = std::chrono::steady_clock::now();
            accepted += recorder.PushFrames(block.left.data(), block.right.data(), 256);
            const double seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - before).count();
            slowestPushSeconds = std::max(slowestPushSeconds, seconds);
        }
    });
    const bool finishedWhileBlocked = audioThread.wait_for(std::chrono::seconds(20)) == std::future_status::ready;
    gate->Release();
    audioThread.wait();
    REQUIRE_TRUE(finishedWhileBlocked);
    std::cout << "  [disk behind] frames accepted=" << accepted << " of " << kAttemptedFrames
              << " slowest push=" << slowestPushSeconds * 1000.0 << " ms\n";
    REQUIRE_TRUE(slowestPushSeconds < 1.0);
    // The ring held its ten seconds and the push after it was refused.
    REQUIRE_TRUE(accepted >= recorder.RingCapacityFrames());
    REQUIRE_TRUE(accepted < kAttemptedFrames);
    REQUIRE_TRUE(recorder.GetEnding() == FroggersTakeRecorder::Ending::RingFull);

    recorder.Finish();
    const std::optional<synth::FileExport> fileExport = PollForExport(recorder);
    REQUIRE_TRUE(fileExport.has_value());
    REQUIRE_TRUE(fileExport->note == "Recording stopped: the disk could not keep up.");
    const std::vector<std::uint8_t> file = ReadFile(fileExport->filePath);
    const ParsedWav wav = ParseWav(file);
    REQUIRE_TRUE(wav.valid);
    REQUIRE_TRUE(wav.dataSizeField == accepted * 4);
    REQUIRE_TRUE(file.size() == wav.dataOffset + accepted * 4);
    for (std::uint64_t frame : {std::uint64_t{0}, accepted / 2, accepted - 1}) {
        const std::size_t at = wav.dataOffset + frame * 4;
        REQUIRE_TRUE(static_cast<std::int16_t>(LittleEndian(file, at, 2)) ==
                     synth_froggers::FloatToPcm16(block.left[frame % 256]));
    }
}

TEST_CASE(quitting_mid_take_leaves_no_take_file) {
    const synth::RuntimeDataPaths paths = UseScratchRuntimeDataPaths("quit_mid_take");
    const std::filesystem::path takes = paths.dataRoot / "takes";
    {
        synth_rig::SynthRig<synth_froggers::FroggersApp> rig(/*patchPumpBudgetBlocks=*/64, paths);
        rig.RunBlocks(4);
        synth::ui::Surface& surface = rig.Application().PortableSurface();
        surface.DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kPlay));
        rig.RunBlocks(8);
        surface.DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRecord));
        rig.RunBlocks(8);
        REQUIRE_TRUE(rig.Application().RecordArmed());
        REQUIRE_TRUE(rig.Application().RecordedFrameCount() > 0);
        // The setup does leave a take behind while it records, so an empty
        // folder afterwards is the quit's doing.
        std::size_t filesWhileRecording = 0;
        for (const auto& entry : std::filesystem::directory_iterator(takes)) {
            (void)entry;
            ++filesWhileRecording;
        }
        REQUIRE_TRUE(filesWhileRecording == 1);
    }
    REQUIRE_TRUE(std::filesystem::exists(takes));
    REQUIRE_TRUE(std::filesystem::directory_iterator(takes) == std::filesystem::directory_iterator());
}

TEST_CASE(the_browser_capture_keeps_its_limit_and_stores_16_bit_stereo) {
    for (const float rate : {44100.0f, 48000.0f}) {
        FroggersTakeRecorder recorder;
        recorder.SetMode(FroggersTakeRecorder::Mode::Memory);
        REQUIRE_TRUE(recorder.Begin(rate, {}) == FroggersTakeRecorder::BeginResult::Ok);

        const Block block(1024);
        const auto limitFrames = static_cast<std::uint64_t>(30.0 * 60.0 * static_cast<double>(rate));
        const auto attemptedFrames = static_cast<std::uint64_t>(31.0 * 60.0 * static_cast<double>(rate));
        std::uint64_t accepted = 0;
        for (std::uint64_t pushed = 0; pushed < limitFrames + static_cast<std::uint64_t>(rate); pushed += 1024) {
            accepted += recorder.PushFrames(block.left.data(), block.right.data(), 1024);
        }
        (void)attemptedFrames;
        std::cout << "  [browser capture] rate=" << rate << " frames kept=" << recorder.Frames()
                  << " allocated=" << recorder.AllocatedBytes() << "\n";
        REQUIRE_TRUE(recorder.Frames() == limitFrames);
        REQUIRE_TRUE(accepted == limitFrames);
        REQUIRE_TRUE(recorder.GetEnding() == FroggersTakeRecorder::Ending::Limit);
        REQUIRE_TRUE(std::string(FroggersTakeRecorder::EndingNote(recorder.GetEnding())) ==
                     "stopped at the 30-minute limit");
        REQUIRE_TRUE(recorder.AllocatedBytes() <=
                     static_cast<std::size_t>(30.0 * 60.0 * static_cast<double>(rate)) * 2 * 2 + 64 * 1024);
    }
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
