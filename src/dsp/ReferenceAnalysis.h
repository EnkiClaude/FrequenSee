#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include "LoudnessMeter.h"
#include "SpectrumEngine.h"

namespace af
{

/** The long-term spectrum and loudness of an audio file, measured with the
    same analysis the plugin runs live so the two can be compared directly. */
struct ReferenceAnalysis
{
    bool ok = false;
    juce::String error;
    std::vector<float> db;          // stereo sum, untilted dBFS per display point
    float lufs = LoudnessMeter::silence;
    float truePeak = LoudnessMeter::silence;
    double seconds = 0.0;
    SpectrumEngine::BandProfile profile;   // width and dynamics of the six broad bands
    bool hasProfile = false;
};

inline bool isReferenceFile (const juce::File& file)
{
    return file.existsAsFile()
        && file.hasFileExtension ("wav;wave;aif;aiff;aifc;flac;ogg;mp3;m4a;aac;caf");
}

/** Decodes and analyses `file`. Blocking: run it off the message thread.
    `shouldStop` lets a caller abandon a long file. */
inline ReferenceAnalysis analyseReferenceFile (const juce::File& file, std::function<bool()> shouldStop = {})
{
    ReferenceAnalysis result;

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
    {
        result.error = "can't read this file type";
        return result;
    }

    const double rate = reader->sampleRate;
    const auto length = reader->lengthInSamples;
    if (rate < 8000.0 || length <= 0)
    {
        result.error = "the file is empty";
        return result;
    }
    if ((double) length / rate > 30.0 * 60.0)
    {
        result.error = "longer than 30 minutes";
        return result;
    }

    constexpr int hop = 2048;
    juce::AudioBuffer<float> buffer ((int) juce::jmax (1u, reader->numChannels), hop);

    // on the heap: worker threads can have small stacks (512 kB on macOS)
    auto meter  = std::make_unique<LoudnessMeter>();
    auto engine = std::make_unique<SpectrumEngine>();
    auto fifo   = std::make_unique<AnalysisFifo>();
    const int channels = reader->numChannels > 1 ? 2 : 1;
    meter->prepare (rate, channels);   // a mono file is measured as one channel, like a live mono track

    for (juce::int64 pos = 0; pos < length; pos += hop)
    {
        if (shouldStop && shouldStop())
        {
            result.error = "cancelled";
            return result;
        }

        const int n = (int) juce::jmin ((juce::int64) hop, length - pos);
        buffer.clear();
        reader->read (&buffer, 0, n, pos, true, true);

        // the spectrum sees a mono file as a centred stereo signal
        const float* l = buffer.getReadPointer (0);
        const float* r = buffer.getNumChannels() > 1 ? buffer.getReadPointer (1) : l;
        const float* in[2] = { l, r };
        meter->process (in, channels, n);
        fifo->push (l, r, n);
        engine->update (*fifo, rate, (float) n / (float) rate);
    }

    result.db.resize ((size_t) SpectrumEngine::numPoints);
    if (! engine->averageSpectrum (result.db.data()))
    {
        result.db.clear();
        result.error = "too short or silent (needs a few seconds of sound)";
        return result;
    }

    result.ok = true;
    result.hasProfile = engine->bandProfile (result.profile);
    result.lufs = meter->integrated.load();
    result.truePeak = meter->truePeakMax.load();
    result.seconds = (double) length / rate;
    return result;
}

} // namespace af
