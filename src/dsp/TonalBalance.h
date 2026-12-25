#pragma once

#include "SpectrumEngine.h"

namespace af
{

/** Broad tonal balance: the long-term average spectrum folded into six
    bands and compared with a target. Levels are on a 4.5 dB/oct tilt (on
    which most finished music lies roughly flat) and relative to the average
    of the four middle bands, so the overall loudness does not matter. */
namespace tonal
{

constexpr int numBands = SpectrumEngine::profileBands;

struct Band
{
    const char* name;
    const char* shortName;
    float lo, hi;   // Hz
};

inline const std::array<Band, numBands>& bands()
{
    static const std::array<Band, numBands> b {{
        { "Sub",       "SUB",   20.0f,    60.0f },
        { "Bass",      "BASS",  60.0f,   250.0f },
        { "Low mids",  "LOMID", 250.0f,  800.0f },
        { "Mids",      "MID",   800.0f,  2500.0f },
        { "Presence",  "PRES",  2500.0f, 7000.0f },
        { "Air",       "AIR",   7000.0f, 20000.0f },
    }};
    return b;
}

using Levels = std::array<float, numBands>;

/** Band levels of a spectrum given as dB per SpectrumEngine display point
    (untilted), as averageSpectrum() and reference files provide it. */
inline bool fromSpectrum (const float* db, Levels& out)
{
    double sum[numBands] = {};
    int count[numBands] = {};
    for (int i = 0; i < SpectrumEngine::numPoints; ++i)
    {
        const float f = SpectrumEngine::pointFrequency (i);
        for (int b = 0; b < numBands; ++b)
            if (f >= bands()[(size_t) b].lo && f < bands()[(size_t) b].hi)
            {
                const float tilted = db[i] + 4.5f * SpectrumEngine::tiltFactor (i);
                sum[b] += std::pow (10.0, (double) tilted / 10.0);
                ++count[b];
                break;
            }
    }

    double middle = 0.0;
    for (int b = 0; b < numBands; ++b)
    {
        out[(size_t) b] = count[b] > 0 ? (float) (10.0 * std::log10 (sum[b] / (double) count[b] + 1.0e-30)) : -140.0f;
        if (b >= 1 && b <= 4)
            middle += out[(size_t) b];
    }
    middle /= 4.0;
    if (middle < -120.0)
        return false;
    for (auto& v : out)
        v = juce::jmax (-40.0f, v - (float) middle);
    return true;
}

/** A target: the expected level of each band and how far off is still fine. */
struct Target
{
    const char* name;
    Levels level;
    Levels tolerance;
};

/** Rough starting points, not measurements of a library of tracks: a
    reference file of the genre is always the better target. */
inline const std::array<Target, 4>& genericTargets()
{
    static const std::array<Target, 4> t {{
        { "Balanced",   { -3.0f,  1.0f, 0.0f, -0.5f, -0.5f, -4.0f }, { 4.0f, 3.0f, 2.5f, 2.5f, 3.0f, 4.0f } },
        { "Bass heavy", {  1.0f,  3.0f, 0.0f, -1.5f, -1.5f, -4.5f }, { 4.0f, 3.0f, 2.5f, 2.5f, 3.0f, 4.0f } },
        { "Warm",       { -4.0f,  1.5f, 1.0f,  0.0f, -1.0f, -6.0f }, { 4.0f, 3.0f, 2.5f, 2.5f, 3.0f, 4.0f } },
        { "Bright",     { -5.0f,  0.0f, -0.5f, 0.0f,  0.5f, -2.0f }, { 4.0f, 3.0f, 2.5f, 2.5f, 3.0f, 4.0f } },
    }};
    return t;
}

/** Largest distance outside the tolerance (0 when every band is inside it). */
inline float deviation (const Levels& levels, const Levels& target, const Levels& tolerance, int& worstBand)
{
    float worst = 0.0f;
    worstBand = -1;
    for (int b = 0; b < numBands; ++b)
    {
        const float d = std::abs (levels[(size_t) b] - target[(size_t) b]) - tolerance[(size_t) b];
        if (d > worst)
        {
            worst = d;
            worstBand = b;
        }
    }
    return worst;
}

} // namespace tonal
} // namespace af
