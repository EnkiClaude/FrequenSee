#pragma once

#include <cstring>

namespace af::help
{

// Every tooltip in FrequenSee, in one place.

/** What each panel shows, indexed like af::Panel. */
inline const char* panel (int index)
{
    static const char* const tips[] = {
        // spectrum
        "Spectrum: level across frequency, bass on the left. Hover for the frequency, musical note "
        "and level. The faint line holds recent peaks. With a reference loaded (REF), the dashed line is "
        "its average spectrum and the amber line is this track's average, measured the same way.",
        // loudness history
        "Loudness history: short-term loudness (bold) and momentary loudness (faint) over the span set in "
        "Settings (up to the whole song). The dashed line is your loudness target. Short red ticks along the top "
        "mark true peaks over -1 dBTP, tall ones clipping, and red along the bottom stretches out of phase.",
        // stereo field
        "Stereo field: one ridge per frequency band, bass at the front, air at the back. Left to "
        "right is where the band sits between the speakers, height is its level, a wide ridge is a "
        "wide (decorrelated) band and red means out of phase, so it cancels in mono. "
        "Drag to orbit, double-click to reset the view.",
        // levels
        "Level meters: true (inter-sample) peak of the left and right channels. The line marks the "
        "highest peak since reset; the bars turn red above -1 dBTP.",
        // readouts
        "Mastering readouts. Hover a number for what it means; click to copy or export the loudness report, "
        "the loudness timeline or the moments (CSV), save a snapshot of the window, or reset the measurement.",
        // waveform
        "Waveform: the last 17 seconds, coloured by what dominates: red for lows, green for mids, "
        "blue for highs, and blends in between.",
        // oscilloscope
        "Oscilloscope: the waveform itself over a few milliseconds, locked to a zero crossing so "
        "steady tones stand still. Shows two traces in Left / Right or Mid / Side mode.",
        // spectrogram
        "Spectrogram: the spectrum over time, newest at the top. Brighter means louder, so you can "
        "see how the balance moves through a section.",
        // VU
        "VU meters: average (RMS) level with the slow needle of a classic analogue meter, which "
        "follows perceived level rather than peaks. 0 VU equals the reference level in Settings.",
        // streaming
        "Streaming: how much each service turns your track up or down when it plays, from its integrated "
        "loudness and true peak. Click LISTEN on a row to hear the track at that level; the plugin's output "
        "changes while listening, and goes back to normal when you click again or close the window.",
        // goniometer
        "Goniometer: every sample plotted with mid upwards and side sideways. Mono is a vertical line, "
        "a wide mix a broad cloud, left-heavy material leans to L; anything spreading horizontally is out "
        "of phase and will cancel in mono. The display gain adjusts itself so quiet material still shows.",
        // phase by frequency
        "Phase by frequency: correlation of each part of the spectrum. Up (+1) is mono, around 0 is wide, "
        "down (red) is out of phase. Bass should stay near +1; quiet bands are dimmed.",
        // checks
        "Mastering checks: a checklist of the measurement since reset, judged for what the track is for "
        "(Check for, in Settings or by clicking the corner caption). Green passed, amber is worth a look, red "
        "failed. Hover a row for what it checks and the limits used.",
        // dynamics
        "Dynamics: how much room the peaks have above the loudness. The histogram shows how often each PSR "
        "(true peak of the last 3 s minus short-term loudness) occurred since reset; most of the bars to the "
        "left means a dense, heavily limited track. Beside it: crest factor, PLR, sample peak, RMS, DC offset "
        "and clipping.",
        // tonal balance
        "Tonal balance: the average spectrum since reset in six broad bands, against a target range (the "
        "shaded boxes). With a reference loaded the target is the reference; otherwise a rough genre curve "
        "chosen in Settings. Levels are relative, so loudness does not matter. Needs a few seconds of music.",
        // reference compare
        "Reference compare: this track against the reference in six broad bands. TONE is the level difference "
        "(loudness matched), WIDTH the difference in stereo width (side share of the band), PUNCH the difference in "
        "dynamics (how far the band's loud moments rise above its typical level). Zero means the same as the "
        "reference. Measured since reset; load a reference file (REF or drop one on the window) to compare.",
    };
    return tips[index];
}

/** The readouts, in the order they are shown. */
inline const char* readout (int index)
{
    static const char* const tips[] = {
        "Momentary loudness: the last 400 ms (EBU R128). Jumpy by design; 'max' is the loudest moment "
        "since reset.",
        "Short-term loudness: the last 3 seconds. Use it to compare sections, such as verse against "
        "chorus. 'max' is the loudest 3 seconds since reset.",
        "Integrated loudness: the whole programme since reset, with silence and quiet passages gated "
        "out. Streaming services turn tracks up or down to their target using this number; below it "
        "is your distance from the target set in Settings.",
        "Loudness range (LRA): how much the loudness varies across the track, in LU. Under about 5 LU "
        "is very consistent (typical of loud pop and EDM masters); 10 LU and above is dynamic.",
        "True peak: the highest peak since reset, including peaks that happen between samples after "
        "conversion. Keep it under -1 dBTP for streaming so encoding does not clip; the count shows "
        "how many times it went over. With no overs it shows the headroom left to the ceiling of the "
        "chosen check profile (-3 for a mix, -1 for streaming or broadcast, -0.3 for a loud master).",
        "PLR (peak to loudness ratio): true peak minus integrated loudness. A high value means punch "
        "and dynamics are left; a very low value (under about 8 dB) means heavy limiting.",
        "PSR (peak to short-term ratio): the same idea for the last 3 seconds, so you can see which "
        "sections are squashed hardest.",
        "Correlation: how alike the left and right channels are. +1 is mono, 0 is very wide, and below "
        "0 parts of the mix cancel when played in mono (phones, clubs, mono speakers).",
        "Width: how much of the energy is in the side (L minus R) signal. 0% is mono; 30-50% is very "
        "wide. Below it: whether the mix leans left or right.",
        "Low end: correlation of everything below the mono-check frequency (120 Hz by default). Bass "
        "and kick should usually be mono: +0.9 or more is fine, lower means wide or phasey lows that "
        "lose power on club systems, mono speakers and vinyl.",
    };
    return tips[index];
}

/** Settings, looked up by their saved id. */
inline const char* setting (const char* id)
{
    static const struct { const char* id; const char* tip; } tips[] = {
        { "theme",        "Colour scheme of the whole plugin." },
        { "style",        "How the spectrum is drawn." },
        { "glow",         "Soft glow around lines. Turning it off saves some drawing work." },
        { "fps",          "How often the displays redraw. 30 fps halves the drawing work." },
        { "tooltips",     "Show these explanations when hovering." },
        { "fft",          "Frequency detail of the spectrum. Higher shows more detail in the lows but reacts more slowly." },
        { "channels",     "Analyse the stereo sum, left and right separately, or mid (centre) and side (stereo) separately." },
        { "speed",        "How quickly the spectrum falls back after a peak." },
        { "smooth",       "Averages neighbouring frequencies for a cleaner curve." },
        { "tilt",         "Tilts the display up towards the highs, as most analysers do. 4.5 dB/oct is the common mixing convention: a typical balanced mix then looks roughly level." },
        { "range",        "How many dB the spectrum shows from top to bottom." },
        { "peakhold",     "Shows recent peaks as a faint line above the spectrum." },
        { "refmatch",     "Matched shifts the reference to this track's level, so you compare tone instead of volume." },
        { "fieldstyle",   "How the 3D stereo field is drawn." },
        { "autorotate",   "Slowly sways the 3D view so its depth is easier to read." },
        { "target",       "The loudness you are aiming for. Integrated loudness shows its distance from this." },
        { "resetonplay",  "Restart the loudness measurement every time playback starts." },
        { "wavecolour",   "Colour the waveform by frequency content, or with the theme colours." },
        { "scopetime",    "How much time the oscilloscope shows across its width." },
        { "vuref",        "The digital level that reads 0 VU. -18 dBFS is the common studio standard." },
        { "historyspan",  "How much time the loudness history shows. Whole song shows everything since the last reset (up to 30 minutes), with the loudest section and any true-peak overs marked." },
        { "lowfreq",      "Upper edge of the low-end mono check. 120 Hz suits most music; use 80 Hz for wide sub-heavy styles, 150-200 Hz for club and vinyl masters." },
        { "checkprofile", "What the mastering checks judge against: a mix going to mastering (headroom, no limiting), a streaming master (target loudness, -1 dBTP), a loud club master, or broadcast delivery (EBU R128, tight tolerances)." },
        { "tonaltarget",  "Target for the tonal balance panel and check. A loaded reference is the best target; the genre curves are rough starting points." },
        { "meterscale",   "Scale of the level meters. True peak shows inter-sample peaks in dBFS. K-20, K-14 and K-12 (Bob Katz's K-system) show average (RMS) level with 0 at -20, -14 or -12 dBFS and the peak as a thin line: aim to sit around 0 with peaks in the amber, rarely in the red. K-20 suits dynamic material, K-14 most pop and rock, K-12 broadcast and loud styles." },
        { "poptop",       "Keep popped-out panels above other windows, including your DAW." },
    };
    for (const auto& t : tips)
        if (std::strcmp (t.id, id) == 0)
            return t.tip;

    if (std::strncmp (id, "show", 4) == 0)
        return "Show or hide this panel. The same switches are in the top bar.";
    return "";
}

inline constexpr const char* moveHint     = "Drag here to move this panel; drop it beside another one or at the top or bottom edge.";
inline constexpr const char* popOutHint   = "Pop this panel out into its own window. Close that window to put it back.";
inline constexpr const char* resizeHint   = "Drag to resize.";
inline constexpr const char* refButton    = "Reference spectrum: capture this track's average spectrum and compare against it in every FrequenSee in the session.";
inline constexpr const char* abButton     = "A/B: switch between this track (A) and the reference file (B), played through the plugin at the same loudness when Match level is on. While the host plays, the reference follows the song position. The meters keep measuring this track; an amber strip along the top shows the reference is playing.";
inline constexpr const char* monitorButton = "Monitor: listen to the output in mono, side only (what disappears in mono), left or right only, or solo one of the six bands of the tonal balance panel (you can also click a band there). Only the output changes, never the meters; an amber strip along the top shows it is on. Back to normal when you close the window.";
inline constexpr const char* resetButton  = "Restart the loudness measurement, maxima, overs and the average spectrum.";
inline constexpr const char* freezeButton = "Freeze the displays to study them. Loudness keeps measuring.";
inline constexpr const char* settingsBtn  = "All settings: appearance, analysis, meters, panels.";
inline constexpr const char* resetLayout  = "Put every panel back where it started.";
inline constexpr const char* layoutButton = "Layouts: switch between ready-made arrangements (mixing, mastering, minimal, meters) or save your own. Saved layouts are available in every project.";

} // namespace af::help
