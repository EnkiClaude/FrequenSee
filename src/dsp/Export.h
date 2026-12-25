#pragma once

#include <juce_core/juce_core.h>
#include "LoudnessMeter.h"
#include "MasteringChecks.h"

namespace af::exporting
{

/** The loudness timeline since the last reset as CSV: one row per 100 ms
    with momentary and short-term loudness and the true peak of that 100 ms.
    Up to the meter's 30 minutes of history. */
inline juce::String timelineCsv (const LoudnessMeter& m)
{
    const uint32_t count = m.historyCount.load (std::memory_order_acquire);
    const uint32_t start = m.historyStart.load (std::memory_order_relaxed);
    const uint32_t first = juce::jmax (start, count > (uint32_t) LoudnessMeter::historySize ? count - (uint32_t) LoudnessMeter::historySize : 0u);

    auto cell = [] (float v, float floorValue)
    {
        return v <= floorValue ? juce::String() : juce::String (v, 2);
    };

    juce::MemoryOutputStream out;
    out << "time_s,momentary_lufs,short_term_lufs,true_peak_dbtp\n";
    for (uint32_t k = first; k < count; ++k)
    {
        const size_t i = k % LoudnessMeter::historySize;
        out << juce::String ((double) (k - start + 1) * 0.1, 1) << ","
            << cell (m.historyM[i].load (std::memory_order_relaxed), -70.0f) << ","
            << cell (m.historyS[i].load (std::memory_order_relaxed), -70.0f) << ","
            << cell (m.historyP[i].load (std::memory_order_relaxed), -100.0f) << "\n";
    }
    return out.toString();
}

/** A stretch of the song worth listening to again. */
struct Moment
{
    enum Kind { over = 0, clip, phase, loudest };
    Kind kind;
    double start, end;   // seconds since the reset
    float value;         // over: highest dBTP; clip: passages; phase: lowest correlation; loudest: LUFS
};

inline juce::String timeText (double seconds)
{
    const int s = juce::jmax (0, (int) seconds);
    return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
}

inline juce::String rangeText (const Moment& m)
{
    return m.end - m.start < 1.0 ? timeText (m.start) : timeText (m.start) + "-" + timeText (m.end);
}

/** Overs (true peak above -1 dBTP), clips, stretches out of phase (correlation
    below -0.2 for half a second or more) and the loudest 3 seconds, from the
    meter's history since the last reset. Neighbouring 100 ms steps of the same
    kind, up to a second apart, are joined into one moment. */
inline std::vector<Moment> findMoments (const LoudnessMeter& m)
{
    const uint32_t count = m.historyCount.load (std::memory_order_acquire);
    const uint32_t start = m.historyStart.load (std::memory_order_relaxed);
    const uint32_t first = juce::jmax (start, count > (uint32_t) LoudnessMeter::historySize ? count - (uint32_t) LoudnessMeter::historySize : 0u);
    std::vector<Moment> out;

    auto scan = [&] (Moment::Kind kind, auto&& test, int minSteps)
    {
        bool open = false;
        Moment current { kind, 0.0, 0.0, 0.0f };
        uint32_t lastHit = 0;
        int steps = 0;
        auto close = [&]
        {
            if (open && steps >= minSteps)
                out.push_back (current);
            open = false;
        };
        for (uint32_t k = first; k < count; ++k)
        {
            float v = 0.0f;
            const double t = (double) (k - start) * 0.1;
            if (! test (k % LoudnessMeter::historySize, v))
                continue;
            if (open && k - lastHit > 10)
                close();
            if (! open)
            {
                current = { kind, t, t + 0.1, kind == Moment::clip ? 0.0f : v };
                open = true;
                steps = 0;
            }
            current.end = t + 0.1;
            current.value = kind == Moment::phase ? juce::jmin (current.value, v)
                          : kind == Moment::clip  ? current.value + v
                                                  : juce::jmax (current.value, v);
            lastHit = k;
            ++steps;
        }
        close();
    };

    scan (Moment::over, [&] (size_t i, float& v) { v = m.historyP[i].load (std::memory_order_relaxed); return v > -1.0f; }, 1);
    scan (Moment::clip, [&] (size_t i, float& v) { v = 1.0f; return m.historyClip[i].load (std::memory_order_relaxed) != 0; }, 1);
    scan (Moment::phase, [&] (size_t i, float& v) { v = m.historyC[i].load (std::memory_order_relaxed); return v < -0.2f; }, 5);

    // the loudest 3 seconds (short-term loudness peaks at its end)
    float loudest = -70.0f;
    uint32_t at = 0;
    for (uint32_t k = first; k < count; ++k)
    {
        const float s = m.historyS[k % LoudnessMeter::historySize].load (std::memory_order_relaxed);
        if (k - start >= 30 && s > loudest) { loudest = s; at = k; }
    }
    if (loudest > -70.0f)
        out.push_back ({ Moment::loudest, juce::jmax (0.0, (double) (at - start) * 0.1 - 2.9), (double) (at - start) * 0.1 + 0.1, loudest });

    std::stable_sort (out.begin(), out.end(), [] (const Moment& a, const Moment& b) { return a.start < b.start; });
    return out;
}

/** "0:32, 1:05-1:09 and 2 more" for the moments of one kind. */
inline juce::String momentsList (const std::vector<Moment>& moments, Moment::Kind kind, int maxShown = 4)
{
    juce::StringArray parts;
    int total = 0;
    for (const auto& m : moments)
        if (m.kind == kind && ++total <= maxShown)
            parts.add (rangeText (m));
    if (total > maxShown)
        parts.add ("and " + juce::String (total - maxShown) + " more");
    return parts.joinIntoString (", ");
}

inline juce::String momentsText (const std::vector<Moment>& moments)
{
    if (moments.empty())
        return {};
    juce::String s = "Moments (time since reset)\n";
    constexpr int maxPerKind = 12;   // the CSV export keeps them all
    int shown[4] = {}, total[4] = {};
    for (const auto& m : moments)
        ++total[m.kind];
    for (const auto& m : moments)
    {
        if (++shown[m.kind] > maxPerKind)
            continue;
        s << "  " << rangeText (m).paddedRight (' ', 12);
        switch (m.kind)
        {
            case Moment::over:    s << "true peak " << juce::String (m.value, 1) << " dBTP (over -1)"; break;
            case Moment::clip:    s << juce::String ((int) m.value) << " clipped 100 ms step" << (m.value >= 2.0f ? "s" : ""); break;
            case Moment::phase:   s << "out of phase, correlation down to " << juce::String (m.value, 2); break;
            case Moment::loudest: s << "loudest 3 seconds, " << juce::String (m.value, 1) << " LUFS short-term"; break;
        }
        s << "\n";
    }
    static const char* plural[] = { "overs", "clipped stretches", "out-of-phase stretches", "" };
    for (int k = 0; k < 4; ++k)
        if (total[k] > maxPerKind)
            s << "  ...and " << (total[k] - maxPerKind) << " more " << plural[k] << " (Export moments (CSV) lists them all)\n";
    return s;
}

/** The moments as CSV for spreadsheets or DAW markers:
    kind,start_s,end_s,value,unit  (times in seconds since the reset). */
inline juce::String momentsCsv (const std::vector<Moment>& moments)
{
    static const char* kinds[] = { "over", "clip", "out_of_phase", "loudest" };
    static const char* units[] = { "dBTP", "clipped_steps", "correlation", "LUFS_short_term" };
    juce::String s = "kind,start_s,end_s,value,unit\n";
    for (const auto& m : moments)
        s << kinds[m.kind] << "," << juce::String (m.start, 1) << "," << juce::String (m.end, 1) << ","
          << juce::String (m.value, m.kind == Moment::phase ? 2 : 1) << "," << units[m.kind] << "\n";
    return s;
}

/** The checks as text lines: "[PASS] Loudness  -14.1 LUFS  on target". */
inline juce::String checksText (const std::vector<checks::Result>& results, int profile)
{
    static const char* tags[] = { "[ -- ]", "[PASS]", "[LOOK]", "[FAIL]" };
    checks::Status worst;
    juce::String s;
    s << "Checks for " << checks::profileName (profile) << ": " << checks::summary (results, worst) << "\n";
    for (const auto& r : results)
        s << tags[r.status] << " " << r.name.paddedRight (' ', 20) << r.value.paddedRight (' ', 16) << r.advice << "\n";
    return s;
}

/** A file name for an export, from the time: "FrequenSee 2026-12-24 1530 report.txt". */
inline juce::String defaultName (const juce::String& what, const juce::String& extension)
{
    return "FrequenSee " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M") + " " + what + extension;
}

} // namespace af::exporting
