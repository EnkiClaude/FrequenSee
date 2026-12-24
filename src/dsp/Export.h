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
