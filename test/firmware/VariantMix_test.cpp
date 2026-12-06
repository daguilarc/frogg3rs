#include "VariantMix_api.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "Check.hpp"

namespace
{
bool Exact(float a, float b)
{
    return a == b;
}

bool Near(float a, float b, float eps = 1e-6f)
{
    return std::fabs(a - b) <= eps;
}

// The weights as the spec states them, not as a rounded decimal.
constexpr float kDry = 7.0f / 12.0f;
constexpr float kRing = 5.0f / 12.0f;
} // namespace

int main()
{
    const float in = 0.37f;
    const float v1 = 0.21f;
    const float v2 = -0.44f;
    const float v3 = 0.62f;
    const float olvl = 0.4f;
    const float ringMod = (in * v1 + in * v2 + in * v3) * (1.0f / 3.0f);

    // Each variant is identified by what it does, not by a string it carries.
    Check(variantmix::SoloHasReverb(), "Solo has the reverb page");
    Check(!variantmix::GuitarHasReverb(), "Guitar has no reverb page");

    // Page navigation wraps against the count, so removing the reverb page
    // leaves no hole -- Guitar simply has one page fewer.
    // Spec "Guitar has a Delay page third in its page order": Guitar loses the reverb page and gains the
    // Delay page, so it has five pages like Solo -- no longer one fewer.
    Check(variantmix::SoloPageCount() == 5, "Solo has five pages");
    Check(variantmix::GuitarPageCount() == 5, "Guitar has five pages: Audio, Marbles, Delay, Filter, Drive");
    Check(variantmix::SoloPageCount() == variantmix::GuitarPageCount(),
          "Guitar's Delay page takes the page count Solo's reverb page gives it");

    // Page order, labels and stored defaults of every slot (rows 8-9 are the unnamed spare slots). The
    // Solo table is what Config() produced before the Delay page existed; Guitar is that table with the
    // Reverb page replaced by the Delay page, so Audio, Marbles, Filter and Drive are shared by value.
    {
        struct Expect { const char* name; float stored; };
        const Expect solo[5][10] = {
            {{"V1VO", 0.35f}, {"V2VO", 0.4f}, {"V3VO", 0.45f}, {"XCPL", 0.5f}, {"PM1A", 0.0f}, {"PM2A", 0.0f}, {"OLVL", 0.4f}, {"FUEG", 0.0f}, {"", 0.0f}, {"", 0.0f}},
            {{"PROB", 1.0f}, {"DJV1", 0.5f}, {"SZ1", 1.0f}, {"SLW1", 0.0f}, {"DJV2", 0.5f}, {"SZ2", 1.0f}, {"SLW2", 0.0f}, {"FUEG", 0.0f}, {"", 0.0f}, {"", 0.0f}},
            {{"RVMX", 0.2f}, {"RSIZ", 0.4f}, {"RDEC", 0.5f}, {"RPRE", 0.1f}, {"RDMP", 0.6f}, {"RMOD", 0.2f}, {"RRAT", 0.2f}, {"FUEG", 0.0f}, {"", 0.0f}, {"", 0.0f}},
            {{"DELF", 0.5f}, {"BUPF", 0.5f}, {"BUPR", 0.0f}, {"BUPW", 0.5f}, {"COMF", 0.5f}, {"COMQ", 0.5f}, {"CMLP", 1.0f}, {"FUEG", 0.0f}, {"", 0.0f}, {"", 0.0f}},
            {{"GAIN", 0.0f}, {"SHAP", 0.0f}, {"SRR1", 0.0f}, {"SRR2", 0.0f}, {"DIGR", 0.0f}, {"HASH", 0.0f}, {"FUZZ", 0.0f}, {"FUEG", 0.0f}, {"", 0.0f}, {"", 0.0f}},
        };
        // Spec "Defaults": TIME 0.687777, FDBK 0.174277, DIFF 0, GRAN 0, SIZE 0, PTCH 0.5, SPRD 0, FUEG 0.
        const Expect delay[10] = {{"TIME", 0.687777f}, {"FDBK", 0.174277f}, {"DIFF", 0.0f}, {"GRAN", 0.0f}, {"SIZE", 0.0f},
                                  {"PTCH", 0.5f}, {"SPRD", 0.0f}, {"FUEG", 0.0f}, {"", 0.0f}, {"", 0.0f}};
        int soloBad = 0;
        int guitarBad = 0;
        for (int page = 0; page < 5; ++page)
        {
            for (int row = 0; row < 10; ++row)
            {
                const variantmix::RowInfo s = variantmix::SoloRow(page, row);
                const variantmix::RowInfo g = variantmix::GuitarRow(page, row);
                const Expect& es = solo[page][row];
                const Expect& eg = page == 2 ? delay[row] : es;
                soloBad += !(std::strcmp(s.name, es.name) == 0 && Exact(s.stored, es.stored));
                guitarBad += !(std::strcmp(g.name, eg.name) == 0 && Near(g.stored, eg.stored, page == 2 ? 1e-6f : 0.0f));
            }
        }
        Check(soloBad == 0, "Solo's pages, labels and stored defaults equal today's (Audio, Marbles, Reverb, Filter, Drive)");
        Check(guitarBad == 0, "Guitar's pages are Audio, Marbles, Delay (TIME FDBK DIFF GRAN SIZE PTCH SPRD FUEG), Filter, Drive, with the stored defaults");
    }

    // Guitar's gate-open mix, against the exact weights.
    const float guitarOpen = variantmix::GuitarMix(in, v1, v2, v3, olvl, true).mix;
    Check(Near(guitarOpen, kDry * in + kRing * ringMod),
          "Guitar gate-open is (7/12)*extIn + (5/12)*ringMod");

    // The weights sum to 1, so Guitar is not louder than Solo at the same knobs.
    Check(Exact(kDry + kRing, 1.0f), "the two weights sum to exactly 1");

    // Solo's gate-open formula is untouched by the Guitar work.
    const float soloOpen = variantmix::SoloMix(in, v1, v2, v3, olvl, true).mix;
    Check(Near(soloOpen, ringMod), "Solo gate-open is the ring mod alone, no dry term");

    // Guitar carries a dry term and Solo does not: the two must differ here, or
    // the variant selector is not reaching the mix at all.
    Check(!Near(guitarOpen, soloOpen, 1e-4f),
          "Guitar and Solo differ with the gate open");

    // Gate closed, the two variants are identical.
    const float soloClosed = variantmix::SoloMix(in, v1, v2, v3, olvl, false).mix;
    const float guitarClosed = variantmix::GuitarMix(in, v1, v2, v3, olvl, false).mix;
    Check(Exact(soloClosed, guitarClosed), "gate closed, both variants are bit-identical");
    Check(Near(soloClosed, olvl * ((v1 + v2 + v3) * (1.0f / 3.0f))),
          "gate closed is OLVL * average(VCO1, VCO2, VCO3)");

    // FUEG/Crispy reaches the engine as a knob value, never as a term in the
    // external mix: with the gate open the OLVL argument must not matter.
    const float guitarOpenOtherOlvl = variantmix::GuitarMix(in, v1, v2, v3, 0.9f, true).mix;
    const float soloOpenOtherOlvl = variantmix::SoloMix(in, v1, v2, v3, 0.9f, true).mix;
    Check(Exact(guitarOpen, guitarOpenOtherOlvl), "Guitar external mix ignores OLVL");
    Check(Exact(soloOpen, soloOpenOtherOlvl), "Solo external mix ignores OLVL");

    // Reverb bypass, Solo only: at a zero mix the reverb does not run, and at a
    // full mix it does. The chain itself runs once per sample either way, which
    // is the "one chain, not two" scenario measured rather than read.
    const variantmix::FxProbe atZero = variantmix::SoloReverbAt(0.0f, 256, true);
    const variantmix::FxProbe atFull = variantmix::SoloReverbAt(1.0f, 256, false);
    Check(atZero.bypassed, "zero reverb mix leaves the reverb bypassed");
    Check(!atFull.bypassed, "a full reverb mix takes the reverb out of bypass");
    Check(atZero.chainRuns == 256, "the output-FX chain runs once per sample, bypassed");
    Check(atFull.chainRuns == 256, "the output-FX chain runs once per sample, engaged");

    // The hysteresis: a mix parked between the two thresholds holds whichever
    // state it arrived in. Both directions are asserted, because a single
    // direction is also what a plain threshold would produce.
    const variantmix::FxProbe boundaryFromBelow = variantmix::SoloReverbAt(3e-4f, 256, false);
    const variantmix::FxProbe boundaryFromAbove = variantmix::SoloReverbAt(3e-4f, 256, true);
    Check(boundaryFromBelow.bypassed, "a mix between the thresholds does not leave bypass");
    Check(!boundaryFromAbove.bypassed, "the same mix approached from above stays engaged");
    Check(boundaryFromBelow.bypassed != boundaryFromAbove.bypassed,
          "one mix, two states: the bypass has real hysteresis, not a bare threshold");

    // One UpdateParams call is one biquad recompute, not six, and each bump
    // smoother advances exactly one step rather than two.
    const variantmix::ParamProbe pp = variantmix::SoloUpdateParamsOnce(0.25f);
    Check(pp.coefficientRecomputes == 1,
          "UpdateParams costs one biquad recompute per sample");
    Check(Exact(pp.bumpFreqAfter, pp.oneStepReference),
          "m_bumpFreq advances exactly one smoother step per sample");
    Check(Exact(pp.bumpWidthAfter, pp.oneStepReference),
          "m_bumpWidth advances exactly one smoother step per sample");
    Check(Exact(pp.bumpFreqAfter, pp.bumpWidthAfter),
          "both bump smoothers sit at the same point of the sweep");

    if (g_failures == 0)
    {
        std::printf("PASS: VariantMix_test, 26 checks\n");
        return 0;
    }
    std::printf("FAILED: %d check(s)\n", g_failures);
    return 1;
}
