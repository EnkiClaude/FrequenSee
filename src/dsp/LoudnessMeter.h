#pragma once

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace af
{

/** Real-time loudness and level meter.

    - ITU-R BS.1770-4 K-weighted loudness: momentary (400 ms), short-term (3 s)
      and gated integrated loudness.
    - EBU Tech 3342 loudness range (LRA).
    - Inter-sample ("true") peak via polyphase oversampling.
    - Stereo correlation, balance and width.

    Everything is computed on the audio thread with fixed, pre-allocated memory
    (gating uses histograms, so memory does not grow with programme length) and
    published through atomics for the UI.
*/
class LoudnessMeter
{
public:
    static constexpr int   historySize = 18000;  // 100 ms hops -> 30 minutes
    static constexpr float silence     = -120.0f;

    void prepare (double newSampleRate, int channels)
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
        numCh      = std::clamp (channels, 1, 2);
        subSize    = std::max (1, (int) std::lround (sampleRate * 0.01));

        designKWeighting();
        designTruePeak();

        for (auto& s : chan)
            s = {};

        resetMeasurement();
    }

    /** Thread-safe: the measurement restarts at the next audio block. */
    void requestReset() noexcept                    { resetFlag.store (true, std::memory_order_relaxed); }

    void process (const float* const* in, int channels, int numSamples) noexcept
    {
        if (resetFlag.exchange (false, std::memory_order_relaxed))
            resetMeasurement();

        channels = std::min (channels, numCh);
        float blockPeak[2] = { 0.0f, 0.0f };
        double sLL = 0.0, sRR = 0.0, sLR = 0.0;

        int pos = 0;
        while (pos < numSamples)
        {
            const int chunk = std::min (numSamples - pos, subSize - subFill);
            float chunkPeak = 0.0f;

            for (int ch = 0; ch < channels; ++ch)
            {
                const float* x = in[ch] + pos;
                auto& s = chan[(size_t) ch];

                // Every use of the true peak is a running maximum (this block for this
                // channel, this 100 ms hop for both), so samples that cannot beat both
                // need not be interpolated at all.
                const float beat = std::min (std::max (hopPeak, chunkPeak), blockPeak[ch]);
                const float pk = truePeak (s, x, chunk, beat);
                chunkPeak = std::max (chunkPeak, pk);
                blockPeak[ch] = std::max (blockPeak[ch], pk);
                subEnergy += kWeightedEnergy (s, x, chunk);
            }

            {
                const float* l = in[0] + pos;
                const float* r = in[channels > 1 ? 1 : 0] + pos;
                float ll = 0.0f, rr = 0.0f, lr = 0.0f, sl = 0.0f, sr = 0.0f, spk = 0.0f;
                for (int i = 0; i < chunk; ++i)
                {
                    ll += l[i] * l[i];
                    rr += r[i] * r[i];
                    lr += l[i] * r[i];
                    sl += l[i];
                    sr += r[i];
                    spk = std::max (spk, std::max (std::abs (l[i]), std::abs (r[i])));
                }
                sLL += ll; sRR += rr; sLR += lr;
                sumL += sl; sumR += sr;
                subRaw += 0.5 * ((double) ll + (double) rr);
                hopSamplePeak = std::max (hopSamplePeak, spk);
                blockSamplePeak = std::max (blockSamplePeak, spk);

                // Clipping: a run of samples stuck at full scale, or anything over it.
                if (spk >= clipLevel)
                    countClips (l, r, chunk);
                else
                    clipState = {};
            }

            hopPeak = std::max (hopPeak, chunkPeak);   // only this chunk: nothing leaks into the next hop
            subFill += chunk;
            pos += chunk;

            if (subFill >= subSize)
                finishSubHop();
        }

        // Per-block ballistics for the level meters and stereo statistics.
        const double dt = (double) numSamples / sampleRate;
        const float decay = (float) std::pow (10.0, -26.0 * dt / 20.0);   // 26 dB/s fallback

        for (int ch = 0; ch < 2; ++ch)
        {
            const int src = ch < channels ? ch : 0;
            peakLin[ch] = std::max (blockPeak[src], peakLin[ch] * decay);
            peakDb[ch].store (toDb (peakLin[ch]), std::memory_order_relaxed);
        }

        // VU: mean square with a ~65 ms time constant, which reaches 99% of a
        // step in about 300 ms like the needle of a classic meter.
        {
            const double a = 1.0 - std::exp (-dt / 0.065);
            const double n = 1.0 / (double) std::max (1, numSamples);
            vuMs[0] += a * (sLL * n - vuMs[0]);
            vuMs[1] += a * (sRR * n - vuMs[1]);
            for (int ch = 0; ch < 2; ++ch)
                vuDb[ch].store (vuMs[ch] > 1.0e-12 ? (float) (10.0 * std::log10 (vuMs[ch])) : silence,
                                std::memory_order_relaxed);

            // K-system meters: RMS averaged over roughly 600 ms
            const double k = 1.0 - std::exp (-dt / 0.2);
            kMs[0] += k * (sLL * n - kMs[0]);
            kMs[1] += k * ((channels > 1 ? sRR : sLL) * n - kMs[1]);
            for (int ch = 0; ch < 2; ++ch)
                rmsDb[ch].store (kMs[ch] > 1.0e-12 ? (float) (10.0 * std::log10 (kMs[ch])) : silence,
                                 std::memory_order_relaxed);
        }

        if (blockSamplePeak > spMaxLin)
        {
            spMaxLin = blockSamplePeak;
            samplePeakMax.store (toDb (spMaxLin), std::memory_order_relaxed);
        }
        blockSamplePeak = 0.0f;

        // DC offset: the mean of each channel over the whole measurement, so
        // the lopsided waveform of a single kick or bass note does not count.
        measuredSamples += (uint64_t) numSamples;
        dcSum[0] += sumL;
        dcSum[1] += sumR;
        sumL = sumR = 0.0;
        if (measuredSamples > 0)
            dcOffset.store ((float) (std::max (std::abs (dcSum[0]), std::abs (dcSum[1])) / (double) measuredSamples),
                            std::memory_order_relaxed);

        const float maxPeak = std::max (blockPeak[0], blockPeak[1]);
        if (maxPeak > tpMaxLin)
        {
            tpMaxLin = maxPeak;
            truePeakMax.store (toDb (tpMaxLin), std::memory_order_relaxed);
        }

        if (channels > 1)
        {
            const double a = 1.0 - std::exp (-dt / 0.25);
            const double n = 1.0 / (double) std::max (1, numSamples);
            smLL += a * (sLL * n - smLL);
            smRR += a * (sRR * n - smRR);
            smLR += a * (sLR * n - smLR);

            // over the whole measurement
            totLL += sLL; totRR += sRR; totLR += sLR;
            const double all = totLL + totRR;
            if (all > 1.0e-6)
            {
                correlationOverall.store ((float) std::clamp (totLR / std::sqrt (totLL * totRR + 1.0e-20), -1.0, 1.0),
                                          std::memory_order_relaxed);
                balanceOverall.store ((float) ((totRR - totLL) / all), std::memory_order_relaxed);
            }

            const double total = smLL + smRR;
            if (total > 1.0e-10)
            {
                const float c = (float) std::clamp (smLR / std::sqrt (smLL * smRR + 1.0e-20), -1.0, 1.0);
                correlation.store (c, std::memory_order_relaxed);
                // lowest reading over the measurement, once the smoothing has settled on real signal
                if (total > 2.0e-5 && (double) measuredSamples > sampleRate
                    && c < correlationMin.load (std::memory_order_relaxed))
                    correlationMin.store (c, std::memory_order_relaxed);
                balance.store ((float) ((smRR - smLL) / total), std::memory_order_relaxed);
                // side energy / total energy: 0 = mono, 0.5 = decorrelated, 1 = pure side
                width.store ((float) std::clamp ((total - 2.0 * smLR) / (2.0 * total), 0.0, 1.0),
                             std::memory_order_relaxed);
            }
        }
    }

    //==============================================================================
    // Published values (dB / LUFS / LU). `silence` means "nothing measured".
    std::atomic<float> momentary   { silence };
    std::atomic<float> shortTerm   { silence };
    std::atomic<float> integrated  { silence };
    std::atomic<float> range       { 0.0f };
    std::atomic<float> truePeakMax { silence };   // held until reset
    std::atomic<float> peakShort   { silence };   // true-peak max of the last 3 s
    std::atomic<float> momentaryMax { silence };  // highest momentary / short-term since reset
    std::atomic<float> shortTermMax { silence };
    std::atomic<uint32_t> overs    { 0 };         // times the true peak went over -1 dBTP
    std::atomic<float> peakDb[2]   { { silence }, { silence } };
    std::atomic<float> vuDb[2]     { { silence }, { silence } };   // RMS level in dBFS, VU ballistics
    std::atomic<float> rmsDb[2]    { { silence }, { silence } };   // RMS level in dBFS, ~600 ms (K-system)
    std::atomic<float> correlation { 1.0f };
    std::atomic<float> correlationMin { 1.0f };      // lowest smoothed correlation since reset
    std::atomic<float> correlationOverall { 1.0f };  // over everything since reset
    std::atomic<float> balanceOverall { 0.0f };
    std::atomic<float> samplePeakMax { silence };    // highest sample, dBFS, held until reset
    std::atomic<float> samplePeakShort { silence };  // highest sample of the last 3 s, dBFS
    std::atomic<float> rmsShort { silence };         // unweighted RMS of the last 3 s, dBFS (sine = -3 dB)
    std::atomic<float> dcOffset { 0.0f };            // linear mean since reset, the larger of the two channels
    std::atomic<uint32_t> clips { 0 };               // clipped passages: 3+ samples at full scale, or over it
    std::atomic<float> balance     { 0.0f };
    std::atomic<float> width       { 0.0f };

    /** True-peak oversampling factor in use (for tests). */
    int getOversampling() const noexcept           { return oversample; }

    /** Tests turn this off to compare against interpolating every sample. */
    bool skipQuietGroups = true;

    /** The largest gain of the true-peak interpolator (for tests). */
    float getTruePeakGain() const noexcept         { return tpGain; }

    // Loudness history, one entry per 100 ms. `historyCount` only ever grows;
    // entry i lives at index (i % historySize).
    std::array<std::atomic<float>, historySize> historyM {};
    std::array<std::atomic<float>, historySize> historyS {};
    std::array<std::atomic<float>, historySize> historyP {};   // true-peak maximum of each 100 ms, dBTP
    std::array<std::atomic<float>, historySize> historyC {};   // stereo correlation at each 100 ms; 2 = silent or mono
    std::array<std::atomic<uint8_t>, historySize> historyClip {};   // 1 if a clipped passage began in that 100 ms
    std::atomic<uint32_t> historyCount { 0 };
    std::atomic<uint32_t> historyStart { 0 };   // historyCount at the last reset: where the "whole song" begins

private:
    //==============================================================================
    struct Biquad
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    };

    static constexpr int tpTaps  = 24;   // per phase
    static constexpr int maxOver = 8;
    struct Channel
    {
        double z[4] = { 0.0, 0.0, 0.0, 0.0 };   // two transposed direct-form II stages
        float hist[tpTaps * 2] = {};
        int histPos = 0;
    };

    static float toDb (float lin) noexcept
    {
        return lin > 1.0e-6f ? 20.0f * std::log10 (lin) : silence;
    }

    static float toLufs (double meanSquare) noexcept
    {
        return meanSquare > 1.0e-12 ? (float) (-0.691 + 10.0 * std::log10 (meanSquare)) : silence;
    }

    static double fromLufs (double lufs) noexcept
    {
        return std::pow (10.0, (lufs + 0.691) / 10.0);
    }

    void designKWeighting()
    {
        const double pi = 3.14159265358979323846;

        {   // stage 1: high shelf
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K  = std::tan (pi * f0 / sampleRate);
            const double Vh = std::pow (10.0, G / 20.0);
            const double Vb = std::pow (Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
            shelf.b1 = 2.0 * (K * K - Vh) / a0;
            shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
            shelf.a1 = 2.0 * (K * K - 1.0) / a0;
            shelf.a2 = (1.0 - K / Q + K * K) / a0;
        }
        {   // stage 2: high pass
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K  = std::tan (pi * f0 / sampleRate);
            const double a0 = 1.0 + K / Q + K * K;
            highpass.b0 = 1.0;
            highpass.b1 = -2.0;
            highpass.b2 = 1.0;
            highpass.a1 = 2.0 * (K * K - 1.0) / a0;
            highpass.a2 = (1.0 - K / Q + K * K) / a0;
        }
    }

    static double besselI0 (double x) noexcept
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 32; ++k)
        {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
        }
        return sum;
    }

    /** Polyphase interpolator for true peak. Phase 0 is the original sample
        itself; phases 1..n-1 evaluate the band-limited signal between samples
        (Kaiser-windowed sinc, 24 taps each). 8x below 88.2 kHz keeps the worst
        under-read of a 20 kHz tone at 48 kHz to about 0.07 dB; at higher rates
        4x is enough, as the same tones sit lower relative to Nyquist. */
    void designTruePeak()
    {
        oversample = sampleRate < 88000.0 ? 8 : 4;

        const double pi = 3.14159265358979323846;
        const double beta = 8.0, halfWidth = tpTaps * 0.5 + 0.5;
        const int delay = tpTaps / 2;

        for (int p = 1; p < oversample; ++p)
        {
            double c[tpTaps], sum = 0.0;
            for (int j = 0; j < tpTaps; ++j)
            {
                const double d = (double) (j - delay) + (double) p / (double) oversample;   // distance in samples
                const double sinc = std::sin (pi * d) / (pi * d);                             // d is never 0 here
                const double r = d / halfWidth;
                c[j] = sinc * besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / besselI0 (beta);
                sum += c[j];
            }
            for (int j = 0; j < tpTaps; ++j)
                tpCoef[p][j] = (float) (c[j] / sum);
        }

        // the same coefficients tap by tap, phases side by side (unused lanes stay 0)
        for (int j = 0; j < tpTaps; ++j)
            for (int p = 0; p < maxOver; ++p)
                tpLanes[j][p] = p > 0 && p < oversample ? tpCoef[p][j] : 0.0f;

        // the most any phase can amplify: the sum of its coefficients' magnitudes
        // (phase 0, the sample itself, is 1), with a margin for float rounding
        tpGain = 1.0f;
        for (int p = 1; p < oversample; ++p)
        {
            float g = 0.0f;
            for (int j = 0; j < tpTaps; ++j)
                g += std::abs (tpCoef[p][j]);
            tpGain = std::max (tpGain, g);
        }
        tpGain *= 1.0001f;
    }

    /** The highest true peak of `x`, or anything not above `floor` where nothing
        in it could beat `floor`. Works through groups of samples: the
        interpolator cannot output more than tpGain times the largest input its
        taps see, so a group whose inputs are all small enough is only stored
        for the next one. The result is exact; most groups in music are skipped. */
    float truePeak (Channel& s, const float* x, int n, float floor) const noexcept
    {
        float pk = 0.0f;
        int w = s.histPos;
        for (int start = 0; start < n; start += tpGroup)
        {
            const int end = std::min (n, start + tpGroup);
            float reach = 0.0f;
            for (int j = 0; j < tpTaps; ++j)   // the inputs before this group that its taps still see
                reach = std::max (reach, std::abs (s.hist[w + j]));
            for (int i = start; i < end; ++i)
                reach = std::max (reach, std::abs (x[i]));

            if (skipQuietGroups && reach * tpGain <= std::max (floor, pk))
            {
                for (int i = start; i < end; ++i)
                {
                    w = (w == 0 ? tpTaps - 1 : w - 1);
                    s.hist[w] = s.hist[w + tpTaps] = x[i];
                }
                continue;
            }
            w = interpolatePeaks (s, x + start, end - start, w, pk);
        }
        s.histPos = w;
        return pk;
    }

    int interpolatePeaks (Channel& s, const float* x, int n, int w, float& pk) const noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            w = (w == 0 ? tpTaps - 1 : w - 1);
            s.hist[w] = s.hist[w + tpTaps] = x[i];
            const float* win = s.hist + w;   // win[j] = x[i - j]

            // All phases at once: the coefficients are stored tap by tap with the
            // phases side by side, so each tap is one multiply-add across eight
            // lanes, which the compiler turns into a single vector instruction.
            using Vec = juce::dsp::SIMDRegister<float>;
            static_assert (maxOver == 2 * Vec::SIMDNumElements || maxOver == Vec::SIMDNumElements);
            Vec lo (0.0f), hi (0.0f);
            for (int j = 0; j < tpTaps; ++j)
            {
                const Vec v = Vec::expand (win[j]);
                lo += Vec::fromRawArray (tpLanes[j]) * v;
                if constexpr (maxOver > Vec::SIMDNumElements)
                    hi += Vec::fromRawArray (tpLanes[j] + Vec::SIMDNumElements) * v;
            }
            const Vec peaks = Vec::max (Vec::abs (lo), Vec::abs (hi));
            float m = std::abs (x[i]);   // phase 0: the sample itself (lane 0 is unused)
            for (size_t p = 0; p < Vec::SIMDNumElements; ++p)
                m = std::max (m, peaks.get (p));
            pk = std::max (pk, m);
        }
        return w;
    }

    double kWeightedEnergy (Channel& s, const float* x, int n) const noexcept
    {
        double z0 = s.z[0], z1 = s.z[1], z2 = s.z[2], z3 = s.z[3];
        double sum = 0.0;

        for (int i = 0; i < n; ++i)
        {
            const double in = (double) x[i];
            const double a = shelf.b0 * in + z0;
            z0 = shelf.b1 * in - shelf.a1 * a + z1;
            z1 = shelf.b2 * in - shelf.a2 * a;

            const double b = highpass.b0 * a + z2;
            z2 = highpass.b1 * a - highpass.a1 * b + z3;
            z3 = highpass.b2 * a - highpass.a2 * b;

            sum += b * b;
        }

        s.z[0] = z0; s.z[1] = z1; s.z[2] = z2; s.z[3] = z3;
        return sum;
    }

    /** Every 10 ms. Momentary and short-term loudness (and their maxima) are
        updated at this rate, so short bursts are caught near their peak; the
        gating blocks, loudness range and history advance every 100 ms, as
        BS.1770 and Tech 3342 specify. */
    void finishSubHop() noexcept
    {
        const double v = subEnergy / (double) subSize;
        const double raw = subRaw / (double) subSize;
        sumRaw += raw - rawSubs[(size_t) subIndex];
        rawSubs[(size_t) subIndex] = raw;
        subRaw = 0.0;
        sumM += v - subs[(size_t) ((subIndex - subsPerM + numSubs) % numSubs)];
        sumS += v - subs[(size_t) subIndex];
        subs[(size_t) subIndex] = v;
        subIndex = (subIndex + 1) % numSubs;
        subEnergy = 0.0;
        subFill = 0;
        ++subsDone;

        if (subsDone % subsPerHop == 0)
        {
            // recompute exactly now and then, so rounding cannot accumulate over hours
            sumM = sumS = sumRaw = 0.0;
            for (double e : rawSubs)
                sumRaw += e;
            for (int k = 1; k <= numSubs; ++k)
            {
                const double e = subs[(size_t) ((subIndex - k + numSubs) % numSubs)];
                sumS += e;
                if (k <= subsPerM)
                    sumM += e;
            }
        }

        const double m = std::max (0.0, sumM / (double) subsPerM);
        const double st = std::max (0.0, sumS / (double) numSubs);
        const float lm = toLufs (m), ls = toLufs (st);
        momentary.store (lm, std::memory_order_relaxed);
        shortTerm.store (ls, std::memory_order_relaxed);
        {
            const double ms = std::max (0.0, sumRaw / (double) std::min<uint64_t> (subsDone, (uint64_t) numSubs));
            rmsShort.store (ms > 1.0e-12 ? (float) (10.0 * std::log10 (ms)) : silence, std::memory_order_relaxed);
        }

        if (subsDone >= (uint64_t) subsPerM && lm > momentaryMax.load (std::memory_order_relaxed))
            momentaryMax.store (lm, std::memory_order_relaxed);
        if (subsDone >= (uint64_t) numSubs && ls > shortTermMax.load (std::memory_order_relaxed))
            shortTermMax.store (ls, std::memory_order_relaxed);

        if (subsDone % subsPerHop == 0)
            finishHop (m, st, lm, ls);
    }

    void finishHop (double m, double st, float lm, float ls) noexcept
    {
        hopSamplePeaks[(size_t) hopIndex] = hopSamplePeak;
        hopSamplePeak = 0.0f;
        hopPeaks[(size_t) hopIndex] = hopPeak;
        hopIndex = (hopIndex + 1) % numHops;
        hopPeak = 0.0f;
        ++hopsDone;

        float pk = 0.0f;
        for (float h : hopPeaks)
            pk = std::max (pk, h);
        peakShort.store (toDb (pk), std::memory_order_relaxed);
        float spk = 0.0f;
        for (float h : hopSamplePeaks)
            spk = std::max (spk, h);
        samplePeakShort.store (toDb (spk), std::memory_order_relaxed);

        // An "over" is each time the true peak rises above the -1 dBTP ceiling
        // most streaming services ask for; a long passage above it counts once.
        const bool over = hopPeaks[(size_t) ((hopIndex - 1 + numHops) % numHops)] > overThreshold;
        if (over && ! wasOver)
            overs.fetch_add (1, std::memory_order_relaxed);
        wasOver = over;

        const uint32_t count = historyCount.load (std::memory_order_relaxed);
        historyM[count % historySize].store (lm, std::memory_order_relaxed);
        historyS[count % historySize].store (ls, std::memory_order_relaxed);
        historyP[count % historySize].store (toDb (hopPeaks[(size_t) ((hopIndex - 1 + numHops) % numHops)]), std::memory_order_relaxed);
        historyC[count % historySize].store (numCh > 1 && smLL + smRR > 2.0e-5 ? correlation.load (std::memory_order_relaxed) : 2.0f,
                                             std::memory_order_relaxed);
        historyClip[count % historySize].store (hopClipped ? 1 : 0, std::memory_order_relaxed);
        hopClipped = false;
        historyCount.store (count + 1, std::memory_order_release);

        if (hopsDone >= 4 && lm > gateFloor)
        {
            const int bin = fineBinFor (lm);
            intCount[(size_t) bin] += 1;
            intEnergy[(size_t) bin] += m;
            updateIntegrated();
        }

        if (hopsDone >= numHops && ls > gateFloor)
        {
            const int bin = binFor (ls);
            lraCount[(size_t) bin] += 1;
            lraEnergy[(size_t) bin] += st;
            if (hopsDone % 5 == 0)
                updateRange();
        }
    }

    /** Integrated loudness uses 0.01 LU bins, so a block can only be put on
        the wrong side of the relative gate if it lies within 0.005 LU of it. */
    static int fineBinFor (float lufs) noexcept
    {
        return std::clamp ((int) ((lufs - gateFloor) * 100.0f), 0, numFineBins - 1);
    }

    static int binFor (float lufs) noexcept
    {
        return std::clamp ((int) ((lufs - gateFloor) * 10.0f), 0, numBins - 1);
    }

    static float binCentre (int bin) noexcept
    {
        return gateFloor + ((float) bin + 0.5f) * 0.1f;
    }

    /** Mean energy of all histogram entries at or above `fromBin`. */
    template <size_t N>
    static double gatedMean (const std::array<uint32_t, N>& counts,
                             const std::array<double, N>& energy, int fromBin) noexcept
    {
        double e = 0.0;
        uint64_t n = 0;
        for (size_t i = (size_t) std::max (0, fromBin); i < N; ++i)
        {
            e += energy[(size_t) i];
            n += counts[(size_t) i];
        }
        return n > 0 ? e / (double) n : 0.0;
    }

    void updateIntegrated() noexcept
    {
        const double absGated = gatedMean (intCount, intEnergy, 0);
        if (absGated <= 0.0)
            return;

        // include the bins whose centre is at or above the relative gate
        const float relGate = toLufs (absGated) - 10.0f;
        int first = fineBinFor (relGate);
        if (gateFloor + ((float) first + 0.5f) * 0.01f < relGate)
            ++first;
        const double gated = gatedMean (intCount, intEnergy, first);
        integrated.store (toLufs (gated > 0.0 ? gated : absGated), std::memory_order_relaxed);
    }

    void updateRange() noexcept
    {
        const double absGated = gatedMean (lraCount, lraEnergy, 0);
        if (absGated <= 0.0)
            return;

        const int first = binFor (toLufs (absGated) - 20.0f);
        uint64_t total = 0;
        for (int i = first; i < numBins; ++i)
            total += lraCount[(size_t) i];

        if (total < 2)
            return;

        const double n10 = 0.10 * (double) (total - 1), n95 = 0.95 * (double) (total - 1);
        float lo = binCentre (first), hi = lo;
        bool gotLo = false;
        uint64_t cum = 0;

        for (int i = first; i < numBins; ++i)
        {
            cum += lraCount[(size_t) i];
            if (! gotLo && (double) cum > n10) { lo = binCentre (i); gotLo = true; }
            if ((double) cum > n95)            { hi = binCentre (i); break; }
        }

        range.store (std::max (0.0f, hi - lo), std::memory_order_relaxed);
    }

    void resetMeasurement() noexcept
    {
        subs.fill (0.0);
        rawSubs.fill (0.0);
        hopPeaks.fill (0.0f);
        hopSamplePeaks.fill (0.0f);
        subRaw = sumRaw = 0.0;
        hopSamplePeak = blockSamplePeak = spMaxLin = 0.0f;
        sumL = sumR = 0.0;
        dcSum[0] = dcSum[1] = 0.0;
        totLL = totRR = totLR = 0.0;
        measuredSamples = 0;
        clipState = {};
        hopClipped = false;
        clips.store (0);
        samplePeakMax.store (silence); samplePeakShort.store (silence); rmsShort.store (silence);
        dcOffset.store (0.0f);
        correlationMin.store (1.0f); correlationOverall.store (1.0f); balanceOverall.store (0.0f);
        intCount.fill (0);  intEnergy.fill (0.0);
        lraCount.fill (0);  lraEnergy.fill (0.0);
        subIndex = 0; subFill = 0; subsDone = 0; hopIndex = 0; hopsDone = 0;
        subEnergy = sumM = sumS = 0.0; hopPeak = 0.0f;
        tpMaxLin = 0.0f;
        peakLin[0] = peakLin[1] = 0.0f;

        // stereo statistics too, so nothing stale survives a change to mono
        smLL = smRR = smLR = 0.0;
        vuMs[0] = vuMs[1] = 0.0;
        kMs[0] = kMs[1] = 0.0;
        correlation.store (1.0f); balance.store (0.0f); width.store (0.0f);

        momentary.store (silence);  shortTerm.store (silence);
        integrated.store (silence); range.store (0.0f);
        truePeakMax.store (silence); peakShort.store (silence);
        momentaryMax.store (silence); shortTermMax.store (silence);
        overs.store (0); wasOver = false;
        historyStart.store (historyCount.load());
    }

    //==============================================================================
    static constexpr int   numSubs     = 300;   // 3 s of 10 ms sub-hops
    static constexpr int   subsPerM    = 40;    // 400 ms
    static constexpr int   subsPerHop  = 10;    // 100 ms
    static constexpr int   numHops     = 30;    // 3 s of 100 ms hops (peaks)
    static constexpr int   numBins     = 800;   // 0.1 LU steps from -70 to +10 LUFS (loudness range)
    static constexpr int   numFineBins = 8000;  // 0.01 LU steps (integrated loudness)
    static constexpr float gateFloor   = -70.0f;

    double sampleRate = 48000.0;
    int numCh = 2, subSize = 480, oversample = 8;
    float tpGain = 2.0f;                 // set by designTruePeak
    static constexpr int tpGroup = 32;   // samples checked together before interpolating

    Biquad shelf, highpass;
    alignas (32) float tpCoef[maxOver][tpTaps] = {};   // [phase][tap]
    alignas (32) float tpLanes[tpTaps][maxOver] = {};  // [tap][phase], for the vector loop
    std::array<Channel, 2> chan;

    std::array<double, numSubs> subs {};
    std::array<float, numHops> hopPeaks {};
    int subIndex = 0, subFill = 0, hopIndex = 0;
    uint64_t subsDone = 0, hopsDone = 0;
    double subEnergy = 0.0, sumM = 0.0, sumS = 0.0;
    float hopPeak = 0.0f;
    bool wasOver = false;
    static constexpr float overThreshold = 0.89125094f;   // -1 dBTP

    std::array<uint32_t, numFineBins> intCount {};
    std::array<double, numFineBins> intEnergy {};
    std::array<uint32_t, numBins> lraCount {};
    std::array<double, numBins> lraEnergy {};

    float tpMaxLin = 0.0f;
    float peakLin[2] = { 0.0f, 0.0f };
    double smLL = 0.0, smRR = 0.0, smLR = 0.0;
    double vuMs[2] = { 0.0, 0.0 };
    double kMs[2] = { 0.0, 0.0 };

    // sample peak, RMS, DC offset, clipping and whole-measurement stereo statistics
    struct ClipState { int run = 0; bool counted = false; };
    static constexpr float clipLevel = 0.99885f;   // -0.01 dBFS
    static constexpr int   clipRun   = 3;

    /** A passage counts once, however many channels clip in it. */
    void countClips (const float* l, const float* r, int n) noexcept
    {
        auto& c = clipState;
        uint32_t found = 0;
        for (int i = 0; i < n; ++i)
        {
            const float a = std::max (std::abs (l[i]), std::abs (r[i]));
            if (a >= clipLevel)
            {
                ++c.run;
                if (! c.counted && (c.run >= clipRun || a > 1.0f))
                {
                    c.counted = true;
                    ++found;
                }
            }
            else
            {
                c.run = 0;
                c.counted = false;
            }
        }
        if (found > 0)
        {
            clips.fetch_add (found, std::memory_order_relaxed);
            hopClipped = true;
        }
    }

    std::array<double, numSubs> rawSubs {};
    std::array<float, numHops> hopSamplePeaks {};
    double subRaw = 0.0, sumRaw = 0.0, sumL = 0.0, sumR = 0.0;
    double dcSum[2] = { 0.0, 0.0 };
    double totLL = 0.0, totRR = 0.0, totLR = 0.0;
    float hopSamplePeak = 0.0f, blockSamplePeak = 0.0f, spMaxLin = 0.0f;
    uint64_t measuredSamples = 0;
    bool hopClipped = false;
    ClipState clipState;

    std::atomic<bool> resetFlag { false };
};

} // namespace af
