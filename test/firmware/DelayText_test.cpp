// The Guitar Delay page's OLED text (design.md section 7). A guitarist reading the Field's
// screen on the Delay page sees TIME in ms or s, gains and amounts in %, and PTCH as LFO ms /
// semitones, with the centre exactly "0.0/0.0". Every row is formatted at x = 0, 0.5, the stored
// default and 1; the expected strings below were computed from DelayMappings with exact decimal
// round-half-up before this test was first run.

#include "DelayText.hpp"

#include <cstdio>
#include <cstring>

#include "Check.hpp"

namespace
{
constexpr int kRows = DelayText::kTextRows;
// Stored defaults from FroggersEngine::Config: TIME FDBK DIFF GRAN SIZE PTCH SPRD.
constexpr float kDefault[kRows] = {0.687777f, 0.174277f, 0.0f, 0.0f, 0.0f, 0.5f, 0.0f};

const char* const kAtZero[kRows] = {"1ms", "0%", "0%", "0%", "0%/5ms", "-5.0/-24.0", "0%"};
const char* const kAtHalf[kRows] = {"71ms", "83%", "50%", "50%", "50%/50ms", "0.0/0.0", "50%"};
const char* const kAtDefault[kRows] = {"350ms", "35%", "0%", "0%", "0%/5ms", "0.0/0.0", "0%"};
const char* const kAtOne[kRows] = {"5.00s", "110%", "100%", "100%", "100%/500ms", "+5.0/+24.0", "100%"};

void CheckRow(int row, float x, const char* want, const char* tag)
{
    char buf[DelayText::kBufSize];
    const size_t n = DelayText::Format(row, x, buf);
    char what[96];
    std::snprintf(what, sizeof what, "row %d at %s: \"%s\" (want \"%s\")", row, tag, buf, want);
    Check(std::strcmp(buf, want) == 0, what);
    Check(n == std::strlen(buf) && n <= DelayText::kMaxChars, "length matches and is at most 12");
}
}

int main()
{
    for (int row = 0; row < kRows; ++row)
    {
        CheckRow(row, 0.0f, kAtZero[row], "x=0");
        CheckRow(row, 0.5f, kAtHalf[row], "x=0.5");
        CheckRow(row, kDefault[row], kAtDefault[row], "default");
        CheckRow(row, 1.0f, kAtOne[row], "x=1");
    }

    // PTCH at the knob positions that give exactly +-12 semitones (b = +-0.5).
    CheckRow(5, 0.8652709f, "+2.5/+12.0", "x(+12 st)");
    CheckRow(5, 0.1347291f, "-2.5/-12.0", "x(-12 st)");

    // FUEG (row 7) has no text: the bar stays.
    char buf[DelayText::kBufSize] = "x";
    Check(DelayText::Format(7, 0.5f, buf) == 0 && buf[0] == '\0', "row 7 (FUEG) has no text");

    // TIME: 999.3 ms stays in ms, 999.7 ms rolls to seconds (never "1000ms"), 1250 ms prints 1.25s.
    CheckRow(0, 0.810954f, "999ms", "TIME 999.3 ms");
    CheckRow(0, 0.8110014f, "1.00s", "TIME 999.7 ms");
    CheckRow(0, 0.837236f, "1.25s", "TIME 1250 ms");

    if (g_failures != 0)
    {
        std::printf("DelayText_test: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("DelayText_test: passed\n");
    return 0;
}
