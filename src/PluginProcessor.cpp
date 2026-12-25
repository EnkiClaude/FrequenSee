#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace af
{

const std::array<SettingInfo, sCount>& settingInfos()
{
    static const std::array<SettingInfo, sCount> infos {{
        { "theme",       "Theme",         "Appearance", { "Midnight", "Aurora", "Ember", "Neon", "Mono", "Paper" }, 0 },
        { "style",       "Spectrum",      "Appearance", { "Filled", "Line", "Bars", "Segments", "Mirror", "Stems", "Steps" }, 0 },
        { "glow",        "Glow",          "Appearance", { "Off", "On" }, 1 },
        { "fps",         "Frame rate",    "Appearance", { "30 fps", "60 fps" }, 1 },
        { "tooltips",    "Tooltips",      "Appearance", { "Off", "On" }, 1 },

        { "fft",         "Resolution",    "Spectrum",   { "2048", "4096", "8192" }, 1 },
        { "channels",    "Channels",      "Spectrum",   { "Stereo", "Left / Right", "Mid / Side" }, 0 },
        { "speed",       "Response",      "Spectrum",   { "Slow", "Medium", "Fast" }, 1 },
        { "smooth",      "Smoothing",     "Spectrum",   { "Off", "1/6 oct", "1/3 oct" }, 1 },
        { "tilt",        "Tilt",          "Spectrum",   { "Flat", "3 dB/oct", "4.5 dB/oct" }, 2 },
        { "range",       "Range",         "Spectrum",   { "60 dB", "90 dB", "120 dB" }, 1 },
        { "peakhold",    "Peak hold",     "Spectrum",   { "Off", "On" }, 1 },
        { "refmatch",    "Reference level", "Spectrum", { "As captured", "Matched" }, 1 },

        { "fieldstyle",  "Style",         "Stereo field", { "Ridges", "Mesh", "Pins", "Arcs", "Glass", "Blocks" }, 0 },
        { "autorotate",  "Drift",         "Stereo field", { "Off", "On" }, 1 },

        { "target",      "Target",        "Loudness",   { "-9 LUFS  Club", "-14 LUFS  Spotify / YouTube", "-16 LUFS  Apple Music", "-23 LUFS  EBU R128", "-24 LUFS  ATSC A/85", "-11 LUFS  Loud master" }, 1 },
        { "resetonplay", "Reset on play", "Loudness",   { "Off", "On" }, 0 },

        { "wavecolour",  "Waveform colour", "Meters",   { "Spectral", "Theme" }, 0 },
        { "scopetime",   "Oscilloscope",  "Meters",     { "5 ms", "20 ms", "50 ms", "100 ms" }, 1 },
        { "vuref",       "0 VU",          "Meters",     { "-14 dBFS", "-18 dBFS", "-20 dBFS" }, 1 },
        { "meterscale",  "Level meters",  "Meters",     { "True peak", "K-20", "K-14", "K-12" }, 0 },
        { "lowfreq",     "Mono check below", "Meters",  { "80 Hz", "120 Hz", "150 Hz", "200 Hz" }, 1 },
        { "historyspan", "Loudness history", "Meters",  { "1 min", "2 min", "5 min", "Whole song" }, 1 },
        { "checkprofile", "Check for",     "Checks",    { "Mix", "Streaming master", "Loud master", "Broadcast" }, 1 },
        { "tonaltarget", "Tonal target",   "Checks",    { "Reference, else Balanced", "Balanced", "Bass heavy", "Warm", "Bright" }, 0 },

        { "showspectrum", "Spectrum",        "Panels", { "Off", "On" }, 1 },
        { "showfield",    "Stereo field",    "Panels", { "Off", "On" }, 1 },
        { "showwaveform", "Waveform",        "Panels", { "Off", "On" }, 1 },
        { "showscope",    "Oscilloscope",    "Panels", { "Off", "On" }, 0 },
        { "showspectrogram", "Spectrogram",  "Panels", { "Off", "On" }, 0 },
        { "showvu",       "VU meters",       "Panels", { "Off", "On" }, 0 },
        { "showhistory",  "Loudness history", "Panels", { "Off", "On" }, 1 },
        { "showlevels",   "Level meters",    "Panels", { "Off", "On" }, 1 },
        { "showstats",    "Readouts",        "Panels", { "Off", "On" }, 1 },
        { "showstreaming", "Streaming",      "Panels", { "Off", "On" }, 0 },
        { "showgonio",    "Goniometer",      "Panels", { "Off", "On" }, 0 },
        { "showphase",    "Phase by frequency", "Panels", { "Off", "On" }, 0 },
        { "showchecks",   "Mastering checks", "Panels", { "Off", "On" }, 0 },
        { "showdynamics", "Dynamics",        "Panels", { "Off", "On" }, 0 },
        { "showtonal",    "Tonal balance",   "Panels", { "Off", "On" }, 0 },
        { "showcompare",  "Reference compare", "Panels", { "Off", "On" }, 0 },

        { "poptop",       "Keep on top",     "Pop-out windows", { "Off", "On" }, 1 },
    }};
    return infos;
}

} // namespace af

//==============================================================================
FrequenSeeProcessor::FrequenSeeProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    const auto& infos = af::settingInfos();
    for (size_t i = 0; i < settings.size(); ++i)
        settings[i].store (infos[i].defaultIndex);

    meter.prepare (48000.0, 2);
    waveform.prepare (48000.0);
}

void FrequenSeeProcessor::setSetting (af::Setting s, int index) noexcept
{
    const int max = af::settingInfos()[(size_t) s].options.size() - 1;
    settings[(size_t) s].store (juce::jlimit (0, max, index), std::memory_order_relaxed);
}

bool FrequenSeeProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    return in == layouts.getMainOutputChannelSet()
        && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
}

void FrequenSeeProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    analysisRate.store (sampleRate);
    meter.prepare (sampleRate, juce::jmax (1, getTotalNumInputChannels()));
    waveform.prepare (sampleRate);
    auditionGain.reset (sampleRate, 0.05);
    auditionGain.setCurrentAndTargetValue (1.0f);
    currentRate = sampleRate;
    const int maxBlock = juce::jmax (512, samplesPerBlock);
    referencePlayer.prepare (sampleRate, maxBlock);
    referenceScratch.setSize (2, maxBlock);
    abMix.reset (sampleRate, 0.03);
    abMix.setCurrentAndTargetValue (listenReference.load() ? 1.0f : 0.0f);
    monitor.prepare (sampleRate, maxBlock);
    wasPlaying = false;
}

void FrequenSeeProcessor::analyse (const juce::AudioBuffer<float>& buffer) noexcept
{
    const int channels = juce::jmin (2, buffer.getNumChannels(), getTotalNumInputChannels());
    const int n = buffer.getNumSamples();
    if (channels <= 0 || n <= 0)
        return;

    if (getSetting (af::sResetOnPlay) != 0)
    {
        bool playing = false;
        if (auto* head = getPlayHead())
            if (auto position = head->getPosition())
                playing = position->getIsPlaying();

        if (playing && ! wasPlaying)
            meter.requestReset();
        wasPlaying = playing;
    }

    const float* in[2] = { buffer.getReadPointer (0), buffer.getReadPointer (channels > 1 ? 1 : 0) };
    meter.process (in, channels, n);
    waveform.process (in[0], in[1], n);

    // The spectrum / field analysis runs on the UI thread, and only while an editor is showing.
    if (editorOpen.load (std::memory_order_relaxed))
        fifo.push (in[0], in[1], n);
}

void FrequenSeeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    analyse (buffer);   // measured before anything below
    mixReference (buffer);
    monitor.process (buffer);

    // Normalisation preview: the output is turned to the chosen service's level
    // only while LISTEN is on; otherwise audio passes through untouched.
    const bool on = audition.on.load (std::memory_order_relaxed);
    auditionGain.setTargetValue (on ? juce::Decibels::decibelsToGain (audition.gainDb.load (std::memory_order_relaxed)) : 1.0f);
    if (auditionGain.isSmoothing() || ! juce::approximatelyEqual (auditionGain.getTargetValue(), 1.0f))
    {
        const int channels = buffer.getNumChannels(), n = buffer.getNumSamples();
        for (int i = 0; i < n; ++i)
        {
            const float gain = auditionGain.getNextValue();
            for (int ch = 0; ch < channels; ++ch)
                buffer.getWritePointer (ch)[i] *= gain;
        }
    }
}

/** A/B: crossfades the output to the reference file. The meters above have
    already measured this track, so they keep showing it. */
void FrequenSeeProcessor::mixReference (juce::AudioBuffer<float>& buffer) noexcept
{
    abMix.setTargetValue (listenReference.load (std::memory_order_relaxed) ? 1.0f : 0.0f);
    if (! abMix.isSmoothing() && abMix.getTargetValue() <= 0.0f)
        return;
    if (buffer.getNumChannels() < 1)
        return;

    double hostSeconds = -1.0;
    if (auto* head = getPlayHead())
        if (auto position = head->getPosition())
            if (position->getIsPlaying())
                if (auto seconds = position->getTimeInSeconds())
                    hostSeconds = juce::jmax (0.0, *seconds);

    const float gain = juce::Decibels::decibelsToGain (referenceGainDb.load (std::memory_order_relaxed));
    const int total = buffer.getNumSamples(), chunkMax = referenceScratch.getNumSamples();
    float* out[2] = { buffer.getWritePointer (0), buffer.getWritePointer (buffer.getNumChannels() > 1 ? 1 : 0) };

    for (int pos = 0; pos < total; pos += chunkMax)
    {
        const int n = juce::jmin (chunkMax, total - pos);
        referenceScratch.clear (0, n);
        float* ref[2] = { referenceScratch.getWritePointer (0), referenceScratch.getWritePointer (1) };
        const bool ok = referencePlayer.render (ref, n, 1.0f, 1.0f,
                                                hostSeconds < 0.0 ? -1.0 : hostSeconds + (double) pos / currentRate);
        for (int i = 0; i < n; ++i)
        {
            const float m = abMix.getNextValue();
            if (! ok)
                continue;   // nothing to play: keep this track
            const float a = 1.0f - m, b = m * gain;
            if (out[1] != out[0])
            {
                out[0][pos + i] = out[0][pos + i] * a + ref[0][i] * b;
                out[1][pos + i] = out[1][pos + i] * a + ref[1][i] * b;
            }
            else   // mono bus: hear both sides of the reference
            {
                out[0][pos + i] = out[0][pos + i] * a + 0.5f * (ref[0][i] + ref[1][i]) * b;
            }
        }
    }
}

void FrequenSeeProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    analyse (buffer);
}

//==============================================================================
void FrequenSeeProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement xml ("FrequenSee");
    const auto& infos = af::settingInfos();
    for (size_t i = 0; i < settings.size(); ++i)
        xml.setAttribute (infos[i].id, settings[i].load());

    const juce::ScopedLock lock (stateLock);
    xml.setAttribute ("width", editorWidth);
    xml.setAttribute ("height", editorHeight);
    xml.addChildElement (layout.toXml().release());

    if (! reference.empty())
    {
        juce::StringArray values;
        for (float v : reference)
            values.add (juce::String (v, 2));
        auto* r = xml.createNewChildElement ("Reference");
        r->setAttribute ("name", referenceName);
        r->setAttribute ("lufs", (double) referenceLufs);
        if (referencePath.isNotEmpty())
            r->setAttribute ("path", referencePath);
        if (hasReferenceProfile)
        {
            juce::StringArray width, dynamics;
            for (int b = 0; b < af::SpectrumEngine::profileBands; ++b)
            {
                width.add (juce::String (referenceProfile.width[b], 4));
                dynamics.add (juce::String (referenceProfile.dynamics[b], 2));
            }
            r->setAttribute ("width", width.joinIntoString (" "));
            r->setAttribute ("dynamics", dynamics.joinIntoString (" "));
        }
        r->addTextElement (values.joinIntoString (" "));
    }
    copyXmlToBinary (xml, dest);
}

void FrequenSeeProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        if (! xml->hasTagName ("FrequenSee"))
            return;

        const auto& infos = af::settingInfos();
        for (size_t i = 0; i < settings.size(); ++i)
            setSetting ((af::Setting) i, xml->getIntAttribute (infos[i].id, infos[i].defaultIndex));

        const juce::ScopedLock lock (stateLock);
        editorWidth  = xml->getIntAttribute ("width", editorWidth);
        editorHeight = xml->getIntAttribute ("height", editorHeight);
        if (auto* saved = xml->getChildByName ("Layout"))
            layout = af::PanelLayout::fromXml (*saved);

        reference.clear();
        referenceName = {};
        referenceLufs = -120.0f;
        referencePath = {};
        hasReferenceProfile = false;
        if (auto* saved = xml->getChildByName ("Reference"))
        {
            referencePath = saved->getStringAttribute ("path");
            auto width = juce::StringArray::fromTokens (saved->getStringAttribute ("width"), " ", {});
            auto dynamics = juce::StringArray::fromTokens (saved->getStringAttribute ("dynamics"), " ", {});
            width.removeEmptyStrings();
            dynamics.removeEmptyStrings();
            if (width.size() == af::SpectrumEngine::profileBands && dynamics.size() == af::SpectrumEngine::profileBands)
            {
                for (int b = 0; b < af::SpectrumEngine::profileBands; ++b)
                {
                    referenceProfile.width[b] = width[b].getFloatValue();
                    referenceProfile.dynamics[b] = dynamics[b].getFloatValue();
                }
                hasReferenceProfile = true;
            }
            referenceName = saved->getStringAttribute ("name");
            referenceLufs = (float) saved->getDoubleAttribute ("lufs", -120.0);
            auto values = juce::StringArray::fromTokens (saved->getAllSubText(), " ", {});
            values.removeEmptyStrings();
            if (values.size() == af::SpectrumEngine::numPoints)
                for (const auto& v : values)
                    reference.push_back (v.getFloatValue());
        }
        stateVersion.fetch_add (1);
    }
}

FrequenSeeProcessor::~FrequenSeeProcessor()
{
    workspace.reset();   // closes any pop-out windows that are still open
}

juce::AudioProcessorEditor* FrequenSeeProcessor::createEditor()
{
    if (workspace == nullptr)
        workspace = std::make_unique<af::Workspace> (*this);
    return new FrequenSeeEditor (*this, *workspace);
}

void FrequenSeeProcessor::releaseWorkspaceIfUnused()
{
    if (workspace != nullptr && ! workspace->isInUse())
        workspace.reset();
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new FrequenSeeProcessor();
}
