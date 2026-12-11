// Guitar's Delay page wired into FroggersEngine (spec froggers-guitar-delay): stored and mapped
// defaults, zero modulation, the two jacks, and page changes. Compiled as the Guitar variant only;
// the cross-variant page list lives in VariantMix_test. The delay's buffers are this test's own
// vectors, as on the host everywhere (the firmware puts them in SDRAM).

#include "FroggersEngine.hpp"
#include "Page.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <vector>

#include "Check.hpp"

#if !FROGGERS_HAS_DELAY_PAGE
#error "DelayPage_test is a Guitar-variant test"
#endif

namespace
{
constexpr float kFs = 48000.0f;
constexpr uint8_t kDelayPage = 2;                    // Audio, Marbles, Delay, Filter, Drive
enum Row { TIME, FDBK, DIFF, GRAN, SIZE, PTCH, SPRD, FUEG };

uint32_t BitsOf(float x)
{
    uint32_t u;
    std::memcpy(&u, &x, sizeof u);
    return u;
}

// One Guitar engine on its own storage, hooked up the way App does: Config, SetSampleRate,
// bind storage, OnHardwareReady.
struct Rig
{
    PageManager pm;
    FroggersEngine e;
    std::vector<float> history = std::vector<float>(MorphDelay::kCapacity);
    std::vector<float> ap[MorphDelay::kStages];

    Rig()
    {
        e.Config(&pm);
        pm.SetAllParamsTracking();
        e.SetSampleRate(kFs);
        float* aps[MorphDelay::kStages];
        for (int i = 0; i < MorphDelay::kStages; ++i)
        {
            ap[i].assign(MorphDelay::kApSize[i], 0.0f);
            aps[i] = ap[i].data();
        }
        e.SetDelayStorage(history.data(), aps);
        e.OnHardwareReady();
    }

    Page& Delay() { return pm.m_pages[kDelayPage]; }
    float Processed(uint8_t row) { return Delay().GetParam(row); }
    void SetStored(uint8_t row, float x) { Delay().m_parameters[row].m_knobValue = x; }
};

// Fixed generator, not std::*_distribution (whose output is implementation-defined).
struct Rng
{
    std::mt19937 g;
    explicit Rng(uint32_t seed) : g(seed) {}
    float Uni() { return static_cast<float>(g() >> 8) * (1.0f / 16777216.0f); }
};

// 0.8-amplitude input the engine's external gate opens on: noise bursts alternating with a sine.
std::vector<float> SeededInput(size_t n, uint32_t seed)
{
    Rng r(seed);
    std::vector<float> in(n);
    for (size_t i = 0; i < n; ++i)
    {
        const bool burst = (i / 4000) % 2 == 0;
        in[i] = burst ? 0.8f * (2.0f * r.Uni() - 1.0f)
                      : 0.8f * std::sin(6.28318530718f * 220.0f * static_cast<float>(i) / kFs);
    }
    return in;
}

constexpr size_t kBlock = 48;

// Runs the whole input in 48-sample blocks. `script(blockStartSample, rig)` runs before each block.
// RGen's state is one static shared by every engine (Marbles reads it), so each run starts from
// the same value, as a fresh process would.
template<typename Script, typename Step>
void RunBlocks(Rig& rig, const std::vector<float>& in, Script script, Step step)
{
    RGen::s_state = 0xa341316cu;
    for (size_t s = 0; s < in.size(); s += kBlock)
    {
        script(s, rig);
        step(&in[s], s);
    }
}

void RandomizeDelayKnobs(Rig& rig, Rng& r)
{
    for (uint8_t row = 0; row < 7; ++row)
    {
        rig.SetStored(row, r.Uni());
    }
}

struct JackRun
{
    std::vector<float> chain;
    std::vector<float> wet;
};

// `split` false: today's ProcessBlock (the chain only). true: the Guitar entry (wet + chain).
// `randomizeDelay`: Delay knobs randomized every 4,800 samples from a fixed seed.
JackRun RunJacks(bool split, bool randomizeDelay, size_t samples)
{
    auto rig = std::make_unique<Rig>();
    const std::vector<float> in = SeededInput(samples, 12345u);
    JackRun out;
    out.chain.assign(samples, 0.0f);
    out.wet.assign(samples, 0.0f);
    Rng knobs(777u);
    RunBlocks(*rig, in,
        [&](size_t s, Rig& r) {
            if (randomizeDelay && s % 4800 == 0)
            {
                RandomizeDelayKnobs(r, knobs);
            }
        },
        [&](const float* src, size_t s) {
            if (split)
            {
                rig->e.ProcessBlockWetAndChain(src, &out.wet[s], &out.chain[s], kBlock);
            }
            else
            {
                rig->e.ProcessBlock(src, &out.chain[s], kBlock);
            }
        });
    return out;
}

size_t CountDifferentBits(const std::vector<float>& a, const std::vector<float>& b)
{
    size_t diff = 0;
    for (size_t i = 0; i < a.size(); ++i)
    {
        diff += BitsOf(a[i]) != BitsOf(b[i]);
    }
    return diff;
}

float PeakAbs(const std::vector<float>& v)
{
    float p = 0.0f;
    for (float x : v)
    {
        p = std::max(p, std::fabs(x));
    }
    return p;
}

float XForTime(float seconds)
{
    return std::log(seconds * 1000.0f) / std::log(5000.0f);
}
} // namespace

int main()
{
    // Guitar's callback path reads the Marbles page once per block, not once per sample.
    {
        Rig r;
        float in[48], wet[48], chain[48];
        for (float& x : in)
        {
            x = 0.1f;
        }
        Marbles::s_updateCount = 0;
        const uint64_t setBefore = r.e.m_delay.SetParamsCount();
        const uint64_t procBefore = r.e.m_delay.ProcessCount();
        r.e.ProcessBlockWetAndChain(in, wet, chain, 48);
        Check(Marbles::s_updateCount == 1, "Marbles::UpdateParams runs once per 48-sample block");
        std::printf("one 48-sample block: delay SetParams %llu, delay Process %llu\n",
                    static_cast<unsigned long long>(r.e.m_delay.SetParamsCount() - setBefore),
                    static_cast<unsigned long long>(r.e.m_delay.ProcessCount() - procBefore));
        Check(r.e.m_delay.SetParamsCount() - setBefore == 1, "delay SetParams runs once per 48-sample block");
        Check(r.e.m_delay.ProcessCount() - procBefore == 48, "delay Process runs once per sample");
    }

    // Stored defaults (spec "Defaults"): within 1e-6 of the stated values, and the labels.
    {
        Rig r;
        const char* labels[8] = {"TIME", "FDBK", "DIFF", "GRAN", "SIZE", "PTCH", "SPRD", "FUEG"};
        const float stored[8] = {0.687777f, 0.174277f, 0.0f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f};
        for (int row = 0; row < 8; ++row)
        {
            Check(std::strcmp(r.Delay().m_parameters[row].GetName(), labels[row]) == 0, "Delay row label");
            Check(std::fabs(r.Delay().m_parameters[row].m_knobValue - stored[row]) <= 1e-6f, "Delay stored default");
        }

        // Mapped defaults, read through the page the way ReadParamsBlock reads them.
        const float timeMs = 1000.0f * DelayMappings::TimeSeconds(r.Processed(TIME));
        const float gain = DelayMappings::FeedbackGain(r.Processed(FDBK));
        std::printf("default TIME %.5f ms, FDBK gain %.6f, PTCH b=%g st=%g r=%.9g depth=%g ms\n", timeMs, gain,
                    DelayMappings::PtchBipolar(r.Processed(PTCH)), DelayMappings::PtchSemitones(r.Processed(PTCH)),
                    DelayMappings::PtchIncrement(r.Processed(PTCH)), DelayMappings::PtchLfoDepthMs(r.Processed(PTCH)));
        Check(std::fabs(timeMs - 350.0f) <= 0.01f, "default TIME maps to 350 ms +-0.01");
        Check(std::fabs(gain - 0.35f) <= 1e-4f, "default FDBK maps to gain 0.35 +-1e-4");
        Check(DelayMappings::PtchBipolar(r.Processed(PTCH)) == 0.0f, "default PTCH b is exactly 0");
        Check(DelayMappings::PtchSemitones(r.Processed(PTCH)) == 0.0f, "default PTCH is exactly 0 st");
        Check(DelayMappings::PtchIncrement(r.Processed(PTCH)) == 1.0f, "default playback increment is exactly 1.0");
        Check(DelayMappings::PtchLfoDepthMs(r.Processed(PTCH)) == 0.0f, "default LFO depth is exactly 0 ms");
    }

    // Zero modulation preserves base (spec "Parameter mappings"): a mod source with depth 0, and an
    // assignment to an inactive external CV, leave every Delay parameter's processed value alone.
    // At the defaults that is exactly the stored value. For arbitrary stored values the reference
    // is the unmodulated processed value: Parameter::Get's FUEG step re-quantizes through x*255 and
    // moves a few percent of arbitrary floats by one ulp even at FUEG = 0 (printed, not tolerated).
    {
        Rig r;
        for (uint8_t row = 0; row < 8; ++row)
        {
            Check(BitsOf(r.Processed(row)) == BitsOf(r.Delay().m_parameters[row].m_knobValue),
                  "defaults: processed equals stored with no modulation");
        }
        r.pm.m_modMgr.m_mods[4] = 0.93f;                 // VCO feature: live, nonzero
        r.pm.m_modMgr.m_mods[0] = 0.71f;                 // external CV 0: inactive (flag false)
        const char* what[2] = {"depth-0 mod keeps the stored default exactly",
                               "mod from an inactive external CV keeps the stored default exactly"};
        for (int mode = 0; mode < 2; ++mode)
        {
            const uint8_t source = mode == 0 ? 4 : 0;
            for (uint8_t row = 0; row < 8; ++row)
            {
                r.pm.SetPageModSource(kDelayPage, row, source);
                r.pm.SetPageModDepth(kDelayPage, row, mode == 0 ? 0.0f : 0.8f);
                Check(r.Delay().m_parameters[row].m_modIndex == source, "mod source is assigned");
            }
            for (uint8_t row = 0; row < 8; ++row)
            {
                Check(BitsOf(r.Processed(row)) == BitsOf(r.Delay().m_parameters[row].m_knobValue), what[mode]);
            }
            Rng x(99u + mode);
            size_t moved = 0;
            const size_t trials = 2000;
            for (size_t k = 0; k < trials; ++k)
            {
                for (uint8_t row = 0; row < 8; ++row)
                {
                    r.SetStored(row, row == FUEG ? 0.0f : x.Uni());
                    Parameter& p = r.Delay().m_parameters[row];
                    const uint8_t saved = p.m_modIndex;
                    p.m_modIndex = 255;
                    const float unmodulated = r.Processed(row);
                    p.m_modIndex = saved;
                    Check(BitsOf(r.Processed(row)) == BitsOf(unmodulated),
                          mode == 0 ? "depth-0 mod equals the unmodulated processed value"
                                    : "inactive-CV mod equals the unmodulated processed value");
                    moved += BitsOf(unmodulated) != BitsOf(p.m_knobValue);
                }
            }
            std::printf("mode %d: %zu of %zu random stored values differ from their unmodulated processed value\n",
                        mode, moved, trials * 8);
        }
    }

    // Right jack is the old left jack (spec "Guitar outputs split"): on two instances with the same
    // seeded input and knob script, the Guitar entry's chain output equals ProcessBlock's, bit for bit.
    // (The comparison against the pre-change engine's ProcessBlock was run once out of tree.)
    for (int randomized = 0; randomized < 2; ++randomized)
    {
        const size_t samples = 96000;
        const JackRun old = RunJacks(false, randomized != 0, samples);
        const JackRun now = RunJacks(true, randomized != 0, samples);
        const size_t diff = CountDifferentBits(old.chain, now.chain);
        std::printf("%s: chain peak %.4f, wet peak %.4f, samples with differing chain bits %zu of %zu\n",
                    randomized ? "randomized Delay knobs" : "default knobs", PeakAbs(now.chain), PeakAbs(now.wet), diff,
                    samples);
        Check(PeakAbs(now.chain) > 0.05f, "the chain carries signal in this run");
        Check(PeakAbs(now.wet) > 0.01f, "the wet jack carries signal in this run");
        Check(diff == 0, randomized ? "right jack equals today's output bit for bit, randomized Delay knobs"
                                    : "right jack equals today's output bit for bit, default knobs");
    }

    // Left jack is wet only: a 0.5 impulse replaces the chain (the engine's insert hook), delay 100 ms.
    {
        struct Inject { long n = 0; long at = 100; };
        Inject inject;
        Rig r;
        r.SetStored(TIME, XForTime(0.1f));
        r.SetStored(FDBK, 0.0f);
        r.e.SetSimFxInsert([](float, void* ctx) -> float {
            Inject* c = static_cast<Inject*>(ctx);
            return c->n++ == c->at ? 0.5f : 0.0f;
        }, &inject);
        const size_t samples = 12000;
        std::vector<float> in(samples, 0.0f), wet(samples), chain(samples);
        RunBlocks(r, in, [](size_t, Rig&) {},
                  [&](const float* src, size_t s) { r.e.ProcessBlockWetAndChain(src, &wet[s], &chain[s], kBlock); });
        const long echo = inject.at + 4800;
        float peak = 0.0f;
        size_t outside = 0, chainNonZero = 0;
        for (long i = 0; i < static_cast<long>(samples); ++i)
        {
            if (std::labs(i - echo) <= 1)
            {
                peak = std::max(peak, std::fabs(wet[i]));
            }
            else
            {
                outside += wet[i] != 0.0f;
            }
            chainNonZero += chain[i] != 0.0f;
        }
        std::printf("impulse: echo peak %.6f, non-zero wet samples outside echo +-1: %zu, non-zero chain samples %zu\n",
                    peak, outside, chainNonZero);
        Check(std::fabs(peak - 0.5f) <= 0.005f, "left jack echo peaks at 0.5 +-0.005 at TIME after the impulse");
        Check(outside == 0, "left jack is exactly 0 everywhere else (no dry on it)");
        Check(chainNonZero == 1 && chain[inject.at] == 0.5f, "right jack carries the dry impulse alone, at full level");
    }

    // History persists across a page change (spec "Robustness"): stepping through other pages and
    // back does not alter the next 48,000 samples of the left jack versus a run that never moved.
    {
        const size_t before = 24000, after = 48000;
        auto run = [&](bool changePage, bool* delayKnobsKept) {
            auto r = std::make_unique<Rig>();
            r->SetStored(TIME, XForTime(0.1f));
            r->SetStored(FDBK, 0.6f);
            r->SetStored(DIFF, 0.4f);
            r->SetStored(GRAN, 0.5f);
            r->SetStored(SIZE, 0.3f);
            r->SetStored(SPRD, 0.3f);
            const std::vector<float> in = SeededInput(before + after, 4242u);
            std::vector<float> wet(before + after), chain(before + after);
            for (float& k : r->pm.m_knobPositions)
            {
                k = 0.95f;                               // far from every stored value: nothing adopts a knob
            }
            float storedBefore[7];
            for (uint8_t row = 0; row < 7; ++row)
            {
                storedBefore[row] = r->Delay().m_parameters[row].m_knobValue;
            }
            RunBlocks(*r, in,
                [&](size_t s, Rig& rig) {
                    if (changePage && s == before)
                    {
                        rig.pm.PageNext();               // Audio -> Marbles
                        rig.pm.PageNext();               // -> Delay
                        rig.pm.PageNext();               // -> Filter
                        rig.pm.PagePrevious();           // -> Delay
                        rig.pm.PagePrevious();           // -> Marbles
                        rig.pm.PageNext();
                        rig.pm.PageNext();               // -> Filter
                    }
                },
                [&](const float* src, size_t s) { r->e.ProcessBlockWetAndChain(src, &wet[s], &chain[s], kBlock); });
            *delayKnobsKept = true;
            for (uint8_t row = 0; row < 7; ++row)
            {
                *delayKnobsKept = *delayKnobsKept && r->Delay().m_parameters[row].m_knobValue == storedBefore[row];
            }
            return std::vector<float>(wet.begin() + before, wet.end());
        };
        bool keptA = false, keptB = false;
        const std::vector<float> still = run(false, &keptA);
        const std::vector<float> moved = run(true, &keptB);
        const size_t diff = CountDifferentBits(still, moved);
        std::printf("page change: wet peak after the change %.4f, differing samples %zu of %zu\n", PeakAbs(still), diff,
                    after);
        Check(PeakAbs(still) > 0.01f, "the 48,000 samples after the change carry echoes");
        Check(keptA && keptB, "page changes leave the Delay page's stored values alone");
        Check(diff == 0, "a page change does not alter the next 48,000 samples of the left jack");
    }

    if (g_failures == 0)
    {
        std::printf("PASS: DelayPage_test\n");
        return 0;
    }
    std::printf("FAILED: %d check(s)\n", g_failures);
    return 1;
}
