#pragma once

#include <juce_dsp/juce_dsp.h>
#include "SpectrumEngine.h"

namespace af
{

/** Listening aids for the plugin's output: mono, side only, one channel, and
    soloing one of the six broad bands. Changes fade out and in over 20 ms so
    switching never clicks. Requests come from the UI through atomics; the
    audio thread applies them. */
class Monitor
{
public:
    enum Mode { stereo = 0, mono, side, left, right, numModes };

    std::atomic<int> mode { stereo };
    std::atomic<int> band { -1 };   // -1 = full range, else a SpectrumEngine profile band

    bool isActive() const noexcept  { return mode.load() != stereo || band.load() >= 0; }
    void resetToNormal() noexcept   { mode.store (stereo); band.store (-1); }

    static const char* modeName (int m)
    {
        static const char* names[] = { "Stereo", "Mono", "Side only", "Left only", "Right only" };
        return names[juce::jlimit (0, numModes - 1, m)];
    }

    void prepare (double sampleRate, int maxBlock)
    {
        rate = sampleRate;
        const juce::dsp::ProcessSpec spec { sampleRate, (juce::uint32) juce::jmax (1, maxBlock), 2 };
        highpass.prepare (spec);
        lowpass.prepare (spec);
        highpass.setType (juce::dsp::LinkwitzRileyFilterType::highpass);
        lowpass.setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
        fade.reset (sampleRate, 0.01);
        fade.setCurrentAndTargetValue (1.0f);
        appliedMode = mode.load();
        appliedBand = band.load();
        configureFilters();
    }

    void process (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int wantMode = mode.load (std::memory_order_relaxed), wantBand = band.load (std::memory_order_relaxed);
        const bool pending = wantMode != appliedMode || wantBand != appliedBand;
        if (! pending && appliedMode == stereo && appliedBand < 0 && ! fade.isSmoothing() && fade.getTargetValue() > 0.0f)
            return;   // nothing to do: the common case costs nothing

        if (pending && fade.getTargetValue() > 0.0f)
            fade.setTargetValue (0.0f);
        else if (! pending && fade.getTargetValue() <= 0.0f)
            fade.setTargetValue (1.0f);   // switched back before the fade finished: fade in again

        const int channels = buffer.getNumChannels(), n = buffer.getNumSamples();
        if (channels < 1)
            return;
        float* l = buffer.getWritePointer (0);
        float* r = buffer.getWritePointer (channels > 1 ? 1 : 0);

        for (int i = 0; i < n; ++i)
        {
            if (pending && ! fade.isSmoothing() && fade.getCurrentValue() <= 0.0f)
            {
                // silent: switch now, then fade back in
                appliedMode = wantMode;
                appliedBand = wantBand;
                configureFilters();
                fade.setTargetValue (1.0f);
            }

            float a = l[i], b = r[i];
            if (appliedBand >= 0)
            {
                if (appliedBand > 0)
                {
                    a = highpass.processSample (0, a);
                    b = highpass.processSample (1, b);
                }
                if (appliedBand < SpectrumEngine::profileBands - 1)
                {
                    a = lowpass.processSample (0, a);
                    b = lowpass.processSample (1, b);
                }
            }

            switch (appliedMode)
            {
                case mono:  { const float m = 0.5f * (a + b); a = b = m; break; }
                case side:  { const float s = 0.5f * (a - b); a = s; b = -s; break; }
                case left:  b = a; break;
                case right: a = b; break;
                default: break;
            }

            const float g = fade.getNextValue();
            l[i] = a * g;
            if (r != l)
                r[i] = b * g;
        }
    }

private:
    void configureFilters()
    {
        highpass.reset();
        lowpass.reset();
        if (appliedBand < 0)
            return;
        const float nyquistGuard = (float) (rate * 0.45);
        highpass.setCutoffFrequency (juce::jmin (nyquistGuard, SpectrumEngine::profileEdge (appliedBand)));
        lowpass.setCutoffFrequency (juce::jmin (nyquistGuard, SpectrumEngine::profileEdge (appliedBand + 1)));
    }

    double rate = 48000.0;
    int appliedMode = stereo, appliedBand = -1;
    juce::dsp::LinkwitzRileyFilter<float> highpass, lowpass;
    juce::SmoothedValue<float> fade { 1.0f };
};

} // namespace af
