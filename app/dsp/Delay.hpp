#pragma once

// synth_froggers::dsp::{DelayParams, StereoDelay, MapRowsToDelayParams} --
// a **copy** of the cited Froggers formulas -- read directly from
// the frozen source before porting, not from memory.
//
// CORRECTED SCOPE: an
// earlier draft claimed 8 of 9 Delay-page params had no frozen original
// because it searched only src/core/. A full original exists in
// the retired simulator's DelayState.hpp + StereoDelay.hpp (absent from src/core/ because
// the delay is a feature only the retired simulator and desktop app had -- the Daisy firmware never shipped it).
// All nine params are ported here. Process() below is not fully so: its
// per-term capacity bounds (the base and Spread clamps against the
// forward reach, `capacity`), its Ping-pong crossing and input steering and its
// Shift stage (DelayShifter) have no counterpart in the frozen source, which had no
// capacity guard and drove cross-feed from its width and width-balance knobs
// directly. All are authored here; everything else on this page is either ported verbatim as
// described above or, where noted at its own site, measured and tuned for
// this app.
//
// Ported from:
//   - the retired simulator's StereoDelay.hpp (whole file) -- DelayParams, WetPair (renamed
//     DelayWetPair to avoid any collision), and StereoDelay::{setSampleRate,
//     clearBuffers, process, toReverbMono, readAt, writeSample, wrapIndex,
//     advanceWrite}, verbatim.
//   - the retired simulator's f236915^:sim/DelayState.hpp:165-198 (processInsert) -- specifically the
//     row -> DelayParams mapping at :180-186 (dtim/dsnd/dfbk/dwid/ddet/
//     dmod/dmix <- rows 0-6) and the Color/Halo folding at :187-193
//     (`params.ddet = clamp(0.5*(ddet+color))`,
//     `params.dmod = clamp(0.5*(dmod+halo))`, folded under
//     `m_useV2Layout` -- this app WAS the V2 layout, so the fold applied
//     unconditionally at the time of this port), plus the final
//     `delay.process(bumpIn, params)` /
//     `delay.toReverbMono(bumpIn, wet, params.dmix)` call shape at :196-198.
//     REMOVED since: the fold no longer exists anywhere in this
//     file -- Detune/Color/Halo (rows 4/7/8) are retired/renamed to
//     Freeze/Reverse blend/Diffusion (FroggersParameters.hpp) and every row
//     maps to its own DelayParams field. See MapRowsToDelayParams below for
//     the current, fold-free mapping.
//
// NOT ported (deliberately): the rest
// of DelayState -- knob smoothing (RuntimeParam `smoothed[]`), mod-source /
// mod-depth routing (`modSource`, `modDepth`, `blendKnob`), the fuego
// cascade (`blendRow`/`Fuegoize`/`V2FuegoStack` -- Fuegoize.hpp already
// ported Fuegoize itself as its own standalone unit; the seam that applies
// it is out of scope here), crispy-row handling, and randomize/sanitize
// machinery (`randomizeKnobs`, `randomizeMod`, `clearModRoutesForIndex`,
// `sanitizeModSources`). Sheaf's parameter model and the app-tier fuego-
// application seam already own all of that -- this port is the AUDIO path
// only: the row ->
// DelayParams mapping and StereoDelay itself (the Color/Halo fold this
// paragraph originally described was removed -- see the
// "REMOVED since" note above).

#include "DspMath.hpp"
#include "Drive.hpp"    // dsp::SampleRateReducer and its knob map, for the Crush knob (see StereoDelay::SetCrush below).
#include "FilterFx.hpp"
#include "Limiter.hpp"
#include "RecoveryTier.hpp"  // dsp::DynamicWatchedBuffer, the delay lines.
#include "StereoField.hpp"  // dsp::DelayDiffuser and StereoSample, shared with dsp::Reverb (dsp/Reverb.hpp).

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <vector>

namespace synth_froggers::dsp {

// Answers the question "why can't we just have limiters for reverb
// and delay?"
// Tuning for `StereoDelay::wetLimiterL`/`wetLimiterR`
// below, a per-channel pair of `dsp::OutputLimiter` instances (dsp/
// Limiter.hpp) inserted on the WET tap (`dL`/`dR`), strictly AFTER the
// feedback loop's own `WriteSample` calls -- so the loop keeps writing the
// unlimited value (the in-loop `PadeSaturator::Saturate` bound,
// `|inSignal| + fbk`, is completely untouched) and only what ESCAPES this
// stage toward Reverb/the master limiter gets bounded further.
//
// Chosen BY MEASUREMENT (scratch harness driving this exact struct with
// dtim swept from 0.0 to 1.0, dfbk pinned to 1.0 -> fbk clamps to 0.98,
// dsnd=1.0, the old Stereo width at 0.3 (the right channel later by 0.3 of the offset's full
// range, which is Spread at 0.35 now), sustained full-scale input, 20000 samples per point --
// not by analogy to the master limiter: analogy-picked constants have been
// measured wrong before in this codebase):
//
//   - Starting point was the master's own tuning (threshold 0.9, attack
//     1ms, release 100ms). It is NOT sufficient: at the shortest reachable
//     delay time (dtim=0 -> ~48-sample round trip at 48kHz), the raw wet
//     tap rises from 0 to its ~1.96 per-sample bound (`inputAmplitude +
//     fbk`) within about 100 samples (~2ms) -- far faster than a 1ms
//     attack's own time constant can track -- and the 1ms-attack limiter's
//     own transient overshoot measured 1.673412, comfortably past the 1.0
//     ceiling. This is the delay's own version of the Filter page's own
//     finding (FilterFx.hpp):
//     "sustained material" is true of the STEADY STATE but the ONSET at
//     minimum delay time is a fast transient, not a slow swell, so a slow
//     attack under-reacts to it exactly like a slow attack under-reacted
//     to the Filter page's own per-sample-random height steps.
//   - kDelayWetLimiterThreshold (0.9): kept AT the master's own value (not
//     lowered) -- measurement (below) shows the attack alone, not the
//     threshold, is what needs to move; this stage still "catches first"
//     because it sits upstream of Reverb and the master in the signal
//     path (FroggersAppCore.hpp's `delay_.Process` runs before
//     `reverb_.Process` and before `SanitizeOutputSample`), so by the time
//     the master ever sees this signal it has already been reduced here.
//   - kDelayWetLimiterAttackSeconds (2 microseconds): sweeping attack alone
//     (threshold 0.9, release 100ms fixed) across dtim in {0, 0.02, 0.05,
//     0.1, 0.3, 1.0} found the worst-case (always at dtim=0, the fast-
//     round-trip extreme) crosses under the 1.0 ceiling between 2.5us
//     (1.000113) and 2.0us (0.999999); 2 microseconds sits just past that
//     crossing with a working margin, and going faster still (1.5us:
//     0.999998, 1.0us: 0.999998) buys nothing further -- the curve has
//     already flattened at the DesiredMagnitude asymptote for this bound,
//     so 2us is the measured knee, not an arbitrary small number.
//   - kDelayWetLimiterReleaseSeconds (100ms, matches the master): the
//     worst-case transient overshoot above is entirely an ATTACK-side
//     effect (a fast-rising raw signal outrunning the envelope's fall);
//     release governs recovery afterward, not this peak, and 100ms is the
//     same "gain reduction that does not pump" value this codebase has
//     already accepted for that job (dsp::OutputLimiter::kDefaultReleaseSeconds,
//     dsp::kFilterOutputLimiterReleaseSeconds) -- reused rather than a fresh number
//     invented where the measurement gave no reason to move it.
// Retargeted from 0.9 to 0.72, preserving the ORIGINAL
// threshold/ceiling ratio (0.9/1.0 == 0.72/0.80) rather than picking a
// round number, so this stage's measured knee (attack/release above) keeps
// its character instead of being re-tuned by accident. 0.9 was strictly
// below kSharedCeiling (1.0) but is ABOVE the retargeted kStageCeiling
// (0.80) -- the negative-headroom exponential-amplifier trap the
// static_assert below exists to catch -- so it comes down in this same edit.
inline constexpr float kDelayWetLimiterThreshold = 0.72f;
inline constexpr float kDelayWetLimiterCeiling = kStageCeiling;
// See dsp::OutputLimiter::kDefaultThreshold's own static_assert
// (dsp/Limiter.hpp).
static_assert(kDelayWetLimiterThreshold < kDelayWetLimiterCeiling,
              "threshold must stay strictly below ceiling; a negative headroom turns "
              "DesiredMagnitude into an exponential amplifier -- see dsp/Limiter.hpp");
inline constexpr float kDelayWetLimiterAttackSeconds = 2.0e-6f;   // 2 microseconds -- see comment above.
inline constexpr float kDelayWetLimiterReleaseSeconds = kSharedReleaseSeconds;  // shared; see Limiter.hpp.

// The wet-level follower `StereoDelay::wetAuthority` reads (decides how much
// of the dry signal Wet/dry is allowed to remove) is `dsp::WetAuthorityFollower`
// (Drive.hpp), shared with `dsp::Reverb::wetAuthority` -- one definition for
// both stages' attack/release coefficients and full-authority level, so
// Reverb's own Send shares this exact protection rather than a second copy
// that happens to agree. See that struct's own header comment (Drive.hpp)
// for the tuning
// derivation.

// the retired simulator's f236915^:sim/StereoDelay.hpp:10-19, plus three fields added later that
// are not present in that frozen source -- see each field's own comment.
struct DelayParams
{
    float dtim = 0.0f;
    float dsnd = 0.0f;
    float dfbk = 0.0f;
    // Spread (slot 4), bipolar: at 0.5, noon, both channels read at the
    // Delay time. Below noon the right channel reads later, so the image
    // leans left; above, the left reads later and it leans right. Either
    // end delays the later channel by 0.35 of the Delay time
    // (StereoDelay::Process).
    float dwid = 0.5f;
    float dfrz = 0.0f;  // Freeze (slot 5, was Detune/ddet). Lengthens the
                        // repeats toward a slow fade, easing new input down over its last quarter --
                        // see StereoDelay::FreezeFeedback and FreezeInputGain below.
    bool dfrzLatched = false;  // The Freeze button: a permanent hold, past the knob's own
                                // ceiling. NOT part of the row -> DelayParams mapping below;
                                // FroggersAppCore sets it from the button.
    float dshf = 0.0f;  // Shift (slot 6). How far StereoDelay's DelayShifter
                        // replaces the tap with its raised copy -- see StereoDelay::Process() below.
    float dmix = 0.0f;
    float drev = 0.0f;  // Reverse blend (slot 7, was Color). Drives
                        // StereoDelay's one DelayReverser, shared by both channels, on the wet tap -- see
                        // StereoDelay::Process() below.
    float ddif = 0.0f;  // Diffusion (slot 8, was Halo). Drives StereoDelay's
                        // per-channel DelayDiffuser on the wet tap -- see StereoDelay::Process() below.
};

// the retired simulator's f236915^:sim/StereoDelay.hpp:21-25 (WetPair). The same shape the
// rest of the chain now carries, so it is that type under its own name rather
// than a second declaration of it.
using DelayWetPair = StereoSample;

// (Reverse Blend, Delay slot 7, this
// file's DelayParams::drev comment): the backward-travelling read into the
// SAME delay lines the forward taps read, plus the crossfade state that
// declicks its wrap. ONE instance serves both channels
// (StereoDelay::reverser, StereoDelay::ApplyReverse). Shape follows
// dsp::DelayDiffuser (dsp/StereoField.hpp)'s precedent for a helper struct --
// Reset()/StateFinite()/StateMagnitude().
//
// UNLIKE DelayDiffuser, this struct's own state is read AGES, not retained
// audio samples -- there is no history array to scan, because the reverse
// read comes straight out of StereoDelay's lineL/lineR (already covered by
// StereoDelay::StateFinite()'s/StateMagnitude()'s own scans).
// StateMagnitude() below is therefore a liveness signal for this struct's
// OWN direct use by tests -- see StereoDelay::StateMagnitude()'s own comment
// for why it is deliberately NOT folded into that aggregate.
struct DelayReverser
{
    // How many samples behind the write head the primary pointer reads.
    // Grows by TWO every call (StereoDelay::ApplyReverse): the pointer steps
    // back one sample while the write head steps forward one, which is what
    // makes the read travel BACKWARD through history. Kept as an age, not an
    // absolute buffer position, so a read that would pass the line's oldest
    // sample is visible as a number rather than hidden by the write head's
    // own wraparound. Reset() sets -1 so the first call reads at age 1, the
    // freshest committed sample.
    float age = -1.0f;
    // Plain elapsed-sample counter since the current sweep started,
    // incremented by exactly one every call -- it times the wrap crossfade
    // (the sweep covers one window of history, then wraps).
    float elapsed = 0.0f;
    // Wrap-declick crossfade state ("not optional garnish... what makes
    // the control shippable"). `fading` is true only while a freshly-armed
    // sweep (fadeAge) is being blended in against the outgoing one (age);
    // both ages advance every call while fading -- same unconditional-advance
    // rule as `age`/`elapsed` above.
    float fadeAge = 0.0f;
    float fadeGain = 0.0f;
    bool fading = false;

    void Reset()
    {
        age = -1.0f;
        elapsed = 0.0f;
        fadeAge = 0.0f;
        fadeGain = 0.0f;
        fading = false;
    }

    bool StateFinite() const
    {
        return std::isfinite(age) && std::isfinite(elapsed) && std::isfinite(fadeAge) && std::isfinite(fadeGain);
    }

    // Liveness signal for this struct's own direct use by tests (see this
    // struct's header comment) -- `elapsed` is the simplest field
    // guaranteed to grow away from Reset()'s 0.0f the moment ApplyReverse
    // is called at all, so it alone is sufficient to prove the pointer is
    // being advanced (the same kind of check
    // stereo_delay_diffusion_state_tracks_the_signal_while_ddif_is_zero
    // does for Diffusion).
    float StateMagnitude() const { return std::fabs(elapsed); }
};

// Shift and Harmony (Delay slots 6 and 11): raises both channels' taps in
// pitch by a ratio from 1 to 7/4. Each channel's tap is written to a short
// buffer of its own, and a read head sweeps from one window behind the newest
// sample toward it, gaining `ratio - 1` samples per sample -- that slope is the
// pitch. Near the newest sample a second head starts a fresh sweep and the two
// crossfade.
//
// ONE SET OF HEADS SERVES BOTH CHANNELS, so left and right always sweep
// together and Spread at noon gives two identical channels however it got
// there.
//
// The fade rules keep every read between the newest sample and the oldest the
// buffer holds, for any ratio and any change of ratio or window at any sample:
//   - a fade starts while the outgoing head can still afford all of it at the
//     STEEPEST slope, because the ratio can rise during the fade;
//   - its length is fixed when it starts, and no second fade starts until it
//     ends. DelayReverser above recomputes its length every sample, which
//     would break this, so the two do not share fade code.
struct DelayShifter
{
    static constexpr float kMaxWindowSeconds = 0.05f;
    static constexpr float kFadeSeconds = 0.005f;
    static constexpr float kSteepestFall = 0.75f;  // ratio 7/4, Harmony's top.

    DynamicWatchedBuffer bufferL;
    DynamicWatchedBuffer bufferR;
    float sampleRate = 48000.0f;
    float maxWindow = 0.0f;
    std::size_t writePos = 0;
    // Ages in samples behind the newest one. `age` is the sounding head;
    // `fadeAge` is the head fading in, meaningful only while `fading`.
    float age = 0.0f;
    float fadeAge = 0.0f;
    bool fading = false;
    int fadeLength = 0;
    int fadeLeft = 0;
    // Where the blend sits, following the target at no more than its full
    // travel in kFadeSeconds. The Freeze latch is an unsmoothed switch, and an
    // unlimited blend would write that step into a loop that is amplifying.
    float blend = 0.0f;

    void Configure(float hz)
    {
        sampleRate = hz;
        maxWindow = kMaxWindowSeconds * hz;
        // The oldest read interpolates between floor(age) and floor(age) + 1
        // samples back.
        const std::size_t size = static_cast<std::size_t>(std::floor(maxWindow)) + 2;
        bufferL.Resize(size);
        bufferR.Resize(size);
        Reset();
    }

    void Reset()
    {
        bufferL.Clear();
        bufferR.Clear();
        writePos = 0;
        age = maxWindow;
        fadeAge = 0.0f;
        fading = false;
        fadeLength = 0;
        fadeLeft = 0;
        blend = 0.0f;
    }

    bool StateFinite() const
    {
        return std::isfinite(age) && std::isfinite(fadeAge) && std::isfinite(blend) && bufferL.AllFinite() &&
               bufferR.AllFinite();
    }

    float StateMagnitude() const { return std::max(bufferL.Magnitude(), bufferR.Magnitude()); }

    // Replaces `tapL`/`tapR` with the blend of each tap and its raised copy.
    // The heads advance on every call, at blend 0 too, so raising Shift never
    // plays stale audio. The ends return the tap itself and the raised copy
    // itself: exact by the branch, not by trusting cos and sin to land on 0.
    // `delaySamples` is the earlier channel's; the other's is never shorter,
    // so a window of half of it fits both.
    // Returns the most the blend can return over its largest input: 1 at either
    // end, cos + sin of the blend angle between them, reached when a tap and its
    // raised copy line up. The feedback loop counts it (FeedbackLoopTerm).
    float Process(float& tapL, float& tapR, float delaySamples, float ratio, float blendTarget)
    {
        bufferL.Write(writePos, tapL);
        bufferR.Write(writePos, tapR);

        StereoSample raised{Read(bufferL, age), Read(bufferR, age)};
        if (fading)
        {
            const float gain =
                fadeLength > 0 ? static_cast<float>(fadeLength - fadeLeft) / static_cast<float>(fadeLength) : 1.0f;
            raised.l = raised.l * (1.0f - gain) + Read(bufferL, fadeAge) * gain;
            raised.r = raised.r * (1.0f - gain) + Read(bufferR, fadeAge) * gain;
        }
        Advance(ratio - 1.0f, std::min(delaySamples * 0.5f, maxWindow));
        writePos = writePos + 1 < bufferL.size() ? writePos + 1 : 0;

        const float maxStep = 1.0f / (kFadeSeconds * sampleRate);
        blend += std::min(maxStep, std::max(-maxStep, blendTarget - blend));
        if (blend <= 0.0f)
        {
            return 1.0f;
        }
        if (blend >= 1.0f)
        {
            tapL = raised.l;
            tapR = raised.r;
            return 1.0f;
        }
        const WetDryGains gains = EqualPowerWetDry(blend, /*minDryLevel=*/0.0f);
        tapL = tapL * gains.dry + raised.l * gains.wet;
        tapR = tapR * gains.dry + raised.r * gains.wet;
        return gains.dry + gains.wet;
    }

private:
    float Read(const DynamicWatchedBuffer& buffer, float readAge) const
    {
        const float whole = std::floor(readAge);
        const float frac = readAge - whole;
#if defined(FROGGERS_DSP_CHECKS)
        assert(readAge >= 0.0f);
        assert(whole + 2.0f <= static_cast<float>(buffer.size()));
#endif
        const std::size_t back = static_cast<std::size_t>(whole);
        const std::size_t newer = writePos >= back ? writePos - back : writePos + buffer.size() - back;
        const std::size_t older = newer > 0 ? newer - 1 : buffer.size() - 1;
        return buffer[newer] * (1.0f - frac) + buffer[older] * frac;
    }

    // Moves the heads on by one sample. `fall` is the current slope.
    void Advance(float fall, float window)
    {
        if (fading && fadeLeft == 0)
        {
            age = fadeAge;
            fading = false;
        }
        if (!fading)
        {
            const float nominal = std::floor(std::min(kFadeSeconds * sampleRate, window / (2.0f * kSteepestFall)));
            // Outside the window only when the delay time has just shortened.
            if (age <= window && age > kSteepestFall * (nominal + 1.0f))
            {
                age -= fall;
                return;
            }
            fadeLength = static_cast<int>(std::min(nominal, std::floor(age / kSteepestFall)));
            fadeLeft = fadeLength;
            fadeAge = window;
            fading = true;
        }
        if (fadeLeft > 0)
        {
            age -= fall;
            fadeAge -= fall;
            --fadeLeft;
        }
    }
};

// the retired simulator's f236915^:sim/StereoDelay.hpp:27-157 (StereoDelay), verbatim.
struct StereoDelay
{
    static constexpr float kMaxDelaySeconds = 2.0f;
    static constexpr size_t kMaxDelaySamples = 384000;

    // The longest delay a forward read may ask for at a given rate, in
    // samples. Tests that need to know how far back a forward read reaches
    // derive it from here rather than recomputing the formula beside it.
    static size_t CapacityForSampleRate(float rate)
    {
        const size_t samples = std::min(kMaxDelaySamples, static_cast<size_t>(std::ceil(kMaxDelaySeconds * rate)));
        return samples < 4 ? size_t{4} : samples;
    }

    // The line length SetSampleRate allocates for a given rate, in samples:
    // twice the forward reach, plus a few samples. A reverse sweep one
    // delay time long reads audio up to two delay times old (ApplyReverse),
    // so the line holds two of the longest delay; the extra samples cover
    // the sweep's last few reads past that (kReverseOvershootSamples) and
    // the interpolating read's own edge (kReverseEdgeSamples).
    static size_t LineLengthForSampleRate(float rate)
    {
        return 2 * CapacityForSampleRate(rate) +
               static_cast<size_t>(kReverseOvershootSamples + kReverseEdgeSamples);
    }

    // Per-channel wet-output limiters (see this file's header comment,
    // above the struct, for the tuning derivation). Per-channel, not one
    // instance driven by max(|dL|,|dR|): the codebase's own established
    // idiom for a two-instance choice is per-unit/per-channel independence
    // (mirrors `outputLimiter_`/`filterChain_.outputLimiter` being separate,
    // independently-configured instances rather than a single shared one,
    // dsp/Limiter.hpp's own header comment on why one shared-tuning instance
    // was wrong for two different jobs). Concretely for THIS stage: the two
    // channels reach these limiters however Spread's read-time offset,
    // Ping-pong's crossing, Reverse Blend and Diffusion happen to have left
    // them, and at Ping-pong's top a repeat sits on one channel while the
    // other is quiet. A linked (max-driven) limiter would instead force BOTH
    // channels to duck whenever EITHER one alone crossed threshold, which is exactly
    // the whole-mix-ducking failure mode this stage exists to eliminate, just
    // narrowed from "the whole mix" to "the whole delay stage" -- a smaller
    // version of the same mistake. Per-channel keeps each channel's own
    // reduction tied to its own excess only, matching how every other
    // per-stage limiter in this codebase (`outputLimiter`, `outputLimiter_`)
    // is scoped to exactly the signal it bounds and nothing wider.
    OutputLimiter wetLimiterL;
    OutputLimiter wetLimiterR;
    // One follower for both channels: it tracks `monoWet`, the value
    // `AdvanceWetLevel` passes each sample, so the measurement costs one fabs, one
    // compare, one multiply-add and one float of state per sample rather than
    // a pair of followers on a value nothing else needs. `WetAuthorityFollower`
    // (Limiter.hpp) is the same unit `dsp::Reverb::wetAuthority` owns.
    WetAuthorityFollower wetAuthority;

    // (Delay slot 9, "Feedback drive" / "FbDr"): the knob's gain, 0.25 to 4.
    // FeedbackLoopTerm() below says what the loop does with it, DriveWet()
    // what the wet output does. Default 1.0f (unity): neither is driven.
    float fbDrive = 1.0f;

    // (Delay slot 10, "Feedback tone" / "FbTn"): per-channel damping of
    // the delayed sound, ahead of both the wet output and the loop (Process). Default alpha 1.0f (bypass, exact identity -- see
    // FrogBlock::SetTone's own comment, Drive.hpp, for why alpha==1.0f is
    // an exact bypass rather than an approximation).
    OnePoleLowPass fbToneL{1.0f};
    OnePoleLowPass fbToneR{1.0f};

    // (Delay slot 12, "Ping-pong" / "PONG"): how far each repeat crosses
    // to the other channel on its way back into the lines, and how much of
    // the fresh input the right line is denied (Process). Default 0.0f:
    // no crossing and both lines fed alike.
    float pong = 0.0f;

    // The Freeze button's fade, 0 released to 1 held (Process).
    float latchPosition = 0.0f;

    // (Delay slot 13, "Crush" / "Crsh"): crushes the delayed sound, ahead of
    // both the wet output and the loop (Process), with dsp::SampleRateReducer
    // AS-IS (Drive.hpp) rather than a hand-rolled copy. Default freq 1.0f -- SampleRateReducer::Process's own
    // `freq >= 1.0f` branch returns input unchanged, an exact bypass ("no
    // crushing") for any instance that never calls SetCrush.
    SampleRateReducer crushL{/*freq=*/1.0f};
    SampleRateReducer crushR{/*freq=*/1.0f};

    // (Delay slot 8, "Diffusion"):
    // per-channel three-section Schroeder allpass cascade applied to the
    // wet tap (see Process() below, applied to dL/dR strictly BEFORE
    // wetLimiterL/R -- once per repeat, not once per round trip; NOT
    // inside the feedback loop, a deliberate placement choice -- see
    // Process()'s own comment at that call site).
    DelayDiffuser diffuserL;
    DelayDiffuser diffuserR;

    // Coefficient requirement: a = ddif * kDiffusionCoeffScale.
    // The bound is enforced BY THIS MAPPING -- 0.7 sits comfortably inside
    // DriveBlendPhase's own 0.98 margin (Drive.hpp:
    // `0.98f * (2.0f*phaseKnob01 - 1.0f)` -> the open interval (-0.98,
    // 0.98), this codebase's established allpass stability margin), so for
    // any ddif in the knob's own [0,1] range, |a| <= 0.7 stays strictly
    // inside the unit circle by construction, not by an unenforced comment.
    static constexpr float kDiffusionCoeffScale = 0.7f;

    // (Delay slot 7, "Reverse blend"): ONE backward sweep serves both
    // channels, timed from the earlier channel's delay time; the channel
    // Spread delays reads the same sweep older by its offset (ApplyReverse
    // below). Two sweeps, one per channel, drifted apart whenever the
    // channels' times differed, and stayed apart after Spread returned to
    // noon -- the same reason DelayShifter serves both channels with one set
    // of heads. Applied to the forward taps dL/dR immediately after the
    // forward reads and BEFORE the feedback write (see that call site).
    DelayReverser reverser;

    // (Delay slots 6 and 11, "Shift" / "Harmony"): applied to the taps after
    // Reverse blend and before the feedback write, so each repeat is raised
    // again. `harmonyRatio` defaults to the registered knob's centre.
    DelayShifter shifter;
    float harmonyRatio = 1.375f;

    // The wrap-declick crossfade
    // duration. "A few ms, sample-rate scaled" -- 5ms sits in that range and
    // is clamped to at
    // most half the current reverse window in ApplyReverse below, so it
    // never exceeds the sweep it is meant to smooth even at the shortest
    // reachable delay time (baseSeconds floors at 0.001s, i.e. 48 samples
    // at 48kHz -- shorter than one un-clamped 5ms fade).
    static constexpr float kReverseWrapCrossfadeSeconds = 0.005f;

    // How many samples short of the line's full length a reverse read may
    // reach: the interpolating read touches the sample one newer than its
    // floor, and the slot at writePos still holds the oldest sample until
    // this call's write replaces it.
    static constexpr float kReverseEdgeSamples = 8.0f;

    // How far past twice the sweep's window a reverse read's age can get at
    // steady settings: the crossfade into the next sweep starts on a whole
    // sample and keeps the outgoing sweep running until its gain, stepped
    // in floating point, reaches one.
    static constexpr float kReverseOvershootSamples = 8.0f;

    // How fast the Freeze button closes over the knobs. Pressed mid-note without
    // a fade, the cut would be caught in the line and click on every lap.
    static constexpr float kFreezeLatchFadeSeconds = 0.005f;

    // Feedback's cap, and the most a pass may return once Feedback drive is
    // past its centre (FeedbackLoopTerm). One value for both, so turning
    // Feedback drive up can never sustain the loop where Feedback alone could not.
    static constexpr float kMaxFeedback = 0.98f;

    // The effective feedback `k` once Shift's peak gain `t` (DelayShifter::
    // Process) counts toward the cap: the loop multiplies by this where it would
    // multiply by `k`. At t == 1 it is exactly `k`. Feedback alone keeps its own
    // value until `k * t` would pass kMaxFeedback; where Freeze or the latch has
    // taken `k` above that, the pair returns `k`, as Freeze itself asks.
    static float FeedbackCountingShift(float k, float t)
    {
        return k <= kMaxFeedback ? std::min(k, kMaxFeedback / t) : k / t;
    }

    // The loop's fed-back term for one channel: `k` the effective feedback
    // after Freeze and FeedbackCountingShift, `g` Feedback drive's gain, `x` the
    // delayed signal, `t` Shift's peak gain.
    // openspec/specs/froggers-sheaf-parameter-model/spec.md, "Feedback drive
    // cannot make the Delay loop sustain itself".
    //   - g <= 1: k * Saturate(g * x), the loop as it always was, bit for bit.
    //   - g > 1: the gain into Saturate rises only while k * t * gain stays at or
    //     below kMaxFeedback; the rest of g (the ratio g / gain, 1 to 4) blends
    //     a hard clip into the curve, at most halfway (owner, 2026-12-16), at
    //     the same level. Saturate and the clamp both return no more than
    //     their input in size, so a pass returns at most k * t * gain times what
    //     went into the line: never more than kMaxFeedback while Feedback alone sets k.
    //     Freeze taking k above kMaxFeedback leaves gain at 1, so Freeze's own
    //     gain is untouched and the knob only shapes the curve.
    // Saturate's +-1 ceiling bounds the term by k at every setting, so the
    // line still never takes more than `|inSignal| + k`.
    static float FeedbackLoopTerm(float k, float g, float x, float t)
    {
        if (g <= 1.0f) {
            return k * PadeSaturator::Saturate(g * x);
        }
        const float gain = k > 0.0f ? std::max(1.0f, std::min(g, kMaxFeedback / (k * t))) : g;
        const float bend = 0.5f * std::min((g / gain - 1.0f) / 3.0f, 1.0f);
        const float y = gain * x;
        return k * ((1.0f - bend) * PadeSaturator::Saturate(y) + bend * std::max(-1.0f, std::min(1.0f, y)));
    }

    // Feedback drive on the wet output, `g` its gain: nothing at or below the
    // centre, then a blend toward Saturate(g * x) scaled so full scale stays full
    // scale. That curve never lies below `x` up to full scale, so turning the knob
    // up cannot turn a repeat down, and it needs no Feedback to be heard.
    static float DriveWet(float g, float x)
    {
        if (g <= 1.0f) {
            return x;
        }
        const float b = (g - 1.0f) / 3.0f;
        return (1.0f - b) * x + b * PadeSaturator::Saturate(g * x) / PadeSaturator::Saturate(g);
    }

    // How far Freeze has gone from lengthening the repeats to holding them, 0 to
    // 1: nothing up to kFreezeHoldStart, everything at the top. Process() moves
    // the loop from the processed repeat to the line's own sound by this much, so
    // a held sound is not worn down by the saturator, Feedback drive, Feedback
    // tone, Crush or Reverse on every pass; they then shape only what is heard.
    static constexpr float kFreezeHoldStart = 0.75f;
    static float FreezeHold(float freeze)
    {
        return std::max(0.0f, (freeze - kFreezeHoldStart) / (1.0f - kFreezeHoldStart));
    }

    // The most the Freeze KNOB lets a pass return, for repeats `seconds` apart.
    // The knob is a very long repeat, not a permanent one: at its top a held
    // sound loses 6 dB every kFreezeHalvingSeconds at Delay times up to about 0.65 s,
    // however short, and less above.
    // Only the Freeze button holds for good (Process). The floor keeps the top
    // above Feedback's own cap at the longest ones.
    static constexpr float kFreezeHalvingSeconds = 30.0f;
    static constexpr float kFreezeCeilingFloor = 0.985f;
    static float FreezeCeiling(float seconds)
    {
        return std::max(kFreezeCeilingFloor, std::exp2(-seconds / kFreezeHalvingSeconds));
    }

    // The Freeze knob's whole feedback mapping, in one place, so Process() below
    // and the tests exercise the SAME arithmetic. `ceiling` is FreezeCeiling's.
    // It takes no fbDrive: turning Freeze up raises the feedback at every
    // Feedback drive setting. Each property is pinned by a test:
    //   - never falls as `freeze` rises over [0,1], at any `fbk`
    //   - exactly `fbk` at freeze == 0
    //   - reaches `ceiling`, below 1, at freeze == 1
    static float FreezeFeedback(float fbk, float freeze, float ceiling)
    {
        return fbk + (ceiling - fbk) * freeze;
    }

    // How much of the incoming sound the lines take: all of it up to
    // kFreezeHoldStart. Past it, it falls just as fast as the rising feedback
    // `fbEff` piles repeats up (repeats of gain k settle at a power of
    // 1 / (1 - k * k)), so what you play stays level to the end of the travel and
    // slowly replaces what is held. `fbk` is Feedback's own value.
    static float FreezeInputGain(float fbk, float freeze, float ceiling, float fbEff)
    {
        if (freeze <= kFreezeHoldStart) {
            return 1.0f;
        }
        const float start = FreezeFeedback(fbk, kFreezeHoldStart, ceiling);
        return std::sqrt((1.0f - fbEff * fbEff) / (1.0f - start * start));
    }

    // f236915^:sim/StereoDelay.hpp:33-40 (clearBuffers).
    void ClearBuffers()
    {
        lineL.Clear();
        lineR.Clear();
        writePos = 0;
        lastWet = {};
        // Cleared with the line it measures: a recovered unit whose follower
        // still held the level of the audio that faulted would grant Wet/dry
        // authority over a path that is now empty. Defaults to 0.0f (a
        // just-cleared wet path has earned nothing) -- see
        // WetAuthorityFollower::Reset's own comment (Limiter.hpp) for why that
        // default differs for `dsp::Reverb`.
        wetAuthority.Reset();
        latchPosition = 0.0f;
        // The wet limiters carry their own per-sample `envelope` state
        // (dsp::OutputLimiter::Process), so a buffer clear -- whether the
        // Stop-transport reset or Tier 1 fault recovery via Reset() below --
        // must reset them too, the same way it resets `lastWet` above. Not
        // load-bearing for post-Stop silence (a reduced-gain envelope only
        // ever multiplies toward zero, never away from it, and the lines
        // are already zeroed), but keeps this unit in a single deterministic
        // state after a clear.
        wetLimiterL.Reset();
        wetLimiterR.Reset();
        // Same "must reset them too" rationale as the wet limiters
        // just above -- the tone filter and crush stage are recursive
        // state sitting inside the loop this clear is meant to silence.
        fbToneL.output = 0.0f;
        fbToneR.output = 0.0f;
        crushL.Reset();
        crushR.Reset();
        // Same "must reset them too" rule this function's own
        // header comment states -- the diffuser's three sections per
        // channel are new recursive state (each section's M-sample
        // xHistory/yHistory) sitting on the wet tap this clear is meant to
        // silence.
        diffuserL.Reset();
        diffuserR.Reset();
        // Same "must reset them too" rule this function's own
        // header comment states -- the reverse pointer's position, elapsed
        // counter and wrap-crossfade state are new recursive state sitting
        // on the wet tap this clear is meant to silence.
        reverser.Reset();
        // Same rule -- the shifter's buffers hold audio from inside the loop.
        shifter.Reset();
    }

    // (Tier 1 recovery, app/FroggersAppCore.hpp): a thin name
    // alias, not a new implementation -- delegates straight to the existing
    // ClearBuffers() above so RecoverIfNonFinite<Unit>() (FroggersAppCore.hpp)
    // can call a uniform Reset() across every recoverable unit without a
    // special case for this one's differently-named method.
    void Reset() { ClearBuffers(); }

    // dsp::StereoDelay::Process() has an early-return guard
    // (`p.dsnd <= 0.0001f`) that most patches take, since Send defaults to
    // 0 -- but once Send is nonzero this unit is just as exposed to
    // upstream-fault cascades as dsp::Reverb (ReadAt/WriteSample have no
    // finiteness guard of their own), so it gets the same Tier 1 coverage.
    bool StateFinite() const
    {
        if (!std::isfinite(lastWet.l) || !std::isfinite(lastWet.r) ||
            !wetAuthority.StateFinite())
        {
            return false;
        }
        // The wet limiters' own `envelope` state participates in this
        // unit's aggregate finiteness the same way every other member here
        // does -- `RecoverIfNonFinite(delay_)` (FroggersAppCore.hpp) calls
        // this StateFinite()/the Reset() above uniformly across the whole
        // unit, so a poisoned limiter envelope must be visible here rather
        // than needing its own separate top-level recovery call.
        if (!wetLimiterL.StateFinite() || !wetLimiterR.StateFinite())
        {
            return false;
        }
        // Same "aggregate finiteness" rule the wetLimiter check
        // above already follows -- the diffuser's own history buffers must
        // be visible here too.
        if (!diffuserL.StateFinite() || !diffuserR.StateFinite())
        {
            return false;
        }
        // Same "aggregate finiteness" rule the diffuser check just
        // above already follows -- the reverse pointer's own position/
        // elapsed/crossfade state must be visible here too.
        if (!reverser.StateFinite())
        {
            return false;
        }
        // Same rule -- the shifter's heads, and its buffers' own counts.
        if (!shifter.StateFinite())
        {
            return false;
        }
        // The lines' own counts, not a walk of seconds of buffer: see
        // dsp::WatchedBuffer (dsp/RecoveryTier.hpp).
        return lineL.AllFinite() && lineR.AllFinite();
    }

    // Read-only diagnostic,
    // NOT wired into RecoverPoisonedUnitState's Tier 2 (this unit stays
    // Tier-1-only, per the comment above StateFinite() -- a BIBO-stable
    // feedback loop can legitimately settle to a large-but-finite steady
    // state under sustained loud input, so the fault-recovery ceiling used
    // for the other ten units would misfire here). Exists so the Stop-flush
    // measurement harness can tell "cleared once and stayed clear" apart
    // from "cleared once, then refilled by a still-ringing upstream unit"
    // -- mirrors dsp::Comb::StateMagnitude()'s own shape (scan the
    // recirculating line, the unit's actual memory).
    float StateMagnitude() const
    {
        float magnitude = std::max(std::fabs(lastWet.l), std::fabs(lastWet.r));
        for (const float sample : lineL)
        {
            magnitude = std::max(magnitude, std::fabs(sample));
        }
        for (const float sample : lineR)
        {
            magnitude = std::max(magnitude, std::fabs(sample));
        }
        // Fold the diffuser's own history into this unit's
        // aggregate magnitude, same idiom as lineL/lineR just above.
        magnitude = std::max(magnitude, std::max(diffuserL.StateMagnitude(), diffuserR.StateMagnitude()));
        // The shifter's buffers hold audio at the line's own scale too.
        magnitude = std::max(magnitude, shifter.StateMagnitude());
        // reverser's own StateMagnitude() is DELIBERATELY NOT
        // folded in here, unlike the diffuser just above -- the diffuser's
        // StateMagnitude() scans retained AUDIO SAMPLES (same scale as
        // lineL/lineR, so std::max-ing them together is meaningful), while
        // DelayReverser::StateMagnitude() reports its `elapsed` sample
        // counter, which counts up to the sweep's length -- hundreds of
        // thousands of samples at long Delay times -- folding
        // it into a std::max() with actual sample magnitudes would make
        // this function report a large "magnitude" from a properly-silent
        // unit any time Reverse Blend had run since the last clear, which
        // would break the Stop-flush harness's own "cleared once and
        // stayed clear" use of this function (this struct's own header
        // comment). See DelayReverser's header comment for where its
        // StateMagnitude() IS used instead (directly, by tests).
        return magnitude;
    }

    // f236915^:sim/StereoDelay.hpp:42-56 (setSampleRate). This
    // struct's
    // only production caller is FroggersAppCore::PrepareToPlay()
    // (delay_.SetSampleRate(sampleRate_)), which validates the host's
    // sample rate ONCE before any downstream use -- so `hz` here is always
    // already positive, and a defensive `44100.0f` re-guard here would be
    // unreachable. The bare `sampleRate = 44100.0f`
    // member default (this struct's `sampleRate` field, declared near its
    // other members below) is a different concern -- a harmless
    // pre-`SetSampleRate()` placeholder; every caller already calls
    // SetSampleRate() before Process() (see the wetLimiter configuration a
    // few lines below this method for that citation), so it is never
    // observably read unconfigured -- and is left as is.
    void SetSampleRate(float hz)
    {
        sampleRate = hz;
        capacity = CapacityForSampleRate(sampleRate);
        lineLength = LineLengthForSampleRate(sampleRate);
        lineL.Resize(lineLength);
        lineR.Resize(lineLength);
        writePos = 0;
        // The wet limiters' attack/release coefficients are sample-
        // rate-dependent (dsp::OutputLimiter::Configure), so they are
        // (re)configured here, the one place a real sample rate is known --
        // every caller of this struct (production's `delay_.SetSampleRate`
        // in FroggersAppCore::PrepareToPlay(), and every DSP-parity test
        // that constructs a StereoDelay) already calls SetSampleRate()
        // before ever calling Process(), so there is no path that reaches
        // the limiter unconfigured.
        wetLimiterL.Configure(sampleRate, kDelayWetLimiterThreshold, kDelayWetLimiterCeiling,
                               kDelayWetLimiterAttackSeconds, kDelayWetLimiterReleaseSeconds);
        wetLimiterR.Configure(sampleRate, kDelayWetLimiterThreshold, kDelayWetLimiterCeiling,
                               kDelayWetLimiterAttackSeconds, kDelayWetLimiterReleaseSeconds);
        // Same reason as the limiters immediately above: this is the one place
        // a real sample rate is known.
        wetAuthority.Configure(sampleRate);
        // Section delay lengths (4.7ms/12.3ms/21.1ms) are converted
        // to samples here, the one place a real sample rate is known --
        // same rationale as the wetLimiter Configure calls just above.
        diffuserL.SetSampleRate(sampleRate);
        diffuserR.SetSampleRate(sampleRate);
        // Sizes the shifter's buffers for this rate and clears them.
        shifter.Configure(sampleRate);
        // DelayReverser carries no sample-rate-dependent
        // configuration of its own (its window length is derived fresh
        // from timeL/timeR every Process() call, the same way the forward
        // tap's own delay time already is) -- but the lines were just
        // resized and `writePos` reset to 0, so the reverser's ages and sweep
        // timing describe audio that is no longer there; they restart here
        // with the lines.
        reverser.Reset();
    }

    // ExpMapCompute range [0.25, 4.0] -- the SAME idiom already
    // established in this codebase for a "drive" pre-gain into a saturator
    // (FilterFxChain's Comb Drive, FroggersAppCore.hpp, Filter slot
    // 7), reused rather than a fresh range invented for the same concept.
    // Default knob 0.5f reproduces fbDrive == 1.0f exactly (unity):
    // ExpMapCompute(0.25,4,0.5) == 0.25*sqrt(16) == 1.0.
    void SetFeedbackDrive(float knob01) { fbDrive = ExpMapCompute(0.25f, 4.0f, knob01); }

    // The SAME control as the Drive page's Tone, so the same map: both read
    // DspMath.hpp's ToneAlphaFromKnob, which is where the range and the
    // reason for its floor live. Every pass round the loop goes through this
    // filter again, so its darkening compounds across repeats -- which makes an inaudibly low floor worse here than on a
    // through-signal, not better.
    void SetFeedbackTone(float knob01)
    {
        const float alpha = ToneAlphaFromKnob(knob01, sampleRate);
        fbToneL.alpha = alpha;
        fbToneR.alpha = alpha;
    }

    // (Delay slot 11, "Harmony" / "Harm"): the ratio Shift raises a repeat by,
    // linear in the knob. 1 at the floor, exactly 11/8 at the centre, 7/4 at
    // the top, so harmonics 8 to 14 fall at equal distances along the travel.
    void SetHarmony(float knob01) { harmonyRatio = 1.0f + DelayShifter::kSteepestFall * knob01; }

    // Identity map, clamped to [0, 1]. Pong touches only the feedback
    // crossing and the right line's share of the input (Process), never a
    // read time, so it cannot move a read toward the end of the line.
    void SetPong(float knob01) { pong = std::min(std::max(knob01, 0.0f), 1.0f); }

    // The same map as the Drive page's SRR 1 and SRR 2 (ReducerFreqFromKnob,
    // Drive.hpp), which is an exact bypass at the default knob 0.
    void SetCrush(float knob01)
    {
        const float freq = ReducerFreqFromKnob(knob01, sampleRate);
        crushL.SetFreq(freq);
        crushR.SetFreq(freq);
    }

    // f236915^:sim/StereoDelay.hpp:58-101 (process).
    DelayWetPair Process(float bumpIn, const DelayParams& p)
    {
        if (p.dsnd <= 0.0001f || capacity == 0)
        {
            lastWet = {};
            // Send is off, so Wet/dry goes inert regardless of what the line
            // still holds: the follower's TARGET drops at once rather than
            // tracking the decaying tail. The follower itself keeps running,
            // so what an operator hears is a fade at the release constant, not
            // a cut. This is why the update is reached on this path at all --
            // an early return that skipped it would freeze authority at
            // whatever the last fed sample left behind.
            AdvanceWetLevel(0.0f);
            return lastWet;
        }

        const float baseSecondsRaw = ExpMapCompute(0.001f, kMaxDelaySeconds, p.dtim);
        const float capacitySeconds = static_cast<float>(capacity) / sampleRate;
        // Two terms feed the read time, bounded against capacity in this
        // order. The base term is bounded first, at its own computation site,
        // so the Spread bound after it works against a non-negative remainder
        // by construction. Reading exactly capacitySeconds is correct and
        // needs no headroom: the line is twice that long and more
        // (LineLengthForSampleRate), so that sample is still held.
        const float baseSeconds = std::min(baseSecondsRaw, capacitySeconds);
        // Spread is bipolar around noon: `spreadSide` runs -1 to 1, its size
        // times 0.35 of baseSeconds is how much later the later channel
        // reads, and its sign says which channel that is (below noon the
        // right, above it the left). The min() is what keeps the later read
        // in bounds, against whatever of `capacity` the base term above has
        // not already spent. At noon `spreadSide` is exactly 0, so both
        // channels read at baseSeconds.
        const float spreadSide = 2.0f * p.dwid - 1.0f;
        const float spreadSecondsRaw = std::fabs(spreadSide) * baseSeconds * 0.35f;
        const float maxSpreadSeconds = std::max(0.0f, capacitySeconds - baseSeconds);
        const float spreadSeconds = std::min(spreadSecondsRaw, maxSpreadSeconds);
        const float earlierSeconds = std::max(0.001f, baseSeconds);
        const float laterSeconds = std::max(0.001f, baseSeconds + spreadSeconds);
        float timeL = spreadSide > 0.0f ? laterSeconds : earlierSeconds;
        float timeR = spreadSide < 0.0f ? laterSeconds : earlierSeconds;
        // ReadAt wraps a request longer than the line modulo the line and
        // returns a short, wrong lag rather than failing. The two bounds
        // above keep these reads within `capacity`, and ApplyReverse's
        // sizing of the line relies on that: its oldest steady read is
        // timeL + timeR in samples. The parity suite samples the reachable knob grid; this
        // holds for every caller and every knob combination. It proves the
        // read stays in range, not that the bounds compute the right value.
        // Compiled only where FROGGERS_DSP_CHECKS is defined -- app/Makefile
        // passes it to every test and check binary it builds -- and by no
        // shipping build. A bare assert would not give that: the browser
        // build compiles without NDEBUG, so it would abort the audio
        // worklet on a violation instead of playing a wrong lag.
#if defined(FROGGERS_DSP_CHECKS)
        assert(timeL <= capacitySeconds);
        assert(timeR <= capacitySeconds);
#endif

        float dL = ReadAt(timeL, lineL);
        float dR = ReadAt(timeR, lineR);
        // What Freeze loops (FreezeHold): the line's own sound, on whole
        // samples, because interpolating again on every pass would dull it.
        const float heldL = std::max(-1.0f, std::min(1.0f, ReadAt(std::round(timeL * sampleRate) / sampleRate, lineL)));
        const float heldR = std::max(-1.0f, std::min(1.0f, ReadAt(std::round(timeR * sampleRate) / sampleRate, lineR)));

        // (Reverse Blend, Delay slot 7): a second, backward-
        // travelling read, one sweep shared by both channels (`reverser`,
        // ApplyReverse below), blended against the forward tap read just
        // above. Placement is deliberate -- immediately after the forward
        // reads and BEFORE the feedback write below, so both the
        // feedback path and the wet output see the SAME blended dL/dR from
        // here on; Diffusion (further below) therefore diffuses
        // whatever Reverse Blend already produced, not the raw forward tap.
        //
        // THE REVERSE TAP RUNS UNCONDITIONALLY, and only its OUTPUT is
        // branched -- the same postflight-fix shape this file already
        // carries for Diffusion (see that comment further below).
        // ApplyReverse both advances the backward pointer/wrap-crossfade
        // and returns this sample's reverse-tap value, so neither ever
        // goes stale while drev sits at its 0.0f default -- the same defect
        // class already guarded for Diffusion, guarded here the same way.
        //
        // Exactness at the default is preserved by the output branch
        // below, not by relying on `dL*(1-0)+reverse*0` to happen to be
        // exact -- "guaranteed rather than argued," the same rule
        // Diffusion's own call site states for the identical reason.
        const StereoSample reverseTap = ApplyReverse(timeL, timeR);
        const float revBlendedL = dL * (1.0f - p.drev) + reverseTap.l * p.drev;
        const float revBlendedR = dR * (1.0f - p.drev) + reverseTap.r * p.drev;
        dL = (p.drev == 0.0f) ? dL : revBlendedL;
        dR = (p.drev == 0.0f) ? dR : revBlendedR;

        // (Shift, Delay slot 6, and Harmony, slot 11): raises the blended taps,
        // reversed or not, so the feedback path and the wet output both carry
        // the raised repeat and the next pass raises it again. Ahead of the
        // in-loop saturator, whose bound on the write below therefore still
        // holds. Freeze, by knob or button, fades the stage out, so a held loop keeps its pitch instead of climbing.
        const float freeze = std::min(std::max(p.dfrz, 0.0f), 1.0f);
        // The Freeze button overrides the knob and goes past its ceiling. `latch`
        // runs from the knob's own state, 0, to the button's, 1.
        const float latchStep = 1.0f / (kFreezeLatchFadeSeconds * sampleRate);
        latchPosition += std::min(latchStep, std::max(-latchStep, (p.dfrzLatched ? 1.0f : 0.0f) - latchPosition));
        const float latch = latchPosition;
        const float shiftFade = (1.0f - freeze) * (1.0f - latch);
        const float shiftPeak =
            shifter.Process(dL, dR, std::min(timeL, timeR) * sampleRate, harmonyRatio, p.dshf * shiftFade);

        // (Crush, slot 13, then Feedback tone, slot 10): on the delayed sound
        // itself, so the wet output carries both from the first repeat, at any
        // Feedback, and the loop compounds them on every later one. Both bypass
        // exactly at their defaults (see the field comments above).
        dL = fbToneL.Process(crushL.Process(dL));
        dR = fbToneR.Process(crushR.Process(dR));

        const float fbk = std::min(std::max(p.dfbk, 0.0f), kMaxFeedback);
        const float send = std::min(std::max(p.dsnd, 0.0f), 1.0f);
        const float inSignal = bumpIn * send;

        // ("delay is the
        // only unsaturated feedback stage"): `dL`/`dR` are unbounded reads
        // off the delay line (ReadAt), so the pre-fix
        // `inSignal + dL * fbk` fed a linear, unsaturated loop -- steady
        // state `in*send/(1-fbk)`, 50x input at fbk's 0.98 clamp. Wraps the
        // fed-back term in the SAME PadeSaturator::Saturate the comb's own
        // loop already uses (`Comb::Process` above, FilterFx.hpp -- reused,
        // not reimplemented), applied to the tapped signal before
        // the feedback-gain multiply, exactly mirroring `feedback *
        // Saturate(filter.Process(tapped))`. `Saturate` clamps to +-1
        // unconditionally, so at Ping-pong 0 a line can never take more than
        // `|inSignal| + fbk` regardless of how many round trips have
        // already run -- a per-sample bound, not just a steady-state one.
        //
        // (Feedback drive): FeedbackLoopTerm, above. It never scales
        // Saturate's output, so the line stays within `|inSignal| + fbEff`
        // at every Feedback drive setting, Ping-pong at 0.
        //
        // (Freeze, Delay slot 5): two quantities change at the write below:
        // how much of the input the lines take (FreezeInputGain, above, an
        // exact 1.0f at freeze==0), and fbk's own effective value.
        //
        // The knob never mentions `fbDrive`: what Feedback drive does to the loop
        // afterwards is its own business, as for every other value in it.
        //
        // The button is not the knob at its top. The knob stops at
        // FreezeCeiling, so its repeats still fade and still let new sound in;
        // the button returns everything, takes in nothing, and loops the line's
        // own sound alone, so what it caught stays until it is released.
        const float ceiling = FreezeCeiling(std::min(timeL, timeR));
        const float knobFeedback = FreezeFeedback(fbk, freeze, ceiling);
        const float fbEff = knobFeedback + (1.0f - knobFeedback) * latch;
        const float loopFeedback = FeedbackCountingShift(fbEff, shiftPeak);
        const float loopL = FeedbackLoopTerm(loopFeedback, fbDrive, dL, shiftPeak);
        const float loopR = FeedbackLoopTerm(loopFeedback, fbDrive, dR, shiftPeak);
        // Ping-pong (slot 12): the delay's input is mono, so with both lines fed
        // alike, crossing the repeats would swap two equal signals and do nothing
        // audible. Raising it keeps the input off the right line and sends the
        // left line's repeat there at full level instead, so one sound is heard
        // left then right at any Feedback. The way back costs Feedback twice, once
        // in the loop term and once here, so a round trip of two delay times fades
        // as much as two repeats do at 0. `shiftPeak` is divided out of the copy
        // sent right, because that crossing has no loop term to count it.
        // No setting returns more than kMaxFeedback of what entered the pair with
        // Freeze at 0 (openspec/specs/froggers-sheaf-parameter-model/spec.md,
        // "Feedback drive cannot make the Delay loop sustain itself").
        // At 0 every added term is an exact zero and every factor an exact 1.0f,
        // and each write stays one expression, so the compiler fuses the input's
        // multiply the same way at every setting.
        const float inputGain = FreezeInputGain(fbk, freeze, ceiling, knobFeedback) * (1.0f - latch);
        const float stay = 1.0f - pong;
        float backL = stay * loopL + pong * fbEff * loopR;
        float backR = stay * loopR + pong * std::max(-1.0f, std::min(1.0f, dL / shiftPeak));
        const float knobHold = FreezeHold(freeze);
        const float hold = knobHold + (1.0f - knobHold) * latch;
        if (hold > 0.0f) {
            backL += hold * (fbEff * (stay * heldL + pong * heldR) - backL);
            backR += hold * (fbEff * (stay * heldR + pong * heldL) - backR);
        }
        WriteSample(inSignal * inputGain + backL, lineL);
        WriteSample(inSignal * (inputGain * std::sqrt(1.0f - pong * pong)) + backR, lineR);
        AdvanceWrite();

        // The loop write above already committed using the
        // UNLIMITED `dL`/`dR` taps -- the in-loop saturator alone still
        // governs the loop's own dynamics/persistence, unaffected.
        // `wetLimiterL`/`wetLimiterR` are applied strictly AFTER
        // that write, to what actually ESCAPES this stage toward
        // `ToStereo`/Reverb/the master limiter, so a hot delay tail no
        // longer forces the downstream chain (Reverb, then the master) to
        // duck around it. See this file's header comment (above the struct)
        // for the tuning and its measurement.
        // (Diffusion, Delay slot 8): applied to dL/dR here -- AFTER
        // the feedback loop's WriteSample/AdvanceWrite calls above (which
        // already committed using the unlimited taps, an established
        // split) and BEFORE wetLimiterL/R just below. Applying
        // it at this exact point means diffusion smears the wet tap ONCE
        // per repeat, equally for every repeat, rather than compounding
        // once per round trip the way an in-loop placement would (a
        // different, rejected control -- see the SchroederAllpassSection/
        // DelayDiffuser header comments in dsp/StereoField.hpp for the full rationale); the
        // existing wet limiters still bound whatever escapes afterward,
        // unchanged.
        //
        // THE DIFFUSER RUNS UNCONDITIONALLY, and only its OUTPUT is branched
        // (a postflight fix -- the original wrote
        // `(p.ddif == 0.0f) ? dL : ApplyDiffusion(...)`, which skipped the
        // CALL and therefore never advanced the sections' xHistory/yHistory
        // while Diffusion sat at its default). Frozen history is stale
        // history: each section holds up to kSection3BaseSeconds (21.1 ms)
        // of it, so re-engaging Diffusion replayed audio captured at
        // whenever the knob was last nonzero. `ddif` is an ordinary page
        // parameter and therefore a modulation TARGET like the other 83, so
        // a source sweeping it across zero would have frozen and thawed that
        // stale content at audio rate -- not merely a knob-turn click.
        //
        // Exactness at the default is preserved by the output branch below
        // rather than by skipping the work: at ddif==0 the coefficient `a`
        // is 0, so each section degenerates to a pure M-sample delay whose
        // history tracks the real signal, and `dry*1 + diffused*0`
        // compares equal to `dry` regardless. The branch keeps that equality
        // guaranteed rather than argued.
        //
        // Equal power, because the smeared copy does not line up with the plain
        // one: a linear blend of the two drops 3 dB half way. The top needs its
        // own case (EqualPowerWetDry's own comment, Limiter.hpp).
        const WetDryGains diffusion =
            p.ddif >= 1.0f ? WetDryGains{0.0f, 1.0f} : EqualPowerWetDry(p.ddif, /*minDryLevel=*/0.0f);
        const float diffusedWetL = ApplyDiffusion(diffuserL, dL, p.ddif, diffusion);
        const float diffusedWetR = ApplyDiffusion(diffuserR, dR, p.ddif, diffusion);
        const float diffusedL = (p.ddif == 0.0f) ? dL : diffusedWetL;
        const float diffusedR = (p.ddif == 0.0f) ? dR : diffusedWetR;

        // (Feedback drive, again): on what is heard, so the first repeat carries
        // it. The loop's own drive is in the write above.
        lastWet.l = wetLimiterL.Process(DriveWet(fbDrive, diffusedL));
        lastWet.r = wetLimiterR.Process(DriveWet(fbDrive, diffusedR));
        // Forms `monoWet`, the value `AdvanceWetLevel` advances the follower
        // with, so one follower serves both channels and measures the value
        // the crossfade actually mixes in.
        AdvanceWetLevel(std::fabs((lastWet.l + lastWet.r) * 0.5f));
        return lastWet;
    }

    // Thin name alias over WetAuthorityFollower::Advance (Limiter.hpp) --
    // called from both of Process()'s exits, which is what makes Send-off a
    // target change rather than a frozen follower.
    void AdvanceWetLevel(float target) { wetAuthority.Advance(target); }

    // How much of Wet/dry's travel the wet path has earned: proportional to
    // the level it holds, saturating where this stage stops getting louder.
    float WetAuthority() const { return wetAuthority.Authority(); }

    DelayWetPair GetLastWet() const { return lastWet; }

    // f236915^:sim/StereoDelay.hpp:108-113 (toReverbMono).
    // Crossfades the dry signal against the wet PAIR and keeps the pair. This
    // used to fold to mono here, which spent the whole stereo delay -- two
    // lines, a cross-feed, per-channel limiters -- and threw the result away
    // on the next line, leaving the Spread control unable to widen
    // anything.
    //
    // Scaled by what the wet path actually holds, so the control cannot trade
    // the instrument away for a processed signal that is not there. Reads
    // follower state rather than updating it, which is what lets this stay
    // const; Process() owns the update.
    //
    // The dry source is mono (everything upstream of this stage is a single
    // float), so it feeds both channels equally and the image comes entirely
    // from the wet pair.
    StereoSample ToStereo(float bumpIn, DelayWetPair wet, float dmix) const
    {
        const float mix = std::min(std::max(dmix, 0.0f), 1.0f) * WetAuthority();
        // Equal-power crossfade, not linear: a linear `(1-mix)*dry + mix*wet`
        // only holds level when the two legs are correlated, and here they
        // are not -- the wet path is a delayed, filtered, cross-fed copy of
        // the same signal, largely uncorrelated with dry at the frequencies
        // that matter. MEASURED worst dip across the control's whole travel
        // under the old linear law: -4.92 dB at 220 Hz, -6.50 dB at 440 Hz,
        // -16.53 dB at 880 Hz. cos/sin quadrant weights hold level regardless
        // of that correlation, the same fix dsp::DriveBlendPhase::Process
        // (Drive.hpp) already applies to the Drive page's own Wet/Dry.
        //
        // theta is capped at acos(kMinDryLevel) rather than a full quarter
        // turn (dsp::kMinDryLevel's own comment, Limiter.hpp), so mix == 1.0
        // reaches this stage's dry floor, not silence -- the dry signal's
        // own gain never drops below kMinDryLevel no matter where Wet/dry
        // sits.
        //
        // The law itself lives in dsp::EqualPowerWetDry (Limiter.hpp), shared
        // with the Drive page, whose only difference from this one is the
        // floor it passes. A nonzero floor is also why this page needs no
        // exact case at the top of its travel: thetaMax sits well short of
        // pi/2, the one place std::cos stops landing on an exact value. The
        // zero endpoint the helper does hold exactly, because mix == 0 has to
        // return `bumpIn` bit-for-bit here and an existing pin depends on it.
        const WetDryGains gains = EqualPowerWetDry(mix, kMinDryLevel);
        const float dryGain = gains.dry;
        const float wetGain = gains.wet;
        const float dry = dryGain * bumpIn;
        return {dry + wetGain * wet.l, dry + wetGain * wet.r};
    }

private:
    // f236915^:sim/StereoDelay.hpp:116-124 (readAt). NOTE: before `writePos` has advanced past
    // `delaySamples` (i.e. during the first ~delaySamples calls after
    // construction/clear), `readPos` is negative, and casting a negative
    // float straight to `size_t` is a negative-float-to-unsigned
    // conversion the standard leaves unspecified/UB when the value is out
    // of range -- identical to the retired simulator's frozen f236915^:sim/StereoDelay.hpp:120.
    //
    // FIX, NOT A REPRODUCTION: as
    // with DigitalReorganizer::Process (Drive.hpp), there is no correct
    // frozen reference to port here instead -- the retired simulator's frozen StereoDelay.hpp
    // hits the identical UB, so carrying it forward would have no parity
    // value. The intended behavior during warm-up (documented above as
    // "confirmed harmless on this target -- correct silence, since the
    // still-unwritten region of the buffer is zero-filled") is made
    // portable and well-defined by flooring and wrapping the index in a
    // signed integral domain *before* ever narrowing to `size_t`, instead
    // of relying on this target's incidental truncating-cast-of-negative-
    // float-saturates-to-0 behavior. For any `readPos >= 0` (the
    // already-well-defined case) `static_cast<long long>(floorPos)` equals
    // the original `static_cast<size_t>(readPos)` exactly (both truncate
    // toward zero for non-negative values, and `readPos - floor(readPos)`
    // is unchanged), so behavior is bit-for-bit identical there; only the
    // negative case, previously UB, is newly defined (floor-mod wraps into
    // the buffer, reading back the zero it was cleared to).
    float ReadAt(float seconds, const DynamicWatchedBuffer& line) const
    {
        const float delaySamples = seconds * sampleRate;
        const float readPos = static_cast<float>(writePos) - delaySamples;
        const float floorPos = std::floor(readPos);
        const float frac = readPos - floorPos;

        const long long lineLengthI = static_cast<long long>(lineLength);
        long long idx0I = static_cast<long long>(floorPos) % lineLengthI;
        if (idx0I < 0)
        {
            idx0I += lineLengthI;
        }
        const size_t idx0 = WrapIndex(static_cast<size_t>(idx0I));
        const size_t idx1 = WrapIndex(idx0 + 1);
        // Process()'s two compares above bound timeL/timeR in seconds
        // against capacitySeconds; these bound the indices actually
        // computed against the vector actually indexed, so a WrapIndex
        // that admits `lineLength` or a line allocated shorter than
        // `lineLength` fires here rather than reading past the end.
#if defined(FROGGERS_DSP_CHECKS)
        assert(idx0 < line.size());
        assert(idx1 < line.size());
#endif
        return line[idx0] * (1.0f - frac) + line[idx1] * frac;
    }

    // f236915^:sim/StereoDelay.hpp:126-129 (writeSample).
    void WriteSample(float sample, DynamicWatchedBuffer& line)
    {
#if defined(FROGGERS_DSP_CHECKS)
        assert(writePos < line.size());
#endif
        line.Write(writePos, sample);
    }

    // f236915^:sim/StereoDelay.hpp:131-138 (wrapIndex).
    size_t WrapIndex(size_t idx) const
    {
        while (idx >= lineLength)
        {
            idx -= lineLength;
        }
        return idx;
    }

    // f236915^:sim/StereoDelay.hpp:140-147 (advanceWrite).
    void AdvanceWrite()
    {
        writePos++;
        if (writePos >= lineLength)
        {
            writePos = 0;
        }
    }

    // Applies one channel's wet-tap diffuser and returns the
    // result blended by `gains`.
    // Called for EVERY sample, including ddif==0, so the sections' history
    // stays current -- see Process()'s own call site for why skipping the
    // call at zero was a defect. The caller branches only the OUTPUT, which
    // is what makes the ddif==0 result exactly `dry`.
    float ApplyDiffusion(DelayDiffuser& diffuser, float dry, float ddif, const WetDryGains& gains)
    {
        const float a = ddif * kDiffusionCoeffScale;
        const float diffused = diffuser.Process(dry, a);
        return dry * gains.dry + diffused * gains.wet;
    }

    // Advances the shared backward sweep by exactly one sample and returns
    // both channels' (possibly wrap-crossfaded) reverse reads. Called for
    // EVERY sample, including drev==0, so the pointer and its crossfade
    // never go stale -- see Process()'s own call site for why skipping the
    // call at zero was the same defect already fixed for Diffusion, guarded
    // here the same way.
    //
    // The pointer moves back one sample per call while writePos moves
    // forward one, so a read's age grows by TWO samples per call: a sweep
    // of `window` calls, the base delay time, reaches 2 * window samples of
    // age plus at most kReverseOvershootSamples, and the later channel (the
    // one Spread delays) reads `offset` older still. The window is timed
    // from the earlier channel's time. Process() keeps timeL and timeR within
    // `capacity`, so 2 * window + offset = timeL + timeR in samples is at
    // most twice `capacity`, and the line is that long plus the overshoot
    // and the edge (LineLengthForSampleRate): at steady settings every read
    // stays inside it (openspec/specs/froggers-sheaf-parameter-model/spec.md,
    // "Reverse blend reads only audio the line still holds, with left and
    // right together"). A quick change of time or Spread mid-sweep can still
    // carry a read further, and ReverseReadAt then holds it at `oldestAge`
    // instead of wrapping to audio a whole line newer.
    //
    StereoSample ApplyReverse(float timeSecondsL, float timeSecondsR)
    {
        DelayReverser& rev = reverser;
        const float earlierSeconds = std::min(timeSecondsL, timeSecondsR);
        const float offsetL = (timeSecondsL - earlierSeconds) * sampleRate;
        const float offsetR = (timeSecondsR - earlierSeconds) * sampleRate;
        const float oldestAge = static_cast<float>(lineLength) - kReverseEdgeSamples;
        const float window = std::max(2.0f, earlierSeconds * sampleRate);
        const float fadeSamples = std::min(kReverseWrapCrossfadeSeconds * sampleRate, window * 0.5f);

        // Unconditional advance -- both the primary pointer and the plain
        // elapsed-time counter that times the wrap crossfade move every call,
        // regardless of drev.
        rev.age += 2.0f;
        rev.elapsed += 1.0f;

        float outL = ReverseReadAt(rev.age + offsetL, oldestAge, lineL);
        float outR = ReverseReadAt(rev.age + offsetR, oldestAge, lineR);

        if (rev.fading)
        {
            // Second pointer, armed below, sweeping its own fresh lap in
            // parallel with the outgoing one -- also advanced
            // unconditionally while armed, same rule as `age` above.
            rev.fadeAge += 2.0f;
            const float incomingL = ReverseReadAt(rev.fadeAge + offsetL, oldestAge, lineL);
            const float incomingR = ReverseReadAt(rev.fadeAge + offsetR, oldestAge, lineR);
            rev.fadeGain = std::min(1.0f, rev.fadeGain + 1.0f / fadeSamples);
            outL = outL * (1.0f - rev.fadeGain) + incomingL * rev.fadeGain;
            outR = outR * (1.0f - rev.fadeGain) + incomingR * rev.fadeGain;

            if (rev.fadeGain >= 1.0f)
            {
                // Crossfade complete: the incoming lap becomes primary.
                // `elapsed` carries forward at `fadeSamples` (how long the
                // incoming lap has already been running), not 0, so the
                // NEXT wrap's own timing is measured correctly rather than
                // restarting the count from scratch.
                rev.age = rev.fadeAge;
                rev.elapsed = fadeSamples;
                rev.fading = false;
                rev.fadeGain = 0.0f;
            }
        }
        else if (rev.elapsed >= window - fadeSamples)
        {
            // Enter the wrap crossfade: arm a second pointer starting a fresh
            // lap at "now" -- one sample behind the write head, the freshest
            // already-committed sample (writePos itself still holds THIS
            // call's about-to-be-overwritten slot until WriteSample runs
            // later in Process()). It is first read on the next call, two
            // samples older again.
            rev.fading = true;
            rev.fadeAge = 1.0f;
            rev.fadeGain = 0.0f;
        }

        return {outL, outR};
    }

    // A reverse read `ageSamples` behind the write head, never older than
    // `oldestAge` (ApplyReverse's comment says when that limit is reached).
    float ReverseReadAt(float ageSamples, float oldestAge, const DynamicWatchedBuffer& line) const
    {
        return ReadAt(std::min(ageSamples, oldestAge) / sampleRate, line);
    }

    float sampleRate = 44100.0f;
    // The forward reach (CapacityForSampleRate) and the allocated length of
    // each line (LineLengthForSampleRate), in samples.
    size_t capacity = 0;
    size_t lineLength = 0;
    size_t writePos = 0;
    DynamicWatchedBuffer lineL;
    DynamicWatchedBuffer lineR;
    DelayWetPair lastWet{};
};

// the retired simulator's f236915^:sim/DelayState.hpp:165-198 (processInsert): originally the row ->
// DelayParams mapping (:180-186) and the Color/Halo fold (:187-193).
// REMOVED: the fold is gone -- every one of the nine arguments below now
// maps to exactly one DelayParams field, no two are combined, and the
// freeze/reverse/diffusion arguments carry the retired Detune/Color/Halo
// rows' new identities (Freeze/Reverse blend/Diffusion,
// FroggersParameters.hpp). Named by DSP field, not by Delay-page slot --
// the page's own slots move independently of this order as the Delay page
// gets renumbered (its own call site says which slot feeds which argument).
// Callers supply the nine already-fuegoized/modulated 0..1 values in this
// fixed field order; this function owns none of the smoothing/mod/fuego
// machinery that produces them (see file header "NOT ported").
inline DelayParams MapRowsToDelayParams(float timeKnob01,
                                        float sendKnob01,
                                        float feedbackKnob01,
                                        float spreadKnob01,
                                        float freezeKnob01,
                                        float shiftKnob01,
                                        float mixKnob01,
                                        float reverseKnob01,
                                        float diffusionKnob01)
{
    DelayParams params;
    params.dtim = timeKnob01;   // row 0 of the file header's DelayState.hpp mapping
    params.dsnd = sendKnob01;   // row 1
    params.dfbk = feedbackKnob01;  // row 2
    params.dwid = spreadKnob01;  // row 3; Delay page slot 4 is Spread (was Stereo width)
    params.dfrz = freezeKnob01;  // row 4, was Detune/ddet -- Delay page slot 5 is now Freeze; see DelayParams::dfrz.
    params.dshf = shiftKnob01;  // Delay page slot 6 is Shift (was Mod depth, row 5).
    params.dmix = mixKnob01;    // row 6
    params.drev = reverseKnob01;    // Delay page slot 7 is Reverse blend (was Color, previously folded into ddet).
    params.ddif = diffusionKnob01;  // Delay page slot 8 is Diffusion (was Halo, previously folded into dmod).
    return params;
}

}  // namespace synth_froggers::dsp
