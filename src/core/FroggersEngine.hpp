#pragma once

#include "Comb.hpp"
#include "FroggersVariant.hpp"
#include "Marbles.hpp"
#if FROGGERS_HAS_DELAY_PAGE
#include "MorphDelay.hpp"
#endif
#include "Page.hpp"
#include "PolynomialDrive.hpp"
#include "ResonantBump.hpp"
#include "RGen.hpp"
#include "SchmidtTrigger.hpp"
#include "SDDSine.hpp"
#include "TanhSaturator.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <tuple>

using SimFxInsertFn = float (*)(float bumpIn, void* ctx);

struct FroggersEngine
{
    ModMgr* m_modMgr;
    Page* m_audioGenParams;
#if FROGGERS_HAS_DELAY_PAGE
    Page* m_delayParams;
#endif
#if FROGGERS_HAS_REVERB
    Page* m_reverbParams;
#endif
    Page* m_filterParams;
    Page* m_driveParams;

    RuntimeParam m_v1vo;
    RuntimeParam m_v2vo;
    RuntimeParam m_v3vo;
    RuntimeParam m_xcpl;
    RuntimeParam m_pm1;
    RuntimeParam m_pm2;
    RuntimeParam m_oscLvl;

    float m_ph1;
    float m_ph2;
    float m_ph3;
    uint8_t m_vco1Wave;
    uint8_t m_vco2Wave;
    float m_m5Hold;
    float m_m5Out;
    uint32_t m_m5Counter;

#if FROGGERS_HAS_REVERB
    RuntimeParam m_rvMix;
    RuntimeParam m_rvSize;
    RuntimeParam m_rvDecay;
    RuntimeParam m_rvPre;
    RuntimeParam m_rvDamp;
    RuntimeParam m_rvWidth;
    RuntimeParam m_rvDiffusion;
    float m_reverbWetL = 0.0f;
    float m_reverbWetR = 0.0f;
    float m_lastRvMix = 0.0f;
    size_t m_rvIndexA;
    size_t m_rvIndexB;
    size_t m_rvPreIndex;
    static constexpr size_t x_rvSize = 4096;
    float m_rvLineA[x_rvSize];
    float m_rvLineB[x_rvSize];
    float m_rvPreLine[x_rvSize];
    OPLowPassFilter m_rvDampFilter;

    // Reverb stays bypassed while the mix rests at zero. Separate enter and
    // exit thresholds so a knob parked on the boundary cannot alternate
    // between processed and skipped every sample.
    static constexpr float x_rvBypassEnter = 1e-4f;
    static constexpr float x_rvBypassExit = 5e-4f;
    bool m_rvBypassed = true;
#endif

    RuntimeParam m_pureDelaySeconds;
    RuntimeParam m_bumpFreq;
    RuntimeParam m_bumpResonance;
    RuntimeParam m_bumpWidth;
    RuntimeParam m_comf;
    RuntimeParam m_comq;
    RuntimeParam m_cmlp;

    RuntimeParam m_srr1;
    RuntimeParam m_srr2;
    RuntimeParam m_fuzz;
    RuntimeParam m_digr;
    RuntimeParam m_hash;

    ResonantBump m_resonantBump;
    Comb m_comFilter;
    PureDelay m_pureDelay;

#if FROGGERS_HAS_DELAY_PAGE
    // The delay's history and all-pass buffers belong to the firmware (SDRAM, which is not usable
    // until the board is initialised). The engine only holds pointers: binding them and building
    // the engine touch no buffer memory; OnHardwareReady() is the first thing that does.
    MorphDelay m_delay;
    float* m_delayHistory = nullptr;
    float* m_delayAp[MorphDelay::kStages] = {nullptr, nullptr, nullptr, nullptr};
#endif

    FrogBlock m_frogBlock;

    Marbles m_marbles;

    OPLowPassFilter m_extEnvFilter;
    SchmidtTrigger m_extGate;
    TanhSaturator<true> m_extInputLimiter;
    static constexpr float x_extInputLimiterDrive = 5.0f;

    float m_sampleRate = 44100.0f;
    float m_envelopeLevel = 0.0f;
    SimFxInsertFn m_simFxInsert = nullptr;
    void* m_simFxInsertCtx = nullptr;

    struct V2ModTapHooks
    {
        void (*processOsc)(float v1, float v2, float v3, void* ctx) = nullptr;
        void (*syncMarbles)(float marbles1, float marbles2, void* ctx) = nullptr;
        void* ctx = nullptr;
    };

    V2ModTapHooks m_v2ModTapHooks{};
    bool m_v2ModTapLayout = false;

    static float WrapPhase(float p)
    {
        return p - std::floor(p);
    }

    static float EvalWave(float phaseWrapped01, uint8_t wave)
    {
        if (wave == 0)
        {
            return SDDSine::Evaluate(phaseWrapped01);
        }
        if (wave == 1)
        {
            return 2.0f * phaseWrapped01 - 1.0f;
        }
        return (phaseWrapped01 < 0.5f) ? 1.0f : -1.0f;
    }

    void ApplySmoothingRates()
    {
        RuntimeParam* params[] = {
            &m_v1vo, &m_v2vo, &m_v3vo, &m_xcpl, &m_pm1, &m_pm2, &m_oscLvl,
#if FROGGERS_HAS_REVERB
            &m_rvMix, &m_rvSize, &m_rvDecay, &m_rvPre, &m_rvDamp, &m_rvWidth, &m_rvDiffusion,
#endif
            &m_pureDelaySeconds, &m_bumpFreq, &m_bumpResonance, &m_bumpWidth,
            &m_comf, &m_comq, &m_cmlp,
            &m_srr1, &m_srr2, &m_fuzz, &m_digr, &m_hash,
        };
        for (RuntimeParam* param : params)
        {
            param->SetSmoothingRate(m_sampleRate);
        }
    }

    void SetSampleRate(float sampleRate)
    {
        m_sampleRate = sampleRate;
        m_extEnvFilter.SetAlphaFromNatFreq(5.0f / m_sampleRate);
        m_extInputLimiter.SetInputGain(x_extInputLimiterDrive);
        m_marbles.SetSampleRate(m_sampleRate);
        ApplySmoothingRates();
    }

#if FROGGERS_HAS_DELAY_PAGE
    void SetDelayStorage(float* history, float* const ap[MorphDelay::kStages])
    {
        m_delayHistory = history;
        for (int i = 0; i < MorphDelay::kStages; ++i)
        {
            m_delayAp[i] = ap[i];
        }
    }
#endif

    // Called once, after the board (and so SDRAM) is up and before audio starts. Guitar zeroes the
    // delay buffers here; Solo has nothing to do (its DaisyIO does not call it).
    void OnHardwareReady()
    {
#if FROGGERS_HAS_DELAY_PAGE
        m_delay.Init(m_delayHistory, m_delayAp, m_sampleRate);
#endif
    }

    void SetSimFxInsert(SimFxInsertFn fn, void* ctx)
    {
        m_simFxInsert = fn;
        m_simFxInsertCtx = ctx;
    }

    void SetV2ModTapLayout(bool enabled, V2ModTapHooks hooks)
    {
        m_v2ModTapLayout = enabled;
        m_v2ModTapHooks = hooks;
    }

    float GetEnvelopeLevel() const
    {
        return m_envelopeLevel;
    }

    void SoftResetFxState()
    {
#if FROGGERS_HAS_REVERB
        for (size_t i = 0; i < x_rvSize; i++)
        {
            m_rvLineA[i] = 0.0f;
            m_rvLineB[i] = 0.0f;
            m_rvPreLine[i] = 0.0f;
        }
        m_rvIndexA = 0;
        m_rvIndexB = 0;
        m_rvPreIndex = 0;
        m_reverbWetL = 0.0f;
        m_reverbWetR = 0.0f;
        m_rvDampFilter = OPLowPassFilter();
        m_rvBypassed = true;
#endif
        m_comFilter.Reset();
    }

    float ExpMap(float min, float max, float value)
    {
        return PhaseUtils::ExpParam::Compute(min, max, value);
    }

    float ZeroedExp(float value)
    {
        return PhaseUtils::ZeroedExpParam::Compute(10.0f, value);
    }

    float CouplingMagnitude(float value)
    {
        float centered = 2.0f * value - 1.0f;
        return ZeroedExp(std::abs(centered));
    }

    void UpdateM5FromVco(float v1, float v2, float v3)
    {
        if (!m_modMgr)
        {
            return;
        }
        uint32_t count = m_m5Counter++;
        if ((count % 64u) == 0u)
        {
            float feature = std::fabs((v1 + v2 + v3) * (1.0f / 3.0f));
            m_m5Hold = feature;
        }
        float compressed = std::tanh(2.5f * m_m5Hold);
        m_m5Out += 0.03f * (compressed - m_m5Out);
        m_modMgr->m_mods[4] = std::min(std::max(m_m5Out, 0.0f), 1.0f);
    }

    float Alpha(float natFreq)
    {
        return 1.0f - std::exp(-2.0f * M_PI * natFreq);
    }

    void ReadParamsBlock()
    {
        const float sr = m_sampleRate;

        m_v1vo.SetTarget(ExpMap(20.0f / sr, 20000.0f / sr, m_audioGenParams->GetParam(0)));
        m_v2vo.SetTarget(ExpMap(20.0f / sr, 20000.0f / sr, m_audioGenParams->GetParam(1)));
        m_v3vo.SetTarget(ExpMap(20.0f / sr, 20000.0f / sr, m_audioGenParams->GetParam(2)));
        m_xcpl.SetTarget(m_audioGenParams->GetParam(3));
        m_pm1.SetTarget(ZeroedExp(m_audioGenParams->GetParam(4)));
        m_pm2.SetTarget(ZeroedExp(m_audioGenParams->GetParam(5)));
        m_oscLvl.SetTarget(ExpMap(0.01f, 1.0f, m_audioGenParams->GetParam(6)));
        // Marbles reads its page here, once per block like every other page: seven GetParam calls
        // (modulation, then Fuego) and two powf were running on every sample.
        m_marbles.UpdateParams();

#if FROGGERS_HAS_DELAY_PAGE
        m_delay.SetParams(
            m_delayParams->GetParam(0), m_delayParams->GetParam(1), m_delayParams->GetParam(2),
            m_delayParams->GetParam(3), m_delayParams->GetParam(4), m_delayParams->GetParam(5),
            m_delayParams->GetParam(6));
#endif

#if FROGGERS_HAS_REVERB
        m_rvMix.SetTarget(m_reverbParams->GetParam(0));
        m_rvSize.SetTarget(ExpMap(0.05f, 1.0f, m_reverbParams->GetParam(1)));
        m_rvDecay.SetTarget(ExpMap(0.1f, 0.98f, m_reverbParams->GetParam(2)));
        m_rvPre.SetTarget(ExpMap(1.0f / sr, 100.0f / sr, m_reverbParams->GetParam(3)));
        m_rvDamp.SetTarget(ExpMap(0.001f, 0.2f, 1.0f - m_reverbParams->GetParam(4)));
        m_rvWidth.SetTarget(m_reverbParams->GetParam(5));
        m_rvDiffusion.SetTarget(m_reverbParams->GetParam(6));
#endif

        m_pureDelaySeconds.SetTarget(PhaseUtils::ExpParam::Compute(0.001f, 0.1f, m_filterParams->GetParam(0)));

        float bumpFreq = PhaseUtils::ExpParam::Compute(20.0f / sr, 20000.0f / sr, m_filterParams->GetParam(1));
        m_bumpFreq.SetTarget(bumpFreq);

        float resonanceKnob = m_filterParams->GetParam(2);
        float bumpGain = PhaseUtils::ExpParam::Compute(1.0f, 10.0f, resonanceKnob);
        m_bumpResonance.SetTarget(bumpGain);

        float bumpQ = PhaseUtils::ExpParam::Compute(0.1f, 10.0f, m_filterParams->GetParam(3));
        m_bumpWidth.SetTarget(bumpQ);

        float comf = PhaseUtils::ExpParam::Compute(20.0f / sr, 10000.0f / sr, m_filterParams->GetParam(4));
        m_comf.SetTarget(comf);
        m_comq.SetTarget(Comb::GetFeedback(m_filterParams->GetParam(5)));
        float cmlp = PhaseUtils::ExpParam::Compute(4.0f * comf, 20000.0f / sr, m_filterParams->GetParam(6));
        m_cmlp.SetTarget(Alpha(cmlp));

        m_srr1.SetTarget(1e-2f + PhaseUtils::ZeroedExpParam::Compute(10.0f, 1 - m_driveParams->GetParam(2)));
        m_srr2.SetTarget(1e-2f + PhaseUtils::ZeroedExpParam::Compute(10.0f, 1 - m_driveParams->GetParam(3)));
        m_digr.SetTarget(m_driveParams->GetParam(4));
        m_hash.SetTarget(m_driveParams->GetParam(5));
        m_fuzz.SetTarget(m_driveParams->GetParam(6));

        m_frogBlock.m_polynomialDrive.SetGain(m_driveParams->GetParam(0));
        m_frogBlock.m_polynomialDrive.SetCoefs(m_driveParams->GetParam(1));
    }

#if FROGGERS_HAS_REVERB
    float ProcessReverb(float input)
    {
        float preNorm = m_rvPre.Process();
        size_t preDelay = static_cast<size_t>(std::round(preNorm * m_sampleRate));
        if (preDelay >= x_rvSize)
        {
            preDelay = x_rvSize - 1;
        }
        m_rvPreLine[m_rvPreIndex] = input;
        size_t preRead = (m_rvPreIndex + x_rvSize - preDelay) % x_rvSize;
        float preOut = m_rvPreLine[preRead];
        m_rvPreIndex = (m_rvPreIndex + 1) % x_rvSize;

        float sizeNorm = m_rvSize.Process();
        size_t baseA = static_cast<size_t>(180.0f + sizeNorm * 1300.0f);
        size_t baseB = static_cast<size_t>(260.0f + sizeNorm * 1800.0f);
        size_t dA = std::min(x_rvSize - 1, std::max(static_cast<size_t>(1), baseA));
        size_t dB = std::min(x_rvSize - 1, std::max(static_cast<size_t>(1), baseB));
        size_t readA = (m_rvIndexA + x_rvSize - dA) % x_rvSize;
        size_t readB = (m_rvIndexB + x_rvSize - dB) % x_rvSize;

        const float valA = m_rvLineA[readA];
        const float valB = m_rvLineB[readB];
        const float fb = m_rvDecay.Process();
        const float diffusion = m_rvDiffusion.Process();
        const float cross = diffusion * 0.5f;
        const float aFb = valB * (1.0f - cross) + valA * cross;
        const float bFb = valA * (1.0f - cross) + valB * cross;
        const float aIn = preOut + aFb * fb;
        const float bIn = preOut + bFb * fb;
        const float aOut = m_rvDampFilter.Process(valA);
        const float bOut = m_rvDampFilter.Process(valB);

        m_rvLineA[m_rvIndexA] = aIn;
        m_rvLineB[m_rvIndexB] = bIn;
        m_rvIndexA = (m_rvIndexA + 1) % x_rvSize;
        m_rvIndexB = (m_rvIndexB + 1) % x_rvSize;

        const float mid = 0.5f * (aOut + bOut);
        const float width = m_rvWidth.Process();
        m_reverbWetL = mid + width * (aOut - mid);
        m_reverbWetR = mid + width * (bOut - mid);
        return 0.5f * (m_reverbWetL + m_reverbWetR);
    }

    float getReverbStereoDeltaL() const
    {
        const float mono = 0.5f * (m_reverbWetL + m_reverbWetR);
        return m_reverbWetL - mono;
    }

    float getReverbStereoDeltaR() const
    {
        const float mono = 0.5f * (m_reverbWetL + m_reverbWetR);
        return m_reverbWetR - mono;
    }

    float getLastRvMix() const
    {
        return m_lastRvMix;
    }
#endif

    void UpdateParams()
    {
        m_pureDelay.SetDelaySeconds(m_pureDelaySeconds.Process(), m_sampleRate);
        m_resonantBump.SetParams(
            m_bumpFreq.Process(), m_bumpResonance.Process(), m_bumpWidth.Process());
        m_comFilter.m_delaySamples = Comb::GetDelaySamples(m_comf.Process());
        m_comFilter.m_feedback = m_comq.Process();
        m_comFilter.SetCutoffAlpha(m_cmlp.Process());

        m_frogBlock.m_sampleRateReducer1.SetFreq(m_srr1.Process());
        m_frogBlock.m_sampleRateReducer2.SetFreq(m_srr2.Process());
        m_frogBlock.m_digitalReorganizer.SetFlip(m_digr.Process());
        m_frogBlock.m_digitalReorganizer.SetHash(m_hash.Process());
        m_frogBlock.m_fuzz = m_fuzz.Process();
#if FROGGERS_HAS_REVERB
        m_rvDampFilter.m_alpha = m_rvDamp.Process();
#endif
    }

    FroggersEngine()
        : m_modMgr(nullptr)
        , m_audioGenParams(nullptr)
#if FROGGERS_HAS_DELAY_PAGE
        , m_delayParams(nullptr)
#endif
#if FROGGERS_HAS_REVERB
        , m_reverbParams(nullptr)
#endif
        , m_filterParams(nullptr)
        , m_driveParams(nullptr)
        , m_ph1(0.0f)
        , m_ph2(0.0f)
        , m_ph3(0.0f)
        , m_vco1Wave(0)
        , m_vco2Wave(0)
        , m_m5Hold(0.0f)
        , m_m5Out(0.0f)
        , m_m5Counter(0)
#if FROGGERS_HAS_REVERB
        , m_rvIndexA(0)
        , m_rvIndexB(0)
        , m_rvPreIndex(0)
        , m_rvLineA{0.0f}
        , m_rvLineB{0.0f}
        , m_rvPreLine{0.0f}
        , m_rvDampFilter()
#endif
        , m_extGate(0.01f, 0.005f)
    {
    }

    void Config(PageManager* pageManager)
    {
        m_modMgr = &pageManager->m_modMgr;
        m_audioGenParams = pageManager->AddPage();
        m_audioGenParams->InitParam("V1VO", 0, 0.35f);
        m_audioGenParams->InitParam("V2VO", 1, 0.4f);
        m_audioGenParams->InitParam("V3VO", 2, 0.45f);
        m_audioGenParams->InitParam("XCPL", 3, 0.5f);
        m_audioGenParams->InitParam("PM1A", 4, 0.0f);
        m_audioGenParams->InitParam("PM2A", 5, 0.0f);
        m_audioGenParams->InitParam("OLVL", 6, 0.4f);
        m_audioGenParams->SetFuegoization();
        SetSampleRate(m_sampleRate);

        Page* marblesPage = pageManager->AddPage();
        m_marbles.InitPage(pageManager, marblesPage);

#if FROGGERS_HAS_DELAY_PAGE
        m_delayParams = pageManager->AddPage();
        m_delayParams->InitParam("TIME", 0, 0.687777f);
        m_delayParams->InitParam("FDBK", 1, 0.174277f);
        m_delayParams->InitParam("DIFF", 2, 0.0f);
        m_delayParams->InitParam("GRAN", 3, 0.0f);
        m_delayParams->InitParam("SIZE", 4, 0.0f);
        m_delayParams->InitParam("PTCH", 5, 0.5f);
        m_delayParams->InitParam("SPRD", 6, 0.0f);
        m_delayParams->SetFuegoization();
#endif

#if FROGGERS_HAS_REVERB
        m_reverbParams = pageManager->AddPage();
        m_reverbParams->InitParam("RVMX", 0, 0.2f);
        m_reverbParams->InitParam("RSIZ", 1, 0.4f);
        m_reverbParams->InitParam("RDEC", 2, 0.5f);
        m_reverbParams->InitParam("RPRE", 3, 0.1f);
        m_reverbParams->InitParam("RDMP", 4, 0.6f);
        m_reverbParams->InitParam("RMOD", 5, 0.2f);
        m_reverbParams->InitParam("RRAT", 6, 0.2f);
        m_reverbParams->SetFuegoization();
#endif

        m_filterParams = pageManager->AddPage();
        m_filterParams->InitParam("DELF", 0, 0.5f);
        m_filterParams->InitParam("BUPF", 1, 0.5f);
        m_filterParams->InitParam("BUPR", 2, 0.0f);
        m_filterParams->InitParam("BUPW", 3, 0.5f);
        m_filterParams->InitParam("COMF", 4, 0.5f);
        m_filterParams->InitParam("COMQ", 5, 0.5f);
        m_filterParams->InitParam("CMLP", 6, 1.0f);

        m_driveParams = pageManager->AddPage();
        m_driveParams->InitParam("GAIN", 0, 0.0f);
        m_driveParams->InitParam("SHAPE", 1, 0.0f);
        m_driveParams->InitParam("SRR1", 2, 0.0f);
        m_driveParams->InitParam("SRR2", 3, 0.0f);
        m_driveParams->InitParam("DIGR", 4, 0.0f);
        m_driveParams->InitParam("HASH", 5, 0.0f);
        m_driveParams->InitParam("FUZZ", 6, 0.0f);

        m_filterParams->SetFuegoization();
        m_driveParams->SetFuegoization();
    }

    void ProcessBlock(const float* in, float* out, size_t n)
    {
        ReadParamsBlock();
        for (size_t i = 0; i < n; i++)
        {
            out[i] = ProcessSample(in[i]);
        }
    }

#if FROGGERS_HAS_DELAY_PAGE
    // Guitar's two jacks: wetOut gets the delay's wet signal, chainOut the chain exactly as
    // ProcessBlock writes it (the delay reads the chain, it never feeds it).
    void ProcessBlockWetAndChain(const float* in, float* wetOut, float* chainOut, size_t n)
    {
        ReadParamsBlock();
        for (size_t i = 0; i < n; i++)
        {
            const float chain = ProcessSample(in[i]);
            chainOut[i] = chain;
            wetOut[i] = m_delay.Process(chain);
        }
    }
#endif

    void ButtonCallback(int button)
    {
        if (button == 0)
        {
            m_marbles.Increment();
        }
        else if (button == 1)
        {
            m_audioGenParams->m_parameters[3].m_knobValue = 0.5f * RGen().UniGen();
        }
        else if (button == 2)
        {
            m_audioGenParams->m_parameters[3].m_knobValue = 0.5f + 0.5f * RGen().UniGen();
        }
        else if (button == 3)
        {
            m_vco2Wave = static_cast<uint8_t>((m_vco2Wave + 1u) % 3u);
        }
        else if (button == 4)
        {
            m_vco1Wave = static_cast<uint8_t>((m_vco1Wave + 1u) % 3u);
        }
    }

    std::tuple<float, float, float> StepOscillators(float fuegKnob)
    {
        float pm1d = m_pm1.Process();
        float pm2d = m_pm2.Process();
        float pm3d = ZeroedExp(fuegKnob);

        float f1 = m_v1vo.Process();
        float f2 = m_v2vo.Process();
        float f3 = m_v3vo.Process();

        float u1 = EvalWave(m_ph1, m_vco1Wave);
        float u2 = EvalWave(m_ph2, m_vco2Wave);
        float u3 = SDDSine::Evaluate(m_ph3);

        float pmOff1;
        float pmOff2;
        float pmOff3;
        float xc = m_xcpl.Process();
        float centered = 2.0f * xc - 1.0f;
        float c12 = (centered < 0.0f) ? CouplingMagnitude(xc) : 0.0f;
        float c23 = (0.0f < centered) ? CouplingMagnitude(xc) : 0.0f;
        pmOff1 = pm1d * c12 * u2;
        pmOff2 = pm2d * (c12 * u1 + c23 * u3);
        pmOff3 = pm3d * c23 * u2;

        float ph1 = WrapPhase(m_ph1 + pmOff1);
        float ph2 = WrapPhase(m_ph2 + pmOff2);
        float ph3 = WrapPhase(m_ph3 + pmOff3);
        float v1 = EvalWave(ph1, m_vco1Wave);
        float v2 = EvalWave(ph2, m_vco2Wave);
        float v3 = SDDSine::Evaluate(ph3);
        UpdateM5FromVco(v1, v2, v3);

        m_ph1 = WrapPhase(m_ph1 + f1);
        m_ph2 = WrapPhase(m_ph2 + f2);
        m_ph3 = WrapPhase(m_ph3 + f3);

        return {v1, v2, v3};
    }

    float MixOscVoices(float v1, float v2, float v3)
    {
        return (v1 + v2 + v3) * (1.0f / 3.0f);
    }

    // Guitar sums the dry external signal with the ring mod. 7:5 puts the dry
    // path 1.4x above the ring-mod path, and the weights sum to 1, so the
    // gate-open level matches Solo at the same knobs.
    static constexpr float x_guitarDryWeight = 7.0f / 12.0f;
    static constexpr float x_guitarRingWeight = 5.0f / 12.0f;

    float MixExternalAndOsc(float input, float v1, float v2, float v3, float olvl, bool hasExternal)
    {
        if (!hasExternal)
        {
            return olvl * MixOscVoices(v1, v2, v3);
        }

        const float ringMod = (input * v1 + input * v2 + input * v3) * (1.0f / 3.0f);
#if FROGGERS_EXTERNAL_DRY_PARALLEL
        return x_guitarDryWeight * input + x_guitarRingWeight * ringMod;
#else
        return ringMod;
#endif
    }

    float ApplyOutputFx(float output)
    {
        output = m_pureDelay.Process(output);
        output = m_comFilter.Process(output);
        output = m_resonantBump.Process(output);
        if (m_simFxInsert)
        {
            output = m_simFxInsert(output, m_simFxInsertCtx);
        }
#if FROGGERS_HAS_REVERB
        const float rvMix = m_rvMix.Process();
        m_lastRvMix = rvMix;
        if (m_rvBypassed)
        {
            if (rvMix > x_rvBypassExit)
            {
                m_rvBypassed = false;
            }
        }
        else if (rvMix < x_rvBypassEnter)
        {
            m_rvBypassed = true;
        }
        if (m_rvBypassed)
        {
            return output;
        }
        const float rvb = ProcessReverb(output);
        return (1.0f - rvMix) * output + rvMix * rvb;
#else
        return output;
#endif
    }

    float ProcessSample(float input)
    {
        UpdateParams();
        m_marbles.Process();
        if (m_v2ModTapLayout && m_v2ModTapHooks.syncMarbles && m_modMgr)
        {
            m_v2ModTapHooks.syncMarbles(
                m_modMgr->m_mods[5], m_modMgr->m_mods[6], m_v2ModTapHooks.ctx);
        }

        float extIn = m_extInputLimiter.Process(input);
        float fuegKnob = m_audioGenParams->GetParam(7);
        auto [v1, v2, v3] = StepOscillators(fuegKnob);
        if (m_v2ModTapLayout && m_v2ModTapHooks.processOsc)
        {
            m_v2ModTapHooks.processOsc(v1, v2, v3, m_v2ModTapHooks.ctx);
        }
        float olvl = m_oscLvl.Process();
        m_envelopeLevel = m_extEnvFilter.Process(std::fabs(extIn));
        m_extGate.Process(m_envelopeLevel);
        bool hasExternal = m_extGate.m_state;
        float chainIn = MixExternalAndOsc(extIn, v1, v2, v3, olvl, hasExternal);
        float output = m_frogBlock.Process(chainIn);
        return ApplyOutputFx(output);
    }
};
