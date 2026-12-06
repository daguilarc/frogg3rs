#pragma once

// OLED text for the Guitar Delay page (design.md section 7). The firmware links newlib-nano
// without float printf, so everything is formatted with integer arithmetic after one rounding of
// the mapped value. Host-testable: it needs only DelayMappings.

#include "DelayMappings.hpp"

#include <cstddef>

namespace DelayText
{
// Page order Audio, Marbles, Delay (FroggersEngine::Config).
constexpr unsigned char kPageIndex = 2;
// A row's text is at most 12 characters (the 72 px bar's width at 6 px per character) plus NUL.
constexpr size_t kMaxChars = 12;
constexpr size_t kBufSize = kMaxChars + 1;
// Rows 0..6 (TIME, FDBK, DIFF, GRAN, SIZE, PTCH, SPRD) have text; row 7 (FUEG) keeps its bar.
constexpr int kTextRows = 7;

namespace detail
{
// Round-to-nearest of a non-negative value.
inline int RoundNonNeg(float v)
{
    return static_cast<int>(v + 0.5f);
}

// Appends the decimal digits of n >= 0, zero-padded to at least minDigits.
inline char* PutInt(char* p, int n, int minDigits = 1)
{
    char tmp[12];
    int len = 0;
    do
    {
        tmp[len++] = static_cast<char>('0' + n % 10);
        n /= 10;
    } while (n > 0);
    for (int i = len; i < minDigits; ++i)
    {
        *p++ = '0';
    }
    while (len > 0)
    {
        *p++ = tmp[--len];
    }
    return p;
}

inline char* PutStr(char* p, const char* s)
{
    while (*s)
    {
        *p++ = *s++;
    }
    return p;
}

// Signed one-decimal value with an explicit sign; a value that rounds to zero prints "0.0".
inline char* PutSignedTenths(char* p, float v)
{
    const bool neg = v < 0.0f;
    const int tenths = RoundNonNeg((neg ? -v : v) * 10.0f);
    if (tenths != 0)
    {
        *p++ = neg ? '-' : '+';
    }
    p = PutInt(p, tenths / 10);
    *p++ = '.';
    return PutInt(p, tenths % 10);
}

inline char* PutPercent(char* p, float fraction)
{
    p = PutInt(p, RoundNonNeg(fraction * 100.0f));
    *p++ = '%';
    return p;
}
}

// Writes the text for Delay row `row` at processed normalized value x into out
// (kBufSize chars) and returns its length; returns 0 and writes "" for a row without text.
inline size_t Format(int row, float x, char* out)
{
    using namespace detail;
    char* p = out;
    switch (row)
    {
    case 0: // TIME: below 1 s in ms, from 1 s in seconds with two decimals.
    {
        const float ms = DelayMappings::TimeSeconds(x) * 1000.0f;
        if (ms < 999.5f)
        {
            p = PutInt(p, RoundNonNeg(ms));
            p = PutStr(p, "ms");
        }
        else
        {
            const int cs = RoundNonNeg(ms * 0.1f);
            p = PutInt(p, cs / 100);
            *p++ = '.';
            p = PutInt(p, cs % 100, 2);
            *p++ = 's';
        }
        break;
    }
    case 1: // FDBK: loop gain, 0..110 %.
        p = PutPercent(p, DelayMappings::FeedbackGain(x));
        break;
    case 2: // DIFF: diffusion amount, the knob's own 0..1 (the all-pass coefficient is 0.75 of it).
        p = PutPercent(p, DelayMappings::Clamp01(x));
        break;
    case 3: // GRAN: morph, 0 conventional .. 100 % granular.
        p = PutPercent(p, DelayMappings::Morph(x));
        break;
    case 4: // SIZE: knob percent, then the granular grain duration.
        p = PutPercent(p, DelayMappings::Clamp01(x));
        *p++ = '/';
        p = PutInt(p, RoundNonNeg(DelayMappings::GrainSeconds(x) * 1000.0f));
        p = PutStr(p, "ms");
        break;
    case 5: // PTCH: conventional LFO depth in ms, granular transposition in semitones.
        p = PutSignedTenths(p, DelayMappings::PtchLfoDepthMs(x));
        *p++ = '/';
        p = PutSignedTenths(p, DelayMappings::PtchSemitones(x));
        break;
    case 6: // SPRD: grain-spread amount, the knob's own 0..1.
        p = PutPercent(p, DelayMappings::Clamp01(x));
        break;
    default:
        break;
    }
    *p = '\0';
    return static_cast<size_t>(p - out);
}
}
