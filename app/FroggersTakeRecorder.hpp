// FroggersTakeRecorder.hpp -- captures what the operator hears as a stereo,
// 16-bit WAV take. One mechanism on every host: the audio thread copies each
// frame into a lock-free ring holding ten seconds of stereo audio, and a writer
// thread converts it to 16-bit PCM and appends it, behind an 80-byte WAV header
// it keeps true, to a sink. Only the sink differs by host.
//
//   Disk   (standalone): the sink is a file in the take folder. The take has no
//          length limit and uses memory that does not grow with its length.
//   Memory (browser, and so the Android app): the sink is one buffer, sized at
//          arm for the whole take, laid out as the finished WAV file. The take
//          ends when the buffer is full (an hour, or less above 48 kHz), and
//          stopping hands the buffer itself over as the export's bytes.
//
// The audio thread never waits: when the ring is full the take stops and says
// why, and so does a sink that is full or fails.
//
// No JUCE and no host code lives here (check-no-juce): the host saves or
// deletes the file a finished Disk take names, through the FileExport the
// recorder returns. The recorder owns the file until TakeExport() hands it
// over. Destroying the recorder first finishes the take and keeps its file in
// the take folder with its true length, so quitting mid-take keeps the take, as
// a crash does; a take that captured no frame is deleted.
//
// Threads. The audio thread calls PushFrame() once per frame and
// PublishBlock() once per block; everything else is the message thread's,
// and the message thread calls Begin() and Finish() only while the audio
// thread is outside a block (FroggersAppCore's writer handshake).

#pragma once

#include "synth/AppConcepts.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace synth_froggers {

static_assert(std::endian::native == std::endian::little,
              "the take writer stores 16-bit samples in memory order, which is WAV's little-endian order");

// One float sample as 16-bit PCM: clamped to full scale and scaled by 32767
// (not 32768) so +1.0f round-trips exactly and the one negative value 32768
// would otherwise reach needs no rule of its own.
inline std::int16_t FloatToPcm16(float sample) {
    if (std::isnan(sample)) {
        return 0;  // not a number is silence; lround(NaN) is unspecified
    }
    const float clamped = std::clamp(sample, -1.0f, 1.0f);
    return static_cast<std::int16_t>(
        std::clamp(std::lround(clamped * 32767.0f), static_cast<long>(-32768), static_cast<long>(32767)));
}

// --- WAV headers -----------------------------------------------------------

// Bytes of a take's header, which reserves room for RF64's `ds64` chunk.
inline constexpr std::size_t kWavLargeFileHeaderBytes = 80;
// What the RIFF size field counts besides the sample data in the large-file
// header: the file's 80 header bytes less the 8 the field itself does not count.
inline constexpr std::uint64_t kWavLargeFileRiffOverheadBytes = kWavLargeFileHeaderBytes - 8;
inline constexpr std::uint64_t kWavFieldMax = 0xFFFFFFFFull;

// Whether a take holding `dataBytes` of samples no longer fits a plain WAV:
// its RIFF size field, which counts the data and the header after it, would
// wrap 32 bits.
inline constexpr bool WavNeedsRf64(std::uint64_t dataBytes) {
    return dataBytes + kWavLargeFileRiffOverheadBytes > kWavFieldMax;
}

// The 80-byte header for `frames` stereo 16-bit frames, written into `out`;
// returns its length. A take under 4 GB gets a placeholder `JUNK` chunk where
// RF64 keeps its `ds64`, so a take that grows past 4 GB is rewritten in place;
// past 4 GB it is an RF64 header (EBU Tech 3306) whose RIFF and data size
// fields hold 0xFFFFFFFF and whose `ds64` chunk states the true sizes.
// Allocates nothing, so the writer can rewrite it while the take runs.
inline std::size_t WriteWavHeader(std::array<std::uint8_t, kWavLargeFileHeaderBytes>& out, float sampleRate,
                                  std::uint64_t frames) {
    constexpr std::uint16_t kChannels = 2;
    constexpr std::uint16_t kBitsPerSample = 16;
    constexpr std::uint16_t kBlockAlign = kChannels * kBitsPerSample / 8;
    const auto rateHz = static_cast<std::uint32_t>(sampleRate > 0.0f ? sampleRate : 0.0f);
    const std::uint64_t dataBytes = frames * kBlockAlign;
    const bool rf64 = WavNeedsRf64(dataBytes);

    std::size_t length = 0;
    const auto tag = [&out, &length](const char* fourCc) {
        for (int ix = 0; ix < 4; ++ix) {
            out[length++] = static_cast<std::uint8_t>(fourCc[ix]);
        }
    };
    const auto put = [&out, &length](std::uint64_t value, int width) {
        for (int ix = 0; ix < width; ++ix) {
            out[length++] = static_cast<std::uint8_t>((value >> (8 * ix)) & 0xff);
        }
    };

    tag(rf64 ? "RF64" : "RIFF");
    put(rf64 ? kWavFieldMax : kWavLargeFileRiffOverheadBytes + dataBytes, 4);
    tag("WAVE");
    tag(rf64 ? "ds64" : "JUNK");
    put(28, 4);
    if (rf64) {
        put(kWavLargeFileRiffOverheadBytes + dataBytes, 8);  // RIFF size
        put(dataBytes, 8);
        put(frames, 8);  // sample count
        put(0, 4);       // no table entries
    } else {
        put(0, 8);
        put(0, 8);
        put(0, 8);
        put(0, 4);
    }
    tag("fmt ");
    put(16, 4);
    put(1, 2);  // integer PCM
    put(kChannels, 2);
    put(rateHz, 4);
    put(static_cast<std::uint64_t>(rateHz) * kBlockAlign, 4);
    put(kBlockAlign, 2);
    put(kBitsPerSample, 2);
    tag("data");
    put(rf64 ? kWavFieldMax : dataBytes, 4);
    return length;
}

inline std::vector<std::uint8_t> BuildWavHeader(float sampleRate, std::uint64_t frames) {
    std::array<std::uint8_t, kWavLargeFileHeaderBytes> header{};
    const std::size_t length = WriteWavHeader(header, sampleRate, frames);
    return std::vector<std::uint8_t>(header.begin(), header.begin() + static_cast<std::ptrdiff_t>(length));
}

// --- sinks -----------------------------------------------------------------

enum class TakeSinkStatus { Ok, DiskFull, Failed, LimitReached };

// Where a take's bytes go. The writer thread is its only caller. Append()
// adds at the end; WriteAt() replaces bytes already written (the header);
// `accepted` is how many bytes of an Append() the sink took even when it
// reports a failure, so the file can say exactly what it holds; Truncate()
// cuts the file to `size` bytes, which the writer uses to drop the part of a
// frame a failed Append() left.
class TakeSink {
public:
    virtual ~TakeSink() = default;
    virtual TakeSinkStatus Append(const std::uint8_t* data, std::size_t size, std::size_t& accepted) = 0;
    virtual TakeSinkStatus WriteAt(std::uint64_t offset, const std::uint8_t* data, std::size_t size) = 0;
    virtual TakeSinkStatus Truncate(std::uint64_t size) = 0;
    virtual TakeSinkStatus Close() = 0;
};
using TakeSinkFactory = std::function<std::unique_ptr<TakeSink>(const std::filesystem::path&)>;

// How a failed write is reported: a full disk, or its quota, is DiskFull and
// any other error is Failed.
inline TakeSinkStatus TakeSinkStatusForWriteError(int error) {
    if (error == ENOSPC) {
        return TakeSinkStatus::DiskFull;
    }
#ifdef EDQUOT
    if (error == EDQUOT) {
        return TakeSinkStatus::DiskFull;
    }
#endif
    return TakeSinkStatus::Failed;
}

// The real sink: one file, unbuffered, so a full disk is reported by the write
// that met it and not by a later flush.
class FileTakeSink final : public TakeSink {
public:
    explicit FileTakeSink(const std::filesystem::path& path) {
#ifdef _WIN32
        file_ = _wfopen(path.c_str(), L"wb");
#else
        file_ = std::fopen(path.c_str(), "wb");
#endif
        if (file_ != nullptr) {
            std::setvbuf(file_, nullptr, _IONBF, 0);
        }
    }
    FileTakeSink(const FileTakeSink&) = delete;
    FileTakeSink& operator=(const FileTakeSink&) = delete;
    ~FileTakeSink() override { Close(); }

    bool Opened() const { return file_ != nullptr; }

    TakeSinkStatus Append(const std::uint8_t* data, std::size_t size, std::size_t& accepted) override {
        accepted = 0;
        if (file_ == nullptr || !SeekTo(end_)) {
            return TakeSinkStatus::Failed;
        }
        return WriteHere(data, size, &accepted);
    }

    TakeSinkStatus WriteAt(std::uint64_t offset, const std::uint8_t* data, std::size_t size) override {
        if (file_ == nullptr || !SeekTo(offset)) {
            return TakeSinkStatus::Failed;
        }
        return WriteHere(data, size, nullptr);
    }

    TakeSinkStatus Truncate(std::uint64_t size) override {
        if (file_ == nullptr) {
            return TakeSinkStatus::Failed;
        }
        std::fflush(file_);
#ifdef _WIN32
        const bool ok = _chsize_s(_fileno(file_), static_cast<__int64>(size)) == 0;
#else
        const bool ok = ftruncate(fileno(file_), static_cast<off_t>(size)) == 0;
#endif
        position_ = kPositionUnknown;  // the next write seeks
        end_ = std::min(end_, size);
        return ok ? TakeSinkStatus::Ok : TakeSinkStatus::Failed;
    }

    TakeSinkStatus Close() override {
        if (file_ == nullptr) {
            return TakeSinkStatus::Ok;
        }
        const int result = std::fclose(file_);
        file_ = nullptr;
        return result == 0 ? TakeSinkStatus::Ok : TakeSinkStatus::Failed;
    }

private:
    bool SeekTo(std::uint64_t offset) {
        if (position_ == offset) {
            return true;
        }
#ifdef _WIN32
        const bool ok = _fseeki64(file_, static_cast<__int64>(offset), SEEK_SET) == 0;
#else
        const bool ok = fseeko(file_, static_cast<off_t>(offset), SEEK_SET) == 0;
#endif
        if (ok) {
            position_ = offset;
        }
        return ok;
    }

    TakeSinkStatus WriteHere(const std::uint8_t* data, std::size_t size, std::size_t* accepted) {
        errno = 0;
        const std::size_t written = std::fwrite(data, 1, size, file_);
        position_ += written;
        end_ = std::max(end_, position_);
        if (accepted != nullptr) {
            *accepted = written;
        }
        if (written == size) {
            return TakeSinkStatus::Ok;
        }
        return TakeSinkStatusForWriteError(errno);
    }

    std::FILE* file_ = nullptr;
    static constexpr std::uint64_t kPositionUnknown = ~std::uint64_t{0};
    std::uint64_t position_ = 0;  // where the file's write position is
    std::uint64_t end_ = 0;       // how long the file is
};

// A sink on the file at `path`, or null when the file cannot be created.
inline std::unique_ptr<TakeSink> OpenFileTakeSink(const std::filesystem::path& path) {
    auto sink = std::make_unique<FileTakeSink>(path);
    if (!sink->Opened()) {
        return nullptr;
    }
    return sink;
}

// The browser's sink: one buffer, sized at arm for the whole take and laid out as
// the finished WAV file (the header, then the samples), so stopping hands the
// buffer over as the file's bytes with no second copy. It never allocates after
// arm: a write past its capacity takes what fits and reports the limit.
class MemoryTakeSink final : public TakeSink {
public:
    // `buffer` must already have `capacityBytes` reserved.
    MemoryTakeSink(std::vector<std::uint8_t>& buffer, std::size_t capacityBytes)
        : buffer_(buffer), capacity_(capacityBytes) {}

    TakeSinkStatus Append(const std::uint8_t* data, std::size_t size, std::size_t& accepted) override {
        const std::size_t at = buffer_.size();
        accepted = std::min(size, capacity_ - at);
        buffer_.resize(at + accepted);  // within the reserved capacity: no allocation
        std::copy_n(data, accepted, buffer_.begin() + static_cast<std::ptrdiff_t>(at));
        return accepted == size ? TakeSinkStatus::Ok : TakeSinkStatus::LimitReached;
    }
    TakeSinkStatus WriteAt(std::uint64_t offset, const std::uint8_t* data, std::size_t size) override {
        if (offset + size > capacity_) {
            return TakeSinkStatus::Failed;
        }
        if (buffer_.size() < offset + size) {
            buffer_.resize(static_cast<std::size_t>(offset) + size);
        }
        std::copy_n(data, size, buffer_.begin() + static_cast<std::ptrdiff_t>(offset));
        return TakeSinkStatus::Ok;
    }
    TakeSinkStatus Truncate(std::uint64_t size) override {
        if (size < buffer_.size()) {
            buffer_.resize(static_cast<std::size_t>(size));
        }
        return TakeSinkStatus::Ok;
    }
    TakeSinkStatus Close() override { return TakeSinkStatus::Ok; }

private:
    std::vector<std::uint8_t>& buffer_;
    std::size_t capacity_;
};

// --- the recorder ----------------------------------------------------------

class FroggersTakeRecorder {
public:
    enum class Mode { Disk, Memory };
    // Why a take stopped on its own. None while it runs or when the operator
    // stopped it.
    enum class Ending { None, Limit, RingFull, DiskFull, WriteFailed };
    enum class BeginResult { Ok, NoFolder, CannotCreate, OutOfMemory };

    static constexpr double kRingSeconds = 10.0;
    // The longest a Memory take runs, and the most memory its samples may
    // take: above 48 kHz the limit is the whole minutes that fit.
    static constexpr std::uint64_t kMemoryLimitMinutes = 60;
    static constexpr std::uint64_t kMemoryLimitBytes = std::uint64_t{768} * 1024 * 1024;

    // The whole minutes a Memory take may run at `sampleRate`.
    static std::uint64_t MemoryLimitMinutes(float sampleRate) {
        const auto rate = static_cast<std::uint64_t>(sampleRate > 1.0f ? sampleRate : 1.0f);
        const std::uint64_t fitting = kMemoryLimitBytes / (rate * 4) / 60;
        return std::max<std::uint64_t>(1, std::min(kMemoryLimitMinutes, fitting));
    }

    FroggersTakeRecorder() {
#ifdef __EMSCRIPTEN__
        mode_ = Mode::Memory;
#endif
    }
    FroggersTakeRecorder(const FroggersTakeRecorder&) = delete;
    FroggersTakeRecorder& operator=(const FroggersTakeRecorder&) = delete;

    // The note that goes with a take that stopped on its own, as the host
    // shows it beside the saved file. `limitMinutes` is a Memory take's limit.
    static std::string EndingNote(Ending ending, std::uint64_t limitMinutes = 0) {
        switch (ending) {
            case Ending::None: return "";
            case Ending::Limit: return "Recording stopped at the " + std::to_string(limitMinutes) + "-minute limit.";
            case Ending::RingFull: return "Recording stopped: the disk could not keep up.";
            case Ending::DiskFull: return "Recording stopped: the disk is full.";
            case Ending::WriteFailed: return "Recording stopped: the take could not be written.";
        }
        return "";
    }

    // Message thread, with no take in progress. Disk is the default everywhere
    // but the browser build, which defaults to Memory.
    void SetMode(Mode mode) { mode_ = mode; }
    Mode GetMode() const { return mode_; }
    // Where Disk takes are written; empty means a file in the take folder.
    void SetSinkFactory(TakeSinkFactory factory) { sinkFactory_ = std::move(factory); }

    // --- message thread ----------------------------------------------------

    // Starts a take. Disk: a new file in `takesDir`. Memory: a buffer for the
    // take's whole limit, or for `memoryCapacityFrames` frames when that is not
    // 0 (a test's way to bound it).
    BeginResult Begin(float sampleRate, const std::filesystem::path& takesDir,
                      std::size_t memoryCapacityFrames = 0) {
        sampleRate_ = sampleRate;
        lastFrames_ = 0;
        lastEnding_ = Ending::None;
        finishQueued_ = false;
        // A take that was stopped with nothing in it, or never finished, goes.
        active_.reset();
        activeRaw_.store(nullptr, std::memory_order_relaxed);
        std::unique_ptr<Take> take = mode_ == Mode::Memory ? MakeMemoryTake(memoryCapacityFrames)
                                                            : MakeDiskTake(takesDir);
        if (take->result != BeginResult::Ok) {
            return take->result;
        }
        // The header goes first, so a take a crash leaves is a WAV that opens.
        const std::vector<std::uint8_t> header = BuildWavHeader(sampleRate_, 0);
        if (take->sink->WriteAt(0, header.data(), header.size()) != TakeSinkStatus::Ok) {
            return BeginResult::CannotCreate;
        }
        take->sampleRate = sampleRate_;
        take->capacityFrames = std::max<std::size_t>(
            1, static_cast<std::size_t>(std::ceil(kRingSeconds * static_cast<double>(sampleRate_))));
        take->ring.assign(take->capacityFrames * 2, 0.0f);
        take->chunk.assign(kWriterChunkFrames * 2, 0);
        take->thread = std::thread([raw = take.get()] { WriterMain(*raw); });
        activeRaw_.store(take.get(), std::memory_order_relaxed);
        active_ = std::move(take);
        return BeginResult::Ok;
    }

    // The audio thread has left; the take is over. Hands the take to its writer
    // to finish; a take that captured nothing is thrown away instead. Idempotent.
    void Finish() {
        if (finishQueued_) {
            return;
        }
        finishQueued_ = true;
        if (active_ == nullptr) {
            return;
        }
        activeRaw_.store(nullptr, std::memory_order_relaxed);
        lastFrames_ = active_->Held();
        lastEnding_ = static_cast<Ending>(active_->ending.load(std::memory_order_acquire));
        if (active_->publishedHead.load(std::memory_order_acquire) == 0) {
            // Nothing was captured: there is nothing to offer, so the writer
            // ends and the file goes.
            active_.reset();
            return;
        }
        active_->exportName = TodayWavName();
        active_->stopRequested.store(true, std::memory_order_release);
        active_->Wake();
        finishing_.push_back(std::move(active_));
    }

    // True when the take stopped on its own and Finish() has not run.
    bool EndedByItself() const { return !finishQueued_ && GetEnding() != Ending::None; }

    // One finished take, as a file export, in the order the takes finished,
    // or nullopt while none is ready. A Disk take names its file; a Memory
    // take's buffer is moved into the export's bytes.
    std::optional<synth::FileExport> TakeExport() {
        if (finishing_.empty() || !finishing_.front()->done.load(std::memory_order_acquire)) {
            return std::nullopt;
        }
        std::unique_ptr<Take> take = std::move(finishing_.front());
        finishing_.pop_front();
        synth::FileExport fileExport;
        fileExport.fileName = take->exportName;
        fileExport.mediaType = "audio/wav";
        fileExport.note = EndingNote(static_cast<Ending>(take->ending.load(std::memory_order_acquire)),
                                     take->limitMinutes);
        if (take->inMemory) {
            fileExport.bytes = std::move(take->memory);
        } else {
            fileExport.filePath = take->path;
            take->owned = false;  // the host owns the file from here
        }
        return fileExport;
    }

    // Frames the take holds, as of the last published block: those a Memory
    // take could not fit are not counted. Kept after Finish() until the next
    // Begin().
    std::uint64_t Frames() const { return active_ != nullptr ? active_->Held() : lastFrames_; }

    Ending GetEnding() const {
        return active_ != nullptr ? static_cast<Ending>(active_->ending.load(std::memory_order_acquire))
                                  : lastEnding_;
    }

    // Bytes the recorder holds for takes: the ring and the writer's chunk, and
    // a Memory take's buffer. Fixed however long a take runs.
    std::size_t AllocatedBytes() const {
        std::size_t bytes = 0;
        if (active_ != nullptr) {
            bytes += active_->AllocatedBytes();
        }
        for (const std::unique_ptr<Take>& take : finishing_) {
            bytes += take->AllocatedBytes();
        }
        return bytes;
    }
    // The part of AllocatedBytes() that is the take itself: a Memory take's
    // buffer, laid out as its WAV file. A Disk take holds none.
    std::size_t TakeStorageBytes() const { return active_ != nullptr ? active_->memory.capacity() : 0; }

    // Test-facing reads of the ring.
    std::size_t RingCapacityFrames() const { return active_ != nullptr ? active_->capacityFrames : 0; }
    std::size_t RingFramesQueued() const {
        if (active_ == nullptr) {
            return 0;
        }
        const std::uint64_t tail = active_->tail.load(std::memory_order_acquire);
        return static_cast<std::size_t>(active_->publishedHead.load(std::memory_order_acquire) - tail);
    }
    // Writer threads still running, in the take in progress and in those
    // finishing: 0 once every take has been finished and handed over, or
    // thrown away.
    std::size_t LiveWriterThreads() const {
        std::size_t live = 0;
        if (active_ != nullptr && !active_->done.load(std::memory_order_acquire)) {
            ++live;
        }
        for (const std::unique_ptr<Take>& take : finishing_) {
            if (!take->done.load(std::memory_order_acquire)) {
                ++live;
            }
        }
        return live;
    }
    // A test's stand-in for a block caught between its last pushed frame and
    // its publish: called on the audio thread at the start of every
    // PublishBlock(). Set it while no block can be running.
    void SetBeforePublishHook(std::function<void()> hook) { beforePublishHook_ = std::move(hook); }

    // --- audio thread ------------------------------------------------------

    // Adds one frame. Returns false once the take has ended, on this frame or
    // before: the ring was full, or the sink was full or failed. Never waits
    // and never allocates.
    bool PushFrame(float left, float right) {
        Take* take = activeRaw_.load(std::memory_order_relaxed);
        return take != nullptr && PushOne(*take, left, right);
    }

    // Makes the frames pushed so far visible to the writer and to Frames().
    void PublishBlock() {
        if (beforePublishHook_) {
            beforePublishHook_();
        }
        if (Take* take = activeRaw_.load(std::memory_order_relaxed)) {
            take->publishedHead.store(take->head, std::memory_order_release);
        }
    }

    // A block's worth of PushFrame() and PublishBlock(); returns the frames
    // taken. What the audio thread's loop does, in one call for a test.
    std::size_t PushFrames(const float* left, const float* right, std::size_t count) {
        std::size_t accepted = 0;
        while (accepted < count && PushFrame(left[accepted], right[accepted])) {
            ++accepted;
        }
        PublishBlock();
        return accepted;
    }

    ~FroggersTakeRecorder() = default;

private:
    // Frames the writer converts and appends per call; also the size of the
    // one buffer it holds.
    static constexpr std::size_t kWriterChunkFrames = 8192;

    // One take: its sink, its ring and its writer thread.
    struct Take {
        BeginResult result = BeginResult::Ok;
        std::filesystem::path path;  // a Disk take's file
        bool inMemory = false;
        std::vector<std::uint8_t> memory;  // a Memory take's buffer: the WAV file
        std::uint64_t limitFrames = 0;     // a Memory take's capacity; 0 for a Disk take
        std::uint64_t limitMinutes = 0;
        std::unique_ptr<TakeSink> sink;
        float sampleRate = 0.0f;
        std::size_t capacityFrames = 0;
        // Zero-filled when made, on the message thread, so the audio thread
        // never first-touches a page.
        std::vector<float> ring;
        std::vector<std::int16_t> chunk;

        // Audio thread only.
        std::uint64_t head = 0;
        std::uint64_t tailSeen = 0;
        std::size_t writeIndex = 0;

        alignas(64) std::atomic<std::uint64_t> publishedHead{0};
        alignas(64) std::atomic<std::uint64_t> tail{0};
        std::atomic<int> ending{static_cast<int>(Ending::None)};
        std::atomic<bool> stopRequested{false};
        std::atomic<bool> done{false};
        std::atomic<std::uint64_t> framesWritten{0};

        std::mutex wakeMutex;
        std::condition_variable wake;
        std::thread thread;

        // Message thread only.
        std::string exportName;
        bool owned = true;

        std::uint64_t Held() const {
            const std::uint64_t pushed = publishedHead.load(std::memory_order_acquire);
            return limitFrames != 0 ? std::min(pushed, limitFrames) : pushed;
        }

        std::size_t AllocatedBytes() const {
            return ring.capacity() * sizeof(float) + chunk.capacity() * sizeof(std::int16_t) + memory.capacity();
        }

        void Wake() {
            { const std::lock_guard<std::mutex> lock(wakeMutex); }
            wake.notify_one();
        }

        // The first reason a take ended is the one it keeps.
        void End(Ending reason) {
            int expected = static_cast<int>(Ending::None);
            ending.compare_exchange_strong(expected, static_cast<int>(reason), std::memory_order_acq_rel);
        }

        // A take destroyed before the host has it (the app quitting mid-take)
        // is finished like a stop: the writer drains the ring and writes the
        // true length, and the file stays in takes/ as a crash would leave it.
        // Only a take that holds no frame is deleted.
        ~Take() {
            stopRequested.store(true, std::memory_order_release);
            Wake();
            if (thread.joinable()) {
                thread.join();
            }
            sink.reset();
            if (owned && !path.empty() && framesWritten.load(std::memory_order_acquire) == 0) {
                std::error_code ignored;
                std::filesystem::remove(path, ignored);
            }
        }
    };

    static bool PushOne(Take& take, float left, float right) {
        if (take.ending.load(std::memory_order_relaxed) != static_cast<int>(Ending::None)) {
            return false;
        }
        if (take.head - take.tailSeen >= take.capacityFrames) {
            take.tailSeen = take.tail.load(std::memory_order_acquire);
            if (take.head - take.tailSeen >= take.capacityFrames) {
                // Publish what the ring holds before the flag the writer
                // reads, so it drains all of it.
                take.publishedHead.store(take.head, std::memory_order_release);
                take.End(Ending::RingFull);
                return false;
            }
        }
        float* slot = &take.ring[take.writeIndex * 2];
        slot[0] = left;
        slot[1] = right;
        ++take.head;
        if (++take.writeIndex == take.capacityFrames) {
            take.writeIndex = 0;
        }
        return true;
    }

    // The writer thread: drains the ring in chunks to the sink, keeps the
    // header true to within a second, and finishes the take when it is over and
    // the ring is empty.
    static void WriterMain(Take& take) {
        const auto sinkEnded = [&take](TakeSinkStatus status) {
            switch (status) {
                case TakeSinkStatus::DiskFull: take.End(Ending::DiskFull); break;
                case TakeSinkStatus::LimitReached: take.End(Ending::Limit); break;
                default: take.End(Ending::WriteFailed); break;
            }
        };
        const auto patchHeader = [&take]() {
            std::array<std::uint8_t, kWavLargeFileHeaderBytes> header{};
            const std::size_t length =
                WriteWavHeader(header, take.sampleRate, take.framesWritten.load(std::memory_order_relaxed));
            return take.sink->WriteAt(0, header.data(), length);
        };
        const auto framesPerHeaderPatch = static_cast<std::uint64_t>(take.sampleRate);
        std::uint64_t sincePatch = 0;
        bool headerIsLarge = false;  // the header on disk is the RF64 form
        bool failed = false;

        while (true) {
            // Flags first, then the head they were set after.
            const bool stop = take.stopRequested.load(std::memory_order_acquire);
            const bool ringFull = take.ending.load(std::memory_order_acquire) == static_cast<int>(Ending::RingFull);
            const std::uint64_t head = take.publishedHead.load(std::memory_order_acquire);
            const std::uint64_t tail = take.tail.load(std::memory_order_relaxed);
            if (tail < head) {
                const std::size_t at = static_cast<std::size_t>(tail % take.capacityFrames);
                const std::size_t frames = static_cast<std::size_t>(std::min<std::uint64_t>(
                    {head - tail, kWriterChunkFrames, take.capacityFrames - at}));
                const float* source = &take.ring[at * 2];
                for (std::size_t ix = 0; ix < frames * 2; ++ix) {
                    take.chunk[ix] = FloatToPcm16(source[ix]);
                }
                std::size_t accepted = 0;
                const TakeSinkStatus status = take.sink->Append(
                    reinterpret_cast<const std::uint8_t*>(take.chunk.data()), frames * 4, accepted);
                const std::uint64_t acceptedFrames = accepted / 4;
                take.framesWritten.fetch_add(acceptedFrames, std::memory_order_relaxed);
                if (status != TakeSinkStatus::Ok) {
                    sinkEnded(status);
                    failed = true;
                    if (accepted % 4 != 0) {
                        // The sink took part of a frame: the file holds whole frames only.
                        take.sink->Truncate(kWavLargeFileHeaderBytes +
                                            take.framesWritten.load(std::memory_order_relaxed) * 4);
                    }
                    break;
                }
                take.tail.store(tail + frames, std::memory_order_release);
                sincePatch += frames;
                // Once a second, and at once when the take outgrows a plain WAV.
                const bool outgrewPlain =
                    !headerIsLarge && WavNeedsRf64(take.framesWritten.load(std::memory_order_relaxed) * 4);
                if (sincePatch >= framesPerHeaderPatch || outgrewPlain) {
                    sincePatch = 0;
                    headerIsLarge = headerIsLarge || outgrewPlain;
                    const TakeSinkStatus patched = patchHeader();
                    if (patched != TakeSinkStatus::Ok) {
                        sinkEnded(patched);
                        failed = true;
                        break;
                    }
                }
                continue;
            }
            if (stop || ringFull) {
                break;
            }
            std::unique_lock<std::mutex> lock(take.wakeMutex);
            take.wake.wait_for(lock, std::chrono::milliseconds(2));
        }

        // The header states exactly the frames the sink took, including after a
        // failure; a header that cannot be written is one more.
        const TakeSinkStatus patched = patchHeader();
        if (patched != TakeSinkStatus::Ok && !failed) {
            sinkEnded(patched);
        }
        take.sink->Close();
        take.done.store(true, std::memory_order_release);
    }

    static std::string TodayWavName() {
        const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        char dateBuffer[16] = {};
        std::strftime(dateBuffer, sizeof(dateBuffer), "%Y-%m-%d", std::localtime(&now));
        return std::string(dateBuffer) + ".wav";
    }

    // A path in `takesDir` no file already holds, so a take a crash left
    // behind is never overwritten.
    static std::filesystem::path NewTakePath(const std::filesystem::path& takesDir) {
        const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        char stamp[32] = {};
        std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", std::localtime(&now));
        std::filesystem::path path = takesDir / (std::string("take-") + stamp + ".wav");
        for (int suffix = 2; std::filesystem::exists(path); ++suffix) {
            path = takesDir / (std::string("take-") + stamp + "-" + std::to_string(suffix) + ".wav");
        }
        return path;
    }

    // A take whose sink is a file in `takesDir` (or the test's stand-in). Its
    // `result` says why it could not be made.
    std::unique_ptr<Take> MakeDiskTake(const std::filesystem::path& takesDir) const {
        auto take = std::make_unique<Take>();
        if (sinkFactory_ == nullptr && takesDir.empty()) {
            take->result = BeginResult::NoFolder;
            return take;
        }
        std::error_code ec;
        std::filesystem::create_directories(takesDir, ec);
        if (ec) {
            take->result = BeginResult::CannotCreate;
            return take;
        }
        take->path = NewTakePath(takesDir);
        take->sink = sinkFactory_ ? sinkFactory_(take->path) : OpenFileTakeSink(take->path);
        if (take->sink == nullptr) {
            take->result = BeginResult::CannotCreate;
        }
        return take;
    }

    // A take whose sink is one buffer for its whole limit. Allocating it is
    // asked of the allocator in a way that answers no instead of aborting (a
    // `new` that cannot be satisfied aborts where C++ exceptions are off, as in
    // the browser build), then done for real, so a take too big for the memory
    // that is left is refused, not fatal.
    std::unique_ptr<Take> MakeMemoryTake(std::size_t capacityFrames) const {
        auto take = std::make_unique<Take>();
        take->inMemory = true;
        take->limitMinutes = MemoryLimitMinutes(sampleRate_);
        take->limitFrames = capacityFrames != 0
            ? capacityFrames
            : take->limitMinutes * 60 * static_cast<std::uint64_t>(sampleRate_);
        const std::uint64_t bytes = kWavLargeFileHeaderBytes + take->limitFrames * 4;
        void* probe = bytes <= std::numeric_limits<std::size_t>::max()
            ? ::operator new(static_cast<std::size_t>(bytes), std::nothrow)
            : nullptr;
        if (probe == nullptr) {
            take->result = BeginResult::OutOfMemory;
            return take;
        }
        ::operator delete(probe);
        try {
            take->memory.reserve(static_cast<std::size_t>(bytes));
        } catch (const std::bad_alloc&) {
            take->result = BeginResult::OutOfMemory;
            return take;
        }
        take->sink = std::make_unique<MemoryTakeSink>(take->memory, static_cast<std::size_t>(bytes));
        return take;
    }

    Mode mode_ = Mode::Disk;
    TakeSinkFactory sinkFactory_;
    std::function<void()> beforePublishHook_;
    float sampleRate_ = 48000.0f;

    // Message thread.
    bool finishQueued_ = true;  // true until a take begins
    std::uint64_t lastFrames_ = 0;
    Ending lastEnding_ = Ending::None;

    // activeRaw_ is the audio thread's way to the take: written by the
    // message thread only while the audio thread is outside a block.
    std::unique_ptr<Take> active_;
    std::atomic<Take*> activeRaw_{nullptr};
    std::deque<std::unique_ptr<Take>> finishing_;
};

}  // namespace synth_froggers
