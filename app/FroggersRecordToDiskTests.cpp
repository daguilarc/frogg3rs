// FroggersRecordToDiskTests.cpp -- a desktop take is written to a file as it
// records, with no time limit; the browser keeps a 60-minute in-memory take,
// written by the same writer thread into a buffer laid out as the WAV file.
//
// The recorder is driven directly (frames pushed the way the audio thread
// pushes them) into sinks the tests control: one that counts, one that keeps
// only a header, one that refuses as a full disk does, one that blocks as a
// stalled disk does. The one case that needs the whole app (quitting
// mid-take) drives FroggersApp through synth_rig::SynthRig.

#include "Froggers.hpp"
#include "FroggersTakeRecorder.hpp"
#include "FroggersTakeTestSinks.hpp"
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
// The largest single request since the last reset, so a test can show that a
// stretch of work asked for no big buffer (no second copy of a take).
std::atomic<std::uint64_t> g_largestRequest{0};

void NoteRequest(std::size_t size) {
    g_bytesRequested.fetch_add(size, std::memory_order_relaxed);
    std::uint64_t seen = g_largestRequest.load(std::memory_order_relaxed);
    while (size > seen && !g_largestRequest.compare_exchange_weak(seen, size, std::memory_order_relaxed)) {
    }
}

}  // namespace

void* operator new(std::size_t size) {
    NoteRequest(size);
    if (void* memory = std::malloc(size == 0 ? 1 : size)) {
        return memory;
    }
    throw std::bad_alloc();
}
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    NoteRequest(size);
    return std::malloc(size == 0 ? 1 : size);
}
void* operator new[](std::size_t size) { return operator new(size); }
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, const std::nothrow_t&) noexcept { std::free(memory); }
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
    TakeSinkStatus Truncate(std::uint64_t) override { return TakeSinkStatus::Ok; }
    TakeSinkStatus Close() override {
        counts_->closed = true;
        return TakeSinkStatus::Ok;
    }

private:
    std::shared_ptr<SinkCounts> counts_;
};

// Wraps the real file sink and holds every Append until released, as a disk
// that has stalled does.
class BlockingSink final : public TakeSink {
public:
    using Gate = synth_froggers_test::Gate;
    BlockingSink(std::unique_ptr<TakeSink> inner, std::shared_ptr<Gate> gate)
        : inner_(std::move(inner)), gate_(std::move(gate)) {}
    TakeSinkStatus Append(const std::uint8_t* data, std::size_t size, std::size_t& accepted) override {
        gate_->EnterAndWait();
        return inner_->Append(data, size, accepted);
    }
    TakeSinkStatus WriteAt(std::uint64_t offset, const std::uint8_t* data, std::size_t size) override {
        return inner_->WriteAt(offset, data, size);
    }
    TakeSinkStatus Truncate(std::uint64_t size) override { return inner_->Truncate(size); }
    TakeSinkStatus Close() override { return inner_->Close(); }

private:
    std::unique_ptr<TakeSink> inner_;
    std::shared_ptr<Gate> gate_;
};

// Keeps every header write (each write at offset 0) in order, and counts the
// bytes appended. Shared, because the recorder destroys its sink when done.
struct HeaderLog {
    std::mutex mutex;
    std::vector<std::vector<std::uint8_t>> headers;
    std::atomic<std::uint64_t> appendedBytes{0};
    std::size_t Count() {
        const std::lock_guard<std::mutex> lock(mutex);
        return headers.size();
    }
};

class HeaderLoggingSink final : public TakeSink {
public:
    explicit HeaderLoggingSink(std::shared_ptr<HeaderLog> log) : log_(std::move(log)) {}
    TakeSinkStatus Append(const std::uint8_t*, std::size_t size, std::size_t& accepted) override {
        log_->appendedBytes += size;
        accepted = size;
        return TakeSinkStatus::Ok;
    }
    TakeSinkStatus WriteAt(std::uint64_t offset, const std::uint8_t* data, std::size_t size) override {
        if (offset == 0) {
            const std::lock_guard<std::mutex> lock(log_->mutex);
            log_->headers.emplace_back(data, data + size);
        }
        return TakeSinkStatus::Ok;
    }
    TakeSinkStatus Truncate(std::uint64_t) override { return TakeSinkStatus::Ok; }
    TakeSinkStatus Close() override { return TakeSinkStatus::Ok; }

private:
    std::shared_ptr<HeaderLog> log_;
};

// A sample for frame `index` on each channel: two different ramps that wrap at
// different lengths, so a frame read from the wrong place or the wrong channel
// differs.
float RampLeft(std::uint64_t index) { return static_cast<float>(static_cast<int>(index % 40000) - 20000) / 20000.0f; }
float RampRight(std::uint64_t index) {
    return static_cast<float>(static_cast<int>((index * 3 + 11) % 30011) - 15005) / 15005.0f;
}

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
    const std::vector<std::uint8_t> plain = synth_froggers::BuildWavHeader(48000.0f, largestPlainFrames);
    REQUIRE_TRUE(Tag(plain, 0) == "RIFF");
    REQUIRE_TRUE(LittleEndian(plain, 4, 4) == kHeaderBytesAfterRiffSize + largestPlainFrames * 4);
    REQUIRE_TRUE(Tag(plain, 12) != "ds64");
    const std::vector<std::uint8_t> large = synth_froggers::BuildWavHeader(48000.0f, largestPlainFrames + 1);
    REQUIRE_TRUE(Tag(large, 0) == "RF64");
    REQUIRE_TRUE(Tag(large, 12) == "ds64");
    REQUIRE_TRUE(LittleEndian(large, 36, 8) == largestPlainFrames + 1);
}

TEST_CASE(a_full_disk_stops_the_take_and_keeps_every_frame_written) {
    const std::filesystem::path takes = ScratchTakes("full_disk");
    constexpr std::uint64_t kAcceptedFrames = 30001;  // not a multiple of the writer's chunk
    constexpr std::uint64_t kPartialFrameBytes = 2;   // the disk takes half of the next frame
    FroggersTakeRecorder recorder;
    recorder.SetMode(FroggersTakeRecorder::Mode::Disk);
    recorder.SetSinkFactory([](const std::filesystem::path& path) {
        return std::unique_ptr<TakeSink>(std::make_unique<synth_froggers_test::LimitedSink>(
            synth_froggers::OpenFileTakeSink(path), kAcceptedFrames * 4 + kPartialFrameBytes,
            TakeSinkStatus::DiskFull));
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
    // The sink took half of one more frame; the file keeps whole frames only.
    REQUIRE_TRUE(wav.dataOffset == 80);
    REQUIRE_TRUE(file.size() == 80 + kAcceptedFrames * 4);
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
    for (std::uint64_t frame = 0; frame < accepted; ++frame) {
        const std::size_t at = wav.dataOffset + frame * 4;
        REQUIRE_TRUE(static_cast<std::int16_t>(LittleEndian(file, at, 2)) ==
                     synth_froggers::FloatToPcm16(block.left[frame % 256]));
        REQUIRE_TRUE(static_cast<std::int16_t>(LittleEndian(file, at + 2, 2)) ==
                     synth_froggers::FloatToPcm16(block.right[frame % 256]));
    }
}

TEST_CASE(a_take_longer_than_the_ring_keeps_every_sample_in_order) {
    const std::filesystem::path takes = ScratchTakes("longer_than_ring");
    FroggersTakeRecorder recorder;
    recorder.SetMode(FroggersTakeRecorder::Mode::Disk);
    REQUIRE_TRUE(recorder.Begin(kRate, takes) == FroggersTakeRecorder::BeginResult::Ok);

    constexpr std::uint64_t kFrames = 25 * 48000;
    constexpr std::size_t kBlockFrames = 256;
    const std::size_t half = recorder.RingCapacityFrames() / 2;
    REQUIRE_TRUE(kFrames > 2 * recorder.RingCapacityFrames());
    std::vector<float> left(kBlockFrames);
    std::vector<float> right(kBlockFrames);
    for (std::uint64_t first = 0; first < kFrames; first += kBlockFrames) {
        while (recorder.RingFramesQueued() > half) {
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(kBlockFrames, kFrames - first));
        for (std::size_t ix = 0; ix < count; ++ix) {
            left[ix] = RampLeft(first + ix);
            right[ix] = RampRight(first + ix);
        }
        REQUIRE_TRUE(recorder.PushFrames(left.data(), right.data(), count) == count);
    }
    recorder.Finish();
    const std::optional<synth::FileExport> fileExport = PollForExport(recorder);
    REQUIRE_TRUE(fileExport.has_value());
    REQUIRE_TRUE(fileExport->note.empty());

    const std::vector<std::uint8_t> file = ReadFile(fileExport->filePath);
    const ParsedWav wav = ParseWav(file);
    REQUIRE_TRUE(wav.valid);
    REQUIRE_TRUE(wav.dataSizeField == kFrames * 4);
    REQUIRE_TRUE(file.size() == wav.dataOffset + kFrames * 4);
    std::uint64_t mismatches = 0;
    for (std::uint64_t frame = 0; frame < kFrames; ++frame) {
        const std::size_t at = wav.dataOffset + frame * 4;
        if (static_cast<std::int16_t>(LittleEndian(file, at, 2)) != synth_froggers::FloatToPcm16(RampLeft(frame)) ||
            static_cast<std::int16_t>(LittleEndian(file, at + 2, 2)) != synth_froggers::FloatToPcm16(RampRight(frame))) {
            ++mismatches;
        }
    }
    std::cout << "  [25 s over a 10 s ring] frames=" << kFrames << " mismatching frames=" << mismatches << "\n";
    REQUIRE_TRUE(mismatches == 0);
}

TEST_CASE(a_take_read_while_recording_has_a_header_that_opens) {
    const std::filesystem::path takes = ScratchTakes("read_while_recording");
    FroggersTakeRecorder recorder;
    recorder.SetMode(FroggersTakeRecorder::Mode::Disk);
    REQUIRE_TRUE(recorder.Begin(kRate, takes) == FroggersTakeRecorder::BeginResult::Ok);

    // Real time: one 256-frame block per 5.333 ms for a little over 2 s of
    // wall time, so the once-a-second header refresh has run twice.
    const Block block(256);
    std::uint64_t pushed = 0;
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < std::chrono::milliseconds(2300)) {
        pushed += recorder.PushFrames(block.left.data(), block.right.data(), 256);
        std::this_thread::sleep_for(std::chrono::microseconds(5333));
    }
    std::vector<std::uint8_t> file;
    for (const auto& entry : std::filesystem::directory_iterator(takes)) {
        file = ReadFile(entry.path());
    }
    const ParsedWav wav = ParseWav(file);
    std::cout << "  [read mid-take] pushed=" << pushed << " header data bytes=" << wav.dataSizeField
              << " riff size=" << wav.riffSize << "\n";
    REQUIRE_TRUE(wav.valid);
    REQUIRE_TRUE(wav.riffSize == 72 + wav.dataSizeField);
    REQUIRE_TRUE(wav.dataSizeField != 0 && wav.dataSizeField % 4 == 0);
    REQUIRE_TRUE(wav.dataSizeField / 4 <= pushed);
    recorder.Finish();
    REQUIRE_TRUE(PollForExport(recorder).has_value());
}

TEST_CASE(crossing_4_gb_mid_take_rewrites_the_header_as_rf64) {
    constexpr std::uint64_t kFrames = (std::uint64_t{1} << 30) + 7;
    FroggersTakeRecorder recorder;
    recorder.SetMode(FroggersTakeRecorder::Mode::Disk);
    auto log = std::make_shared<HeaderLog>();
    recorder.SetSinkFactory([log](const std::filesystem::path&) {
        return std::unique_ptr<TakeSink>(std::make_unique<HeaderLoggingSink>(log));
    });
    REQUIRE_TRUE(recorder.Begin(kRate, ScratchTakes("crossing_4gb")) == FroggersTakeRecorder::BeginResult::Ok);

    const Block block(4096);
    REQUIRE_TRUE(PushPaced(recorder, block, kFrames) == kFrames);
    // Let the writer drain the ring, with the take still running, so every
    // header written so far was written mid-take.
    for (int attempt = 0; attempt < 5000 && recorder.RingFramesQueued() != 0; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE_TRUE(recorder.RingFramesQueued() == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const std::size_t headersBeforeStop = log->Count();
    recorder.Finish();
    REQUIRE_TRUE(PollForExport(recorder).has_value());

    constexpr std::uint64_t kLargestPlainDataBytes = 0xFFFFFFFFull - 72;
    std::size_t plainHeaders = 0;
    std::size_t rf64BeforeStop = 0;
    for (std::size_t ix = 0; ix < log->headers.size(); ++ix) {
        const std::vector<std::uint8_t>& header = log->headers[ix];
        REQUIRE_TRUE(header.size() == 80);
        const bool rf64 = Tag(header, 0) == "RF64";
        const std::uint64_t dataBytes = rf64 ? LittleEndian(header, 28, 8) : LittleEndian(header, 76, 4);
        if (dataBytes <= kLargestPlainDataBytes) {
            ++plainHeaders;
            REQUIRE_TRUE(Tag(header, 0) == "RIFF");
            REQUIRE_TRUE(Tag(header, 12) == "JUNK");
        }
        if (rf64) {
            REQUIRE_TRUE(Tag(header, 12) == "ds64");
            if (ix < headersBeforeStop) {
                ++rf64BeforeStop;
            }
        }
    }
    std::cout << "  [crossing 4 GB] headers=" << log->headers.size() << " before stop=" << headersBeforeStop
              << " plain=" << plainHeaders << " RF64 before stop=" << rf64BeforeStop << "\n";
    REQUIRE_TRUE(plainHeaders > 0);
    REQUIRE_TRUE(rf64BeforeStop >= 1);
}

TEST_CASE(another_write_failure_stops_the_take_with_its_note) {
    const std::filesystem::path takes = ScratchTakes("write_failure");
    constexpr std::uint64_t kAcceptedFrames = 12345;
    FroggersTakeRecorder recorder;
    recorder.SetMode(FroggersTakeRecorder::Mode::Disk);
    recorder.SetSinkFactory([](const std::filesystem::path& path) {
        return std::unique_ptr<TakeSink>(std::make_unique<synth_froggers_test::LimitedSink>(
            synth_froggers::OpenFileTakeSink(path), kAcceptedFrames * 4, TakeSinkStatus::Failed));
    });
    REQUIRE_TRUE(recorder.Begin(kRate, takes) == FroggersTakeRecorder::BeginResult::Ok);

    const Block block(256);
    PushPaced(recorder, block, 100000);
    for (int attempt = 0; attempt < 2000 && !recorder.EndedByItself(); ++attempt) {
        recorder.PushFrames(block.left.data(), block.right.data(), 256);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE_TRUE(recorder.GetEnding() == FroggersTakeRecorder::Ending::WriteFailed);
    recorder.Finish();
    const std::optional<synth::FileExport> fileExport = PollForExport(recorder);
    REQUIRE_TRUE(fileExport.has_value());
    REQUIRE_TRUE(fileExport->note == "Recording stopped: the take could not be written.");
    const std::vector<std::uint8_t> file = ReadFile(fileExport->filePath);
    const ParsedWav wav = ParseWav(file);
    REQUIRE_TRUE(wav.valid);
    REQUIRE_TRUE(wav.dataSizeField == kAcceptedFrames * 4);
    REQUIRE_TRUE(wav.riffSize == wav.dataOffset - 8 + wav.dataSizeField);
    REQUIRE_TRUE(file.size() == wav.dataOffset + kAcceptedFrames * 4);
}

TEST_CASE(the_file_sink_reports_enospc_and_edquot_as_a_full_disk) {
    using synth_froggers::TakeSinkStatusForWriteError;
    REQUIRE_TRUE(TakeSinkStatusForWriteError(ENOSPC) == TakeSinkStatus::DiskFull);
#ifdef EDQUOT
    REQUIRE_TRUE(TakeSinkStatusForWriteError(EDQUOT) == TakeSinkStatus::DiskFull);
#endif
    REQUIRE_TRUE(TakeSinkStatusForWriteError(EIO) == TakeSinkStatus::Failed);
    REQUIRE_TRUE(TakeSinkStatusForWriteError(EBADF) == TakeSinkStatus::Failed);
    REQUIRE_TRUE(TakeSinkStatusForWriteError(0) == TakeSinkStatus::Failed);
}

// openspec/changes/record-to-disk/specs/froggers-transport-and-reset-controls/spec.md,
// "Save moves, cancel deletes, quit keeps": quitting mid-take keeps the take
// in takes/ with its true length, as a crash leaves it.
TEST_CASE(quitting_mid_take_keeps_the_take_with_its_length) {
    const synth::RuntimeDataPaths paths = UseScratchRuntimeDataPaths("quit_mid_take");
    const std::filesystem::path takes = paths.dataRoot / "takes";
    std::uint64_t framesRecorded = 0;
    {
        synth_rig::SynthRig<synth_froggers::FroggersApp> rig(/*patchPumpBudgetBlocks=*/64, paths);
        rig.RunBlocks(4);
        synth::ui::Surface& surface = rig.Application().PortableSurface();
        surface.DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kPlay));
        rig.RunBlocks(8);
        surface.DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kRecord));
        rig.RunBlocks(8);
        REQUIRE_TRUE(rig.Application().RecordArmed());
        framesRecorded = rig.Application().RecordedFrameCount();
        REQUIRE_TRUE(framesRecorded > 0);
    }
    std::vector<std::filesystem::path> left;
    for (const auto& entry : std::filesystem::directory_iterator(takes)) {
        left.push_back(entry.path());
    }
    REQUIRE_TRUE(left.size() == 1);
    const std::vector<std::uint8_t> bytes = ReadFile(left.front());
    const ParsedWav wav = ParseWav(bytes);
    REQUIRE_TRUE(wav.valid);
    REQUIRE_TRUE(wav.channels == 2);
    REQUIRE_TRUE(wav.dataSizeField == framesRecorded * 4);
    REQUIRE_TRUE(bytes.size() == wav.dataOffset + framesRecorded * 4);
    std::filesystem::remove_all(paths.dataRoot);
}

// Pushes frames the way real time lets the writer keep up (see PushPaced) until
// the take ends or `frames` have been pushed, then waits for the writer to say
// why it ended. Returns the frames the ring took.
std::uint64_t PushUntilEnded(FroggersTakeRecorder& recorder, const Block& block, std::uint64_t frames) {
    const std::uint64_t accepted = PushPaced(recorder, block, frames);
    for (int attempt = 0; attempt < 5000 && recorder.GetEnding() == FroggersTakeRecorder::Ending::None; ++attempt) {
        recorder.PushFrames(block.left.data(), block.right.data(), 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return accepted;
}

TEST_CASE(the_browser_capture_keeps_its_limit_and_stores_16_bit_stereo) {
    struct Case {
        float rate;
        std::uint64_t minutes;
    };
    for (const Case& expected : {Case{44100.0f, 60}, Case{48000.0f, 60}, Case{96000.0f, 34}, Case{192000.0f, 17}}) {
        FroggersTakeRecorder recorder;
        recorder.SetMode(FroggersTakeRecorder::Mode::Memory);
        REQUIRE_TRUE(FroggersTakeRecorder::MemoryLimitMinutes(expected.rate) == expected.minutes);
        REQUIRE_TRUE(recorder.Begin(expected.rate, {}) == FroggersTakeRecorder::BeginResult::Ok);

        const Block block(1024);
        const auto rate = static_cast<std::uint64_t>(expected.rate);
        const std::uint64_t limitFrames = expected.minutes * 60 * rate;
        // 60 minutes and 1 second at the rates that keep the hour; for the
        // higher rates the same extra second past their own, shorter limit.
        const std::uint64_t pushed = PushUntilEnded(recorder, block, limitFrames + rate);
        REQUIRE_TRUE(pushed >= limitFrames);
        const std::size_t takeBytes = recorder.TakeStorageBytes();
        std::cout << "  [browser capture] rate=" << expected.rate << " limit=" << expected.minutes
                  << " min frames kept=" << recorder.Frames() << " take buffer=" << takeBytes
                  << " all allocated=" << recorder.AllocatedBytes() << "\n";
        REQUIRE_TRUE(recorder.Frames() == limitFrames);
        REQUIRE_TRUE(recorder.GetEnding() == FroggersTakeRecorder::Ending::Limit);
        // The take's buffer is the WAV file and never more than its limit; the
        // ring that stages it, a fixed 10 seconds, is the only thing beside it.
        REQUIRE_TRUE(takeBytes <= 80 + limitFrames * 4 + 64 * 1024);
        REQUIRE_TRUE(recorder.AllocatedBytes() <= takeBytes + std::size_t{10} * rate * 2 * 4 + 64 * 1024);
        if (expected.minutes < 60) {
            REQUIRE_TRUE(takeBytes <= FroggersTakeRecorder::kMemoryLimitBytes + 80 + 64 * 1024);
        }

        recorder.Finish();
        const std::optional<synth::FileExport> fileExport = PollForExport(recorder);
        REQUIRE_TRUE(fileExport.has_value());
        REQUIRE_TRUE(fileExport->note ==
                     "Recording stopped at the " + std::to_string(expected.minutes) + "-minute limit.");
        REQUIRE_TRUE(fileExport->bytes.size() == 80 + limitFrames * 4);
        const ParsedWav wav = ParseWav(fileExport->bytes);
        REQUIRE_TRUE(wav.valid && wav.channels == 2 && wav.bits == 16 && wav.sampleRate == rate);
        REQUIRE_TRUE(wav.dataSizeField == limitFrames * 4);
    }
}

TEST_CASE(stopping_a_browser_take_makes_no_second_copy) {
    FroggersTakeRecorder recorder;
    recorder.SetMode(FroggersTakeRecorder::Mode::Memory);
    REQUIRE_TRUE(recorder.Begin(kRate, {}) == FroggersTakeRecorder::BeginResult::Ok);
    const Block block(1024);
    constexpr std::uint64_t kMinute = 60 * 48000;
    REQUIRE_TRUE(PushPaced(recorder, block, kMinute) == kMinute);

    g_largestRequest = 0;
    recorder.Finish();
    const std::optional<synth::FileExport> fileExport = PollForExport(recorder);
    const std::uint64_t largest = g_largestRequest.load();
    REQUIRE_TRUE(fileExport.has_value());
    std::cout << "  [stop a 1-minute browser take] largest single allocation=" << largest << " bytes, export is "
              << fileExport->bytes.size() << " bytes\n";
    REQUIRE_TRUE(largest <= 64 * 1024);
    // The export is the WAV file: the buffer itself, header and samples.
    REQUIRE_TRUE(fileExport->bytes.size() == 80 + kMinute * 4);
    const ParsedWav wav = ParseWav(fileExport->bytes);
    REQUIRE_TRUE(wav.valid && wav.channels == 2 && wav.dataSizeField == kMinute * 4);
    REQUIRE_TRUE(static_cast<std::int16_t>(LittleEndian(fileExport->bytes, wav.dataOffset, 2)) ==
                 synth_froggers::FloatToPcm16(block.left[0]));
    REQUIRE_TRUE(fileExport->filePath.empty());
}

TEST_CASE(a_browser_take_that_cannot_be_allocated_is_refused) {
    const synth::RuntimeDataPaths paths = UseScratchRuntimeDataPaths("browser_take_no_memory");
    synth_rig::SynthRig<synth_froggers::FroggersApp> rig(/*patchPumpBudgetBlocks=*/64, paths);
    rig.RunBlocks(4);
    synth::ui::Surface& surface = rig.Application().PortableSurface();
    synth_froggers::FroggersApp& app = rig.Application();
    app.SetCaptureMode(FroggersTakeRecorder::Mode::Memory);
    surface.DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kPlay));
    rig.RunBlocks(8);

    // A buffer no machine has: the allocator says no, and nothing aborts.
    constexpr std::size_t kImpossibleFrames = std::size_t{1} << 55;
    REQUIRE_TRUE(!app.ArmRecording(kImpossibleFrames));
    REQUIRE_TRUE(app.RecordRefusalReason() != nullptr);
    REQUIRE_TRUE(std::string(app.RecordRefusalReason()) == "Cannot record: there is not enough memory for a take.");
    REQUIRE_TRUE(!app.RecordArmed());
    rig.RunBlocks(8);  // the app keeps running
    REQUIRE_TRUE(app.RecordedFrameCount() == 0);

    // The next Record press tries again.
    REQUIRE_TRUE(app.ArmRecording(/*capacityFramesOverride=*/100000));
    REQUIRE_TRUE(app.RecordRefusalReason() == nullptr);
    REQUIRE_TRUE(app.RecordArmed());
    surface.DispatchAction(synth::ui::Action::Named(synth_froggers::FroggersActions::kStop));
    rig.RunBlocks(4);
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
    // Every take the tests exported lives under the scratch root; none is kept.
    std::error_code ignored;
    std::filesystem::remove_all(std::filesystem::temp_directory_path() / "froggers-record-to-disk-tests", ignored);
    return failed == 0 ? 0 : 1;
}
