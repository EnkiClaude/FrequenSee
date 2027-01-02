// DSP self-test and headless UI snapshot tool.
//
//   FrequenSeeTests                 run the meter checks
//   FrequenSeeTests out.png [theme] [style] [channels] [settings] [width] [height] [field]
//                                     also render the editor with a test mix
#include "PluginEditor.h"
#include "dsp/ReferenceAnalysis.h"

#include <chrono>
#include <functional>
#include <map>
#include <thread>
#include <typeinfo>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <sys/resource.h>
#endif

namespace
{
constexpr double fs = 48000.0;
constexpr double twoPi = 6.283185307179586;
int failures = 0;

void check (const char* name, double value, double expected, double tolerance)
{
    const bool ok = std::abs (value - expected) <= tolerance;
    std::printf ("%s  %-44s %8.2f  (expected %.2f +/- %.2f)\n", ok ? "ok  " : "FAIL", name, value, expected, tolerance);
    if (! ok)
        ++failures;
}

/** Runs `seconds` of a stereo signal produced by `gen (n, l, r)` through a meter. */
template <typename Gen>
void feed (af::LoudnessMeter& meter, double seconds, int64_t& n, Gen&& gen)
{
    constexpr int block = 512;
    float l[block], r[block];
    const float* in[2] = { l, r };
    const auto end = n + (int64_t) (seconds * fs);

    while (n < end)
    {
        for (int i = 0; i < block; ++i, ++n)
            gen (n, l[i], r[i]);
        meter.process (in, 2, block);
    }
}

// Meters are created on the heap throughout: one is about 330 kB (30 minutes of
// loudness history), too big for the 1 MB stack Windows gives a program.
void runMeterChecks()
{
    auto sine = [] (double hz, double dbfs, double phase = 0.0)
    {
        const double amp = std::pow (10.0, dbfs / 20.0);
        return [=] (int64_t n, float& l, float& r) { l = r = (float) (amp * std::sin (twoPi * hz * (double) n / fs + phase)); };
    };

    {   // EBU Tech 3341, case 1 and 2
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        feed (m, 20.0, n, sine (997.0, -23.0));
        check ("997 Hz -23 dBFS: integrated", m.integrated.load(), -23.0, 0.1);
        check ("997 Hz -23 dBFS: momentary", m.momentary.load(), -23.0, 0.1);
        check ("997 Hz -23 dBFS: short-term", m.shortTerm.load(), -23.0, 0.1);
        check ("997 Hz -23 dBFS: true peak", m.truePeakMax.load(), -23.0, 0.1);
        check ("997 Hz mono-compatible: correlation", m.correlation.load(), 1.0, 0.01);
        check ("997 Hz -23 dBFS: momentary max", m.momentaryMax.load(), -23.0, 0.1);
        check ("997 Hz -23 dBFS: no overs", (double) m.overs.load(), 0.0, 0.0);
    }
    {   // two separate passages above -1 dBTP count as two overs
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        feed (m, 1.0, n, sine (997.0, -0.5));
        feed (m, 1.0, n, sine (997.0, -20.0));
        feed (m, 1.0, n, sine (997.0, -0.5));
        feed (m, 1.0, n, sine (997.0, -20.0));
        check ("two loud passages: overs", (double) m.overs.load(), 2.0, 0.0);
    }
    {
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        feed (m, 20.0, n, sine (997.0, -33.0));
        check ("997 Hz -33 dBFS: integrated", m.integrated.load(), -33.0, 0.1);
    }
    {   // EBU Tech 3341, case 3: gating must ignore the quiet sections
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        feed (m, 10.0, n, sine (997.0, -36.0));
        feed (m, 60.0, n, sine (997.0, -23.0));
        feed (m, 10.0, n, sine (997.0, -36.0));
        check ("-36 / -23 / -36 dBFS: gated integrated", m.integrated.load(), -23.0, 0.1);
    }
    {   // EBU Tech 3342, case 1
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        feed (m, 20.0, n, sine (997.0, -20.0));
        feed (m, 20.0, n, sine (997.0, -30.0));
        check ("-20 then -30 dBFS: loudness range", m.range.load(), 10.0, 1.0);
    }
    {   // fs/4 sine sampled 45 degrees off its peaks: samples reach -3 dBFS, the waveform 0 dBTP
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        feed (m, 2.0, n, sine (fs / 4.0, 0.0, twoPi / 8.0));
        check ("inter-sample peak (fs/4, 45 deg)", m.truePeakMax.load(), 0.0, 0.3);
    }
    {
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        feed (m, 3.0, n, [] (int64_t i, float& l, float& r) { l = (float) (0.5 * std::sin (twoPi * 440.0 * (double) i / fs)); r = -l; });
        check ("inverted right channel: correlation", m.correlation.load(), -1.0, 0.01);
        check ("inverted right channel: width", m.width.load(), 1.0, 0.01);
    }
}

/** Regression checks for the fixes from the accuracy audit. */
void runAuditChecks()
{
    // True peak: a lone sample must read at least its own value.
    {
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (48000.0, 2);
        float x[64] = {}; x[10] = 0.5f;
        const float* in[2] = { x, x };
        m.process (in, 2, 64);
        check ("true peak of a single sample (dBTP)", m.truePeakMax.load(), 20.0 * std::log10 (0.5), 0.01);
    }

    // True peak: fs/4 sine with samples at 45 degrees (EBU 3341 #19 style) at several rates.
    for (double rate : { 48000.0, 96000.0, 192000.0 })
    {
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (rate, 2);
        std::vector<float> x (4800);
        const double amp = 1.0 / std::sin (twoPi / 8.0);   // samples reach exactly 0 dBFS
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = (float) juce::jlimit (-1.0, 1.0, amp * std::sin (twoPi * 0.25 * (double) i + twoPi / 8.0));
        const float* in[2] = { x.data(), x.data() };
        m.process (in, 2, (int) x.size());
        m.requestReset();   // ignore the start: a tone switched on abruptly really does overshoot
        for (int b = 0; b < 10; ++b)
            m.process (in, 2, (int) x.size());
        char name[96];
        std::snprintf (name, sizeof name, "true peak fs/4 at 45 deg, %.0f kHz (dBTP)", rate / 1000.0);
        check (name, m.truePeakMax.load(), 3.01, 0.1);
    }

    // True peak: a 20 kHz tone at 48 kHz, the hardest in-band case.
    {
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (48000.0, 2);
        int64_t n = 0;
        auto tone = [] (int64_t i, float& l, float& r) { l = r = (float) (0.5 * std::sin (twoPi * 20000.0 * (double) i / fs + 0.3)); };
        feed (m, 0.2, n, tone);
        m.requestReset();   // as above: measure the steady tone, not its abrupt start
        feed (m, 0.5, n, tone);
        check ("true peak of a 20 kHz -6 dBFS tone at 48 kHz", m.truePeakMax.load(), -6.02, 0.1);
    }

    // Momentary max must catch a 0.4 s burst whatever its timing (EBU 3341 #13 style).
    for (double onset : { 0.0, 0.033, 0.071 })
    {
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (48000.0, 2);
        int64_t n = 0;
        const double amp = std::pow (10.0, -20.0 / 20.0);
        const auto start = (int64_t) ((1.0 + onset) * fs), end = start + (int64_t) (0.4 * fs);
        feed (m, 3.0, n, [=] (int64_t i, float& l, float& r)
        {
            l = r = (i >= start && i < end) ? (float) (amp * std::sin (twoPi * 997.0 * (double) i / fs)) : 0.0f;
        });
        char name[96];
        std::snprintf (name, sizeof name, "momentary max of a 0.4 s burst, onset +%.0f ms", onset * 1000.0);
        check (name, m.momentaryMax.load(), -20.0, 0.1);
    }

    // Stereo readouts must not freeze after a change to mono.
    {
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (48000.0, 2);
        int64_t n = 0;
        feed (m, 1.0, n, [] (int64_t i, float& l, float& r) { l = (float) (0.5 * std::sin (twoPi * 440.0 * (double) i / fs)); r = -l; });
        m.prepare (48000.0, 1);
        check ("correlation after switching to mono", m.correlation.load(), 1.0, 0.001);
    }

    // Long-term average spectrum: pink noise slopes -3 dB/oct and the level
    // does not depend on the FFT size.
    float levelAt1k[2] = {};
    int which = 0;
    for (int order : { 11, 13 })
    {
        af::SpectrumEngine engine;
        engine.setOrder (order);
        af::AnalysisFifo fifo;
        juce::Random rng (7);
        double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
        float l[800], r[800];
        for (int frame = 0; frame < 600; ++frame)   // 10 s
        {
            for (int i = 0; i < 800; ++i)
            {
                // Paul Kellet's pink-noise filter
                const double w = rng.nextDouble() * 2.0 - 1.0;
                b0 = 0.99886 * b0 + w * 0.0555179; b1 = 0.99332 * b1 + w * 0.0750759;
                b2 = 0.96900 * b2 + w * 0.1538520; b3 = 0.86650 * b3 + w * 0.3104856;
                b4 = 0.55000 * b4 + w * 0.5329522; b5 = -0.7616 * b5 - w * 0.0168980;
                l[i] = r[i] = (float) ((b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362) * 0.05);
                b6 = w * 0.115926;
            }
            fifo.push (l, r, 800);
            engine.update (fifo, fs, 1.0f / 60.0f);
        }

        float db[af::SpectrumEngine::numPoints];
        engine.averageSpectrum (db);
        auto at = [&db] (double hz)
        {
            int best = 0;
            for (int i = 0; i < af::SpectrumEngine::numPoints; ++i)
                if (std::abs (std::log (af::SpectrumEngine::pointFrequency (i) / hz)) < std::abs (std::log (af::SpectrumEngine::pointFrequency (best) / hz)))
                    best = i;
            return db[best];
        };
        const double slope = (at (8000.0) - at (125.0)) / 6.0;   // six octaves
        char name[96];
        std::snprintf (name, sizeof name, "pink noise average slope, FFT %d (dB/oct)", 1 << order);
        check (name, slope, -3.0, 0.3);
        levelAt1k[which++] = at (1000.0);
    }
    check ("average level independent of FFT size (dB)", levelAt1k[1] - levelAt1k[0], 0.0, 0.5);
}

void runDetailChecks()
{

    auto sineGen = [] (double hz, double amp) { return [=] (int64_t n, float& l, float& r) { l = r = (float) (amp * std::sin (twoPi * hz * (double) n / fs)); }; };
    {   // a sine: sample peak = amplitude, RMS 3 dB lower, crest 3 dB, no clips, no DC
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        feed (m, 5.0, n, sineGen (1000.0, 0.5));
        check ("sine -6 dBFS: sample peak", m.samplePeakMax.load(), -6.02, 0.05);
        check ("sine -6 dBFS: RMS of 3 s", m.rmsShort.load(), -9.03, 0.05);
        check ("sine: crest factor (dB)", m.samplePeakShort.load() - m.rmsShort.load(), 3.01, 0.05);
        check ("sine: clips", (double) m.clips.load(), 0.0, 0.0);
        check ("sine: DC offset (%)", m.dcOffset.load() * 100.0, 0.0, 0.01);
        check ("sine: overall correlation", m.correlationOverall.load(), 1.0, 0.001);
        check ("sine -6 dBFS: K-system RMS", m.rmsDb[0].load(), -9.03, 0.05);
    }
    {   // DC: a 1% offset on both channels
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        feed (m, 6.0, n, [] (int64_t i, float& l, float& r) { l = r = (float) (0.01 + 0.3 * std::sin (twoPi * 200.0 * (double) i / fs)); });
        check ("1% DC offset (%)", m.dcOffset.load() * 100.0, 1.0, 0.01);
    }
    {   // clipping: three separate hard-clipped bursts, each counted once
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        for (int burst = 0; burst < 3; ++burst)
        {
            feed (m, 0.2, n, [] (int64_t i, float& l, float& r) { l = r = (float) juce::jlimit (-1.0, 1.0, 1.5 * std::sin (twoPi * 100.0 * (double) i / fs)); });
            feed (m, 0.5, n, sineGen (100.0, 0.3));
        }
        // 0.2 s of a clipped 100 Hz sine has 40 or 41 flat tops, depending on phase; each is one passage
        check ("clipped sine bursts: clips", (double) m.clips.load(), 3.0 * 41.0, 3.0);
        const double before = (double) m.clips.load();
        feed (m, 1.0, n, [] (int64_t i, float& l, float& r) { l = r = (i % 4800) == 0 ? 1.2f : 0.0f; });
        check ("single samples over 0 dBFS count as clips", (double) m.clips.load() - before, 10.0, 0.0);
    }
    {   // overall stereo statistics: left twice as loud, decorrelated passage dips the minimum
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        feed (m, 3.0, n, [] (int64_t i, float& l, float& r) { r = (float) (0.2 * std::sin (twoPi * 300.0 * (double) i / fs)); l = 2.0f * r; });
        check ("left 6 dB louder: overall balance", m.balanceOverall.load(), (1.0 - 4.0) / 5.0, 0.01);
        feed (m, 2.0, n, [] (int64_t i, float& l, float& r) { l = (float) (0.2 * std::sin (twoPi * 300.0 * (double) i / fs)); r = -l; });
        check ("an out-of-phase passage: lowest correlation", m.correlationMin.load(), -1.0, 0.05);
    }

    {   // loudness timeline export: one row per 100 ms since the reset, plus a header
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        feed (m, 2.0, n, sineGen (997.0, 0.1));
        m.requestReset();
        feed (m, 5.0, n, sineGen (997.0, 0.1));
        const auto lines = juce::StringArray::fromLines (af::exporting::timelineCsv (m).trim());
        check ("timeline CSV: rows for 5 s after a reset", lines.size() - 1, 50.0, 1.0);
        const auto last = juce::StringArray::fromTokens (lines[lines.size() - 1], ",", {});
        check ("timeline CSV: short-term of a -20 dBFS 997 Hz tone", last[2].getDoubleValue(), -20.0, 0.1);
    }

    {   // moments: an over, a clipped burst and an out-of-phase stretch, found at the right times
        auto meterOnHeap = std::make_unique<af::LoudnessMeter>(); auto& m = *meterOnHeap; m.prepare (fs, 2); int64_t n = 0;
        auto quiet = sineGen (440.0, 0.1);
        feed (m, 10.0, n, quiet);
        feed (m, 1.0, n, sineGen (440.0, 0.95));                                            // 10-11 s: over -1 dBTP
        feed (m, 9.0, n, quiet);
        feed (m, 0.5, n, [] (int64_t i, float& l, float& r) { l = r = (float) juce::jlimit (-1.0, 1.0, 1.5 * std::sin (twoPi * 100.0 * (double) i / fs)); });   // 20 s: clips
        feed (m, 9.5, n, quiet);
        feed (m, 3.0, n, [] (int64_t i, float& l, float& r) { l = (float) (0.1 * std::sin (twoPi * 440.0 * (double) i / fs)); r = -l; });   // 30-33 s
        feed (m, 3.0, n, quiet);
        const auto moments = af::exporting::findMoments (m);
        auto startOf = [&] (af::exporting::Moment::Kind kind)
        {
            for (const auto& x : moments)
                if (x.kind == kind)
                    return x.start;
            return -1.0;
        };
        check ("moments: over starts at (s)", startOf (af::exporting::Moment::over), 10.0, 0.2);
        check ("moments: clipping starts at (s)", startOf (af::exporting::Moment::clip), 20.0, 0.2);
        check ("moments: out of phase from (s)", startOf (af::exporting::Moment::phase), 30.0, 0.5);
        std::printf ("%s", af::exporting::momentsText (moments).toRawUTF8());
        const auto csvLines = juce::StringArray::fromLines (af::exporting::momentsCsv (moments).trim());
        check ("moments CSV: header plus one row per moment", csvLines.size(), (double) moments.size() + 1.0, 0.0);
        {
            std::vector<af::exporting::Moment> many;
            for (int i = 0; i < 30; ++i)
                many.push_back ({ af::exporting::Moment::phase, i * 10.0, i * 10.0 + 1.0, -0.5f });
            const auto text = af::exporting::momentsText (many);
            check ("moments report: capped at 12 per kind", juce::StringArray::fromLines (text.trim()).size(), 1.0 + 12.0 + 1.0, 0.0);
            check ("moments report: says how many more", text.contains ("18 more out-of-phase") ? 1.0 : 0.0, 1.0, 0.0);
        }
        check ("moments CSV: clip row at 20 s", csvLines.joinIntoString ("|").contains ("clip,20.0,") ? 1.0 : 0.0, 1.0, 0.0);
    }

    {   // monitor: mono cancels an inverted pair, side keeps it; band solo passes its band only
        af::Monitor mon;
        mon.prepare (fs, 480);
        juce::AudioBuffer<float> buf (2, 480);
        auto level = [&] (int mode, int band, double hz, bool inverted)
        {
            mon.mode.store (mode);
            mon.band.store (band);
            double rms = 0.0;
            int64_t n = 0;
            for (int b = 0; b < 200; ++b)
            {
                for (int i = 0; i < 480; ++i, ++n)
                {
                    const float v = (float) (0.5 * std::sin (twoPi * hz * (double) n / fs));
                    buf.setSample (0, i, v);
                    buf.setSample (1, i, inverted ? -v : v);
                }
                mon.process (buf);
                if (b >= 150)
                    rms += buf.getRMSLevel (0, 0, 480) / 50.0;
            }
            return 20.0 * std::log10 (juce::jmax (1.0e-9, rms) / (0.5 / std::sqrt (2.0)));
        };
        check ("monitor mono: inverted pair cancels (dB)", juce::jmax (-100.0, level (af::Monitor::mono, -1, 1000.0, true)), -100.0, 1.0);
        check ("monitor side: inverted pair stays (dB)", level (af::Monitor::side, -1, 1000.0, true), 0.0, 0.1);
        check ("monitor solo mids: 1.4 kHz passes (dB)", level (af::Monitor::stereo, 3, 1414.0, false), -1.0, 1.0);
        check ("monitor solo sub: 1.4 kHz is gone (below -40 dB)", juce::jmax (-40.0, level (af::Monitor::stereo, 0, 1414.0, false)), -40.0, 0.01);
        check ("monitor back to normal: untouched (dB)", level (af::Monitor::stereo, -1, 1000.0, false), 0.0, 0.01);

        // mono and straight back within one block: no gap, no jump
        {
            mon.mode.store (af::Monitor::stereo); mon.band.store (-1);
            juce::AudioBuffer<float> one (2, 480);
            float worstStep = 0.0f, last = 0.5f;
            int64_t n = 0;
            for (int b = 0; b < 20; ++b)
            {
                for (int i = 0; i < 480; ++i, ++n)
                    one.setSample (0, i, 0.5f), one.setSample (1, i, 0.5f);
                if (b == 5) mon.mode.store (af::Monitor::mono);
                if (b == 5) { mon.process (one); mon.mode.store (af::Monitor::stereo); }
                else mon.process (one);
                for (int i = 0; i < 480; ++i)
                {
                    worstStep = juce::jmax (worstStep, std::abs (one.getSample (0, i) - last));
                    last = one.getSample (0, i);
                }
            }
            check ("monitor toggled back mid-fade: largest step between samples", worstStep, 0.0, 0.01);
            check ("monitor toggled back mid-fade: ends at full level", last, 0.5, 0.001);
        }
    }

    check ("true-peak ceilings: mix, streaming, loud, broadcast",
           af::checks::truePeakCeiling (0) * 1000 + af::checks::truePeakCeiling (1) * 100 + af::checks::truePeakCeiling (2) * 10 + af::checks::truePeakCeiling (3),
           -3000.0 - 100.0 - 3.0 - 1.0, 0.01);

    // mastering checks
    {
        af::checks::Input in;
        in.seconds = 120.0f; in.integrated = -14.2f; in.target = -14.0f; in.truePeak = -1.2f; in.range = 6.0f;
        in.correlation = 0.6f; in.correlationMin = 0.1f; in.lowEnd = 0;
        auto results = af::checks::evaluate (in, af::checks::streaming);
        af::checks::Status worst;
        af::checks::summary (results, worst);
        check ("clean streaming master: every check passes", worst == af::checks::pass ? 1.0 : 0.0, 1.0, 0.0);

        in.truePeak = 0.4f; in.clips = 5; in.integrated = -7.5f;   // PLR 7.9
        results = af::checks::evaluate (in, af::checks::streaming);
        int fails = 0;
        for (auto& r : results) fails += r.status == af::checks::fail ? 1 : 0;
        check ("hot master: true peak and clipping fail", (double) fails, 2.0, 0.0);
        results = af::checks::evaluate (in, af::checks::loud);
        int loudFails = 0;
        for (auto& r : results) loudFails += r.status == af::checks::fail ? 1 : 0;
        check ("same master judged as loud: still fails peak and clips", (double) loudFails, 2.0, 0.0);

        af::checks::Input quiet;
        quiet.seconds = 1.0f;
        results = af::checks::evaluate (quiet, af::checks::mixing);
        af::checks::summary (results, worst);
        check ("nothing measured yet: no verdict", worst == af::checks::notYet ? 1.0 : 0.0, 1.0, 0.0);
    }

    // band profile: mono noise has no width, independent noise in each channel about 50%
    for (int decorrelated = 0; decorrelated < 2; ++decorrelated)
    {
        af::SpectrumEngine engine;
        af::AnalysisFifo fifo;
        juce::Random rng (3);
        float l[800], r[800];
        for (int frame = 0; frame < 300; ++frame)
        {
            for (int i = 0; i < 800; ++i)
            {
                l[i] = rng.nextFloat() - 0.5f;
                r[i] = decorrelated ? rng.nextFloat() - 0.5f : l[i];
            }
            fifo.push (l, r, 800);
            engine.update (fifo, fs, 1.0f / 60.0f);
        }
        af::SpectrumEngine::BandProfile profile;
        const bool ok = engine.bandProfile (profile);
        check (decorrelated ? "band profile: independent noise, mids width" : "band profile: mono noise, mids width",
               ok ? profile.width[3] : -1.0, decorrelated ? 0.5 : 0.0, 0.05);
        if (! decorrelated)
            check ("band profile: steady noise has little punch (dB)", ok ? profile.dynamics[3] : -1.0, 0.5, 1.0);
    }

    // tonal balance: a spectrum lying on the 4.5 dB/oct line reads flat
    {
        float db[af::SpectrumEngine::numPoints];
        for (int i = 0; i < af::SpectrumEngine::numPoints; ++i)
            db[i] = -30.0f - 4.5f * af::SpectrumEngine::tiltFactor (i);
        af::tonal::Levels levels {};
        const bool ok = af::tonal::fromSpectrum (db, levels);
        float worst = 0.0f;
        for (float v : levels) worst = juce::jmax (worst, std::abs (v));
        check ("tonal balance of a -4.5 dB/oct spectrum: flattest band error (dB)", ok ? worst : 99.0, 0.0, 0.05);
        for (int i = 0; i < af::SpectrumEngine::numPoints; ++i)
            if (af::SpectrumEngine::pointFrequency (i) < 60.0f)
                db[i] += 6.0f;
        af::tonal::fromSpectrum (db, levels);
        check ("tonal balance: +6 dB below 60 Hz shows in Sub (dB)", levels[0], 6.0, 0.05);
    }
}

void runLowEndChecks()
{
    // 60 Hz bass plus a mono 2 kHz tone; only the bass's stereo image changes.
    auto run = [] (double rightPhase, const char* name, int expected)
    {
        af::SpectrumEngine engine;
        af::AnalysisFifo fifo;
        float l[800], r[800];
        int64_t n = 0;
        for (int frame = 0; frame < 240; ++frame)   // 4 s at 60 fps
        {
            for (int i = 0; i < 800; ++i, ++n)
            {
                const double t = (double) n / fs;
                const double hi = 0.1 * std::sin (twoPi * 2000.0 * t);
                l[i] = (float) (0.5 * std::sin (twoPi * 60.0 * t) + hi);
                r[i] = (float) (0.5 * std::sin (twoPi * 60.0 * t + rightPhase) + hi);
            }
            fifo.push (l, r, 800);
            engine.update (fifo, fs, 1.0f / 60.0f);
        }
        const auto verdict = af::LowEnd::from (engine);
        std::printf ("%s  low end, %-30s corr %+.2f side %.2f -> %s\n", verdict.state == expected ? "ok  " : "FAIL", name,
                     engine.lowCorrelation, engine.lowSide,
                     verdict.state == af::LowEnd::mono ? "mono" : (verdict.state == af::LowEnd::wide ? "wide" : "out of phase"));
        if (verdict.state != expected)
            ++failures;
    };

    run (0.0,          "mono bass",               af::LowEnd::mono);
    run (twoPi / 4.0,  "bass 90 degrees apart",   af::LowEnd::wide);
    run (twoPi / 2.0,  "bass inverted on right",  af::LowEnd::outOfPhase);
}

/** Writes `seconds` of a stereo signal to a 24-bit WAV file. */
template <typename Gen>
bool writeWav (const juce::File& file, double seconds, Gen&& gen)
{
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    juce::WavAudioFormat wav;
    const auto options = juce::AudioFormatWriterOptions{}.withSampleRate (fs).withNumChannels (2).withBitsPerSample (24);
    auto writer = wav.createWriterFor (stream, options);   // takes ownership of the stream on success
    if (writer == nullptr)
        return false;

    juce::AudioBuffer<float> buffer (2, 4800);
    int64_t n = 0;
    for (int64_t done = 0; done < (int64_t) (seconds * fs); done += 4800)
    {
        for (int i = 0; i < 4800; ++i, ++n)
            gen (n, buffer.getWritePointer (0)[i], buffer.getWritePointer (1)[i]);
        writer->writeFromAudioSampleBuffer (buffer, 0, 4800);
    }
    return true;
}

void runStreamingChecks()
{
    const auto& services = af::streamingServices();
    auto gain = [&] (const char* name, float lufs, float tp)
    {
        for (const auto& s : services)
            if (juce::String (s.name) == name)
                return (double) s.gainFor (lufs, tp);
        return 999.0;
    };
    // Spotify's own example: a -20 LUFS track peaking at -5 dBTP is raised only to -16 LUFS
    check ("Spotify: -20 LUFS, -5 dBTP is raised by (dB)", gain ("Spotify", -20.0f, -5.0f), 4.0, 0.01);
    check ("Spotify: -8 LUFS is turned down by (dB)", gain ("Spotify", -8.0f, -0.5f), -6.0, 0.01);
    check ("Spotify Loud: -20 LUFS raised regardless of peak (dB)", gain ("Spotify Loud", -20.0f, -5.0f), 9.0, 0.01);
    check ("YouTube: quiet track left alone (dB)", gain ("YouTube", -20.0f, -5.0f), 0.0, 0.01);
    check ("YouTube: -9 LUFS turned down (dB)", gain ("YouTube", -9.0f, -0.3f), -5.0, 0.01);
    check ("Apple Music: -9 LUFS turned down (dB)", gain ("Apple Music", -9.0f, -0.3f), -7.0, 0.01);
}

void runLayoutPresetChecks()
{
    const auto& presets = af::builtInLayouts();
    bool allValid = ! presets.empty();
    for (const auto& p : presets)
        allValid = allValid && p.layout.isValid();
    check ("built-in layouts are all valid", allValid ? 1.0 : 0.0, 1.0, 0.0);

    // save two layouts, replace one, delete one, and read the file back
    const auto file = juce::File::createTempFile (".xml");
    {
        af::UserLayouts user (file);
        auto a = presets[1]; a.name = "Club check";
        auto b = presets[3]; b.name = "Tiny";
        user.save (a);
        user.save (b);
        b.visible[(size_t) af::pVu] = true;
        user.save (b);   // same name: replaces
        user.remove ("Club check");
    }
    af::UserLayouts reread (file);
    file.deleteFile();
    const bool ok = reread.all().size() == 1 && reread.all()[0].name == "Tiny"
                 && reread.all()[0].visible[(size_t) af::pVu] && reread.all()[0].layout.isValid();
    check ("saved layouts: save, replace, delete, reload", ok ? 1.0 : 0.0, 1.0, 0.0);
}

void runReferenceFileChecks()
{
    const auto file = juce::File::createTempFile (".wav");
    const double amp = std::pow (10.0, -23.0 / 20.0);
    writeWav (file, 12.0, [amp] (int64_t n, float& l, float& r) { l = r = (float) (amp * std::sin (twoPi * 997.0 * (double) n / fs)); });

    const auto result = af::analyseReferenceFile (file);
    file.deleteFile();
    if (! result.ok)
    {
        std::printf ("FAIL  reference file: %s\n", result.error.toRawUTF8());
        ++failures;
        return;
    }

    int loudest = 0;
    for (int i = 1; i < af::SpectrumEngine::numPoints; ++i)
        if (result.db[(size_t) i] > result.db[(size_t) loudest])
            loudest = i;

    check ("reference file 997 Hz -23 dBFS: LUFS", result.lufs, -23.0, 0.2);
    check ("reference file: loudest frequency (Hz)", af::SpectrumEngine::pointFrequency (loudest), 997.0, 40.0);
    check ("reference file: length (s)", result.seconds, 12.0, 0.1);

    // a mono file is measured as one channel, like a live mono track: -23 dBFS reads -26 LUFS
    {
        const auto mono = juce::File::createTempFile (".wav");
        mono.deleteFile();
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (mono);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (fs).withNumChannels (1).withBitsPerSample (24));
        juce::AudioBuffer<float> buffer (1, 4800);
        int64_t n = 0;
        for (int b = 0; b < 100; ++b)
        {
            for (int i = 0; i < 4800; ++i, ++n)
                buffer.setSample (0, i, (float) (amp * std::sin (twoPi * 997.0 * (double) n / fs)));
            writer->writeFromAudioSampleBuffer (buffer, 0, 4800);
        }
        writer.reset();
        const auto monoResult = af::analyseReferenceFile (mono);
        mono.deleteFile();
        check ("mono reference file -23 dBFS: LUFS", monoResult.lufs, -26.0, 0.2);
    }

    const auto missing = af::analyseReferenceFile (juce::File::createTempFile (".wav"));
    check ("reference file: unreadable file is refused", missing.ok ? 1.0 : 0.0, 0.0, 0.0);

    // A/B: the processor plays the reference (48 kHz file, 44.1 kHz session) in place of
    // its input, at the matching gain, and returns to the input when switched back.
    {
        const auto refFile = juce::File::createTempFile (".wav");
        writeWav (refFile, 6.0, [amp] (int64_t n, float& l, float& r) { l = r = (float) (amp * std::sin (twoPi * 997.0 * (double) n / fs)); });
        auto processor = std::make_unique<FrequenSeeProcessor>();
        processor->setPlayConfigDetails (2, 2, 44100.0, 441);
        processor->prepareToPlay (44100.0, 441);
        const bool loaded = processor->referencePlayer.load (refFile);
        check ("A/B: reference file opens for playback", loaded ? 1.0 : 0.0, 1.0, 0.0);
        processor->referenceGainDb.store (-6.0f);
        processor->listenReference.store (true);

        juce::AudioBuffer<float> buffer (2, 441);
        juce::MidiBuffer midi;
        auto run = [&] (int blocks)
        {
            double rms = 0.0;
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < 441; ++i)
                    buffer.setSample (0, i, 0.5f * (float) std::sin (twoPi * 200.0 * i / 441.0)), buffer.setSample (1, i, buffer.getSample (0, i));
                processor->processBlock (buffer, midi);
                if (b >= blocks - 50)
                    rms += buffer.getRMSLevel (0, 0, 441) / 50.0;
                juce::Thread::sleep (1);   // lets the read-ahead thread keep up in this fast loop
            }
            return 20.0 * std::log10 (juce::jmax (1.0e-9, rms));
        };
        check ("A/B on: output is the reference at -6 dB (dBFS RMS)", run (200), -23.0 - 3.01 - 6.0, 0.3);
        processor->listenReference.store (false);
        check ("A/B off: output is the input again (dBFS RMS)", run (100), -9.03, 0.1);
        processor.reset();
        refFile.deleteFile();
    }

    // A/B on a mono bus: the reference is folded to mono (a left-only tone comes out 6 dB down)
    {
        const auto refFile = juce::File::createTempFile (".wav");
        writeWav (refFile, 6.0, [amp] (int64_t n, float& l, float& r) { l = (float) (amp * std::sin (twoPi * 997.0 * (double) n / fs)); r = 0.0f; });
        auto processor = std::make_unique<FrequenSeeProcessor>();
        processor->setPlayConfigDetails (1, 1, 48000.0, 480);
        processor->prepareToPlay (48000.0, 480);
        processor->referencePlayer.load (refFile);
        processor->referenceGainDb.store (0.0f);
        processor->listenReference.store (true);
        juce::AudioBuffer<float> buffer (1, 480);
        juce::MidiBuffer midi;
        double rms = 0.0;
        for (int b = 0; b < 200; ++b)
        {
            buffer.clear();
            processor->processBlock (buffer, midi);
            if (b >= 150)
                rms += buffer.getRMSLevel (0, 0, 480) / 50.0;
            juce::Thread::sleep (1);
        }
        check ("A/B on a mono bus: both sides folded in (dBFS RMS)", 20.0 * std::log10 (juce::jmax (1.0e-9, rms)), -23.0 - 3.01 - 6.02, 0.3);
        processor.reset();
        refFile.deleteFile();
    }

    // A/B follows the song position: tone for the first 3 s of the file, silence after
    {
        const auto refFile = juce::File::createTempFile (".wav");
        writeWav (refFile, 6.0, [amp] (int64_t n, float& l, float& r) { l = r = n < (int64_t) (3.0 * fs) ? (float) (amp * std::sin (twoPi * 997.0 * (double) n / fs)) : 0.0f; });
        auto player = std::make_unique<af::ReferencePlayer>();
        player->prepare (fs, 480);
        player->load (refFile);
        float l[480], r[480];
        float* out[2] = { l, r };
        auto levelAt = [&] (double startSeconds)
        {
            double rms = 0.0;
            for (int b = 0; b < 60; ++b)
            {
                std::fill (l, l + 480, 0.0f);
                std::fill (r, r + 480, 0.0f);
                player->render (out, 480, 1.0f, 1.0f, startSeconds + b * 0.01);
                if (b >= 40)
                {
                    double sum = 0.0;
                    for (float v : l) sum += (double) v * v;
                    rms += std::sqrt (sum / 480.0) / 20.0;
                }
                juce::Thread::sleep (2);
            }
            return 20.0 * std::log10 (juce::jmax (1.0e-9, rms));
        };
        check ("A/B follows the song: at 1 s the tone plays (dBFS RMS)", levelAt (1.0), -26.0, 0.3);
        check ("A/B follows the song: at 4 s it is silent (dBFS RMS)", juce::jmax (-100.0, levelAt (4.0)), -100.0, 1.0);
        check ("A/B follows the song: at 7 s it has looped to 1 s (dBFS RMS)", levelAt (7.0), -26.0, 0.3);
        player.reset();
        refFile.deleteFile();
    }

    // a 50 ms reference: loops without gaps in both modes, and survives a sample-rate change
    {
        const auto refFile = juce::File::createTempFile (".wav");
        writeWav (refFile, 0.05, [amp] (int64_t n, float& l, float& r) { l = r = (float) (amp * std::sin (twoPi * 1000.0 * (double) n / fs)); });
        auto player = std::make_unique<af::ReferencePlayer>();
        player->prepare (fs, 480);
        check ("short reference: opens", player->load (refFile) ? 1.0 : 0.0, 1.0, 0.0);
        float l[480], r[480];
        float* out[2] = { l, r };
        auto level = [&] (double hostStart)
        {
            double rms = 0.0;
            for (int b = 0; b < 80; ++b)
            {
                std::fill (l, l + 480, 0.0f);
                std::fill (r, r + 480, 0.0f);
                player->render (out, 480, 1.0f, 1.0f, hostStart < 0.0 ? -1.0 : hostStart + b * 0.01);
                if (b >= 60)
                {
                    double sum = 0.0;
                    for (float v : l) sum += (double) v * v;
                    rms += std::sqrt (sum / 480.0) / 20.0;
                }
                juce::Thread::sleep (2);
            }
            return 20.0 * std::log10 (juce::jmax (1.0e-9, rms));
        };
        check ("short reference: plays freely, looping (dBFS RMS)", level (-1.0), -26.0, 0.5);
        check ("short reference: follows the song at 12.3 s (dBFS RMS)", level (12.3), -26.0, 0.5);
        player->prepare (96000.0, 1024);
        double rms = 0.0;
        float l2[1024], r2[1024];
        float* out2[2] = { l2, r2 };
        for (int b = 0; b < 80; ++b)
        {
            std::fill (l2, l2 + 1024, 0.0f);
            std::fill (r2, r2 + 1024, 0.0f);
            player->render (out2, 1024, 1.0f, 1.0f, -1.0);
            if (b >= 60)
            {
                double sum = 0.0;
                for (float v : l2) sum += (double) v * v;
                rms += std::sqrt (sum / 1024.0) / 20.0;
            }
            juce::Thread::sleep (2);
        }
        check ("short reference: after a change to 96 kHz (dBFS RMS)", 20.0 * std::log10 (juce::jmax (1.0e-9, rms)), -26.0, 0.5);
        player.reset();
        refFile.deleteFile();
    }
}

/** A busy, deliberately "mix-like" test signal for the snapshot. */
struct TestMix
{
    double bright = 1.0;   // scales hats and air
    juce::Random rng { 42 };
    double pinkL[3] = {}, pinkR[3] = {};
    int64_t n = 0;

    static double pink (juce::Random& r, double* s)
    {
        const double w = r.nextDouble() * 2.0 - 1.0;
        s[0] = 0.99765 * s[0] + w * 0.0990460;
        s[1] = 0.96300 * s[1] + w * 0.2965164;
        s[2] = 0.57000 * s[2] + w * 1.0526913;
        return (s[0] + s[1] + s[2] + w * 0.1848) * 0.25;
    }

    void next (float& l, float& r)
    {
        const double t = (double) n++ / fs;
        const double beat = std::fmod (t * 2.0, 1.0);
        const double kick = std::exp (-beat * 9.0) * std::sin (twoPi * (48.0 + 60.0 * std::exp (-beat * 30.0)) * t);
        const double bass = 0.5 * std::sin (twoPi * 55.0 * t) + 0.2 * std::sin (twoPi * 110.0 * t);

        double chordL = 0.0, chordR = 0.0;
        const double notes[] = { 220.0, 277.18, 329.63, 440.0, 554.37 };
        for (int i = 0; i < 5; ++i)
            for (int h = 1; h <= 6; ++h)
            {
                const double v = std::sin (twoPi * notes[i] * h * t + i) / (h * 1.5);
                const double pan = 0.5 + 0.38 * std::sin (i * 1.7 + 0.4);
                chordL += v * (1.0 - pan);
                chordR += v * pan;
            }

        const double lead = std::sin (twoPi * 1320.0 * t + 3.0 * std::sin (twoPi * 5.0 * t));   // panned right
        const double wide = std::sin (twoPi * 3100.0 * t) + 0.7 * std::sin (twoPi * 3600.0 * t); // out of phase
        const double airL = pink (rng, pinkL), airR = pink (rng, pinkR);
        const double hat = (std::fmod (t * 4.0, 1.0) < 0.06 ? 1.0 : 0.15) * bright;

        const double a = 0.42 * kick + 0.30 * bass + 0.10 * chordL + 0.03 * lead + 0.05 * wide + 0.22 * hat * airL + 0.05 * (airL + airR);
        const double b = 0.42 * kick + 0.30 * bass + 0.10 * chordR + 0.12 * lead - 0.05 * wide + 0.22 * hat * airR + 0.05 * (airL + airR);
        l = (float) std::tanh (a * 0.8);
        r = (float) std::tanh (b * 0.8);
    }
};

static void runTruePeakSkipCheck()
{
    {   // true peak: skipping groups that cannot beat the running peaks changes nothing
        for (double rate : { 44100.0, 48000.0, 96000.0 })
        {
            auto fastMeter = std::make_unique<af::LoudnessMeter>(), fullMeter = std::make_unique<af::LoudnessMeter>();
            fastMeter->prepare (rate, 2);
            fullMeter->prepare (rate, 2);
            fullMeter->skipQuietGroups = false;
            TestMix mix;
            juce::Random rng (7);
            std::vector<float> l (1000), r (1000);
            int mismatches = 0;
            for (int b = 0; b < (int) (rate * 20.0 / 700.0); ++b)
            {
                const int n = 1 + rng.nextInt (999);   // odd block sizes too
                for (int i = 0; i < n; ++i)
                {
                    mix.next (l[(size_t) i], r[(size_t) i]);
                    if (b % 37 == 0 && i < 64)   // bursts with inter-sample peaks near Nyquist
                    {
                        const float v = 0.98f * (float) std::sin (3.14159265 * 0.5 * (i + 0.5));
                        l[(size_t) i] = v;
                        r[(size_t) i] = -v;
                    }
                }
                const float* in[2] = { l.data(), r.data() };
                fastMeter->process (in, 2, n);
                fullMeter->process (in, 2, n);
                for (int ch = 0; ch < 2; ++ch)
                    mismatches += fastMeter->peakDb[ch].load() != fullMeter->peakDb[ch].load() ? 1 : 0;
            }
            const auto hops = fullMeter->historyCount.load();
            for (uint32_t h = 0; h < hops; ++h)
                mismatches += fastMeter->historyP[h % af::LoudnessMeter::historySize].load() != fullMeter->historyP[h % af::LoudnessMeter::historySize].load() ? 1 : 0;
            mismatches += fastMeter->truePeakMax.load() != fullMeter->truePeakMax.load() ? 1 : 0;
            mismatches += fastMeter->overs.load() != fullMeter->overs.load() ? 1 : 0;
            check (("true peak with skipping is identical at " + juce::String ((int) rate) + " Hz (mismatches)").toRawUTF8(), mismatches, 0.0, 0.0);
        }
        auto meterForGain = std::make_unique<af::LoudnessMeter>();
        meterForGain->prepare (48000.0, 2);
        std::printf ("true-peak interpolator gain %.4f\n", meterForGain->getTruePeakGain());
    }
}

bool renderSnapshot (const juce::StringArray& args)
{
    FrequenSeeProcessor processor;
    if (args.size() > 1) processor.setSetting (af::sTheme, args[1].getIntValue());
    if (args.size() > 2) processor.setSetting (af::sStyle, args[2].getIntValue());
    if (args.size() > 3) processor.setSetting (af::sChannels, args[3].getIntValue());
    if (args.size() > 7) processor.setSetting (af::sFieldStyle, args[7].getIntValue());

    processor.setPlayConfigDetails (2, 2, fs, 480);
    processor.prepareToPlay (fs, 480);

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    auto* view = dynamic_cast<FrequenSeeEditor*> (editor.get());
    if (args.size() > 4 && args[4].getIntValue() != 0)
        view->setSettingsVisible (true);
    if (args.size() > 6)
        view->setSize (args[5].getIntValue(), args[6].getIntValue());

    TestMix mix;
    juce::AudioBuffer<float> buffer (2, 480);
    juce::MidiBuffer midi;
    constexpr int blocks = 100 * 24;   // 24 s
    juce::int64 audioTicks = 0, frameTicks = 0;

    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < 480; ++i)
            mix.next (buffer.getWritePointer (0)[i], buffer.getWritePointer (1)[i]);
        const auto t0 = juce::Time::getHighResolutionTicks();
        processor.processBlock (buffer, midi);
        const auto t1 = juce::Time::getHighResolutionTicks();
        view->advanceFrame (0.01f);
        audioTicks += t1 - t0;
        frameTicks += juce::Time::getHighResolutionTicks() - t1;
    }

    const double audioUs = juce::Time::highResolutionTicksToSeconds (audioTicks) * 1.0e6 / blocks;
    const double frameUs = juce::Time::highResolutionTicksToSeconds (frameTicks) * 1.0e6 / blocks;
    std::printf ("audio thread: %.1f us per 10 ms block (%.3f%% of one core)\n", audioUs, audioUs / 100.0);
    std::printf ("ui analysis:  %.1f us per frame (FFT + ballistics, excluding painting)\n", frameUs);

    if (args.size() > 8)
    {
        // Rearrange through the same code path as a real drag: ask the overlay
        // where a panel would land at a given point, then apply it.
        auto& overlay = view->getLayoutOverlay();
        auto move = [&] (int panel, int x, int y)
        {
            const auto drop = overlay.dropAt ({ x, y }, panel);
            std::printf ("drop panel %d at (%d, %d): %s\n", panel, x, y, drop.valid ? "ok" : "no target");
            overlay.apply (drop, panel);
            view->resized();
        };

        const int scenario = args[8].getIntValue();
        const int w = view->getWidth(), h = view->getHeight();
        if (scenario == 1)
        {
            move (af::pField, 30, h / 3);            // field to the far left
            move (af::pStats, w / 2, 46);            // readouts along the top
            processor.setSetting (af::sShowLevels, 0);
        }
        else if (scenario == 2)
        {
            move (af::pStats, w - 60, h / 2);        // readouts as a sidebar right of the field
            move (af::pWaveform, w / 4, h - 12);     // waveform full width along the bottom
            processor.setSetting (af::sShowHistory, 0);
        }
        else if (scenario == 3)
        {
            // New panels on, then pop two of them out into their own windows.
            processor.setSetting (af::sShowScope, 1);
            processor.setSetting (af::sShowSpectrogram, 1);
            processor.setSetting (af::sShowVu, 1);
            view->getWorkspace().applySettings();
            view->getWorkspace().popOut (af::pVu);
            view->getWorkspace().popOut (af::pScope);
        }
        else if (scenario == 5)
        {
            // capture a reference, then make the mix darker so the two differ
            view->getWorkspace().captureReference();
            mix.bright = 0.35;
            for (int i = 0; i < 300; ++i)
            {
                for (int k = 0; k < 480; ++k)
                    mix.next (buffer.getWritePointer (0)[k], buffer.getWritePointer (1)[k]);
                processor.processBlock (buffer, midi);
                view->advanceFrame (0.01f);
            }
            std::printf ("reference captured: %s\n", view->getWorkspace().hasReference() ? "yes" : "no");
        }
        else if (scenario == 6)
        {
            // Tooltips: the readouts and the layout handles return the right text.
            view->advanceFrame (0.01f);
            auto& ws = view->getWorkspace();
            auto* stats = dynamic_cast<af::StatsView*> (&ws.panel (af::pStats));
            const auto area = stats->getLocalBounds();
            juce::String readoutTip;
            for (int i = 0; i < 9; ++i)
            {
                const juce::Point<int> p (area.getX() + area.getWidth() * (2 * i + 1) / 18, area.getCentreY());
                const auto tip = stats->tooltipAt (p);
                std::printf ("tooltip readout %d: %s\n", i, tip.upToFirstOccurrenceOf (":", false, false).toRawUTF8());
                if (i == 5)
                    readoutTip = tip;
            }

            auto& overlay = view->getLayoutOverlay();
            const auto spectrumBounds = ws.panel (af::pSpectrum).getBounds();
            std::printf ("tooltip spectrum handle: %s\n",
                         overlay.tooltipAt ({ spectrumBounds.getX() + 60, spectrumBounds.getY() + 14 }).upToFirstOccurrenceOf (":", false, false).toRawUTF8());
            std::printf ("tooltip pop-out button: %s\n",
                         overlay.tooltipAt ({ spectrumBounds.getRight() - 18, spectrumBounds.getY() + 14 }).upToFirstOccurrenceOf (" ", false, false).toRawUTF8());

            // render one tooltip with the plugin's styling
            juce::TooltipWindow tip (nullptr, 0);
            tip.setLookAndFeel (&ws.lookAndFeel);
            tip.displayTip ({ 300, 300 }, readoutTip);
            const auto image = tip.createComponentSnapshot (tip.getLocalBounds(), true, 2.0f);
            juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile ("tooltip.png");
            out.deleteFile();
            juce::FileOutputStream stream (out);
            juce::PNGImageFormat().writeImageToStream (image, stream);
            std::printf ("tooltip size: %d x %d\n", tip.getWidth(), tip.getHeight());
            tip.setLookAndFeel (nullptr);
        }
        else if (scenario == 7)
        {
            // Load a darker version of the mix from a file as the reference.
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile ("Reference Mix.wav");
            TestMix ref;
            ref.bright = 0.25;
            writeWav (file, 15.0, [&ref] (int64_t, float& l, float& r) { ref.next (l, r); l *= 1.4f; r *= 1.4f; });
            const auto result = af::analyseReferenceFile (file);
            std::printf ("reference file: %s, %.1f LUFS\n", result.ok ? "ok" : result.error.toRawUTF8(), result.lufs);
            view->getWorkspace().applyReference (result.db, file.getFileName(), result.lufs);
            file.deleteFile();
        }
        else if (scenario == 8)
        {
            view->fileDragEnter ({ "/tmp/song.wav" }, 100, 100);
        }
        else if (scenario >= 10 && scenario < 10 + (int) af::builtInLayouts().size())
        {
            view->getWorkspace().applyLayout (af::builtInLayouts()[(size_t) (scenario - 10)]);
            std::printf ("layout: %s\n", af::builtInLayouts()[(size_t) (scenario - 10)].name.toRawUTF8());
        }
        else if (scenario == 9)
        {
            // New panels, whole-song history, and LISTEN at Spotify's level.
            for (auto setting : { af::sShowStreaming, af::sShowGonio, af::sShowPhase })
                processor.setSetting (setting, 1);
            processor.setSetting (af::sShowSpectrogram, 0);
            processor.setSetting (af::sShowWaveform, 0);
            processor.setSetting (af::sHistorySpan, 3);
            auto& ws = view->getWorkspace();
            ws.applySettings();

            // 30 s more, with a loud stretch in the middle that goes over -1 dBTP
            for (int b = 0; b < 3000; ++b)
            {
                const float boost = (b > 1200 && b < 1800) ? 2.2f : 1.0f;
                for (int k = 0; k < 480; ++k)
                {
                    mix.next (buffer.getWritePointer (0)[k], buffer.getWritePointer (1)[k]);
                    buffer.getWritePointer (0)[k] *= boost;
                    buffer.getWritePointer (1)[k] *= boost;
                }
                processor.processBlock (buffer, midi);
                view->advanceFrame (0.01f);
            }

            auto* streaming = dynamic_cast<af::StreamingView*> (&ws.panel (af::pStreaming));
            streaming->toggleListen (0);   // Spotify
            const float expected = af::streamingServices()[0].gainFor (processor.meter.integrated.load(), processor.meter.truePeakMax.load());
            for (int b = 0; b < 20; ++b)   // let the gain ramp settle
            {
                for (int k = 0; k < 480; ++k)
                    mix.next (buffer.getWritePointer (0)[k], buffer.getWritePointer (1)[k]);
                juce::AudioBuffer<float> dry (buffer);
                processor.processBlock (buffer, midi);
                if (b == 19)
                {
                    const double ratio = 20.0 * std::log10 (buffer.getRMSLevel (0, 0, 480) / dry.getRMSLevel (0, 0, 480));
                    std::printf ("listen at Spotify: output changed by %.2f dB (expected %.2f)\n", ratio, expected);
                }
                view->advanceFrame (0.01f);
            }
            std::printf ("integrated %.1f LUFS, true peak %.1f dBTP, overs %u\n", processor.meter.integrated.load(),
                         processor.meter.truePeakMax.load(), processor.meter.overs.load());
        }
        else if (scenario == 16)
        {
            // Checks, dynamics and tonal balance with a reference of the same mix but brighter
            for (auto setting : { af::sShowChecks, af::sShowDynamics, af::sShowTonal })
                processor.setSetting (setting, 1);
            for (auto setting : { af::sShowSpectrogram, af::sShowWaveform, af::sShowField })
                processor.setSetting (setting, 0);
            processor.setSetting (af::sMeterScale, 2);   // K-14
            auto& ws = view->getWorkspace();
            ws.applySettings();
            for (int b = 0; b < 1000; ++b)
            {
                for (int k = 0; k < 480; ++k)
                    mix.next (buffer.getWritePointer (0)[k], buffer.getWritePointer (1)[k]);
                processor.processBlock (buffer, midi);
                view->advanceFrame (0.01f);
            }
            if (std::getenv ("FS_LOUDNESS_DIST") != nullptr)
            {
                ws.getDynamicsView().setShowLoudness (true);
                ws.getDynamicsView().refresh();
            }
            const auto& a = ws.ui.assessment;
            for (const auto& r : a.results)
                std::printf ("check %-20s %-14s %d  %s\n", r.name.toRawUTF8(), r.value.toRawUTF8(), (int) r.status, r.advice.toRawUTF8());
            std::printf ("%s\n", ws.fullReport().toRawUTF8());
            std::printf ("tonal vs %s:", a.targetName.toRawUTF8());
            for (float v : a.levels)
                std::printf (" %+.1f", v);
            std::printf ("\n");
        }
        else if (scenario == 17)
        {
            // Reference compare against a file of the same mix, brighter and narrower
            const auto refFile = juce::File::createTempFile (".wav");
            TestMix other;
            other.bright = 2.5;
            writeWav (refFile, 20.0, [&other] (int64_t, float& l, float& r)
            {
                other.next (l, r);
                const float m = 0.5f * (l + r), sd = 0.5f * (l - r) * 0.4f;
                l = m + sd; r = m - sd;
            });
            const auto analysis = af::analyseReferenceFile (refFile);
            std::printf ("reference analysed: %s, %.1f LUFS\n", analysis.ok ? "ok" : analysis.error.toRawUTF8(), analysis.lufs);
            auto& ws = view->getWorkspace();
            ws.applyReference (analysis.db, "brighter mix.wav", analysis.lufs, refFile.getFullPathName(), &analysis.profile);
            for (auto setting : { af::sShowCompare, af::sShowTonal, af::sShowChecks })
                processor.setSetting (setting, 1);
            for (auto setting : { af::sShowSpectrogram, af::sShowWaveform, af::sShowField })
                processor.setSetting (setting, 0);
            ws.applySettings();
            for (int b = 0; b < 600; ++b)
            {
                for (int k = 0; k < 480; ++k)
                    mix.next (buffer.getWritePointer (0)[k], buffer.getWritePointer (1)[k]);
                processor.processBlock (buffer, midi);
                view->advanceFrame (0.01f);
            }
            auto* compare = dynamic_cast<af::CompareView*> (&ws.panel (af::pCompare));
            for (int row = 0; row < 3; ++row)
            {
                std::printf ("compare row %d:", row);
                for (int b = 0; b < 6; ++b)
                {
                    float mine = 0, theirs = 0;
                    if (compare->difference (row, b, mine, theirs))
                        std::printf (" %+.1f", mine - theirs);
                    else
                        std::printf (" --");
                }
                std::printf ("\n");
            }
            std::printf ("A/B available: %s\n", ws.canListenToReference() ? "yes" : "no");
            ws.toggleReferenceListen();
            ws.setMonitor (af::Monitor::mono, 1);   // mono, bass solo
            view->resized();
            refFile.deleteFile();
        }
        else if (scenario == 4)
        {
            processor.setSetting (af::sShowScope, 1);
            processor.setSetting (af::sShowSpectrogram, 1);
            processor.setSetting (af::sShowVu, 1);
            view->getWorkspace().applySettings();
        }
        view->resized();
        for (int i = 0; i < 30; ++i)
        {
            for (int k = 0; k < 480; ++k)
                mix.next (buffer.getWritePointer (0)[k], buffer.getWritePointer (1)[k]);
            processor.processBlock (buffer, midi);
            view->advanceFrame (0.01f);
        }
    }

    if (juce::SystemStats::getEnvironmentVariable ("AF_PAINT_TIMES", {}).isNotEmpty())
    {
        // Average cost of one repaint of each visible panel at its current size,
        // with the signal still moving between frames as it would live.
        auto& ws = view->getWorkspace();
        for (int i = 0; i < af::numPanels; ++i)
        {
            auto& panel = ws.panel (i);
            if (! panel.isVisible() || panel.getWidth() <= 0)
                continue;
            for (float scale : { 1.0f, 2.0f })
            {
                constexpr int frames = 40;
                double total = 0.0;
                for (int f = 0; f < frames; ++f)
                {
                    for (int k = 0; k < 480; ++k)
                        mix.next (buffer.getWritePointer (0)[k], buffer.getWritePointer (1)[k]);
                    processor.processBlock (buffer, midi);
                    view->advanceFrame (0.016f);
                    const auto t0 = juce::Time::getHighResolutionTicks();
                    auto img = panel.createComponentSnapshot (panel.getLocalBounds(), true, scale);
                    total += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
                }
                std::printf ("paint %-18s %4d x %-4d @%.0fx  %6.2f ms\n", af::Workspace::panelName (i),
                             panel.getWidth(), panel.getHeight(), scale, total * 1000.0 / frames);
            }
        }
    }

    const auto paintStart = juce::Time::getMillisecondCounterHiRes();
    const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
    std::printf ("full software repaint at 2x: %.1f ms\n", juce::Time::getMillisecondCounterHiRes() - paintStart);

    auto save = [] (const juce::Image& img, const juce::File& file)
    {
        file.deleteFile();
        juce::FileOutputStream stream (file);
        return stream.openedOk() && juce::PNGImageFormat().writeImageToStream (img, stream);
    };

    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile (args[0]);
    bool ok = save (image, out);

    // Popped-out panels are no longer part of the editor: snapshot each one too.
    auto& workspace = view->getWorkspace();
    for (int i = 0; i < af::numPanels; ++i)
        if (workspace.isPopped (i))
        {
            auto& panel = workspace.panel (i);
            std::printf ("popped out: %s (%d x %d)\n", af::Workspace::panelName (i), panel.getWidth(), panel.getHeight());
            ok = save (panel.createComponentSnapshot (panel.getLocalBounds(), true, 2.0f),
                       out.getSiblingFile (out.getFileNameWithoutExtension() + "-pop" + juce::String (i) + ".png")) && ok;
        }

    // Close the plugin window while pop-outs are open: they must survive it,
    // and go away cleanly with the processor.
    const bool hadPopouts = workspace.isInUse() && processor.workspace != nullptr;
    editor.reset();
    if (hadPopouts)
        std::printf ("after closing the editor: workspace %s\n", processor.workspace != nullptr ? "kept (pop-outs open)" : "released");

    return ok;
}
}

/** Performance measurement: `FrequenSeeTests bench`. Audio-thread cost with the
    editor closed and open, UI analysis per frame at 60 fps, and painting the
    whole window, for the default layout and for every panel at once. */
/** The real thing: the editor in a window with the message loop running, audio
    fed at real-time pace from another thread, and the process's CPU time. */
static void runLiveBenchmark (const juce::String& layoutName, int seconds)
{
    const double rate = 48000.0;
    constexpr int block = 512;
    FrequenSeeProcessor processor;
    processor.setPlayConfigDetails (2, 2, rate, block);
    processor.prepareToPlay (rate, block);
    processor.setSetting (af::sFps, std::getenv ("FS_FPS30") != nullptr ? 0 : 1);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    auto* view = dynamic_cast<FrequenSeeEditor*> (editor.get());
    view->setSize (1600, 1000);
    for (const auto& preset : af::builtInLayouts())
        if (preset.name == layoutName)
            view->getWorkspace().applyLayout (preset);
    view->addToDesktop (juce::ComponentPeer::windowHasTitleBar);
    view->setVisible (true);

    std::atomic<bool> stop { false };
    std::atomic<juce::int64> audioTicks { 0 };
    // the test signal is generated up front, so only the plugin's own work is measured
    juce::AudioBuffer<float> song (2, (int) rate * 8);
    {
        TestMix mix;
        for (int i = 0; i < song.getNumSamples(); ++i)
            mix.next (song.getWritePointer (0)[i], song.getWritePointer (1)[i]);
    }
    std::thread audio ([&]
    {
        juce::AudioBuffer<float> buffer (2, block);
        juce::MidiBuffer midi;
        int pos = 0;
        auto next = std::chrono::steady_clock::now();
        while (! stop.load())
        {
            if (pos + block > song.getNumSamples())
                pos = 0;
            for (int ch = 0; ch < 2; ++ch)
                buffer.copyFrom (ch, 0, song, ch, pos, block);
            pos += block;
            const auto t0 = juce::Time::getHighResolutionTicks();
            processor.processBlock (buffer, midi);
            audioTicks += juce::Time::getHighResolutionTicks() - t0;
            next += std::chrono::microseconds ((int) (block / rate * 1.0e6));
            std::this_thread::sleep_until (next);
        }
    });

    auto cpuSeconds = []
    {
        // process CPU time, all threads
       #if JUCE_WINDOWS
        FILETIME created, exited, kernel, user;
        GetProcessTimes (GetCurrentProcess(), &created, &exited, &kernel, &user);
        auto seconds = [] (FILETIME t) { return (double) ((uint64_t (t.dwHighDateTime) << 32) | t.dwLowDateTime) * 1.0e-7; };
        return seconds (kernel) + seconds (user);
       #else
        rusage u {};
        getrusage (RUSAGE_SELF, &u);
        return (double) u.ru_utime.tv_sec + u.ru_utime.tv_usec * 1.0e-6 + (double) u.ru_stime.tv_sec + u.ru_stime.tv_usec * 1.0e-6;
       #endif
    };
    juce::MessageManager::getInstance()->runDispatchLoopUntil (2000);   // warm up
    const double cpu0 = cpuSeconds();
    const auto audio0 = audioTicks.load();
    const double wall0 = juce::Time::getMillisecondCounterHiRes();
    juce::MessageManager::getInstance()->runDispatchLoopUntil (seconds * 1000);
    const double wall = (juce::Time::getMillisecondCounterHiRes() - wall0) * 0.001;
    const double cpu = cpuSeconds() - cpu0;
    const double audioCpu = juce::Time::highResolutionTicksToSeconds (audioTicks.load() - audio0);
    stop.store (true);
    audio.join();
    std::printf ("BENCH live %-12s whole process %5.1f%% of one core (audio thread %.2f%%, the rest is UI and painting)\n",
                 layoutName.toRawUTF8(), cpu / wall * 100.0, audioCpu / wall * 100.0);
    view->removeFromDesktop();
}

/** Deterministic paint cost for profiling under callgrind:
    `paintbench <layout> <seconds>` feeds audio and paints the whole window at 30 fps. */
static void runPaintBench (const juce::String& layoutName, double seconds)
{
    const double rate = 48000.0;
    constexpr int block = 512;
    FrequenSeeProcessor processor;
    processor.setPlayConfigDetails (2, 2, rate, block);
    processor.prepareToPlay (rate, block);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    auto* view = dynamic_cast<FrequenSeeEditor*> (editor.get());
    view->setSize (1600, 1000);
    for (const auto& preset : af::builtInLayouts())
        if (preset.name == layoutName)
            view->getWorkspace().applyLayout (preset);
    view->resized();

    TestMix mix;
    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;
    juce::Image canvas (juce::Image::ARGB, 1600, 1000, true);
    double t = 0.0, nextFrame = 0.0;
    int frames = 0;
    while (t < seconds)
    {
        for (int i = 0; i < block; ++i)
            mix.next (buffer.getWritePointer (0)[i], buffer.getWritePointer (1)[i]);
        processor.processBlock (buffer, midi);
        t += block / rate;
        while (nextFrame <= t)
        {
            nextFrame += 1.0 / 30.0;
            view->advanceFrame (1.0f / 30.0f);
            if (t > 1.0)
            {
                juce::Graphics g (canvas);
                view->paintEntireComponent (g, true);
                ++frames;
            }
        }
    }
    std::printf ("PAINTBENCH %s %d frames\n", layoutName.toRawUTF8(), frames);
}

static void runBenchmarks()
{
    auto usPer = [] (juce::int64 ticks, int n) { return juce::Time::highResolutionTicksToSeconds (ticks) * 1.0e6 / n; };
    constexpr int block = 512;
    const double rate = 48000.0;

    {   // audio only, no editor
        FrequenSeeProcessor processor;
        processor.setPlayConfigDetails (2, 2, rate, block);
        processor.prepareToPlay (rate, block);
        TestMix mix;
        juce::AudioBuffer<float> buffer (2, block);
        juce::MidiBuffer midi;
        juce::int64 ticks = 0;
        const int blocks = (int) (30.0 * rate / block);
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < block; ++i)
                mix.next (buffer.getWritePointer (0)[i], buffer.getWritePointer (1)[i]);
            const auto t0 = juce::Time::getHighResolutionTicks();
            processor.processBlock (buffer, midi);
            ticks += juce::Time::getHighResolutionTicks() - t0;
        }
        const double us = usPer (ticks, blocks);
        std::printf ("BENCH audio, editor closed:  %6.1f us per %d-sample block  (%.2f%% of real time)\n", us, block, us / (block / rate * 1.0e6) * 100.0);
    }

    for (int layout = 0; layout < 2; ++layout)
    {
        FrequenSeeProcessor processor;
        processor.setPlayConfigDetails (2, 2, rate, block);
        processor.prepareToPlay (rate, block);
        processor.setSetting (af::sFps, 1);   // 60 fps
        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        auto* view = dynamic_cast<FrequenSeeEditor*> (editor.get());
        view->setSize (1600, 1000);
        if (layout == 1)
            for (const auto& preset : af::builtInLayouts())
                if (preset.name == "Everything")
                    view->getWorkspace().applyLayout (preset);
        view->resized();

        TestMix mix;
        juce::AudioBuffer<float> buffer (2, block);
        juce::MidiBuffer midi;
        juce::Image canvas (juce::Image::ARGB, 1600, 1000, true);
        juce::int64 audioTicks = 0, frameTicks = 0, paintTicks = 0, editorTicks = 0;
        const bool perPanel = layout == 1 && std::getenv ("FS_BENCH_PANELS") != nullptr;
        struct Slot { juce::Image image; juce::int64 ticks = 0; };
        std::map<juce::Component*, Slot> panelTimes;
        int blocks = 0, frames = 0;
        double audioTime = 0.0, nextFrame = 0.0;
        while (audioTime < 20.0)
        {
            for (int i = 0; i < block; ++i)
                mix.next (buffer.getWritePointer (0)[i], buffer.getWritePointer (1)[i]);
            const auto t0 = juce::Time::getHighResolutionTicks();
            processor.processBlock (buffer, midi);
            audioTicks += juce::Time::getHighResolutionTicks() - t0;
            ++blocks;
            audioTime += block / rate;
            while (nextFrame <= audioTime)
            {
                nextFrame += 1.0 / 60.0;
                const auto t1 = juce::Time::getHighResolutionTicks();
                view->advanceFrame (1.0f / 60.0f);
                const auto t2 = juce::Time::getHighResolutionTicks();
                frameTicks += t2 - t1;
                if (audioTime > 2.0)   // paint once the displays have filled
                {
                    if (perPanel)
                    {
                        // each visible panel on its own, with fresh data every frame
                        int k = 0;
                        for (auto* child : view->getChildren())
                        {
                            if (! child->isVisible() || child->getWidth() < 2 || child->getHeight() < 2)
                                continue;
                            auto& slot = panelTimes[child];
                            if (slot.image.isNull())
                                slot.image = juce::Image (juce::Image::ARGB, child->getWidth(), child->getHeight(), true);
                            const auto a = juce::Time::getHighResolutionTicks();
                            {
                                juce::Graphics g (slot.image);
                                child->paintEntireComponent (g, true);
                            }
                            slot.ticks += juce::Time::getHighResolutionTicks() - a;
                            ++k;
                        }
                        const auto a = juce::Time::getHighResolutionTicks();
                        {
                            juce::Graphics g (canvas);
                            view->paint (g);
                        }
                        editorTicks += juce::Time::getHighResolutionTicks() - a;
                    }
                    else
                    {
                        juce::Graphics g (canvas);
                        view->paintEntireComponent (g, true);
                    }
                    paintTicks += juce::Time::getHighResolutionTicks() - t2;
                    ++frames;
                }
            }
        }
        for (auto& [c, slot] : panelTimes)
            std::printf ("BENCH   %-32s %4dx%-4d %6.2f ms per frame\n", typeid (*c).name(), c->getWidth(), c->getHeight(), usPer (slot.ticks, frames) / 1000.0);
        if (perPanel)
            std::printf ("BENCH   editor background                         %6.2f ms per frame\n", usPer (editorTicks, frames) / 1000.0);
        const char* name = layout == 0 ? "default layout" : "every panel   ";
        const double us = usPer (audioTicks, blocks);
        std::printf ("BENCH audio, editor open:    %6.1f us per block  (%.2f%% of real time)\n", us, us / (block / rate * 1.0e6) * 100.0);
        std::printf ("BENCH %s  ui analysis %6.0f us per frame, painting %6.2f ms per frame (1600x1000)\n",
                     name, usPer (frameTicks, (int) (20.0 * 60.0)), usPer (paintTicks, frames) / 1000.0);
    }
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc > 2 && juce::String (argv[1]) == "audiobench")
    {
        // audio thread only, for instruction counts under callgrind
        FrequenSeeProcessor processor;
        processor.setPlayConfigDetails (2, 2, 48000.0, 512);
        processor.prepareToPlay (48000.0, 512);
        juce::AudioBuffer<float> song (2, 48000 * 4);
        TestMix mix;
        for (int i = 0; i < song.getNumSamples(); ++i)
            mix.next (song.getWritePointer (0)[i], song.getWritePointer (1)[i]);
        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer midi;
        const int blocks = (int) (juce::String (argv[2]).getDoubleValue() * 48000.0 / 512.0);
        for (int b = 0, pos = 0; b < blocks; ++b, pos += 512)
        {
            if (pos + 512 > song.getNumSamples())
                pos = 0;
            for (int ch = 0; ch < 2; ++ch)
                buffer.copyFrom (ch, 0, song, ch, pos, 512);
            processor.processBlock (buffer, midi);
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[1]) == "paintbench")
    {
        runPaintBench (argv[2], juce::String (argv[3]).getDoubleValue());
        return 0;
    }
    if (argc > 1 && juce::String (argv[1]) == "live")
    {
        for (auto name : { "Minimal", "Default", "Everything" })
            runLiveBenchmark (name, argc > 2 ? juce::String (argv[2]).getIntValue() : 10);
        return 0;
    }
    if (argc > 1 && juce::String (argv[1]) == "bench")
    {
        runBenchmarks();
        return 0;
    }
    runMeterChecks();
    runAuditChecks();
    runLowEndChecks();
    runReferenceFileChecks();
    runLayoutPresetChecks();
    runStreamingChecks();
    runDetailChecks();
    runTruePeakSkipCheck();

    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (argv[i]);

    if (! args.isEmpty() && ! renderSnapshot (args))
    {
        std::printf ("FAIL  could not write snapshot\n");
        ++failures;
    }

    std::printf (failures == 0 ? "all checks passed\n" : "%d check(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
