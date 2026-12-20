#pragma once

// synth_froggers::dsp::SwingClock -- delays the second quarter note of every
// pair. The envelope gate and the stepped random sources read the position
// this returns instead of the clock's own.
//
// Within a pair, with x the clock position (0 to 2 quarter notes) and d the
// swing as a fraction of a quarter note (0 to 0.5):
//
//   x / (1 + d)                  while x < 1 + d
//   1 + (x - (1 + d)) / (1 - d)  after that
//
// so the first beat is on time, the second is d late, and the pair's length
// never changes.

#include <cmath>

namespace synth_froggers::dsp {

// The slider's top, as a fraction of a quarter note. At this value the long
// beat is three times the short one.
inline constexpr float kMaxSwing = 0.5f;

class SwingClock {
public:
    // `quarterNotes` is the clock's position and `swing` the fraction now
    // asked for. A new swing is taken up where a pair starts and held to its
    // end: taking it up inside a pair could move the position back across the
    // second beat and sound it twice.
    double Position(double quarterNotes, float swing) {
        const double pair = std::floor(quarterNotes / 2.0);
        if (!started_ || pair != pair_) {
            started_ = true;
            pair_ = pair;
            swing_ = static_cast<double>(swing);
        }
        if (swing_ == 0.0) {
            return quarterNotes;
        }
        const double start = 2.0 * pair;
        const double x = quarterNotes - start;
        const double second = 1.0 + swing_;
        return start + (x < second ? x / second : 1.0 + (x - second) / (1.0 - swing_));
    }

    // The transport stopped: the next position starts a pair afresh.
    void Reset() { started_ = false; }

private:
    bool started_ = false;
    double pair_ = 0.0;
    double swing_ = 0.0;
};

}  // namespace synth_froggers::dsp
