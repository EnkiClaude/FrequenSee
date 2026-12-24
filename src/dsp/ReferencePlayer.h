#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

namespace af
{

/** Plays the reference file inside the plugin for level-matched A/B
    comparison. The file streams from disk on a background thread
    (BufferingAudioSource), is resampled to the session rate and loops.
    While the host plays, it follows the song position, so bar 1 of the
    session lines up with the start of the reference; otherwise it runs
    freely from wherever it was.

    load() / clear() run on the message thread; render() on the audio thread. */
class ReferencePlayer
{
public:
    ReferencePlayer()
    {
        formats.registerBasicFormats();
    }

    ~ReferencePlayer()
    {
        clear();
        thread.stopThread (2000);
    }

    /** Called from prepareToPlay, never while render() runs. */
    void prepare (double newSampleRate, int maxBlock)
    {
        hostRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
        blockSize = juce::jmax (512, maxBlock);
        if (chain != nullptr)
            chain->prepare (hostRate, blockSize);
    }

    /** Opens `file` for playback. False if it cannot be read. */
    bool load (const juce::File& file)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
            return false;

        if (! thread.isThreadRunning())
            thread.startThread (juce::Thread::Priority::normal);

        auto next = std::make_unique<Chain> (std::move (reader), thread);
        next->prepare (hostRate, blockSize);
        {
            const juce::SpinLock::ScopedLockType lock (chainLock);
            std::swap (chain, next);
        }
        loadedFile = file;
        return true;   // the previous chain, if any, is destroyed here on the message thread
    }

    void clear()
    {
        std::unique_ptr<Chain> old;
        {
            const juce::SpinLock::ScopedLockType lock (chainLock);
            std::swap (chain, old);
        }
        loadedFile = juce::File();
    }

    bool isLoaded() const                               { return loadedFile != juce::File(); }
    const juce::File& getFile() const                   { return loadedFile; }

    /** Adds `gain` times the reference to `out` (two channels, `n` samples,
        n <= the prepared block size). `hostSeconds` < 0 means the host is
        not playing. Returns false if nothing could be rendered. */
    bool render (float* const* out, int n, float gainStart, float gainEnd, double hostSeconds) noexcept
    {
        const juce::SpinLock::ScopedTryLockType lock (chainLock);
        if (! lock.isLocked() || chain == nullptr || n > chain->scratch.getNumSamples())
            return false;
        return chain->render (out, n, gainStart, gainEnd, hostSeconds);
    }

private:
    struct Chain
    {
        Chain (std::unique_ptr<juce::AudioFormatReader> r, juce::TimeSliceThread& thread)
            : fileRate (r->sampleRate), length (r->lengthInSamples), mono (r->numChannels < 2)
        {
            auto* source = new juce::AudioFormatReaderSource (r.release(), true);
            source->setLooping (true);
            buffering = std::make_unique<juce::BufferingAudioSource> (source, thread, true, (int) (fileRate * 2.0), 2, true);
            resampler = std::make_unique<juce::ResamplingAudioSource> (buffering.get(), false, 2);
        }

        void prepare (double rate, int block)
        {
            hostRate = rate;
            resampler->setResamplingRatio (fileRate / hostRate);
            resampler->prepareToPlay (block, hostRate);
            scratch.setSize (2, block, false, true, false);
        }

        bool render (float* const* out, int n, float gainStart, float gainEnd, double hostSeconds) noexcept
        {
            if (hostSeconds >= 0.0)
            {
                // follow the song position, looping the reference
                const double wanted = std::fmod (hostSeconds * fileRate, (double) length);
                const double now = std::fmod (position, (double) length);
                double drift = std::abs (wanted - now);
                drift = juce::jmin (drift, (double) length - drift);
                if (drift > 0.1 * fileRate)
                {
                    buffering->setNextReadPosition ((juce::int64) wanted);
                    resampler->flushBuffers();
                    position = wanted;
                }
            }

            juce::AudioSourceChannelInfo info (&scratch, 0, n);
            resampler->getNextAudioBlock (info);
            position += (double) n * fileRate / hostRate;
            if (position > 1.0e12)
                position = std::fmod (position, (double) length);

            if (mono)
                scratch.copyFrom (1, 0, scratch, 0, 0, n);
            for (int ch = 0; ch < 2; ++ch)
            {
                const float* src = scratch.getReadPointer (ch);
                float* dst = out[ch];
                const float step = (gainEnd - gainStart) / (float) juce::jmax (1, n);
                for (int i = 0; i < n; ++i)
                    dst[i] += src[i] * (gainStart + step * (float) i);
            }
            return true;
        }

        double fileRate, hostRate = 48000.0;
        juce::int64 length;
        bool mono;
        double position = 0.0;   // in file samples, as requested from the buffer
        std::unique_ptr<juce::BufferingAudioSource> buffering;
        std::unique_ptr<juce::ResamplingAudioSource> resampler;
        juce::AudioBuffer<float> scratch;
    };

    juce::AudioFormatManager formats;
    juce::TimeSliceThread thread { "FrequenSee reference playback" };
    juce::SpinLock chainLock;
    std::unique_ptr<Chain> chain;
    juce::File loadedFile;
    double hostRate = 48000.0;
    int blockSize = 512;
};

} // namespace af
