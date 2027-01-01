#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../dsp/SpectrumEngine.h"
#include "../dsp/MasteringChecks.h"
#include "../dsp/TonalBalance.h"
#include "../dsp/Export.h"

namespace af
{

struct Theme
{
    juce::Colour bg, panel, line, text, dim;
    juce::Colour a, b;      // accent gradient: low -> high frequency
    juce::Colour warn, hot; // caution / over, anti-phase
};

inline Theme themeFor (int index)
{
    using C = juce::Colour;
    switch (index)
    {
        case 1:  return { C (0xff07100f), C (0xff0c1817), C (0xff1c2e2b), C (0xffe6f2ee), C (0xff64807a), C (0xff5dffb0), C (0xff37b8ff), C (0xffffc857), C (0xffff5470) }; // Aurora
        case 2:  return { C (0xff110b09), C (0xff19110e), C (0xff32221c), C (0xfff6ebe4), C (0xff8d7468), C (0xffffc46b), C (0xffff5d5d), C (0xfffff0a0), C (0xffc86bff) }; // Ember
        case 3:  return { C (0xff0c0914), C (0xff130e1f), C (0xff2a2140), C (0xfff0eaff), C (0xff7b7099), C (0xffff6ad5), C (0xff6f7dff), C (0xffffd166), C (0xffff4d4d) }; // Neon
        case 4:  return { C (0xff0b0b0c), C (0xff121213), C (0xff29292b), C (0xfff2f2f2), C (0xff77777b), C (0xfff4f4f4), C (0xff8e8e93), C (0xffd9b36c), C (0xffff5a4f) }; // Mono
        case 5:  return { C (0xffeceae4), C (0xfff9f8f5), C (0xffd9d5cb), C (0xff1d1c1a), C (0xff8a857a), C (0xff1769e0), C (0xffd6336c), C (0xffb86a00), C (0xffd92c2c) }; // Paper
        default: return { C (0xff090b10), C (0xff0f1219), C (0xff222838), C (0xffe8ecf4), C (0xff687086), C (0xff4de1ff), C (0xff8b6bff), C (0xffffb347), C (0xffff4d6a) }; // Midnight
    }
}

/** Look and feel for menus and tooltips. Tooltips get a small title (the
    text before the first colon) and wrap to a readable width. */
class LookAndFeel final : public juce::LookAndFeel_V4
{
public:
    static constexpr float padding = 10.0f, maxWidth = 330.0f;

    static juce::TextLayout layoutTooltip (const juce::String& text, juce::Colour title, juce::Colour body)
    {
        juce::AttributedString s;
        s.setJustification (juce::Justification::topLeft);
        s.setWordWrap (juce::AttributedString::byWord);
        s.setLineSpacing (2.0f);

        const int colon = text.indexOfChar (':');
        const int newline = text.indexOfChar ('\n');
        if (colon > 0 && colon < 48 && (newline < 0 || colon < newline))
        {
            s.append (text.substring (0, colon + 1), juce::FontOptions (12.5f).withStyle ("Bold"), title);
            s.append (text.substring (colon + 1), juce::FontOptions (12.5f), body);
        }
        else
        {
            s.append (text, juce::FontOptions (12.5f), body);
        }

        juce::TextLayout layout;
        layout.createLayout (s, maxWidth);
        return layout;
    }

    juce::Rectangle<int> getTooltipBounds (const juce::String& text, juce::Point<int> pos, juce::Rectangle<int> area) override
    {
        const auto layout = layoutTooltip (text, juce::Colours::white, juce::Colours::white);
        const int w = (int) std::ceil (layout.getWidth() + padding * 2.0f);
        const int h = (int) std::ceil (layout.getHeight() + padding * 2.0f);
        return juce::Rectangle<int> (pos.x > area.getCentreX() ? pos.x - (w + 12) : pos.x + 18,
                                     pos.y > area.getCentreY() ? pos.y - (h + 8)  : pos.y + 18, w, h)
                   .constrainedWithin (area);
    }

    void drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height) override
    {
        const auto bounds = juce::Rectangle<float> ((float) width, (float) height);
        g.setColour (findColour (juce::TooltipWindow::backgroundColourId));
        g.fillRoundedRectangle (bounds, 6.0f);
        g.setColour (findColour (juce::TooltipWindow::outlineColourId));
        g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f, 1.0f);

        const auto body = findColour (juce::TooltipWindow::textColourId);
        layoutTooltip (text, findColour (juce::PopupMenu::highlightedTextColourId).interpolatedWith (accent, 0.85f), body.withAlpha (0.85f))
            .draw (g, bounds.reduced (padding));
    }

    juce::Colour accent { juce::Colours::white };
};

/** Verdict of the low-end mono check. */
struct LowEnd
{
    enum State { mono, wide, outOfPhase };
    bool present = false;          // enough low end to judge
    float correlation = 1.0f;
    State state = mono;

    static LowEnd from (const SpectrumEngine& e)
    {
        LowEnd l;
        l.present = e.lowLevelDb > -60.0f;
        l.correlation = e.lowCorrelation;
        l.state = e.lowCorrelation < -0.1f ? outOfPhase   // clearly negative, not rounding noise around 0
                : (e.lowCorrelation >= 0.9f && e.lowSide < 0.06f ? mono : wide);
        return l;
    }
};

/** Everything the views share. Owned by the editor. */
struct Ui
{
    Theme theme = themeFor (0);
    SpectrumEngine engine;

    int   style      = 0;       // spectrum: filled, line, bars, segments, mirror, stems
    bool  waveTheme  = false;   // waveform coloured by theme instead of low/mid/high
    int   fieldStyle = 0;       // field: ridges, mesh, pins, arcs
    bool  glow       = true;
    bool  tooltips   = true;
    bool  drift      = true;
    float rangeDb    = 90.0f;
    float targetLufs = -14.0f;
    int   historySpan = 1;      // 1 min, 2 min, 5 min, whole song
    int   meterScale = 0;       // level meters: true peak, K-20, K-14, K-12

    // Reference spectrum (stereo sum, untilted dBFS per display point; empty = none)
    std::vector<float> reference;
    float referenceOffset = 0.0f;   // dB added when drawing it (level matching)
    bool  referenceMatched = false;
    juce::String referenceName;     // file name, or "captured"
    float referenceLufs = -120.0f;  // its integrated loudness, if known
    juce::String referencePath;     // its file, for A/B listening; empty when captured
    SpectrumEngine::BandProfile referenceProfile;   // its width and dynamics per broad band
    bool  hasReferenceProfile = false;
    juce::String referenceStatus;   // "analysing ..." or an error, shown in the spectrum
    bool  referenceStatusIsError = false;

    int checkProfile = checks::streaming;
    int soloBand = -1;              // band soloed on the output by the monitor, or -1
    int tonalTarget = 0;            // 0 = the reference if there is one, else Balanced; 1.. generic curves

    /** The measurement judged as a whole, updated a few times a second. */
    struct Assessment
    {
        tonal::Levels levels {}, target {}, tolerance {}, referenceLevels {};
        SpectrumEngine::BandProfile profile;
        bool hasProfile = false, hasReferenceLevels = false;
        bool hasLevels = false, hasTarget = false, targetIsReference = false;
        juce::String targetName;
        checks::Input input;
        std::vector<checks::Result> results;
        std::vector<exporting::Moment> moments;   // overs, clips, phase problems, loudest part
        int version = 0;            // bumped when a check's value, status or advice changed
        int tonalVersion = 0;       // bumped when the tonal balance, reference or band profile would look different
    } assessment;
};

inline juce::Font uiFont (float height, bool bold = false)
{
    auto options = juce::FontOptions().withHeight (height);
    return juce::Font (bold ? options.withStyle ("Bold") : options);
}

inline juce::Font capsFont (float height = 10.0f)
{
    return uiFont (height).withExtraKerningFactor (0.14f);
}

inline juce::String formatLevel (float value, float floorValue, int decimals = 1)
{
    return value <= floorValue ? juce::String ("--") : juce::String (value, decimals);
}

inline juce::String formatFrequency (float hz)
{
    return hz >= 1000.0f ? juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz"
                         : juce::String (juce::roundToInt (hz)) + " Hz";
}

inline juce::String noteName (float hz)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const int midi = juce::roundToInt (69.0f + 12.0f * std::log2 (hz / 440.0f));
    return juce::String (names[((midi % 12) + 12) % 12]) + juce::String (midi / 12 - 1);
}

inline juce::ColourGradient faded (juce::ColourGradient gradient, float alpha)
{
    gradient.multiplyOpacity (alpha);
    return gradient;
}

/** Fills the component with the background and draws its rounded panel. */
inline juce::Rectangle<float> drawPanel (juce::Graphics& g, juce::Rectangle<int> bounds, const Theme& t)
{
    // Panels repaint every frame, so each pixel is written once: the panel body
    // as plain rectangles, and only the margin and the four corners need the
    // background colour and the rounded shape.
    constexpr int radius = 8;
    const auto p = bounds.reduced (4);
    if (p.getWidth() <= radius * 2 || p.getHeight() <= radius * 2)
    {
        g.fillAll (t.bg);
        g.setColour (t.panel);
        g.fillRoundedRectangle (p.toFloat(), (float) radius);
        return p.toFloat();
    }

    juce::RectangleList<int> body;
    body.addWithoutMerging (p.reduced (radius, 0));
    body.addWithoutMerging ({ p.getX(), p.getY() + radius, radius, p.getHeight() - radius * 2 });
    body.addWithoutMerging ({ p.getRight() - radius, p.getY() + radius, radius, p.getHeight() - radius * 2 });

    {
        juce::Graphics::ScopedSaveState outside (g);
        for (const auto& r : body)
            g.excludeClipRegion (r);
        g.fillAll (t.bg);
        g.setColour (t.panel);
        g.fillRoundedRectangle (p.toFloat(), (float) radius);
    }

    g.setColour (t.panel);
    g.fillRectList (body);
    return p.toFloat();
}

/** Small right-hand caption in a panel's title row. It stops short of the
    corner, which is where the pop-out button appears. */
inline void drawCornerNote (juce::Graphics& g, juce::Rectangle<float> panel, const Theme& t, const juce::String& text)
{
    g.setColour (t.dim);
    g.setFont (capsFont());
    g.drawText (text, panel.reduced (12.0f, 9.0f).withTrimmedRight (22.0f).removeFromTop (12.0f),
                juce::Justification::centredRight, false);
}

inline void drawTitle (juce::Graphics& g, juce::Rectangle<float> panel, const Theme& t, const juce::String& title)
{
    g.setColour (t.dim);
    g.setFont (capsFont());
    g.drawText (title, panel.reduced (12.0f, 9.0f).removeFromTop (12.0f), juce::Justification::centredLeft, false);
}

} // namespace af
