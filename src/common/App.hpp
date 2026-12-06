#pragma once

#include "DaisyIO.hpp"

template<typename T>
struct App
{
    DaisyIO m_daisyIO;
    T m_app;
    static App* s_instance;

    void Config()
    {
        m_app.Config(&m_daisyIO.m_pageManager);
        m_app.SetSampleRate(48000.0f);
    }

    static void StaticProcess(daisy::AudioHandle::InputBuffer in, daisy::AudioHandle::OutputBuffer out, size_t size)
    {
        if (s_instance)
        {
            s_instance->Process(in, out, size);
        }
    }

    static void StaticButtonCallback(int button)
    {
        if (s_instance)
        {
            s_instance->ButtonCallback(button);
        }
    }

#if FROGGERS_HAS_DELAY_PAGE
    static void StaticHardwareReady()
    {
        if (s_instance)
        {
            s_instance->m_app.OnHardwareReady();
        }
    }
#endif

    void ButtonCallback(int button)
    {
        m_app.ButtonCallback(button);
    }

    void Process(daisy::AudioHandle::InputBuffer& in, daisy::AudioHandle::OutputBuffer& out, size_t size)
    {
#ifdef FROGGERS_PROFILE
        m_daisyIO.m_cpuMeter.OnBlockStart();
#endif
        m_app.Process(in, out, size);
#ifdef FROGGERS_PROFILE
        m_daisyIO.m_cpuMeter.OnBlockEnd();
#endif
    }

    void Init()
    {
        Config();
        m_daisyIO.m_buttonCallback = StaticButtonCallback;
#if FROGGERS_HAS_DELAY_PAGE
        m_daisyIO.m_hardwareReadyCallback = StaticHardwareReady;
#endif
        s_instance = this;
        m_daisyIO.Init(StaticProcess);
    }

    void MainLoop()
    {
        m_daisyIO.MainLoop();
    }

    void LetsFuckingDoThisShit()
    {
        Init();
        MainLoop();
    }
};

template<typename T>
App<T>* App<T>::s_instance = nullptr;