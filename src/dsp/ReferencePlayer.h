#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

namespace af
{

/** Plays the reference file inside the plugin for level-matched A/B
    comparison. A reader thread decodes the file ahead into a lock-free ring
    buffer; the audio thread only reads from the ring and resamples to the
    session rate, so it never waits on the disk or a lock. The reference
    loops. While the host plays, it follows the song position, so bar 1 of
    the session lines up with the start of the reference; otherwise it runs
    freely from wherever it was.

    load() / clear() run on the message thread; render() on the audio thread. */
class ReferencePlayer
{
public:
    ReferencePlayer()                                   { formats.registerBasicFormats(); }
    ~ReferencePlayer()                                  { clear(); }

    /** Called from prepareToPlay, never while render() runs. */
    void prepare (double newSampleRate, int maxBlock)
    {
        hostRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
        blockSize = juce::jmax (512, maxBlock);
        const juce::SpinLock::ScopedLockType lock (chainLock);
        if (chain != nullptr)
            chain->prepare (hostRate, blockSize);
    }

    /** Opens `file` for playback. False if it cannot be read. */
    bool load (const juce::File& file)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
            return false;

        auto next = std::make_unique<Chain> (std::move (reader));
        next->prepare (hostRate, blockSize);
        next->startReading();
        {
            const juce::SpinLock::ScopedLockType lock (chainLock);
            std::swap (chain, next);
        }
        loadedFile = file;
        return true;   // the previous chain, if any, stops and is destroyed here, off the audio thread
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
    /** Single-producer, single-consumer ring of decoded audio. The stream
        restarts at a new file position with each "epoch" the audio thread
        requests; it outputs silence until the reader has caught up. */
    class Ring final : public juce::AudioSource,
                       private juce::Thread
    {
    public:
        explicit Ring (std::unique_ptr<juce::AudioFormatReader> r)
            : juce::Thread ("FrequenSee reference reader"), reader (std::move (r)),
              length (reader->lengthInSamples), capacity ((int) juce::jlimit (16384.0, 1048576.0, reader->sampleRate * 3.0))
        {
            ring.setSize (2, capacity);
            ring.clear();
            chunk.setSize (2, chunkSize);
        }

        ~Ring() override                                { stopThread (2000); }

        void start()                                    { startThread (juce::Thread::Priority::normal); }

        /** Audio thread: restart the stream at `filePosition`. */
        void seek (juce::int64 filePosition) noexcept
        {
            readIndex.store (0, std::memory_order_relaxed);
            seekPosition.store (filePosition, std::memory_order_relaxed);
            requestedEpoch.fetch_add (1, std::memory_order_release);
            notify();
        }

        void prepareToPlay (int, double) override       {}
        void releaseResources() override                {}

        void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
        {
            const int n = info.numSamples;
            const auto read = readIndex.load (std::memory_order_relaxed);
            const bool current = epoch.load (std::memory_order_acquire) == requestedEpoch.load (std::memory_order_relaxed);
            const auto available = current ? written.load (std::memory_order_acquire) - read : 0;
            const int take = (int) juce::jlimit ((juce::int64) 0, (juce::int64) n, available);

            for (int ch = 0; ch < juce::jmin (2, info.buffer->getNumChannels()); ++ch)
            {
                float* dst = info.buffer->getWritePointer (ch, info.startSample);
                const float* src = ring.getReadPointer (ch);
                int start = (int) (read % capacity), done = 0;
                while (done < take)
                {
                    const int run = juce::jmin (take - done, capacity - start);
                    std::copy (src + start, src + start + run, dst + done);
                    done += run;
                    start = 0;
                }
                std::fill (dst + take, dst + n, 0.0f);   // not decoded yet: silence
            }
            if (current)
                readIndex.store (read + take, std::memory_order_release);
        }

    private:
        void run() override
        {
            juce::int64 filePos = 0;
            while (! threadShouldExit())
            {
                const int wanted = requestedEpoch.load (std::memory_order_acquire);
                if (wanted != epoch.load (std::memory_order_relaxed))
                {
                    filePos = juce::jlimit ((juce::int64) 0, length - 1, seekPosition.load (std::memory_order_relaxed));
                    written.store (0, std::memory_order_relaxed);
                    epoch.store (wanted, std::memory_order_release);
                }

                const auto space = (juce::int64) capacity - (written.load (std::memory_order_relaxed) - readIndex.load (std::memory_order_acquire));
                if (space < chunkSize)
                {
                    wait (5);
                    continue;
                }

                const int n = (int) juce::jmin ((juce::int64) chunkSize, length - filePos);
                reader->read (&chunk, 0, n, filePos, true, true);
                if (reader->numChannels < 2)
                    chunk.copyFrom (1, 0, chunk, 0, 0, n);

                // a seek may have arrived while decoding: drop this chunk
                if (requestedEpoch.load (std::memory_order_acquire) != epoch.load (std::memory_order_relaxed))
                    continue;

                const auto w = written.load (std::memory_order_relaxed);
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float* src = chunk.getReadPointer (ch);
                    float* dst = ring.getWritePointer (ch);
                    int start = (int) (w % capacity), done = 0;
                    while (done < n)
                    {
                        const int run = juce::jmin (n - done, capacity - start);
                        std::copy (src + done, src + done + run, dst + start);
                        done += run;
                        start = 0;
                    }
                }
                written.store (w + n, std::memory_order_release);
                filePos = (filePos + n) % length;   // loops
            }
        }

        static constexpr int chunkSize = 4096;
        std::unique_ptr<juce::AudioFormatReader> reader;
        const juce::int64 length;
        const int capacity;
        juce::AudioBuffer<float> ring, chunk;
        std::atomic<juce::int64> written { 0 }, readIndex { 0 }, seekPosition { 0 };
        std::atomic<int> epoch { 0 }, requestedEpoch { 0 };
    };

    struct Chain
    {
        explicit Chain (std::unique_ptr<juce::AudioFormatReader> r)
            : fileRate (r->sampleRate), length (r->lengthInSamples)
        {
            ring = std::make_unique<Ring> (std::move (r));
            resampler = std::make_unique<juce::ResamplingAudioSource> (ring.get(), false, 2);
        }

        ~Chain()
        {
            resampler.reset();
            ring.reset();   // stops the reader thread
        }

        void startReading()                             { ring->start(); }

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
                double drift = std::abs (wanted - std::fmod (position, (double) length));
                drift = juce::jmin (drift, (double) length - drift);
                if (drift > 0.1 * fileRate)
                {
                    ring->seek ((juce::int64) wanted);
                    resampler->flushBuffers();
                    position = wanted;
                }
            }

            juce::AudioSourceChannelInfo info (&scratch, 0, n);
            resampler->getNextAudioBlock (info);
            position = std::fmod (position + (double) n * fileRate / hostRate, (double) length);

            const float step = (gainEnd - gainStart) / (float) juce::jmax (1, n);
            for (int ch = 0; ch < 2; ++ch)
            {
                const float* src = scratch.getReadPointer (ch);
                float* dst = out[ch];
                for (int i = 0; i < n; ++i)
                    dst[i] += src[i] * (gainStart + step * (float) i);
            }
            return true;
        }

        double fileRate, hostRate = 48000.0;
        juce::int64 length;
        double position = 0.0;   // file samples, as requested from the ring
        std::unique_ptr<Ring> ring;
        std::unique_ptr<juce::ResamplingAudioSource> resampler;
        juce::AudioBuffer<float> scratch;
    };

    juce::AudioFormatManager formats;
    juce::SpinLock chainLock;
    std::unique_ptr<Chain> chain;
    juce::File loadedFile;
    double hostRate = 48000.0;
    int blockSize = 512;
};

} // namespace af
