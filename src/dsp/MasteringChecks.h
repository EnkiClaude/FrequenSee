#pragma once

#include <juce_core/juce_core.h>
#include <vector>

namespace af
{

/** Pass / check / fail judgements of a measurement, like a mastering
    engineer's checklist. The thresholds depend on what the track is for. */
namespace checks
{

enum Profile { mixing = 0, streaming, loud, broadcast, numProfiles };
enum Status  { notYet = 0, pass, warn, fail };

/** Everything the checks look at. Levels use the meter's floors for "nothing measured". */
struct Input
{
    float seconds = 0.0f;          // programme measured since the reset
    float integrated = -120.0f;    // LUFS
    float target = -14.0f;         // LUFS, the chosen loudness target
    float truePeak = -120.0f;      // dBTP, maximum
    float samplePeak = -120.0f;    // dBFS, maximum
    float range = 0.0f;            // LU
    uint32_t clips = 0;
    uint32_t overs = 0;            // true peak over -1 dBTP
    float correlation = 1.0f;      // over the whole measurement
    float correlationMin = 1.0f;   // lowest smoothed reading
    float balance = 0.0f;          // -1 left .. +1 right, energy
    float dcOffset = 0.0f;         // linear
    bool  stereo = true;
    int   lowEnd = -1;             // -1 not judged, 0 mono, 1 wide, 2 out of phase
    float lowHz = 120.0f;
    float tonalDeviation = -1.0f;  // dB the worst band lies outside the tonal target's range; < 0 = no target
    juce::String tonalBand;        // the band it is in
    juce::String tonalTarget;      // what the target is (a reference file, a genre curve)
    bool  tonalIsReference = false; // generic curves are rough guides: they never fail a track
};

struct Result
{
    juce::String name, value, advice;
    Status status = notYet;
};

inline const char* profileName (int p)
{
    static const char* names[] = { "Mix", "Streaming master", "Loud master", "Broadcast" };
    return names[juce::jlimit (0, numProfiles - 1, p)];
}

inline juce::String signedDb (float v, int decimals = 1)
{
    return (v >= 0.0f ? "+" : "") + juce::String (v, decimals);
}

/** The highest true peak each profile passes: headroom for a mix, -1 dBTP for
    streaming and broadcast, a little closer to full scale for a loud master. */
inline float truePeakCeiling (int profile)
{
    return profile == mixing ? -3.0f : (profile == loud ? -0.3f : -1.0f);
}

inline std::vector<Result> evaluate (const Input& in, int profile)
{
    std::vector<Result> out;
    const bool measured = in.seconds >= 3.0f && in.integrated > -70.0f;
    const bool settled = in.seconds >= 10.0f;
    auto add = [&] (const char* name, juce::String value, Status status, juce::String advice)
    {
        out.push_back ({ name, measured ? std::move (value) : juce::String ("--"), std::move (advice), measured ? status : notYet });
    };

    // --- Loudness ------------------------------------------------------------
    {
        const float i = in.integrated;
        if (profile == mixing)
        {
            const Status st = i <= -16.0f ? pass : (i <= -12.0f ? warn : fail);
            add ("Loudness", juce::String (i, 1) + " LUFS", st,
                 st == pass ? "leaves room for mastering"
                            : (st == warn ? "loud for a mix: leave the mastering engineer some room"
                                          : "very loud for a mix: take the bus limiter off before mastering"));
        }
        else
        {
            const float d = i - in.target;
            const float ok = profile == broadcast ? 0.5f : 1.0f;
            const float near = profile == broadcast ? 1.0f : 2.5f;
            const Status st = std::abs (d) <= ok ? pass : (std::abs (d) <= near ? warn : (profile == broadcast || d < 0.0f ? fail : warn));
            juce::String advice;
            if (st == pass)
                advice = "on target";
            else if (d > 0.0f)
                advice = profile == broadcast ? "too loud for delivery: turn it down"
                                              : signedDb (d) + " LU over target: services will turn it down";
            else
                advice = profile == broadcast ? "too quiet for delivery: turn it up"
                                              : signedDb (d) + " LU under target: it may play quieter than others";
            add ("Loudness", juce::String (i, 1) + " LUFS", st, advice);
        }
    }

    // --- True peak -----------------------------------------------------------
    {
        const float tp = in.truePeak;
        const float limit = truePeakCeiling (profile);
        const Status st = tp <= limit ? pass : (tp <= 0.0f && profile != broadcast ? warn : fail);
        juce::String advice;
        if (st == pass)
            advice = profile == mixing ? "enough headroom" : "safe for encoding";
        else if (profile == mixing)
            advice = "peaks near full scale: lower the mix bus " + juce::String (tp - limit, 1) + " dB";
        else if (tp > 0.0f)
            advice = "over 0 dBTP: it will distort when encoded or converted";
        else
            advice = "above " + juce::String (limit, 1) + " dBTP: lossy encoding may clip";
        add ("True peak", juce::String (tp, 1) + " dBTP", st, advice);
    }

    // --- Clipping ------------------------------------------------------------
    {
        const Status st = in.clips == 0 ? pass : (in.clips <= 3 && profile == loud ? warn : fail);
        juce::String value = in.clips == 0 ? juce::String ("none") : juce::String ((int) in.clips) + (in.clips == 1 ? " clip" : " clips");
        add ("Clipping", value, st,
             st == pass ? (in.overs > 0 ? juce::String ((int) in.overs) + " passages over -1 dBTP, no hard clipping" : juce::String ("no samples stuck at full scale"))
                        : "samples stuck at full scale: find the stage that clips");
    }

    // --- Dynamics (peak to loudness ratio) -----------------------------------
    {
        const float plr = in.truePeak - in.integrated;
        const float good = profile == mixing ? 12.0f : (profile == loud ? 6.0f : (profile == broadcast ? 12.0f : 8.0f));
        const float okay = profile == mixing ? 9.0f : (profile == loud ? 4.5f : (profile == broadcast ? 9.0f : 6.0f));
        const Status st = plr >= good ? pass : (plr >= okay ? warn : fail);
        add ("Dynamics (PLR)", juce::String (plr, 1) + " dB", st,
             st == pass ? "punchy, peaks stand clear of the body"
                        : (st == warn ? "dense: transients are being shaved" : "squashed: ease off the limiting"));
    }

    // --- Loudness range ------------------------------------------------------
    {
        const float lra = in.range;
        Status st = pass;
        juce::String advice = "a natural amount of movement";
        if (! settled)
        {
            st = notYet;
            advice = "needs at least 10 seconds";
        }
        else if (profile == broadcast ? lra > 20.0f : lra > 15.0f)
        {
            st = warn;
            advice = "big jumps in level: quiet parts may get lost";
        }
        else if (lra < 2.0f && profile != loud)
        {
            st = warn;
            advice = "very flat: little difference between sections";
        }
        out.push_back ({ "Loudness range", measured ? juce::String (lra, 1) + " LU" : juce::String ("--"), advice, measured ? st : notYet });
    }

    // --- Stereo / mono compatibility -----------------------------------------
    if (in.stereo)
    {
        const float c = in.correlation;
        Status st = c < 0.0f ? fail : ((c < 0.2f || in.correlationMin < -0.3f) ? warn : pass);
        juce::String advice = st == pass ? "mono compatible"
                            : (c < 0.0f ? "out of phase: parts cancel in mono"
                                        : (c < 0.2f ? "very wide: check it in mono" : "a passage dips out of phase (lowest " + signedDb (in.correlationMin, 2) + ")"));
        add ("Mono compatibility", signedDb (c, 2), st, advice);
    }

    // --- Low end -------------------------------------------------------------
    if (in.stereo)
    {
        const auto below = "below " + juce::String (juce::roundToInt (in.lowHz)) + " Hz";
        if (in.lowEnd < 0)
            out.push_back ({ "Low end", "--", "not enough bass to judge " + below, measured ? pass : notYet });
        else
            add ("Low end", in.lowEnd == 0 ? juce::String ("mono") : (in.lowEnd == 1 ? juce::String ("wide") : juce::String ("out of phase")),
                 in.lowEnd == 0 ? pass : (in.lowEnd == 1 ? warn : fail),
                 in.lowEnd == 0 ? "bass is centred " + below
                                : (in.lowEnd == 1 ? "stereo bass " + below + ": a vinyl cut or club rig may not like it"
                                                  : "bass cancels in mono " + below));
    }

    // --- Balance -------------------------------------------------------------
    if (in.stereo)
    {
        const float b = in.balance;
        const float db = (float) (10.0 * std::log10 ((1.0 + std::abs (b)) / juce::jmax (1.0e-6, 1.0 - std::abs (b))));
        const Status st = db < 0.5f ? pass : (db < 1.5f ? warn : fail);
        add ("Balance", db < 0.05f ? juce::String ("centred") : juce::String (db, 1) + " dB " + (b < 0.0f ? "left" : "right"), st,
             st == pass ? "left and right carry the same energy" : "one side is louder: check panning and stereo effects");
    }

    // --- DC offset -----------------------------------------------------------
    {
        const float dcDb = in.dcOffset > 1.0e-7f ? 20.0f * std::log10 (in.dcOffset) : -140.0f;
        const Status st = dcDb < -60.0f ? pass : (dcDb < -40.0f ? warn : fail);
        add ("DC offset", dcDb < -100.0f ? juce::String ("none") : (in.dcOffset * 100.0f < 0.01f ? juce::String ("under 0.01%") : juce::String (in.dcOffset * 100.0f, 2) + "%"), st,
             st == pass ? "the waveform is centred" : "the waveform is off centre: add a high-pass at 5 to 20 Hz");
    }

    // --- Tonal balance -------------------------------------------------------
    if (in.tonalDeviation >= 0.0f)
    {
        const float d = in.tonalDeviation;
        const Status st = d <= 0.5f ? pass : (d <= 3.0f || ! in.tonalIsReference ? warn : fail);
        add ("Tonal balance", d < 0.05f ? juce::String ("in range") : juce::String (d, 1) + " dB out", st,
             st == pass ? "every band is close to " + in.tonalTarget
                        : in.tonalBand + " is " + juce::String (d, 1) + " dB outside " + in.tonalTarget);
    }

    return out;
}

/** "3 passed, 1 to check": a one-line verdict. */
inline juce::String summary (const std::vector<Result>& results, Status& worst)
{
    int counts[4] = {};
    for (const auto& r : results)
        ++counts[r.status];
    worst = counts[fail] > 0 ? fail : (counts[warn] > 0 ? warn : (counts[pass] > 0 ? pass : notYet));
    if (counts[pass] + counts[warn] + counts[fail] == 0)
        return "Play the track to run the checks";

    juce::StringArray parts;
    parts.add (juce::String (counts[pass]) + " passed");
    if (counts[warn] > 0)
        parts.add (juce::String (counts[warn]) + " to check");
    if (counts[fail] > 0)
        parts.add (juce::String (counts[fail]) + " failed");
    return parts.joinIntoString (", ");
}

} // namespace checks
} // namespace af
