// FroggersTakeTestSinks.hpp -- sinks the take tests share: stand-ins for a disk
// that fills, fails, or stalls, wrapped around the real file sink so the file a
// test reads is a real one. Test-only; nothing ships this header.

#pragma once

#include "FroggersTakeRecorder.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>

namespace synth_froggers_test {

// A latch a test releases to let a held sink call go on.
class Gate {
public:
    void Release() {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            released_ = true;
        }
        cv_.notify_all();
    }
    // Marks the caller as arrived, then holds it until Release().
    void EnterAndWait() {
        std::unique_lock<std::mutex> lock(mutex_);
        entered_ = true;
        cv_.wait(lock, [this] { return released_; });
    }
    // Whether a caller has arrived, read under the lock that marks it.
    bool Entered() {
        const std::lock_guard<std::mutex> lock(mutex_);
        return entered_;
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    bool released_ = false;
    bool entered_ = false;
};

// Wraps the real file sink and refuses once `limitBytes` have been accepted, as
// a full disk does: the bytes up to the limit are taken, the rest are not, and
// the refusal carries `refusal` (DiskFull for a full disk, Failed for any other
// error). With `closeGate`, Close() holds until the gate is released, as a disk
// that is slow to finish does.
class LimitedSink final : public synth_froggers::TakeSink {
public:
    LimitedSink(std::unique_ptr<synth_froggers::TakeSink> inner, std::uint64_t limitBytes,
                synth_froggers::TakeSinkStatus refusal, std::shared_ptr<Gate> closeGate = nullptr)
        : inner_(std::move(inner)), limitBytes_(limitBytes), refusal_(refusal), closeGate_(std::move(closeGate)) {}

    synth_froggers::TakeSinkStatus Append(const std::uint8_t* data, std::size_t size,
                                          std::size_t& accepted) override {
        const std::uint64_t room = limitBytes_ - std::min(limitBytes_, taken_);
        if (size <= room) {
            taken_ += size;
            return inner_->Append(data, size, accepted);
        }
        std::size_t partial = 0;
        inner_->Append(data, static_cast<std::size_t>(room), partial);
        taken_ += partial;
        accepted = partial;
        return refusal_;
    }
    synth_froggers::TakeSinkStatus WriteAt(std::uint64_t offset, const std::uint8_t* data,
                                           std::size_t size) override {
        return inner_->WriteAt(offset, data, size);
    }
    synth_froggers::TakeSinkStatus Truncate(std::uint64_t size) override { return inner_->Truncate(size); }
    synth_froggers::TakeSinkStatus Close() override {
        if (closeGate_ != nullptr) {
            closeGate_->EnterAndWait();
        }
        return inner_->Close();
    }

private:
    std::unique_ptr<synth_froggers::TakeSink> inner_;
    std::uint64_t limitBytes_;
    synth_froggers::TakeSinkStatus refusal_;
    std::shared_ptr<Gate> closeGate_;
    std::uint64_t taken_ = 0;
};

}  // namespace synth_froggers_test
