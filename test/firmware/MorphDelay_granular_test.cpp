// The Guitar Delay page's granular reader and the GRAN morph (design.md sections 1 and 5). A
// guitarist turning GRAN hears shimmer, octave-down and clouds that never read garbage or
// truncate, and morphs smoothly between conventional and granular. Every scenario of the spec
// requirements "Granular reader is safe, pitched and bounded" and "Morph and shared feedback" is
// asserted with its stated tolerance, plus the GRAN-sweep step bound from tasks.md 3.4 and WAV
// exports of the listening cases.
//
// Input amplitudes: every measuring test keeps the wet path inside the saturator's identity range
// (<= 0.5 at the saturator): sines and noise are 0.4 or 0.3 at FDBK 0; the recursion burst is 0.3
// at FDBK 0.6, whose echoes stay below 0.3. The WAV exports are free of that limit.

#include "MorphDelay.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <vector>

#include "Check.hpp"
#include "MorphDelay_rig.hpp"

#ifndef FROGGERS_TEST_OUT_DIR
#error "FROGGERS_TEST_OUT_DIR must name the WAV export directory"
#endif

using namespace DelayMappings;

namespace
{
constexpr double kTwoPi = 6.28318530717958647692;
constexpr double kG = 2.0;                                   // guard G of design 5
constexpr double kCap = static_cast<double>(MorphDelay::kCapacity);

// ---------------------------------------------------------------- hooks

struct ReadStats
{
    uint64_t reads = 0;
    uint64_t badClosedForm = 0;       // logged age differs from A + (1 - r) n
    uint64_t outOfRange = 0;          // closed-form age outside [G, min(w, cap) - G]
    uint64_t pastEnd = 0;             // n > N
    double minSlack = 1e30;           // smallest distance from the nearer bound
};
ReadStats g_rs;

void ReadHook(const MorphDelay::GrainReadRecord& rec)
{
    const double expected = rec.A + (1.0 - rec.r) * static_cast<double>(rec.n);   // the test's own closed form
    const double hi = std::min(static_cast<double>(rec.w), kCap) - kG;
    ++g_rs.reads;
    if (std::fabs(rec.age - expected) > 1e-9)
    {
        ++g_rs.badClosedForm;
    }
    if (expected < kG || expected > hi)
    {
        ++g_rs.outOfRange;
    }
    if (rec.n > rec.N)
    {
        ++g_rs.pastEnd;
    }
    g_rs.minSlack = std::min(g_rs.minSlack, std::min(expected - kG, hi - expected));
}

std::vector<MorphDelay::GrainSpawnRecord> g_spawns;
void SpawnHook(const MorphDelay::GrainSpawnRecord& rec)
{
    g_spawns.push_back(rec);
}

// ---------------------------------------------------------------- signals and analysis

auto Sine(float hz, float amp)
{
    return [=](long n) { return amp * static_cast<float>(std::sin(kTwoPi * hz * static_cast<double>(n % 48000) / kFs)); };
}

std::vector<float> Noise(long count, float amp, unsigned seed)
{
    std::mt19937 gen(seed);
    std::uniform_real_distribution<float> dist(-amp, amp);
    std::vector<float> v(count);
    for (float& x : v)
    {
        x = dist(gen);
    }
    return v;
}

void Fft(std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
        {
            j ^= bit;
        }
        j ^= bit;
        if (i < j)
        {
            std::swap(a[i], a[j]);
        }
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const std::complex<double> wl = std::polar(1.0, -kTwoPi / static_cast<double>(len));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w = 1.0;
            for (size_t k = 0; k < len / 2; ++k)
            {
                const std::complex<double> u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

// Hann-windowed spectrum of y[start, start + size), size a power of two zero-padded to `padded`.
std::vector<double> Spectrum(const std::vector<float>& y, long start, size_t size, size_t padded)
{
    std::vector<std::complex<double>> a(padded, 0.0);
    for (size_t i = 0; i < size; ++i)
    {
        const double w = 0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(i) / static_cast<double>(size)));
        a[i] = w * y[start + i];
    }
    Fft(a);
    std::vector<double> mag(padded / 2);
    for (size_t k = 0; k < mag.size(); ++k)
    {
        mag[k] = std::abs(a[k]);
    }
    return mag;
}

// Method: Hann-windowed FFT of 65,536 samples, parabolic interpolation of the log magnitude around
// the strongest bin.
double EstimateHz(const std::vector<float>& y, long start)
{
    const size_t N = 65536;
    auto mag = Spectrum(y, start, N, N);
    size_t k = 1;
    for (size_t i = 2; i + 1 < mag.size(); ++i)
    {
        if (mag[i] > mag[k])
        {
            k = i;
        }
    }
    const double a = std::log(mag[k - 1]), b = std::log(mag[k]), c = std::log(mag[k + 1]);
    const double delta = 0.5 * (a - c) / (a - 2.0 * b + c);
    return (static_cast<double>(k) + delta) * kFs / static_cast<double>(N);
}

// Energy of y[start, start + len) between lo and hi Hz (Hann window, zero-padded FFT).
double BandEnergy(const std::vector<float>& y, long start, long len, double lo, double hi)
{
    const size_t padded = 65536;
    auto mag = Spectrum(y, start, static_cast<size_t>(len), padded);
    double e = 0.0;
    for (size_t k = 0; k < mag.size(); ++k)
    {
        const double f = static_cast<double>(k) * kFs / static_cast<double>(padded);
        if (f >= lo && f <= hi)
        {
            e += mag[k] * mag[k];
        }
    }
    return e;
}

double Stddev(const std::vector<double>& v)
{
    double m = 0.0;
    for (double x : v)
    {
        m += x;
    }
    m /= static_cast<double>(v.size());
    double s = 0.0;
    for (double x : v)
    {
        s += (x - m) * (x - m);
    }
    return std::sqrt(s / static_cast<double>(v.size()));
}

float XForGrain(float seconds)
{
    return std::log(seconds / 0.005f) / std::log(100.0f);
}

// A full run with per-sample taps of the readers and the morph value.
struct Taps
{
    std::vector<float> wet, conv, gran;
    std::vector<double> morph;
};

void RunTapped(Rig& r, long count, const std::vector<float>& in, Taps& t)
{
    for (long i = 0; i < count; ++i, ++r.n)
    {
        if (r.n % 48 == 0)
        {
            r.d.SetParams(r.p.time, r.p.fdbk, r.p.diff, r.p.gran, r.p.size, r.p.ptch, r.p.sprd);
        }
        t.wet.push_back(r.d.Process(in[r.n]));
        t.conv.push_back(r.d.LastConv());
        t.gran.push_back(r.d.LastGran());
        t.morph.push_back(r.d.MorphValue());
    }
}

double MaxStep(const std::vector<float>& v, size_t from)
{
    double s = 0.0;
    for (size_t i = std::max<size_t>(from, 1); i < v.size(); ++i)
    {
        s = std::max(s, std::fabs(static_cast<double>(v[i]) - static_cast<double>(v[i - 1])));
    }
    return s;
}

double MaxAbs(const std::vector<float>& v, size_t from)
{
    double m = 0.0;
    for (size_t i = from; i < v.size(); ++i)
    {
        m = std::max(m, static_cast<double>(std::fabs(v[i])));
    }
    return m;
}

void WriteWav(const std::string& path, const std::vector<float>& y)
{
    std::FILE* f = std::fopen(path.c_str(), "wb");
    Check(f != nullptr, "WAV export: output file opens");
    if (!f)
    {
        return;
    }
    const uint32_t dataBytes = static_cast<uint32_t>(y.size() * 2);
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f);
    u32(36 + dataBytes);
    std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16);
    u16(1);              // PCM
    u16(1);              // mono
    u32(48000);
    u32(48000 * 2);
    u16(2);
    u16(16);
    std::fwrite("data", 1, 4, f);
    u32(dataBytes);
    for (float v : y)
    {
        const float c = std::min(1.0f, std::max(-1.0f, v));
        const int16_t s = static_cast<int16_t>(std::lround(c * 32767.0f));
        std::fwrite(&s, 2, 1, f);
    }
    std::fclose(f);
}

// ---------------------------------------------------------------- read safety

struct SafetyCase
{
    float timeS, size, sprd, ptch, seconds;
};

void TestReadSafety()
{
    // Includes start-up (history almost empty), TIME 5 s with SPRD 1, 500 ms grains, and PTCH at both ends.
    const SafetyCase cases[] = {
        {5.0f, 1.0f, 1.0f, 0.0f, 14.0f}, {5.0f, 1.0f, 1.0f, 1.0f, 14.0f}, {5.0f, 0.5f, 1.0f, 0.5f, 14.0f},
        {0.1f, 0.0f, 1.0f, 1.0f, 4.0f},  {0.01f, 0.3f, 1.0f, 0.0f, 4.0f}, {1.0f, 0.95f, 1.0f, PtchInverse(0.5f), 8.0f},
        {3.0f, 1.0f, 0.5f, PtchInverse(-0.5f), 12.0f}, {0.001f, 1.0f, 1.0f, 1.0f, 3.0f}, {2.0f, 0.8f, 0.0f, 1.0f, 8.0f},
    };
    uint64_t reads = 0, engineViolations = 0, bad = 0, nonFinite = 0, spawns = 0;
    double minSlack = 1e30;
    for (const SafetyCase& c : cases)
    {
        Rig r;
        // Poison the history: any read of an unwritten slot becomes NaN and shows in the grain output.
        std::fill(r.storage.begin(), r.storage.end(), std::nanf(""));
        r.d.SetGrainReadHook(ReadHook);
        g_rs = ReadStats();
        r.p.time = XForTime(c.timeS);
        r.p.gran = 1.0f;
        r.p.size = c.size;
        r.p.sprd = c.sprd;
        r.p.ptch = c.ptch;
        auto noise = Noise(static_cast<long>(c.seconds * kFs), 0.3f, 11);
        for (long i = 0; i < static_cast<long>(c.seconds * kFs); ++i, ++r.n)
        {
            if (r.n % 48 == 0)
            {
                r.d.SetParams(r.p.time, r.p.fdbk, r.p.diff, r.p.gran, r.p.size, r.p.ptch, r.p.sprd);
            }
            r.d.Process(noise[i]);
            nonFinite += !std::isfinite(r.d.LastGran());
        }
        reads += g_rs.reads;
        engineViolations += r.d.GrainViolations();
        bad += g_rs.badClosedForm + g_rs.outOfRange + g_rs.pastEnd;
        spawns += r.d.Spawned();
        minSlack = std::min(minSlack, g_rs.minSlack);
    }
    std::printf("  read safety: %llu grain reads over %zu configs, %llu spawned; closed-form violations %llu, engine violations %llu, "
                "non-finite (poisoned history) %llu, smallest slack to a bound %.3f samples\n",
        static_cast<unsigned long long>(reads), sizeof cases / sizeof cases[0], static_cast<unsigned long long>(spawns),
        static_cast<unsigned long long>(bad), static_cast<unsigned long long>(engineViolations), static_cast<unsigned long long>(nonFinite), minSlack);
    Check(reads > 100000 && spawns > 1000, "read safety: the setup produced grain reads");
    Check(bad == 0, "read safety: every read age equals A + (1 - r) n and lies in [G, min(w, capacity) - G]");
    Check(engineViolations == 0, "read safety: the engine's own per-read assertion never fires");
    Check(nonFinite == 0, "read safety: no grain ever reads an unwritten (NaN-poisoned) slot");
}

// ---------------------------------------------------------------- pitch

void TestPitch()
{
    const struct { float st; double want; } cases[] = {{12.0f, 880.0}, {-12.0f, 220.0}};
    for (auto c : cases)
    {
        Rig r;
        r.p.gran = 1.0f;
        r.p.time = XForTime(0.2f);
        r.p.size = XForGrain(0.4f);                  // 400 ms grains
        r.p.ptch = PtchInverse(c.st / 24.0f);
        auto y = r.Run(6 * 48000, Sine(440.0f, 0.4f));
        const double hz = EstimateHz(y, 3 * 48000);
        const double err = std::fabs(hz / c.want - 1.0);
        std::printf("  pitch %+.0f st (x = %.4f, grain %.1f ms): estimated %.3f Hz, want %.0f, error %.4f %% (limit 1 %%)\n", c.st, r.p.ptch,
            1000.0 * GrainSeconds(r.p.size), hz, c.want, 100.0 * err);
        char msg[96];
        std::snprintf(msg, sizeof msg, "pitch %+.0f st: output is %.0f Hz within 1 %%", c.st, c.want);
        Check(err <= 0.01, msg);
    }
}

// ---------------------------------------------------------------- determinism and spread

double ClampTest(double v, double lo, double hi) { return std::min(std::max(v, lo), hi); }

// Runs 12 s at the given SPRD and returns the start ages of the spawns after 8 s; checks each spawn's
// clamp and request against the test's own arithmetic.
std::vector<double> CollectStartAges(float sprd, bool* allExact, double* maxApRounding, double* maxTimeErr, size_t* clamped)
{
    Rig r;
    g_spawns.clear();
    r.d.SetGrainSpawnHook(SpawnHook);
    r.p.gran = 1.0f;
    r.p.time = XForTime(2.0f);
    r.p.size = 0.3f;
    r.p.sprd = sprd;
    r.Run(12 * 48000, Sine(440.0f, 0.4f));
    std::vector<double> ages;
    *allExact = true;
    *maxApRounding = 0.0;
    *maxTimeErr = 0.0;
    *clamped = 0;
    const double timeWant = static_cast<double>(TimeSeconds(r.p.time)) * kFs;
    const double lap = static_cast<double>(r.p.size) * (timeWant - kG);
    for (const auto& s : g_spawns)
    {
        const double N = s.N;
        const double aMin = kG + std::max(0.0, (s.r - 1.0) * N);
        const double aMax = std::min(static_cast<double>(s.w), kCap) - kG - std::max(0.0, (1.0 - s.r) * N);
        const double req = s.time - s.apSum + s.u * (s.sprd * (s.time * 0.5 + N));
        const double want = ClampTest(req, aMin, aMax);
        *allExact = *allExact && s.a == want && s.aReq == req && aMin <= aMax;
        if (s.w >= 8 * 48000)
        {
            ages.push_back(s.a);
            *clamped += (s.a != s.aReq);
            *maxTimeErr = std::max(*maxTimeErr, std::fabs(s.time - timeWant));
            if (sprd == 0.0f)
            {
                *maxApRounding = std::max(*maxApRounding, std::fabs((s.time - s.apSum) - (timeWant - lap)));
            }
        }
    }
    return ages;
}

void TestDeterminismAndSpread()
{
    double std3[3];
    const float sprds[3] = {0.0f, 0.5f, 1.0f};
    for (int i = 0; i < 3; ++i)
    {
        bool exact = false;
        double rounding = 0.0, timeErr = 0.0;
        size_t clamped = 0;
        auto ages = CollectStartAges(sprds[i], &exact, &rounding, &timeErr, &clamped);
        Check(!ages.empty(), "spread: grains were spawned after 8 s");
        std3[i] = Stddev(ages);
        const double D = sprds[i] * (2.0 * kFs / 2.0 + 0.0199 * kFs);
        std::printf("  spread SPRD %.1f: %zu grains, start-age stddev %.2f samples (uniform +-D theory %.2f), %zu clamped\n", sprds[i], ages.size(),
            std3[i], D / std::sqrt(3.0), clamped);
        Check(exact, "spawn: every start age equals the clamp of its request to the closed-form range");
        if (sprds[i] == 0.0f)
        {
            std::printf("  SPRD 0: start age minus (TIME - L_ap) worst %.3f samples (4 stage roundings, limit 2), TIME mapping error %.2e\n", rounding, timeErr);
            Check(std3[i] == 0.0, "SPRD 0: every grain starts at the same age");
            Check(rounding <= 2.0, "SPRD 0: start age equals TIME - L_ap to within the four stage-length roundings (2 samples)");
            Check(timeErr < 1e-6, "SPRD 0: the smoothed TIME equals its mapping");
            Check(clamped == 0, "SPRD 0 case is unclamped, so the raw TIME - L_ap is what was checked");
        }
    }
    Check(std3[0] < std3[1] && std3[1] < std3[2], "spread: start-age stddev strictly increases as SPRD goes 0 -> 0.5 -> 1");
}

// ---------------------------------------------------------------- overlap, envelope, pool

// Every spawned grain is owed N + 1 reads (n = 0..N reaches the envelope's last table entry): the reads
// done plus the reads the running grains still owe must equal the sum over all spawns.
bool ReadsOwedMatch(const Rig& r)
{
    uint64_t total = 0;
    for (const auto& s : g_spawns)
    {
        total += static_cast<uint64_t>(s.N) + 1;
    }
    std::printf("  reads: %llu done + %llu owed = %llu, spawns owe %llu\n", static_cast<unsigned long long>(r.d.GrainReads()),
        static_cast<unsigned long long>(r.d.PendingReads()), static_cast<unsigned long long>(r.d.GrainReads() + r.d.PendingReads()),
        static_cast<unsigned long long>(total));
    return r.d.GrainReads() + r.d.PendingReads() == total;
}

void TestOverlapSweep()
{
    Rig r;
    r.d.SetGrainReadHook(ReadHook);
    r.d.SetGrainSpawnHook(SpawnHook);
    g_spawns.clear();
    g_rs = ReadStats();
    r.p.gran = 1.0f;
    r.p.time = XForTime(1.0f);
    r.p.fdbk = XForGain(0.5f);
    r.p.sprd = 0.5f;
    const long total = 10 * 48000;
    auto noise = Noise(total, 0.3f, 5);
    int maxSeen = 0;
    bool finite = true;
    for (long b = 0; b < total / 48; ++b)
    {
        const double t = static_cast<double>(b) * 48.0 / kFs;
        r.p.size = static_cast<float>(0.5 + 0.5 * std::sin(kTwoPi * 0.37 * t));       // 5 ms .. 500 ms and back, several times
        r.p.ptch = static_cast<float>(0.5 + 0.5 * std::sin(kTwoPi * 0.23 * t + 1.0)); // -24 .. +24 st
        for (int k = 0; k < 48; ++k)
        {
            if (k == 0)
            {
                r.d.SetParams(r.p.time, r.p.fdbk, r.p.diff, r.p.gran, r.p.size, r.p.ptch, r.p.sprd);
            }
            const float y = r.d.Process(noise[r.n]);
            ++r.n;
            finite = finite && std::isfinite(y);
            maxSeen = std::max(maxSeen, r.d.ActiveVoices());
        }
    }
    const uint64_t live = static_cast<uint64_t>(r.d.ActiveVoices());
    std::printf("  overlap sweep 10 s: max active voices %d (limit 8), spawned %llu = completed %llu + active %llu, busy skips %llu, no-room skips %llu, "
                "violations %llu\n", maxSeen, static_cast<unsigned long long>(r.d.Spawned()), static_cast<unsigned long long>(r.d.Completed()),
        static_cast<unsigned long long>(live), static_cast<unsigned long long>(r.d.BusySkips()), static_cast<unsigned long long>(r.d.NoRoomSkips()),
        static_cast<unsigned long long>(r.d.GrainViolations()));
    Check(finite, "sweep: output stays finite");
    Check(maxSeen <= MorphDelay::kVoices && r.d.MaxActive() <= MorphDelay::kVoices, "sweep: active voices never exceed 8");
    Check(r.d.Spawned() > 1000, "sweep: the setup spawned many grains");
    Check(r.d.Spawned() == r.d.Completed() + live, "sweep: every spawned grain either ran to its last envelope entry or is still running (none stolen or truncated)");
    Check(ReadsOwedMatch(r), "sweep: reads done + reads owed equals N + 1 for every spawned grain, so each voice reaches its last table entry");
    Check(g_rs.pastEnd == 0 && g_rs.badClosedForm == 0 && g_rs.outOfRange == 0 && r.d.GrainViolations() == 0, "sweep: every grain read stays in the closed-form safe range");
}

void TestPoolExhaustion()
{
    Rig r;
    r.d.SetGrainReadHook(ReadHook);
    r.d.SetGrainSpawnHook(SpawnHook);
    g_spawns.clear();
    g_rs = ReadStats();
    r.p.gran = 1.0f;
    r.p.time = XForTime(1.0f);
    r.p.sprd = 0.3f;
    r.p.size = 1.0f;                                        // 500 ms grains: 4-5 live
    auto noise = Noise(20 * 48000, 0.3f, 3);
    auto in = [&](long n) { return noise[n]; };
    r.Run(3 * 48000, in);                                   // 500 ms grains: 4-5 live
    // Ramp SIZE from 1 down to 0 in 0.25 s (5 ms grains every 1.25 ms pile up on the long ones) and back
    // up in 0.25 s, six times. A step change is phase-locked to the long grains' ends and can sit exactly
    // at 8 voices, so the ramp is the setup that exhausts the pool.
    for (int k = 0; k < 6; ++k)
    {
        for (int dir = 0; dir < 2; ++dir)
        {
            for (int b = 0; b < 250; ++b)
            {
                const float x = static_cast<float>(b) / 250.0f;
                r.p.size = dir == 0 ? 1.0f - x : x;
                r.Run(48, in);
            }
        }
    }
    r.Run(48000, in);
    const uint64_t skips = r.d.BusySkips();
    const uint64_t live = static_cast<uint64_t>(r.d.ActiveVoices());
    std::printf("  pool exhaustion: %llu spawns skipped while all 8 voices were busy; spawned %llu = completed %llu + active %llu; max active %d\n",
        static_cast<unsigned long long>(skips), static_cast<unsigned long long>(r.d.Spawned()), static_cast<unsigned long long>(r.d.Completed()),
        static_cast<unsigned long long>(live), r.d.MaxActive());
    Check(skips > 0, "pool: the setup exhausted the pool (spawns were skipped)");
    Check(r.d.MaxActive() == MorphDelay::kVoices, "pool: all eight voices were in use at the peak");
    Check(r.d.Spawned() == r.d.Completed() + live, "pool: skipping never steals or truncates a running grain");
    Check(ReadsOwedMatch(r), "pool: reads done + reads owed equals N + 1 for every spawned grain");
    Check(g_rs.pastEnd == 0 && g_rs.badClosedForm == 0 && g_rs.outOfRange == 0, "pool: reads stay in range");
}

// ---------------------------------------------------------------- morph endpoints

bool SameBits(const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

void TestEndpoints()
{
    auto noise = Noise(6 * 48000, 0.2f, 9);
    auto in = [&](long n) { return noise[n]; };
    for (float g : {0.0f, 1.0f})
    {
        std::vector<float> run[2];
        for (int forced = 0; forced < 2; ++forced)
        {
            Rig r;
            r.p.time = XForTime(0.3f);
            r.p.fdbk = XForGain(0.5f);
            r.p.diff = 0.5f;
            r.p.size = 0.4f;
            r.p.ptch = 0.62f;
            r.p.sprd = 0.7f;
            r.p.gran = g;
            // GRAN 0: force the granular output to 0 in the second run; GRAN 1: force the conventional one.
            r.d.ForceReaderZero(forced && g == 1.0f, forced && g == 0.0f);
            run[forced] = r.Run(6 * 48000, in);
        }
        const float peak = static_cast<float>(MaxAbs(run[0], 0));
        std::printf("  endpoint GRAN %.0f: normal vs other reader forced to 0, %zu samples, peak %.4f, bit-identical %s\n", g, run[0].size(), peak,
            SameBits(run[0], run[1]) ? "yes" : "NO");
        Check(peak > 0.05f, "endpoint: the output is not silent (the comparison means something)");
        Check(SameBits(run[0], run[1]), g == 0.0f ? "GRAN 0: out[0] equals a run with the granular output forced to 0, bit for bit"
                                                  : "GRAN 1: out[0] equals a run with the conventional output forced to 0, bit for bit");
    }

    // The smoothed GRAN reaches 0 and 1 exactly, and from then the morph is exactly one reader.
    for (float target : {0.0f, 1.0f})
    {
        Rig r;
        r.p.time = XForTime(0.3f);
        r.p.size = 0.4f;
        r.p.sprd = 0.7f;
        r.p.gran = 0.5f;
        r.Run(48000, in);
        r.p.gran = target;
        long reached = -1;
        bool sawInterior = false, exactAfter = true;
        long tail = 0;
        for (long i = 0; i < 6 * 48000 - 48000; ++i, ++r.n)
        {
            if (r.n % 48 == 0)
            {
                r.d.SetParams(r.p.time, r.p.fdbk, r.p.diff, r.p.gran, r.p.size, r.p.ptch, r.p.sprd);
            }
            r.d.Process(noise[r.n % noise.size()]);
            const double m = r.d.MorphValue();
            sawInterior = sawInterior || (m > 0.0 && m < 1.0);
            if (reached < 0 && m == target)
            {
                reached = i;
            }
            if (reached >= 0)
            {
                ++tail;
                const float want = target == 0.0f ? r.d.LastConv() : r.d.LastGran();
                const float got = r.d.LastMorphed();
                exactAfter = exactAfter && m == target && std::memcmp(&want, &got, sizeof(float)) == 0;
            }
        }
        std::printf("  GRAN 0.5 -> %.0f: exact after %ld samples (%.2f s), then %ld samples with morphed == that reader bit-exact: %s\n", target, reached,
            static_cast<double>(reached) / kFs, tail, exactAfter ? "yes" : "NO");
        Check(sawInterior && reached > 0, "endpoint: GRAN glides (interior values seen) and then lands exactly on its target");
        Check(tail > 48000 && exactAfter, "endpoint: after landing, the pre-diffusion morph is bit-identical to the one reader");
    }
}

// ---------------------------------------------------------------- recursion

struct RecursionResult
{
    std::vector<float> wet;
};

RecursionResult RunRecursion(float gran, float seconds)
{
    Rig r;
    r.p.time = XForTime(1.0f);
    r.p.size = 0.65f;                                       // grains 99.6 ms; keeps TIME - L_ap above the +12 st clamp
    r.p.fdbk = XForGain(0.6f);
    r.p.ptch = PtchInverse(0.5f);                           // +12 st
    r.p.gran = gran;
    auto burst = [](long n) {
        if (n >= 9600) { return 0.0f; }                     // 200 ms of 220 Hz at 0.3, 5 ms linear ramps in and out
        float env = std::min(1.0f, std::min(static_cast<float>(n), static_cast<float>(9600 - n)) / 240.0f);
        return 0.3f * env * static_cast<float>(std::sin(kTwoPi * 220.0 * static_cast<double>(n) / kFs));
    };
    return {r.Run(static_cast<long>(seconds * kFs), burst)};
}

void TestRecursion()
{
    auto g1 = RunRecursion(1.0f, 4.0f);
    auto g0 = RunRecursion(0.0f, 4.0f);
    // Cycle k of a 1 s TIME occupies [k s - 0.2 s, k s + 0.8 s).
    const long c1 = static_cast<long>(0.8 * kFs), c2 = static_cast<long>(1.8 * kFs), len = 48000;
    const double e1_880 = BandEnergy(g1.wet, c1, len, 820.0, 940.0), e1_440 = BandEnergy(g1.wet, c1, len, 400.0, 480.0);
    const double e2_880 = BandEnergy(g1.wet, c2, len, 820.0, 940.0), e2_440 = BandEnergy(g1.wet, c2, len, 400.0, 480.0);
    const double ctl2_880 = BandEnergy(g0.wet, c2, len, 820.0, 940.0);
    const double dB = 10.0 * std::log10(e2_880 / std::max(ctl2_880, 1e-300));
    std::printf("  recursion (GRAN 1, +12 st, FDBK 0.6, 220 Hz burst): cycle 1 band energy 440 Hz %.3e, 880 Hz %.3e; cycle 2 440 Hz %.3e, 880 Hz %.3e; "
                "GRAN 0 control cycle 2 at 880 Hz %.3e; ratio %.1f dB (limit 20)\n", e1_440, e1_880, e2_440, e2_880, ctl2_880, dB);
    Check(e2_880 > 0.0 && dB >= 20.0, "recursion: the second feedback cycle has >= 20 dB more 880 Hz energy than the GRAN 0 control");
    Check(e1_440 > e1_880, "recursion: the first cycle is the single octave up (440 Hz above 880 Hz)");
    WriteWav(std::string(FROGGERS_TEST_OUT_DIR) + "/recursion_220hz_plus12_fdbk60.wav", g1.wet);
}

// ---------------------------------------------------------------- GRAN sweep step bound (tasks.md 3.4)

void TestGranSweep()
{
    struct Cfg { const char* name; float sprd, ptch; };
    const Cfg cfgs[] = {{"SPRD 0, PTCH centre", 0.0f, 0.5f}, {"SPRD 0.5, PTCH +12 st", 0.5f, PtchInverse(0.5f)}};
    const long total = 13 * 48000;
    auto sine = Sine(440.0f, 0.4f);
    std::vector<float> in(total);
    for (long i = 0; i < total; ++i)
    {
        in[i] = sine(i);
    }
    for (const Cfg& c : cfgs)
    {
        auto setup = [&](Rig& r) {
            r.p.time = XForTime(0.1f);
            r.p.size = 0.5f;
            r.p.sprd = c.sprd;
            r.p.ptch = c.ptch;
        };
        Taps ctl0, ctl1, sweep;
        {
            Rig r; setup(r); r.p.gran = 0.0f; RunTapped(r, total, in, ctl0);
        }
        {
            Rig r; setup(r); r.p.gran = 1.0f; RunTapped(r, total, in, ctl1);
        }
        {
            // GRAN 0 for 3 s, stepped to 1 for 5 s, stepped back to 0 for 5 s; each step lands on a block boundary.
            Rig r; setup(r);
            r.p.gran = 0.0f; RunTapped(r, 3 * 48000, in, sweep);
            r.p.gran = 1.0f; RunTapped(r, 5 * 48000, in, sweep);
            r.p.gran = 0.0f; RunTapped(r, 5 * 48000, in, sweep);
        }
        const size_t from = 48000;                           // history full and grains running
        // Each reader's own max step and peak, from the control runs where GRAN never moves. On a correct
        // engine they equal the in-run values (FDBK 0, so the readers do not depend on GRAN); see below.
        const double Sc = MaxStep(ctl0.conv, from), Sg = MaxStep(ctl1.gran, from);
        const double P = std::max(MaxAbs(ctl0.conv, from), MaxAbs(ctl1.gran, from));
        double D = 0.0;
        for (size_t i = std::max<size_t>(from, 1); i < sweep.morph.size(); ++i)
        {
            D = std::max(D, std::fabs(sweep.morph[i] - sweep.morph[i - 1]));
        }
        const double bound = std::max(Sc, Sg) + D * 2.0 * P;
        const double step = MaxStep(sweep.wet, from);
        // The tasks.md wording, "each reader's own max step in that run", measured on the sweep run itself.
        const double ScIn = MaxStep(sweep.conv, from), SgIn = MaxStep(sweep.gran, from);
        const double PIn = std::max(MaxAbs(sweep.conv, from), MaxAbs(sweep.gran, from));
        const double boundIn = std::max(ScIn, SgIn) + D * 2.0 * PIn;
        std::printf("  GRAN sweep [%s]: wet max step %.6f <= bound %.6f (S_c %.6f, S_g %.6f, D %.3e, P %.4f); in-run readers: S_c %.6f S_g %.6f, in-run bound %.6f %s\n",
            c.name, step, bound, Sc, Sg, D, P, ScIn, SgIn, boundIn, step <= boundIn ? "holds" : "violated");
        Check(D > 0.0 && step > 0.0 && Sg > 0.0, "GRAN sweep: the setup moved GRAN and produced signal");
        Check(step <= bound, "GRAN sweep: wet max step <= max(S_c, S_g) + D * 2P, readers measured with GRAN held");
        Check(ScIn == Sc && SgIn == Sg, "GRAN sweep: moving GRAN leaves each reader's own output unchanged (no voice reset, no state coupling)");
    }
}

// ---------------------------------------------------------------- Clear reseeds the RNG

void TestClearReseeds()
{
    Rig r;
    r.p.gran = 1.0f;
    r.p.time = XForTime(0.5f);
    r.p.size = 0.4f;
    r.p.sprd = 1.0f;
    auto noise = Noise(3 * 48000, 0.3f, 21);
    auto in = [&](long n) { return noise[n]; };
    auto a = r.Run(3 * 48000, in);
    r.d.Clear();
    r.n = 0;
    auto b = r.Run(3 * 48000, in);
    std::printf("  clear: two runs of %zu samples around Clear(), bit-identical %s\n", a.size(), SameBits(a, b) ? "yes" : "NO");
    Check(MaxAbs(a, 48000) > 0.01, "clear: the run is not silent");
    Check(SameBits(a, b), "Clear() reseeds the grain RNG and voices: the same input replays bit for bit");
}

// ---------------------------------------------------------------- Clear resets the voice count

void TestClearResetsActive()
{
    Rig r;
    r.p.gran = 1.0f;
    r.p.time = XForTime(0.5f);
    r.p.size = 1.0f;                                        // 500 ms grains: several live at once
    auto noise = Noise(3 * 48000, 0.3f, 21);
    r.Run(3 * 48000, [&](long n) { return noise[n]; });
    const int before = r.d.ActiveVoices();
    r.d.Clear();
    std::printf("  clear: %d active voices before Clear(), %d after\n", before, r.d.ActiveVoices());
    Check(before > 0, "clear: the setup left voices active (the check is not vacuous)");
    Check(r.d.ActiveVoices() == 0, "Clear() resets the active-voice count");
}

// ---------------------------------------------------------------- Start-age bounds, closed form

// Synthetic inputs against design 5 with G = 2: A_min = G + max(0, (r-1)N), A_max = w - G - max(0, (1-r)N).
// Expected values are written out by hand, so each of the two max() terms is the only thing separating
// a case from its plain-guard value.
void TestGrainStartBounds()
{
    struct Case { const char* name; double w, r, N, aMin, aMax; bool skip; };
    const Case cases[] = {
        {"r = 1 (neither term)",           10000.0, 1.0, 4800.0, 2.0,    9998.0, false},
        {"r = 2 ((r-1)N term, 4800)",      10000.0, 2.0, 4800.0, 4802.0, 9998.0, false},
        {"r = 0.5 ((1-r)N term, 2400)",    10000.0, 0.5, 4800.0, 2.0,    7598.0, false},
        {"r = 2, short history (skip)",     4000.0, 2.0, 4800.0, 4802.0, 3998.0, true},
        {"r = 0, short history (skip)",     1000.0, 0.0, 4800.0, 2.0,   -3802.0, true},
    };
    for (const Case& c : cases)
    {
        const MorphDelay::GrainBounds b = MorphDelay::GrainStartBounds(c.w, c.r, c.N);
        std::printf("  bounds %-30s aMin %.1f aMax %.1f\n", c.name, b.aMin, b.aMax);
        Check(b.aMin == c.aMin, c.name);
        Check(b.aMax == c.aMax, c.name);
        Check((b.aMin > b.aMax) == c.skip, c.name);
    }
}

// ---------------------------------------------------------------- WAV exports

std::vector<float> Pluck(long count)
{
    // Deterministic plucked notes: A2, E3, A3, C#4, then a rest, repeating each 1.25 s.
    const double notes[] = {110.0, 164.81, 220.0, 277.18, 0.0, 220.0};
    std::vector<float> y(count, 0.0f);
    for (long i = 0; i < count; ++i)
    {
        const long k = i / 60000;
        const double t = static_cast<double>(i % 60000) / kFs, f = notes[k % 6];
        double v = 0.0;
        for (int h = 1; h <= 4 && f > 0.0; ++h)
        {
            v += std::sin(kTwoPi * f * h * t) * std::exp(-t / (0.35 / h)) / h;
        }
        y[i] = static_cast<float>(0.3 * v);
    }
    return y;
}

void TestExports()
{
    struct Export { const char* file; float time, fdbk, diff, gran, size, ptch, sprd; };
    const Export ex[] = {
        {"shimmer_octave_up.wav", 0.45f, 0.65f, 0.3f, 1.0f, 0.7f, 0.8653f, 0.2f},
        {"octave_down.wav", 0.40f, 0.5f, 0.2f, 1.0f, 0.7f, 0.1347f, 0.1f},
        {"cloud_size_high_sprd_1.wav", 0.60f, 0.4f, 0.4f, 1.0f, 0.9f, 0.5f, 1.0f},
    };
    auto pluck = Pluck(8 * 48000);
    for (const Export& e : ex)
    {
        Rig r;
        r.p.time = XForTime(e.time);
        r.p.fdbk = XForGain(e.fdbk);
        r.p.diff = e.diff;
        r.p.gran = e.gran;
        r.p.size = e.size;
        r.p.ptch = e.ptch;
        r.p.sprd = e.sprd;
        auto y = r.Run(8 * 48000, [&](long n) { return pluck[n]; });
        const double peak = MaxAbs(y, 0);
        bool finite = true;
        for (float v : y)
        {
            finite = finite && std::isfinite(v);
        }
        std::printf("  export %s: 8 s, wet peak %.3f\n", e.file, peak);
        Check(finite && peak > 0.02 && peak < 1.0, "export: the wet signal is finite, audible and below full scale");
        WriteWav(std::string(FROGGERS_TEST_OUT_DIR) + "/" + e.file, y);
    }
}
}

int main()
{
    std::filesystem::create_directories(FROGGERS_TEST_OUT_DIR);
    TestReadSafety();
    TestPitch();
    TestDeterminismAndSpread();
    TestOverlapSweep();
    TestPoolExhaustion();
    TestEndpoints();
    TestRecursion();
    TestGranSweep();
    TestClearReseeds();
    TestClearResetsActive();
    TestGrainStartBounds();
    TestExports();

    if (g_failures != 0)
    {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("MorphDelay_granular_test: all checks passed\n");
    return 0;
}
