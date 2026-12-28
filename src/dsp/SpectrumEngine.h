#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

namespace af
{

/** Lock-free single-producer / single-consumer stereo sample queue.
    The audio thread pushes, the UI thread pulls. If the UI falls behind the
    audio thread simply drops samples - it never blocks or allocates. */
class AnalysisFifo
{
public:
    void push (const float* l, const float* r, int n) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite (n, s1, n1, s2, n2);
        if (n1 > 0) { std::copy_n (l, n1, left + s1);       std::copy_n (r, n1, right + s1); }
        if (n2 > 0) { std::copy_n (l + n1, n2, left + s2);  std::copy_n (r + n1, n2, right + s2); }
        fifo.finishedWrite (n1 + n2);
    }

    /** Consumer side: throws away everything waiting, e.g. audio queued up
        before the window opened. */
    void discardAll() noexcept                      { fifo.finishedRead (fifo.getNumReady()); }

    int pull (float* l, float* r, int maxSamples) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToRead (maxSamples, s1, n1, s2, n2);
        if (n1 > 0) { std::copy_n (left + s1, n1, l);       std::copy_n (right + s1, n1, r); }
        if (n2 > 0) { std::copy_n (left + s2, n2, l + n1);  std::copy_n (right + s2, n2, r + n1); }
        fifo.finishedRead (n1 + n2);
        return n1 + n2;
    }

private:
    static constexpr int capacity = 16384;
    juce::AbstractFifo fifo { capacity };
    float left[capacity] = {}, right[capacity] = {};
};

//==============================================================================
/** UI-thread spectrum and stereo-field analysis.

    Produces, once per display frame:
      - up to two log-frequency spectrum curves with ballistics and peak hold
      - per-band stereo position, phase correlation and level for the 3D field
*/
class SpectrumEngine
{
public:
    enum Mode { stereo = 0, leftRight, midSide };

    static constexpr int   numPoints = 240;
    static constexpr int   numBands  = 36;
    static constexpr float minFreq   = 20.0f;
    static constexpr float maxFreq   = 20000.0f;
    static constexpr float floorDb   = -140.0f;

    SpectrumEngine()
    {
        ringL.resize (ringSize, 0.0f);
        ringR.resize (ringSize, 0.0f);
        clear();
        setOrder (12);
    }

    void setOrder (int newOrder)
    {
        newOrder = juce::jlimit (10, 13, newOrder);
        if (newOrder == order && fft != nullptr)
            return;

        order = newOrder;
        fftSize = 1 << order;
        fft = std::make_unique<juce::dsp::FFT> (order);
        dataL.assign ((size_t) fftSize * 2, 0.0f);
        dataR.assign ((size_t) fftSize * 2, 0.0f);
        window.resize ((size_t) fftSize);
        for (int i = 0; i < fftSize; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) fftSize);
        mappedRate = 0.0;
    }

    void setMode (Mode m) noexcept                 { mode = m; }
    void setReleaseSeconds (float s) noexcept      { release = s; }
    void setSmoothingPoints (int halfWidth) noexcept { smoothHalf = halfWidth; }
    void setTilt (float dbPerOctave) noexcept      { tilt = dbPerOctave; }
    void setPeakHold (bool on) noexcept            { peakHold = on; }

    /** Upper edge of the low-end mono check. */
    void setLowEndFrequency (float hz) noexcept
    {
        if (! juce::exactlyEqual (hz, lowEndHz))
        {
            lowEndHz = hz;
            mappedRate = 0.0;   // rebuild the bin ranges
        }
    }
    float getLowEndFrequency() const noexcept      { return lowEndHz; }

    bool hasSecondCurve() const noexcept           { return mode != stereo; }
    Mode getMode() const noexcept                  { return mode; }

    static constexpr int maxLatest = 8192;

    /** Copies the newest `n` samples (n <= maxLatest), oldest first. */
    void copyLatest (float* l, float* r, int n) const noexcept
    {
        const int start = (ringPos - n + ringSize) & (ringSize - 1);
        for (int i = 0; i < n; ++i)
        {
            const auto idx = (size_t) ((start + i) & (ringSize - 1));
            l[i] = ringL[idx];
            r[i] = ringR[idx];
        }
    }

    static float pointFrequency (int i) noexcept
    {
        return minFreq * std::pow (maxFreq / minFreq, (float) i / (float) (numPoints - 1));
    }

    /** Pulls new audio and advances the display state by `dt` seconds.
        Returns false when nothing visible changed, so the UI can skip repainting. */
    bool update (AnalysisFifo& fifo, double sampleRate, float dt)
    {
        int got = 0;
        for (;;)
        {
            const int n = fifo.pull (tmpL, tmpR, tmpSize);
            if (n == 0)
                break;
            for (int i = 0; i < n; ++i)
            {
                ringL[(size_t) ringPos] = tmpL[i];
                ringR[(size_t) ringPos] = tmpR[i];
                ringPos = (ringPos + 1) & (ringSize - 1);
            }
            got += n;
        }

        idleTime = got > 0 ? 0.0f : idleTime + dt;
        const bool live = idleTime < 0.15f;

        if (live)
        {
            analyse (sampleRate);
        }
        else if (settled)
        {
            return false;
        }
        else
        {
            // The host stopped sending audio: let the display fall away.
            std::fill (std::begin (targetA), std::end (targetA), floorDb);
            std::fill (std::begin (targetB), std::end (targetB), floorDb);
            std::fill (std::begin (bandInL), std::end (bandInL), 0.0f);
            std::fill (std::begin (bandInR), std::end (bandInR), 0.0f);
            std::fill (std::begin (bandInC), std::end (bandInC), 0.0f);
            lowInL = lowInR = lowInC = 0.0f;
        }

        applyBallistics (dt);
        return true;
    }

    /** Long-term average spectrum (stereo sum, no tilt) since the last
        resetAverage(), in dB per display point: power density, referred to
        the bin width of a 4096-point FFT. False until a few seconds of signal
        have gone through. Meant for broadband material such as music; a
        single tone reads low, as its power is averaged across the point. */
    bool averageSpectrum (float* outDb) const noexcept
    {
        if (avgFrames < 60)
            return false;

        float smooth[numPoints];
        for (int i = 0; i < numPoints; ++i)
        {
            const int lo = juce::jmax (0, i - 3), hi = juce::jmin (numPoints - 1, i + 3);
            double s = 0.0;
            for (int j = lo; j <= hi; ++j)
                s += avgSum[j];
            smooth[i] = (float) (s / (double) (hi - lo + 1) / (double) avgFrames);
        }
        for (int i = 0; i < numPoints; ++i)
            outDb[i] = juce::jmax (floorDb, 10.0f * std::log10 (smooth[i] + 1.0e-20f));
        return true;
    }

    void resetAverage() noexcept
    {
        std::fill (std::begin (avgSum), std::end (avgSum), 0.0);
        avgFrames = 0;
        for (auto& p : profile)
            p = {};
    }

    //==============================================================================
    /** Six broad bands (sub, bass, low mids, mids, presence, air), shared by
        the tonal balance and the reference comparison. */
    static constexpr int profileBands = 6;
    static float profileEdge (int i) noexcept
    {
        static constexpr float edges[profileBands + 1] = { 20.0f, 60.0f, 250.0f, 800.0f, 2500.0f, 7000.0f, 20000.0f };
        return edges[i];
    }

    /** Stereo width and dynamics of each broad band since resetAverage(). */
    struct BandProfile
    {
        float width[profileBands] {};      // side share of the band's energy: 0 mono, 0.5 uncorrelated, 1 out of phase
        float dynamics[profileBands] {};   // dB between the band's typical and loud moments (95th minus 50th percentile)
    };

    bool bandProfile (BandProfile& out) const noexcept
    {
        if (avgFrames < 60)
            return false;
        for (int b = 0; b < profileBands; ++b)
        {
            const auto& p = profile[(size_t) b];
            const double total = p.l + p.r;
            out.width[b] = total > 1.0e-12 ? (float) juce::jlimit (0.0, 1.0, (total - 2.0 * p.c) / (2.0 * total)) : 0.0f;

            uint32_t count = 0;
            for (auto n : p.hist)
                count += n;
            out.dynamics[b] = 0.0f;
            if (count < 20)
                continue;
            uint32_t cum = 0;
            float median = 0.0f, loud = 0.0f;
            bool gotMedian = false;
            for (int k = 0; k < profileHistBins; ++k)
            {
                cum += p.hist[(size_t) k];
                const float db = (float) k * 0.5f + 0.25f;
                if (! gotMedian && cum * 2 >= count) { median = db; gotMedian = true; }
                if ((double) cum >= 0.95 * (double) count) { loud = db; break; }
            }
            out.dynamics[b] = loud - median;
        }
        return true;
    }

    float getTilt() const noexcept                 { return tilt; }
    static float tiltFactor (int point) noexcept
    {
        return std::log2 (pointFrequency (point) / 1000.0f);
    }

    void clear()
    {
        std::fill (std::begin (curveA), std::end (curveA), floorDb);
        std::fill (std::begin (curveB), std::end (curveB), floorDb);
        std::fill (std::begin (peakA), std::end (peakA), floorDb);
        std::fill (std::begin (peakTimer), std::end (peakTimer), 0.0f);
        std::fill (std::begin (bandL), std::end (bandL), 0.0f);
        std::fill (std::begin (bandR), std::end (bandR), 0.0f);
        std::fill (std::begin (bandC), std::end (bandC), 0.0f);
        std::fill (std::begin (bandLevel), std::end (bandLevel), 0.0f);
        std::fill (std::begin (bandPan), std::end (bandPan), 0.0f);
        std::fill (std::begin (bandCorr), std::end (bandCorr), 1.0f);
        lowL = lowR = lowC = 0.0f;
        lowCorrelation = 1.0f; lowSide = 0.0f; lowLevelDb = floorDb;
        settled = true;
    }

    //==============================================================================
    // Display state (dBFS unless noted)
    float curveA[numPoints], curveB[numPoints], peakA[numPoints];

    float bandLevel[numBands];   // 0..1
    float bandPan[numBands];     // -1 (left) .. +1 (right)
    float bandCorr[numBands];    // -1 .. +1

    // Low-end mono check (below getLowEndFrequency())
    float lowCorrelation = 1.0f; // -1 .. +1
    float lowSide = 0.0f;        // share of the low end's energy in the side signal, 0 .. 1
    float lowLevelDb = floorDb;  // level of the low end, dBFS

private:
    void rebuildMapping (double sampleRate)
    {
        mappedRate = sampleRate;
        const float binsPerHz = (float) fftSize / (float) sampleRate;
        const float maxBin = (float) (fftSize / 2 - 1);
        const float ratio = std::pow (maxFreq / minFreq, 1.0f / (float) (numPoints - 1));
        const float half = std::sqrt (ratio);

        for (int i = 0; i < numPoints; ++i)
        {
            const float f = pointFrequency (i);
            pointBin[i] = juce::jlimit (1.0f, maxBin, f * binsPerHz);
            pointLo[i]  = juce::jlimit (1, (int) maxBin, (int) std::ceil (f / half * binsPerHz));
            pointHi[i]  = juce::jlimit (1, (int) maxBin, (int) std::floor (f * half * binsPerHz));
            pointTilt[i] = std::log2 (f / 1000.0f);
        }

        for (int b = 0; b < profileBands; ++b)
        {
            profBinLo[b] = juce::jlimit (1, (int) maxBin, (int) std::ceil (profileEdge (b) * binsPerHz));
            profBinHi[b] = juce::jlimit (profBinLo[b], (int) maxBin, (int) std::ceil (profileEdge (b + 1) * binsPerHz) - 1);
        }

        lowBinHi = juce::jlimit (1, (int) maxBin, (int) std::floor (lowEndHz * binsPerHz));
        lowBinLo = juce::jlimit (1, lowBinHi, (int) std::ceil (20.0f * binsPerHz));

        const float bandLo = 30.0f, bandHi = 18000.0f;
        for (int b = 0; b < numBands; ++b)
        {
            const float f0 = bandLo * std::pow (bandHi / bandLo, (float) b / (float) numBands);
            const float f1 = bandLo * std::pow (bandHi / bandLo, (float) (b + 1) / (float) numBands);
            int lo = (int) std::ceil (f0 * binsPerHz), hi = (int) std::floor (f1 * binsPerHz);
            if (hi < lo)   // band narrower than one bin: use the nearest bin
                lo = hi = (int) std::lround (std::sqrt (f0 * f1) * binsPerHz);
            bandBinLo[b] = juce::jlimit (1, (int) maxBin, lo);
            bandBinHi[b] = juce::jlimit (1, (int) maxBin, hi);
        }
    }

    void analyse (double sampleRate)
    {
        if (! juce::exactlyEqual (sampleRate, mappedRate))
            rebuildMapping (sampleRate);

        const int start = (ringPos - fftSize + ringSize) & (ringSize - 1);
        for (int i = 0; i < fftSize; ++i)
        {
            const auto idx = (size_t) ((start + i) & (ringSize - 1));
            dataL[(size_t) i] = ringL[idx] * window[(size_t) i];
            dataR[(size_t) i] = ringR[idx] * window[(size_t) i];
        }

        fft->performRealOnlyForwardTransform (dataL.data(), true);
        fft->performRealOnlyForwardTransform (dataR.data(), true);

        // In place: turn the complex spectra into |L|^2, |R|^2 and Re(L R*).
        const int bins = fftSize / 2;
        const float scale = (4.0f / (float) fftSize) * (4.0f / (float) fftSize);   // Hann, 0 dBFS sine -> 0 dB
        float* pl = dataL.data();
        float* pr = dataR.data();

        // (Writing index k is safe: later iterations only read indices >= 2k + 2.)
        for (int k = 0; k < bins; ++k)
        {
            const float lr = dataL[(size_t) (2 * k)], li = dataL[(size_t) (2 * k + 1)];
            const float rr = dataR[(size_t) (2 * k)], ri = dataR[(size_t) (2 * k + 1)];
            const float c = (lr * rr + li * ri) * scale;
            pl[k] = (lr * lr + li * li) * scale;
            pr[k] = (rr * rr + ri * ri) * scale;
            cross[(size_t) k] = c;
        }

        // Spectrum curves
        for (int i = 0; i < numPoints; ++i)
        {
            float a, b;
            if (pointHi[i] - pointLo[i] < 1)
            {
                // Narrower than a bin (the low end): fit a parabola through the
                // nearest bin and its neighbours in dB. With a Hann window this
                // puts a tone's peak where the tone really is, and at its level,
                // instead of on whichever bin happens to be nearest.
                const int k = juce::jlimit (2, bins - 2, juce::roundToInt (pointBin[i]));
                const float t = juce::jlimit (-0.5f, 0.5f, pointBin[i] - (float) k);
                float am, bm, a0, b0, ap, bp;
                binValues (k - 1, am, bm);
                binValues (k, a0, b0);
                binValues (k + 1, ap, bp);
                a = parabolic (am, a0, ap, t);
                b = parabolic (bm, b0, bp, t);
            }
            else
            {
                a = b = 0.0f;
                for (int k = pointLo[i]; k <= pointHi[i]; ++k)
                {
                    float ka, kb;
                    binValues (k, ka, kb);
                    a = juce::jmax (a, ka);
                    b = juce::jmax (b, kb);
                }
            }
            powA[i] = a;
            powB[i] = b;

            // The long-term average always uses the stereo sum, whatever the
            // display mode shows. It is the mean power of the bins under each
            // point (not their maximum, which reads noise high, more so at
            // high frequencies), scaled to the bin width of a 4096-point FFT,
            // so pink noise slopes at -3 dB/oct and the result does not
            // depend on the FFT size chosen.
            const int k = juce::jlimit (1, bins - 1, (int) pointBin[i]);
            float sum = 0.0f;
            if (pointHi[i] - pointLo[i] < 1)
                sum = 0.5f * (dataL[(size_t) k] + dataR[(size_t) k]);
            else
            {
                for (int j = pointLo[i]; j <= pointHi[i]; ++j)
                    sum += 0.5f * (dataL[(size_t) j] + dataR[(size_t) j]);
                sum /= (float) (pointHi[i] - pointLo[i] + 1);
            }
            sumPow[i] = sum * (float) fftSize / 4096.0f;
        }

        float total = 0.0f;
        for (int i = 0; i < numPoints; ++i)
            total += sumPow[i];
        if (total > 1.0e-9f)   // skip silence, so pauses do not drag the average down
        {
            for (int i = 0; i < numPoints; ++i)
                avgSum[i] += sumPow[i];
            ++avgFrames;

            // broad-band width and level distribution, for the reference comparison
            for (int b = 0; b < profileBands; ++b)
            {
                float l = 0.0f, r = 0.0f, c = 0.0f;
                for (int k = profBinLo[b]; k <= profBinHi[b]; ++k)
                {
                    l += pl[k];
                    r += pr[k];
                    c += cross[(size_t) k];
                }
                auto& p = profile[(size_t) b];
                p.l += l; p.r += r; p.c += c;
                const float db = 10.0f * std::log10 (0.5f * (l + r) + 1.0e-20f);   // dBFS, 0 .. -120
                p.hist[(size_t) juce::jlimit (0, profileHistBins - 1, (int) ((db + 120.0f) * 2.0f))] += 1;
            }
        }

        if (smoothHalf > 0)
        {
            boxSmooth (powA);
            boxSmooth (powB);
        }

        for (int i = 0; i < numPoints; ++i)
        {
            const float t = tilt * pointTilt[i];
            targetA[i] = juce::jmax (floorDb, 10.0f * std::log10 (powA[i] + 1.0e-20f) + t);
            targetB[i] = juce::jmax (floorDb, 10.0f * std::log10 (powB[i] + 1.0e-20f) + t);
        }

        // Stereo-field bands
        for (int b = 0; b < numBands; ++b)
        {
            float l = 0.0f, r = 0.0f, c = 0.0f;
            for (int k = bandBinLo[b]; k <= bandBinHi[b]; ++k)
            {
                l += pl[k];
                r += pr[k];
                c += cross[(size_t) k];
            }
            bandInL[b] = l;
            bandInR[b] = r;
            bandInC[b] = c;
        }

        // Low end: everything from 20 Hz up to the mono-check frequency.
        lowInL = lowInR = lowInC = 0.0f;
        for (int k = lowBinLo; k <= lowBinHi; ++k)
        {
            lowInL += pl[k];
            lowInR += pr[k];
            lowInC += cross[(size_t) k];
        }
    }

    /** Power at fractional offset t (-0.5..0.5) from the middle of three
        bins, interpolated as a parabola in the log domain. */
    static float parabolic (float pm, float p0, float pp, float t) noexcept
    {
        constexpr float tiny = 1.0e-24f;
        const float lm = std::log (pm + tiny), l0 = std::log (p0 + tiny), lp = std::log (pp + tiny);
        const float l = l0 + 0.5f * t * (lp - lm) + 0.5f * t * t * (lp - 2.0f * l0 + lm);
        return std::exp (juce::jmin (l, juce::jmax (lm, juce::jmax (l0, lp)) + 0.5f));   // never more than 2 dB over the bins
    }

    void binValues (int k, float& a, float& b) const noexcept
    {
        const float l = dataL[(size_t) k], r = dataR[(size_t) k], c = cross[(size_t) k];
        switch (mode)
        {
            case leftRight: a = l; b = r; break;
            case midSide:   a = juce::jmax (0.0f, (l + r + 2.0f * c) * 0.25f);
                            b = juce::jmax (0.0f, (l + r - 2.0f * c) * 0.25f); break;
            case stereo:
            default:        a = (l + r) * 0.5f; b = 0.0f; break;
        }
    }

    void boxSmooth (float* p) noexcept
    {
        float tmp[numPoints];
        for (int i = 0; i < numPoints; ++i)
        {
            const int lo = juce::jmax (0, i - smoothHalf), hi = juce::jmin (numPoints - 1, i + smoothHalf);
            float s = 0.0f;
            for (int j = lo; j <= hi; ++j)
                s += p[j];
            tmp[i] = s / (float) (hi - lo + 1);
        }
        std::copy_n (tmp, numPoints, p);
    }

    void applyBallistics (float dt)
    {
        const float attack = 1.0f - std::exp (-dt / 0.012f);
        const float rel    = 1.0f - std::exp (-dt / juce::jmax (0.01f, release));
        bool active = false;

        for (int i = 0; i < numPoints; ++i)
        {
            curveA[i] += (targetA[i] - curveA[i]) * (targetA[i] > curveA[i] ? attack : rel);
            curveB[i] += (targetB[i] - curveB[i]) * (targetB[i] > curveB[i] ? attack : rel);

            if (curveA[i] >= peakA[i])
            {
                peakA[i] = curveA[i];
                peakTimer[i] = 1.2f;
            }
            else if (peakTimer[i] > 0.0f)
                peakTimer[i] -= dt;
            else
                peakA[i] = juce::jmax (curveA[i], peakA[i] - 14.0f * dt);

            active = active || curveA[i] > floorDb + 1.0f || curveB[i] > floorDb + 1.0f
                            || (peakHold && peakA[i] > floorDb + 1.0f);
        }

        const float bandCoef = 1.0f - std::exp (-dt / 0.22f);
        for (int b = 0; b < numBands; ++b)
        {
            bandL[b] += (bandInL[b] - bandL[b]) * bandCoef;
            bandR[b] += (bandInR[b] - bandR[b]) * bandCoef;
            bandC[b] += (bandInC[b] - bandC[b]) * bandCoef;

            const float e = bandL[b] + bandR[b];
            if (e > 1.0e-9f)
            {
                const float db = 10.0f * std::log10 (e);
                bandLevel[b] = juce::jlimit (0.0f, 1.0f, (db + 72.0f) / 60.0f);
                bandPan[b]   = (bandR[b] - bandL[b]) / e;
                bandCorr[b]  = juce::jlimit (-1.0f, 1.0f, bandC[b] / std::sqrt (bandL[b] * bandR[b] + 1.0e-18f));
                active = true;
            }
            else
            {
                bandLevel[b] = 0.0f;
            }
        }

        // The low-end check averages over about half a second, so single
        // kick drums do not make it flicker.
        const float lowCoef = 1.0f - std::exp (-dt / 0.5f);
        lowL += (lowInL - lowL) * lowCoef;
        lowR += (lowInR - lowR) * lowCoef;
        lowC += (lowInC - lowC) * lowCoef;
        const float lowSum = lowL + lowR;
        lowLevelDb = lowSum > 1.0e-12f ? 10.0f * std::log10 (lowSum * 0.5f) : floorDb;
        if (lowSum > 1.0e-12f)
        {
            lowCorrelation = juce::jlimit (-1.0f, 1.0f, lowC / std::sqrt (lowL * lowR + 1.0e-24f));
            lowSide = juce::jlimit (0.0f, 1.0f, (lowSum - 2.0f * lowC) / (2.0f * lowSum));
        }

        settled = ! active;
    }

    //==============================================================================
    static constexpr int ringSize = 8192;   // largest FFT
    static constexpr int tmpSize  = 2048;

    int order = 0, fftSize = 0;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window, dataL, dataR, ringL, ringR;
    std::array<float, ringSize / 2> cross {};
    float tmpL[tmpSize], tmpR[tmpSize];
    int ringPos = 0;

    Mode mode = stereo;
    float release = 0.25f, tilt = 0.0f;
    int smoothHalf = 0;
    bool peakHold = true;

    double mappedRate = 0.0;
    float pointBin[numPoints], pointTilt[numPoints];
    int pointLo[numPoints], pointHi[numPoints];
    int bandBinLo[numBands], bandBinHi[numBands];

    float powA[numPoints], powB[numPoints], targetA[numPoints], targetB[numPoints];
    float sumPow[numPoints] = {};
    double avgSum[numPoints] = {};
    int64_t avgFrames = 0;
    float peakTimer[numPoints];
    float bandInL[numBands] = {}, bandInR[numBands] = {}, bandInC[numBands] = {};
    float bandL[numBands], bandR[numBands], bandC[numBands];
    float lowInL = 0.0f, lowInR = 0.0f, lowInC = 0.0f, lowL = 0.0f, lowR = 0.0f, lowC = 0.0f;
    float lowEndHz = 120.0f;
    int lowBinLo = 1, lowBinHi = 1;

    static constexpr int profileHistBins = 260;   // 0.5 dB steps from -120 to +10 dBFS
    struct Profile
    {
        double l = 0.0, r = 0.0, c = 0.0;
        std::array<uint32_t, profileHistBins> hist {};
    };
    std::array<Profile, profileBands> profile {};
    int profBinLo[profileBands] {}, profBinHi[profileBands] {};

    float idleTime = 1.0f;
    bool settled = true;
};

} // namespace af
