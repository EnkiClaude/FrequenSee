#pragma once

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
    static constexpr int   historySize = 1200;   // 100 ms hops -> two minutes
    static constexpr float silence     = -120.0f;

    void prepare (double newSampleRate, int channels)
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
        numCh      = std::clamp (channels, 1, 2);
        hopSize    = std::max (1, (int) std::lround (sampleRate * 0.1));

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
            const int chunk = std::min (numSamples - pos, hopSize - hopFill);

            for (int ch = 0; ch < channels; ++ch)
            {
                const float* x = in[ch] + pos;
                auto& s = chan[(size_t) ch];

                blockPeak[ch] = std::max (blockPeak[ch], truePeak (s, x, chunk));
                hopEnergy += kWeightedEnergy (s, x, chunk);
            }

            {
                const float* l = in[0] + pos;
                const float* r = in[channels > 1 ? 1 : 0] + pos;
                float ll = 0.0f, rr = 0.0f, lr = 0.0f;
                for (int i = 0; i < chunk; ++i)
                {
                    ll += l[i] * l[i];
                    rr += r[i] * r[i];
                    lr += l[i] * r[i];
                }
                sLL += ll; sRR += rr; sLR += lr;
            }

            hopPeak = std::max (hopPeak, std::max (blockPeak[0], blockPeak[1]));
            hopFill += chunk;
            pos += chunk;

            if (hopFill >= hopSize)
                finishHop();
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
        }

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

            const double total = smLL + smRR;
            if (total > 1.0e-10)
            {
                correlation.store ((float) std::clamp (smLR / std::sqrt (smLL * smRR + 1.0e-20), -1.0, 1.0),
                                   std::memory_order_relaxed);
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
    std::atomic<float> correlation { 1.0f };
    std::atomic<float> balance     { 0.0f };
    std::atomic<float> width       { 0.0f };

    // Loudness history, one entry per 100 ms. `historyCount` only ever grows;
    // entry i lives at index (i % historySize).
    std::array<std::atomic<float>, historySize> historyM {};
    std::array<std::atomic<float>, historySize> historyS {};
    std::atomic<uint32_t> historyCount { 0 };

private:
    //==============================================================================
    struct Biquad
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    };

    static constexpr int tpTaps  = 12;   // per phase
    static constexpr int maxOver = 4;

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

    void designTruePeak()
    {
        // 4x below 80 kHz, 2x below 160 kHz, otherwise sample peak is close enough.
        oversample = sampleRate < 80000.0 ? 4 : (sampleRate < 160000.0 ? 2 : 1);

        const double pi = 3.14159265358979323846;
        const int total = oversample * tpTaps;
        const double centre = (total - 1) * 0.5;
        const double beta = 7.0;

        for (int p = 0; p < oversample; ++p)
        {
            double sum = 0.0;
            double c[tpTaps];
            for (int k = 0; k < tpTaps; ++k)
            {
                const int n = p + oversample * k;
                const double t = (n - centre) / oversample;
                const double sinc = std::abs (t) < 1.0e-9 ? 1.0 : std::sin (pi * t) / (pi * t);
                const double r = (n - centre) / (centre + 0.5);
                const double w = besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / besselI0 (beta);
                c[k] = sinc * w;
                sum += c[k];
            }
            for (int k = 0; k < tpTaps; ++k)
                tpCoef[p][k] = (float) (c[k] / sum);
        }
    }

    float truePeak (Channel& s, const float* x, int n) const noexcept
    {
        float pk = 0.0f;

        if (oversample == 1)
        {
            for (int i = 0; i < n; ++i)
                pk = std::max (pk, std::abs (x[i]));
            return pk;
        }

        int w = s.histPos;
        for (int i = 0; i < n; ++i)
        {
            w = (w == 0 ? tpTaps - 1 : w - 1);
            s.hist[w] = s.hist[w + tpTaps] = x[i];
            const float* win = s.hist + w;

            for (int p = 0; p < oversample; ++p)
            {
                const float* c = tpCoef[p];
                float acc = 0.0f;
                for (int k = 0; k < tpTaps; ++k)
                    acc += c[k] * win[k];
                pk = std::max (pk, std::abs (acc));
            }
        }
        s.histPos = w;
        return pk;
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

    void finishHop() noexcept
    {
        hops[(size_t) hopIndex]     = hopEnergy / (double) hopSize;
        hopPeaks[(size_t) hopIndex] = hopPeak;
        hopIndex = (hopIndex + 1) % numHops;
        hopEnergy = 0.0;
        hopPeak = 0.0f;
        hopFill = 0;
        ++hopsDone;

        double m = 0.0, st = 0.0;
        float pk = 0.0f;
        for (int i = 0; i < numHops; ++i)
        {
            st += hops[(size_t) i];
            pk = std::max (pk, hopPeaks[(size_t) i]);
        }
        for (int i = 1; i <= 4; ++i)
            m += hops[(size_t) ((hopIndex - i + numHops) % numHops)];

        m *= 0.25;
        st /= (double) numHops;

        const float lm = toLufs (m), ls = toLufs (st);
        momentary.store (lm, std::memory_order_relaxed);
        shortTerm.store (ls, std::memory_order_relaxed);
        peakShort.store (toDb (pk), std::memory_order_relaxed);

        if (hopsDone >= 4 && lm > momentaryMax.load (std::memory_order_relaxed))
            momentaryMax.store (lm, std::memory_order_relaxed);
        if (hopsDone >= numHops && ls > shortTermMax.load (std::memory_order_relaxed))
            shortTermMax.store (ls, std::memory_order_relaxed);

        // An "over" is each time the true peak rises above the -1 dBTP ceiling
        // most streaming services ask for; a long passage above it counts once.
        const bool over = hopPeaks[(size_t) ((hopIndex - 1 + numHops) % numHops)] > overThreshold;
        if (over && ! wasOver)
            overs.fetch_add (1, std::memory_order_relaxed);
        wasOver = over;

        const uint32_t count = historyCount.load (std::memory_order_relaxed);
        historyM[count % historySize].store (lm, std::memory_order_relaxed);
        historyS[count % historySize].store (ls, std::memory_order_relaxed);
        historyCount.store (count + 1, std::memory_order_release);

        if (hopsDone >= 4 && lm > gateFloor)
        {
            const int bin = binFor (lm);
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

    static int binFor (float lufs) noexcept
    {
        return std::clamp ((int) ((lufs - gateFloor) * 10.0f), 0, numBins - 1);
    }

    static float binCentre (int bin) noexcept
    {
        return gateFloor + ((float) bin + 0.5f) * 0.1f;
    }

    /** Mean energy of all histogram entries at or above `fromBin`. */
    static double gatedMean (const std::array<uint32_t, 800>& counts,
                             const std::array<double, 800>& energy, int fromBin) noexcept
    {
        double e = 0.0;
        uint64_t n = 0;
        for (int i = fromBin; i < numBins; ++i)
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

        const float relGate = toLufs (absGated) - 10.0f;
        const double gated = gatedMean (intCount, intEnergy, binFor (relGate));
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
        hops.fill (0.0);
        hopPeaks.fill (0.0f);
        intCount.fill (0);  intEnergy.fill (0.0);
        lraCount.fill (0);  lraEnergy.fill (0.0);
        hopIndex = 0; hopFill = 0; hopsDone = 0;
        hopEnergy = 0.0; hopPeak = 0.0f;
        tpMaxLin = 0.0f;
        peakLin[0] = peakLin[1] = 0.0f;

        momentary.store (silence);  shortTerm.store (silence);
        integrated.store (silence); range.store (0.0f);
        truePeakMax.store (silence); peakShort.store (silence);
        momentaryMax.store (silence); shortTermMax.store (silence);
        overs.store (0); wasOver = false;
    }

    //==============================================================================
    static constexpr int   numHops   = 30;      // 3 s of 100 ms hops
    static constexpr int   numBins   = 800;     // 0.1 LU steps from -70 to +10 LUFS
    static constexpr float gateFloor = -70.0f;

    double sampleRate = 48000.0;
    int numCh = 2, hopSize = 4800, oversample = 4;

    Biquad shelf, highpass;
    float tpCoef[maxOver][tpTaps] = {};
    std::array<Channel, 2> chan;

    std::array<double, numHops> hops {};
    std::array<float, numHops> hopPeaks {};
    int hopIndex = 0, hopFill = 0;
    uint64_t hopsDone = 0;
    double hopEnergy = 0.0;
    float hopPeak = 0.0f;
    bool wasOver = false;
    static constexpr float overThreshold = 0.89125094f;   // -1 dBTP

    std::array<uint32_t, numBins> intCount {}, lraCount {};
    std::array<double, numBins> intEnergy {}, lraEnergy {};

    float tpMaxLin = 0.0f;
    float peakLin[2] = { 0.0f, 0.0f };
    double smLL = 0.0, smRR = 0.0, smLR = 0.0;
    double vuMs[2] = { 0.0, 0.0 };

    std::atomic<bool> resetFlag { false };
};

} // namespace af
