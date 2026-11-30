#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace af
{

/** A scrolling overview of the signal, DJ-style: one slice every 1/60 s holding
    the peak level and how the energy splits between lows, mids and highs.

    Runs on the audio thread (two one-pole filters and a few sums per sample),
    so the history keeps filling while the window is closed. Each slice is
    published as a single packed atomic, so the UI always reads a consistent one. */
class WaveformHistory
{
public:
    static constexpr int size = 1024;   // about 17 seconds

    struct Slice
    {
        float peak, low, mid, high;     // peak 0..1; bands 0..1, loudest band = 1
    };

    void prepare (double sampleRate)
    {
        const double fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        sliceLength = std::max (16, (int) std::lround (fs / 60.0));
        lowCoef  = (float) (1.0 - std::exp (-6.283185307179586 * 200.0 / fs));
        highCoef = (float) (1.0 - std::exp (-6.283185307179586 * 2500.0 / fs));
        lp1 = lp2 = 0.0f;
        fill = 0;
        peak = sumLow = sumMid = sumHigh = 0.0f;
    }

    void process (const float* l, const float* r, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            const float x = 0.5f * (l[i] + r[i]);
            peak = std::max (peak, std::max (std::abs (l[i]), std::abs (r[i])));

            lp1 += lowCoef * (x - lp1);
            lp2 += highCoef * (x - lp2);
            const float mid = lp2 - lp1, high = x - lp2;
            sumLow += lp1 * lp1;
            sumMid += mid * mid;
            sumHigh += high * high;

            if (++fill >= sliceLength)
                finishSlice();
        }
    }

    Slice read (uint32_t index) const noexcept
    {
        const uint32_t v = slices[index % size].load (std::memory_order_relaxed);
        constexpr float k = 1.0f / 255.0f;
        return { (float) (v >> 24) * k, (float) ((v >> 16) & 255u) * k, (float) ((v >> 8) & 255u) * k, (float) (v & 255u) * k };
    }

    /** Total slices written so far; slice i lives at index (i % size). */
    std::atomic<uint32_t> count { 0 };

private:
    void finishSlice() noexcept
    {
        // Music carries far more energy in the lows, so lift mids and highs
        // before comparing; otherwise everything would read as bass.
        const float inv = 1.0f / (float) sliceLength;
        const float low  = std::sqrt (sumLow * inv);
        const float mid  = std::sqrt (sumMid * inv) * 1.8f;
        const float high = std::sqrt (sumHigh * inv) * 3.5f;
        const float top  = std::max (low, std::max (mid, high));

        uint32_t packed = (uint32_t) std::lround (std::min (1.0f, peak) * 255.0f) << 24;
        if (top > 1.0e-6f)
        {
            const float k = 255.0f / top;
            packed |= (uint32_t) std::lround (low * k) << 16
                    | (uint32_t) std::lround (mid * k) << 8
                    | (uint32_t) std::lround (high * k);
        }

        const uint32_t c = count.load (std::memory_order_relaxed);
        slices[c % size].store (packed, std::memory_order_relaxed);
        count.store (c + 1, std::memory_order_release);

        fill = 0;
        peak = sumLow = sumMid = sumHigh = 0.0f;
    }

    std::array<std::atomic<uint32_t>, size> slices {};
    int sliceLength = 800, fill = 0;
    float lowCoef = 0.0f, highCoef = 0.0f, lp1 = 0.0f, lp2 = 0.0f;
    float peak = 0.0f, sumLow = 0.0f, sumMid = 0.0f, sumHigh = 0.0f;
};

} // namespace af
