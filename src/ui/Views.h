#pragma once

#include "Common.h"
#include "../dsp/LoudnessMeter.h"
#include "../dsp/WaveformHistory.h"
#include "Help.h"
#include "../Layout.h"

namespace af
{

//==============================================================================
/** Log-frequency spectrum analyser. The grid is cached in an image, so each
    frame only costs one blit plus one or two paths. */
class SpectrumView final : public juce::Component
{
public:
    explicit SpectrumView (Ui& u) : ui (u)      { setOpaque (true); }

    void invalidate()                           { grid = {}; fillImage = {}; repaint(); }

    void resized() override                     { grid = {}; }

    void paint (juce::Graphics& g) override
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (grid.isNull() || ! juce::approximatelyEqual (scale, gridScale))
            renderGrid (scale);

        g.drawImage (grid, getLocalBounds().toFloat());

        const auto& t = ui.theme;
        const auto& e = ui.engine;
        const auto plot = plotArea();
        const bool two = e.hasSecondCurve();

        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (plot.toNearestInt());

            const juce::ColourGradient sweep (t.a, plot.getX(), 0.0f, t.b, plot.getRight(), 0.0f, false);

            const juce::ColourGradient solidA (t.a, 0.0f, 0.0f, t.a, 1.0f, 0.0f, false);
            const juce::ColourGradient solidB (t.b, 0.0f, 0.0f, t.b, 1.0f, 0.0f, false);

            switch (ui.style)
            {
                case 2:  drawBars (g, plot, two, sweep);      break;
                case 3:  drawSegments (g, plot, two, sweep);  break;
                case 4:   // mirror
                    drawMirror (g, plot, two, sweep);
                    break;

                case 5:   // stems
                    drawStems (g, plot, e.curveA, two ? solidA : sweep, 0.0f);
                    if (two)
                        drawStems (g, plot, e.curveB, solidB, 0.5f);
                    break;

                case 6:  drawSteps (g, plot, two, sweep);     break;

                default:  // filled / line
                    drawCurves (g, plot, two, sweep);
                    break;
            }

            if (showPeaks && (ui.style < 2 || ui.style == 5 || ui.style == 6))
            {
                buildCurve (curveB, plot, e.peakA);
                g.setColour (t.text.withAlpha (0.28f));
                g.strokePath (curveB, juce::PathStrokeType (1.0f));
            }

            if (hasReference())
            {
                float db[SpectrumEngine::numPoints];
                referenceCurve (db);
                buildCurve (curveB, plot, db);
                juce::Path dashed;
                const float dashes[] = { 5.0f, 4.0f };
                juce::PathStrokeType (1.4f).createDashedStroke (dashed, curveB, dashes, 2);
                g.setColour (t.text.withAlpha (0.75f));
                g.fillPath (dashed);

                // The reference is a long-term average, so compare it with this
                // track's long-term average, measured the same way.
                if (ownAverage (db))
                {
                    buildCurve (curveB, plot, db);
                    g.setColour (t.warn.withAlpha (0.9f));
                    g.strokePath (curveB, juce::PathStrokeType (1.6f));
                }
            }
        }

        if (ui.referenceStatus.isNotEmpty())
        {
            g.setFont (capsFont());
            g.setColour (ui.referenceStatusIsError ? t.hot : t.a);
            g.drawText (ui.referenceStatus.toUpperCase(), juce::Rectangle<float> (plot.getX() + 8.0f, plot.getY() + 6.0f, plot.getWidth() - 16.0f, 12.0f),
                        juce::Justification::centredLeft, true);
        }
        else if (hasReference())
        {
            g.setFont (capsFont());
            g.setColour (t.dim);
            auto name = ui.referenceName.isEmpty() ? juce::String() : ui.referenceName;
            if (name.length() > 32)
                name = name.substring (0, 30) + "..";
            auto label = juce::String ("REF");
            if (name.isNotEmpty())
                label << "  " << name.toUpperCase();
            if (ui.referenceLufs > -70.0f)
                label << "  " << juce::String (ui.referenceLufs, 1) << " LUFS";
            if (ui.referenceMatched)
                label << "  MATCHED " << (ui.referenceOffset >= 0.0f ? "+" : "") << juce::String (ui.referenceOffset, 1) << " DB";
            float avg[SpectrumEngine::numPoints];
            label << (ownAverage (avg) ? "   AMBER: YOUR AVERAGE" : "   (YOUR AVERAGE APPEARS AFTER A FEW SECONDS)");
            g.drawText (label, juce::Rectangle<float> (plot.getX() + 8.0f, plot.getY() + 6.0f, plot.getWidth() - 16.0f, 12.0f),
                        juce::Justification::centredLeft, true);
        }

        if (two)
        {
            const bool ms = e.hasSecondCurve() && midSideLegend;
            drawLegend (g, plot, ms ? "MID" : "LEFT", ms ? "SIDE" : "RIGHT");
        }

        if (hover.x >= 0.0f && plot.contains (hover))
            drawReadout (g, plot);
    }

    void mouseMove (const juce::MouseEvent& ev) override    { hover = ev.position; repaint(); }
    void mouseDrag (const juce::MouseEvent& ev) override    { hover = ev.position; repaint(); }
    void mouseExit (const juce::MouseEvent&) override       { hover = { -1.0f, -1.0f }; repaint(); }

    bool showPeaks = true, midSideLegend = false;

private:
    bool hasReference() const
    {
        return (int) ui.reference.size() == SpectrumEngine::numPoints && ui.style != 4;
    }

    /** The reference as drawn: with the display tilt and any level matching. */
    void referenceCurve (float* db) const
    {
        const float tilt = ui.engine.getTilt();
        for (int i = 0; i < SpectrumEngine::numPoints; ++i)
            db[i] = ui.reference[(size_t) i] + tilt * SpectrumEngine::tiltFactor (i) + ui.referenceOffset;
    }

    /** This track's long-term average as drawn (with the display tilt). */
    bool ownAverage (float* db) const
    {
        if (! ui.engine.averageSpectrum (db))
            return false;
        const float tilt = ui.engine.getTilt();
        for (int i = 0; i < SpectrumEngine::numPoints; ++i)
            db[i] += tilt * SpectrumEngine::tiltFactor (i);
        return true;
    }

    juce::Rectangle<float> plotArea() const
    {
        return getLocalBounds().toFloat().reduced (4.0f).withTrimmedLeft (38.0f).withTrimmedRight (12.0f)
                                         .withTrimmedTop (28.0f).withTrimmedBottom (22.0f);
    }

    static float xForFrequency (juce::Rectangle<float> plot, float hz)
    {
        return plot.getX() + plot.getWidth() * std::log (hz / SpectrumEngine::minFreq)
                                             / std::log (SpectrumEngine::maxFreq / SpectrumEngine::minFreq);
    }

    float yForDb (juce::Rectangle<float> plot, float db) const
    {
        return plot.getY() + plot.getHeight() * juce::jlimit (-0.05f, 1.05f, -db / ui.rangeDb);
    }

    void buildCurve (juce::Path& p, juce::Rectangle<float> plot, const float* db) const
    {
        p.clear();
        const float dx = plot.getWidth() / (float) (SpectrumEngine::numPoints - 1);
        float px = plot.getX(), py = yForDb (plot, db[0]);
        p.startNewSubPath (px, py);

        // Corner-cutting through the points: as smooth as a curve at this
        // density, but a plain polyline is far cheaper to stroke and fill.
        p.preallocateSpace (SpectrumEngine::numPoints * 6 + 8);
        for (int i = 1; i < SpectrumEngine::numPoints; ++i)
        {
            const float x = plot.getX() + dx * (float) i, y = yForDb (plot, db[i]);
            p.lineTo (px + (x - px) * 0.25f, py + (y - py) * 0.25f);
            p.lineTo (px + (x - px) * 0.75f, py + (y - py) * 0.75f);
            px = x; py = y;
        }
        p.lineTo (px, py);
    }

    void drawCurves (juce::Graphics& g, juce::Rectangle<float> plot, bool two, const juce::ColourGradient& sweep)
    {
        const auto& t = ui.theme;
        const auto& e = ui.engine;
        buildCurve (curve, plot, e.curveA);

        if (ui.style == 0)
        {
            juce::Path fill (curve);
            fill.lineTo (plot.getRight(), plot.getBottom() + 4.0f);
            fill.lineTo (plot.getX(), plot.getBottom() + 4.0f);
            fill.closeSubPath();

            // The colour sweep and the fade towards the floor are baked into one
            // cached image, so each frame costs a single clipped image draw
            // instead of two gradient fills.
            const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
            const auto size = (plot.withHeight (plot.getHeight() + 4.0f).getSmallestIntegerContainer().toFloat() * scale).getSmallestIntegerContainer();
            if (fillImage.isNull() || fillImage.getWidth() != size.getWidth() || fillImage.getHeight() != size.getHeight() || fillTwo != two)
            {
                fillTwo = two;
                fillImage = juce::Image (juce::Image::ARGB, juce::jmax (1, size.getWidth()), juce::jmax (1, size.getHeight()), true);
                juce::Graphics f (fillImage);
                const float w = (float) fillImage.getWidth(), h = (float) fillImage.getHeight(), plotH = plot.getHeight() * scale;
                if (two) f.setColour (t.a.withAlpha (0.20f));
                else     f.setGradientFill (faded (juce::ColourGradient (t.a, 0.0f, 0.0f, t.b, w, 0.0f, false), 0.30f));
                f.fillAll();
                f.setGradientFill (juce::ColourGradient (t.panel.withAlpha (0.0f), 0.0f, plotH * 0.25f,
                                                         t.panel.withAlpha (0.9f), 0.0f, plotH, false));
                f.fillRect (0.0f, 0.0f, w, h);
            }

            juce::Graphics::ScopedSaveState clipToFill (g);
            g.reduceClipRegion (fill);
            g.drawImage (fillImage, plot.withHeight (plot.getHeight() + 4.0f).getSmallestIntegerContainer().toFloat());
        }

        if (two)
        {
            buildCurve (curveB, plot, e.curveB);
            g.setColour (t.b.withAlpha (0.9f));
            g.strokePath (curveB, juce::PathStrokeType (1.3f, juce::PathStrokeType::beveled));
        }

        if (ui.glow)
        {
            if (two) g.setColour (t.a.withAlpha (0.13f));
            else     g.setGradientFill (faded (sweep, 0.13f));
            g.strokePath (curve, juce::PathStrokeType (5.0f, juce::PathStrokeType::beveled));
        }

        if (two) g.setColour (t.a);
        else     g.setGradientFill (sweep);
        g.strokePath (curve, juce::PathStrokeType (1.5f, juce::PathStrokeType::beveled));
    }

    /** Level grows outwards from a centre line. With two channels the first
        takes the upper half and the second the lower half. */
    void drawMirror (juce::Graphics& g, juce::Rectangle<float> plot, bool two, const juce::ColourGradient& sweep)
    {
        const auto& t = ui.theme;
        const auto& e = ui.engine;
        const float cy = plot.getCentreY(), half = plot.getHeight() * 0.5f - 2.0f;
        const float dx = plot.getWidth() / (float) (SpectrumEngine::numPoints - 1);

        auto build = [&] (juce::Path& p, const float* db, float direction)
        {
            p.clear();
            float px = plot.getX(), py = cy;
            p.startNewSubPath (px, py);
            for (int i = 0; i < SpectrumEngine::numPoints; ++i)
            {
                const float x = plot.getX() + dx * (float) i;
                const float y = cy - direction * half * juce::jlimit (0.0f, 1.0f, 1.0f + db[i] / ui.rangeDb);
                p.quadraticTo (px, py, (px + x) * 0.5f, (py + y) * 0.5f);
                px = x; py = y;
            }
            p.lineTo (px, py);
            p.lineTo (plot.getRight(), cy);
        };

        build (curve, e.curveA, 1.0f);
        build (curveB, two ? e.curveB : e.curveA, -1.0f);

        auto draw = [&] (const juce::Path& p, juce::Colour solid, bool useSolid)
        {
            if (useSolid) g.setColour (solid.withAlpha (0.22f)); else g.setGradientFill (faded (sweep, 0.26f));
            g.fillPath (p);
            if (ui.glow)
            {
                if (useSolid) g.setColour (solid.withAlpha (0.13f)); else g.setGradientFill (faded (sweep, 0.13f));
                g.strokePath (p, juce::PathStrokeType (5.0f, juce::PathStrokeType::beveled));
            }
            if (useSolid) g.setColour (solid); else g.setGradientFill (sweep);
            g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::beveled));
        };

        draw (curve, t.a, two);
        draw (curveB, t.b, two);

        g.setColour (t.panel);
        g.fillRect (plot.getX(), cy - 1.0f, plot.getWidth(), 2.0f);
    }

    void drawStems (juce::Graphics& g, juce::Rectangle<float> plot, const float* db,
                    juce::ColourGradient fill, float offset) const
    {
        constexpr int group = 3, stems = SpectrumEngine::numPoints / group;
        const float w = plot.getWidth() / (float) stems;
        juce::Path lines, dots;

        for (int b = 0; b < stems; ++b)
        {
            float v = db[b * group];
            for (int j = 1; j < group; ++j)
                v = juce::jmax (v, db[b * group + j]);

            const float y = yForDb (plot, v);
            if (y > plot.getBottom() - 1.0f)
                continue;

            const float x = plot.getX() + w * ((float) b + 0.25f + offset);
            lines.addRectangle (x - 0.5f, y, 1.0f, plot.getBottom() - y);
            dots.addEllipse (x - 2.5f, y - 2.5f, 5.0f, 5.0f);
        }

        fill.point1 = { plot.getX(), 0.0f };
        fill.point2 = { plot.getRight(), 0.0f };
        g.setGradientFill (faded (fill, 0.4f));
        g.fillPath (lines);
        if (ui.glow)
        {
            g.setGradientFill (faded (fill, 0.18f));
            g.strokePath (dots, juce::PathStrokeType (4.0f));
        }
        g.setGradientFill (fill);
        g.fillPath (dots);
    }

    //==============================================================================
    /** Loudest point in each of `count` equal slices of a curve. */
    static void groupLevels (const float* db, int count, float* out) noexcept
    {
        const int group = SpectrumEngine::numPoints / count;
        for (int b = 0; b < count; ++b)
        {
            float v = db[b * group];
            for (int j = 1; j < group; ++j)
                v = juce::jmax (v, db[b * group + j]);
            out[b] = v;
        }
    }

    juce::ColourGradient brightSweep (juce::Rectangle<float> plot, bool two, bool second) const
    {
        const auto& t = ui.theme;
        const auto c1 = (two ? (second ? t.b : t.a) : t.a).interpolatedWith (t.text, 0.55f);
        const auto c2 = (two ? (second ? t.b : t.a) : t.b).interpolatedWith (t.text, 0.55f);
        return { c1, plot.getX(), 0.0f, c2, plot.getRight(), 0.0f, false };
    }

    /** Fills `body` with the theme sweep, shaded darker towards the floor. */
    void fillShaded (juce::Graphics& g, juce::Rectangle<float> plot, const juce::Path& body,
                     bool two, bool second, const juce::ColourGradient& sweep, float alpha) const
    {
        const auto& t = ui.theme;
        if (two) g.setColour ((second ? t.b : t.a).withAlpha (alpha));
        else     g.setGradientFill (faded (sweep, alpha));
        g.fillPath (body);

        g.setGradientFill (juce::ColourGradient (t.panel.withAlpha (0.0f), 0.0f, plot.getY() + plot.getHeight() * 0.15f,
                                                 t.panel.withAlpha (0.62f), 0.0f, plot.getBottom(), false));
        g.fillPath (body);
    }

    /** Slim bars with a bright cap and a floating peak marker. With two
        channels each bar splits into a left and a right half. */
    void drawBars (juce::Graphics& g, juce::Rectangle<float> plot, bool two, const juce::ColourGradient& sweep)
    {
        constexpr int bars = 48;
        const auto& t = ui.theme;
        const auto& e = ui.engine;
        const float pitch = plot.getWidth() / (float) bars;
        const float gap = juce::jlimit (2.0f, 5.0f, pitch * 0.3f);
        const float w = pitch - gap, half = (w - 1.0f) * 0.5f;
        float level[bars];

        for (int channel = 0; channel < (two ? 2 : 1); ++channel)
        {
            groupLevels (channel == 0 ? e.curveA : e.curveB, bars, level);
            const float bw = two ? half : w;
            const float offset = gap * 0.5f + (channel == 1 ? half + 1.0f : 0.0f);
            juce::Path body, caps;

            for (int b = 0; b < bars; ++b)
            {
                const float y = yForDb (plot, level[b]);
                if (y > plot.getBottom() - 1.0f)
                    continue;

                const float x = plot.getX() + pitch * (float) b + offset;
                body.addRoundedRectangle (x, y, bw, plot.getBottom() - y + 4.0f, juce::jmin (2.0f, bw * 0.5f));
                caps.addRectangle (x, y, bw, 2.0f);
            }

            fillShaded (g, plot, body, two, channel == 1, sweep, 0.88f);
            g.setGradientFill (brightSweep (plot, two, channel == 1));
            g.fillPath (caps);
        }

        if (showPeaks)
        {
            groupLevels (e.peakA, bars, level);
            juce::Path marks;
            for (int b = 0; b < bars; ++b)
            {
                const float y = yForDb (plot, level[b]);
                if (y < plot.getBottom() - 4.0f)
                    marks.addRectangle (plot.getX() + pitch * (float) b + gap * 0.5f, y - 3.5f, w, 1.5f);
            }
            g.setColour (t.text.withAlpha (0.4f));
            g.fillPath (marks);
        }
    }

    //==============================================================================
    struct SegmentGrid
    {
        int cell = 8, rows = 1, gap = 2, bottom = 0;
        juce::RectangleList<int> slots;   // the lit area of every row
    };

    /** The LED matrix geometry, shared by the cached unlit cells and the lit ones. */
    SegmentGrid segmentGrid (juce::Rectangle<float> plot) const
    {
        SegmentGrid s;
        s.cell   = juce::jmax (5, juce::roundToInt (plot.getHeight() / 30.0f));
        s.rows   = juce::jmax (1, (int) plot.getHeight() / s.cell);
        s.gap    = s.cell >= 8 ? 3 : 2;
        s.bottom = (int) plot.getBottom();
        for (int r = 0; r < s.rows; ++r)
            s.slots.addWithoutMerging ({ (int) plot.getX(), s.bottom - (r + 1) * s.cell + s.gap,
                                         (int) plot.getWidth() + 1, s.cell - s.gap });
        return s;
    }

    static constexpr int maxSegmentColumns = 40;
    int segmentColumns() const                  { return ui.engine.hasSecondCurve() ? 30 : maxSegmentColumns; }

    void segmentColumn (juce::Rectangle<float> plot, int column, float& x, float& w) const
    {
        const float pitch = plot.getWidth() / (float) segmentColumns();
        const float gap = juce::jlimit (2.0f, 5.0f, pitch * 0.26f);
        x = std::round (plot.getX() + pitch * (float) column + gap * 0.5f);
        w = std::round (pitch - gap);
    }

    /** LED matrix: unlit cells stay faintly visible, the top lit cell is brighter
        and the held peak floats above as a single cell. */
    void drawSegments (juce::Graphics& g, juce::Rectangle<float> plot, bool two, const juce::ColourGradient& sweep)
    {
        const auto& e = ui.engine;
        const auto cells = segmentGrid (plot);
        const int columns = segmentColumns();
        float level[maxSegmentColumns], peak[maxSegmentColumns];

        juce::Graphics::ScopedSaveState slots (g);
        g.reduceClipRegion (cells.slots);

        auto rowsLit = [&] (float db)
        {
            return juce::roundToInt ((float) cells.rows * juce::jlimit (0.0f, 1.0f, 1.0f + db / ui.rangeDb));
        };

        for (int channel = 0; channel < (two ? 2 : 1); ++channel)
        {
            groupLevels (channel == 0 ? e.curveA : e.curveB, columns, level);
            groupLevels (e.peakA, columns, peak);
            juce::Path body, tops, held;

            for (int c = 0; c < columns; ++c)
            {
                float x, w;
                segmentColumn (plot, c, x, w);
                if (two)
                {
                    w = std::floor ((w - 1.0f) * 0.5f);
                    if (channel == 1)
                        x += w + 1.0f;
                }

                const int lit = rowsLit (level[c]);
                if (lit > 0)
                {
                    body.addRectangle (x, (float) (cells.bottom - lit * cells.cell), w, (float) (lit * cells.cell));
                    tops.addRectangle (x, (float) (cells.bottom - lit * cells.cell), w, (float) cells.cell);
                }

                const int heldRow = rowsLit (peak[c]);
                if (showPeaks && channel == 0 && heldRow > lit)
                    held.addRectangle (x, (float) (cells.bottom - heldRow * cells.cell), two ? w * 2.0f + 1.0f : w, (float) cells.cell);
            }

            fillShaded (g, plot, body, two, channel == 1, sweep, 0.92f);
            g.setGradientFill (brightSweep (plot, two, channel == 1));
            g.fillPath (tops);
            g.setGradientFill (faded (brightSweep (plot, two, false), 0.5f));
            g.fillPath (held);
        }
    }

    //==============================================================================
    /** A staircase outline: one flat step per band. */
    void drawSteps (juce::Graphics& g, juce::Rectangle<float> plot, bool two, const juce::ColourGradient& sweep)
    {
        constexpr int steps = 60;
        const auto& t = ui.theme;
        const auto& e = ui.engine;
        const float w = plot.getWidth() / (float) steps;
        float level[steps];

        auto build = [&] (juce::Path& p, const float* db)
        {
            groupLevels (db, steps, level);
            p.clear();
            for (int b = 0; b < steps; ++b)
            {
                const float x = plot.getX() + w * (float) b, y = yForDb (plot, level[b]);
                if (b == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                p.lineTo (x + w, y);
            }
        };

        build (curve, e.curveA);
        juce::Path fill (curve);
        fill.lineTo (plot.getRight(), plot.getBottom() + 4.0f);
        fill.lineTo (plot.getX(), plot.getBottom() + 4.0f);
        fill.closeSubPath();
        fillShaded (g, plot, fill, two, false, sweep, 0.26f);

        if (two)
        {
            build (curveB, e.curveB);
            g.setColour (t.b.withAlpha (0.9f));
            g.strokePath (curveB, juce::PathStrokeType (1.3f, juce::PathStrokeType::mitered));
        }

        if (ui.glow)
        {
            if (two) g.setColour (t.a.withAlpha (0.13f));
            else     g.setGradientFill (faded (sweep, 0.13f));
            g.strokePath (curve, juce::PathStrokeType (5.0f, juce::PathStrokeType::mitered));
        }

        if (two) g.setColour (t.a);
        else     g.setGradientFill (sweep);
        g.strokePath (curve, juce::PathStrokeType (1.5f, juce::PathStrokeType::mitered));
    }

    void drawLegend (juce::Graphics& g, juce::Rectangle<float> plot, const char* first, const char* second) const
    {
        auto row = juce::Rectangle<float> (plot.getRight() - 150.0f, 13.0f, 130.0f, 12.0f);
        g.setFont (capsFont());
        auto item = [&] (juce::Colour c, const char* text)
        {
            auto cell = row.removeFromLeft (65.0f);
            g.setColour (c);
            g.fillEllipse (cell.removeFromLeft (6.0f).withSizeKeepingCentre (6.0f, 6.0f));
            g.setColour (ui.theme.dim);
            g.drawText (text, cell.withTrimmedLeft (6.0f), juce::Justification::centredLeft, false);
        };
        item (ui.theme.a, first);
        item (ui.theme.b, second);
    }

    void drawReadout (juce::Graphics& g, juce::Rectangle<float> plot) const
    {
        const auto& t = ui.theme;
        const float pos = (hover.x - plot.getX()) / plot.getWidth();
        const float hz = SpectrumEngine::minFreq * std::pow (SpectrumEngine::maxFreq / SpectrumEngine::minFreq, pos);
        const int index = juce::jlimit (0, SpectrumEngine::numPoints - 1, juce::roundToInt (pos * (SpectrumEngine::numPoints - 1)));
        const float db = ui.engine.curveA[index];

        g.setColour (t.text.withAlpha (0.25f));
        g.drawVerticalLine (juce::roundToInt (hover.x), plot.getY(), plot.getBottom());

        if (ui.style != 4)
        {
            g.setColour (t.text);
            g.fillEllipse (hover.x - 3.0f, yForDb (plot, db) - 3.0f, 6.0f, 6.0f);
        }

        juce::String text = formatFrequency (hz) + "   " + noteName (hz) + "   "
                          + (db < -ui.rangeDb - 10.0f ? juce::String ("--") : juce::String (db, 1) + " dB");
        if (hasReference())
        {
            float ref[SpectrumEngine::numPoints], avg[SpectrumEngine::numPoints];
            referenceCurve (ref);
            if (ownAverage (avg))   // average against average: the like-for-like comparison
            {
                const float d = avg[index] - ref[index];
                text += "   avg " + juce::String (d >= 0.0f ? "+" : "") + juce::String (d, 1) + " vs ref";
            }
        }
        auto box = juce::Rectangle<float> (hasReference() ? 275.0f : 170.0f, 22.0f)
                       .withPosition (hover.x + 10.0f, plot.getY() + 6.0f);
        if (box.getRight() > plot.getRight())
            box.setX (hover.x - 10.0f - box.getWidth());

        g.setColour (t.bg.withAlpha (0.92f));
        g.fillRoundedRectangle (box, 5.0f);
        g.setColour (t.line);
        g.drawRoundedRectangle (box, 5.0f, 1.0f);
        g.setColour (t.text);
        g.setFont (uiFont (11.5f));
        g.drawText (text, box, juce::Justification::centred, false);
    }

    void renderGrid (float scale)
    {
        gridScale = scale;
        const int w = juce::jmax (1, juce::roundToInt ((float) getWidth() * scale));
        const int h = juce::jmax (1, juce::roundToInt ((float) getHeight() * scale));
        grid = juce::Image (juce::Image::RGB, w, h, false);

        juce::Graphics g (grid);
        g.addTransform (juce::AffineTransform::scale (scale));

        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "SPECTRUM");
        const auto plot = plotArea();

        // Segments fills the plot itself; Mirror has no dB axis.
        const bool lines = ui.style != 3;
        const bool dbAxis = ui.style != 4;

        if (ui.style == 3)
        {
            juce::Graphics::ScopedSaveState slots (g);
            g.reduceClipRegion (segmentGrid (plot).slots);
            juce::Path cells;
            for (int c = 0; c < segmentColumns(); ++c)
            {
                float x, cellWidth;
                segmentColumn (plot, c, x, cellWidth);
                cells.addRectangle (x, plot.getY(), cellWidth, plot.getHeight());
            }
            g.setColour (t.line.withAlpha (0.5f));
            g.fillPath (cells);
        }

        g.setFont (uiFont (10.0f));

        for (float decade = 10.0f; decade < 20000.0f; decade *= 10.0f)
        {
            for (int m = 1; m < 10; ++m)
            {
                const float hz = decade * (float) m;
                if (hz < 20.0f || hz > 20000.0f)
                    continue;

                const bool major = (m == 1 || m == 2 || m == 5);
                const float x = std::round (xForFrequency (plot, hz));
                if (lines)
                {
                    g.setColour (t.line.withAlpha (major ? 0.75f : 0.3f));
                    g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());
                }

                if (major)
                {
                    g.setColour (t.dim);
                    const auto label = hz >= 1000.0f ? juce::String (juce::roundToInt (hz / 1000.0f)) + "k"
                                                     : juce::String (juce::roundToInt (hz));
                    g.drawText (label, juce::Rectangle<float> (x - 20.0f, plot.getBottom() + 5.0f, 40.0f, 12.0f),
                                juce::Justification::centred, false);
                }
            }
        }

        const float step = ui.rangeDb / 5.0f;
        for (int i = 0; i <= 5 && dbAxis; ++i)
        {
            const float db = -step * (float) i;
            const float y = std::round (yForDb (plot, db));
            if (lines)
            {
                g.setColour (t.line.withAlpha (0.75f));
                g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
            }
            g.setColour (t.dim);
            g.drawText (juce::String (juce::roundToInt (db)), juce::Rectangle<float> (panel.getX(), y - 6.0f, 28.0f, 12.0f),
                        juce::Justification::centredRight, false);
        }
    }

    Ui& ui;
    juce::Image grid;
    float gridScale = 0.0f;
    juce::Path curve, curveB;
    juce::Point<float> hover { -1.0f, -1.0f };
    juce::Image fillImage;
    bool fillTwo = false;

};

//==============================================================================
/** The stereo field in 3D, one shape per frequency band. Whatever the style, a
    band sits where it sits between the speakers, rises with its level, spreads
    as it decorrelates and changes colour when it goes out of phase.
    Drag to orbit, double-click to reset. */
class FieldView final : public juce::Component
{
public:
    FieldView (Ui& u, LoudnessMeter& m) : ui (u), meter (m)
    {
        setOpaque (true);
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }

    void advance (float dt)                     { phase += dt * 0.35f; }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "STEREO FIELD");

        // low-end verdict in the title row, so a wide bass is noticed at a glance
        const auto low = LowEnd::from (ui.engine);
        if (low.present)
        {
            const auto hz = juce::String (juce::roundToInt (ui.engine.getLowEndFrequency()));
            g.setFont (capsFont());
            g.setColour (low.state == LowEnd::mono ? t.dim : (low.state == LowEnd::outOfPhase ? t.hot : t.warn));
            g.drawText (low.state == LowEnd::mono ? "LOWS MONO <" + hz : (low.state == LowEnd::outOfPhase ? "LOWS OUT OF PHASE <" + hz : "LOWS WIDE <" + hz),
                        panel.reduced (12.0f, 9.0f).withTrimmedRight (22.0f).removeFromTop (12.0f), juce::Justification::centredRight, false);
        }

        auto area = panel.reduced (8.0f).withTrimmedTop (16.0f);
        const auto corrArea = area.removeFromBottom (36.0f);

        // camera
        const float yawNow = yaw + (ui.drift && ! dragging ? 0.16f * std::sin (phase) : 0.0f);
        cosYaw = std::cos (yawNow);  sinYaw = std::sin (yawNow);
        cosPitch = std::cos (pitch); sinPitch = std::sin (pitch);

        // Fit the scene to the panel whatever the orbit angle or aspect ratio:
        // project its bounding box with a unit lens, then scale and centre it.
        focal = 1.0f;
        centre = {};
        juce::Rectangle<float> box (project (-1.0f, 0.0f, -1.0f), project (1.0f, 0.0f, 1.0f));
        for (float x : { -1.0f, 1.0f })
            for (float y : { 0.0f, 0.8f })
                for (float z : { -1.0f, 1.0f })
                {
                    const auto p = project (x, y, z);
                    box = box.getUnion ({ p.x, p.y, 0.0f, 0.0f });
                }

        const auto fit = area.reduced (44.0f, 16.0f);
        focal = juce::jmin (fit.getWidth() / box.getWidth(), fit.getHeight() / box.getHeight());
        centre = { fit.getCentreX() - box.getCentreX() * focal, fit.getCentreY() + (-box.getCentreY()) * focal };

        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (area.toNearestInt());

            computeBands();

            switch (ui.fieldStyle)
            {
                case 1:  drawFloor (g); drawMesh (g);   drawLabels (g, false); break;
                case 2:  drawFloor (g); drawPins (g);   drawLabels (g, false); break;
                case 3:  drawArcs (g);                  drawLabels (g, true);  break;
                case 4:  drawFloor (g); drawGlass (g);  drawLabels (g, false); break;
                case 5:  drawFloor (g); drawBlocks (g); drawLabels (g, false); break;
                default: drawFloor (g); drawRidges (g); drawLabels (g, false); break;
            }
        }

        drawCorrelation (g, corrArea.reduced (8.0f, 0.0f));
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        dragging = true;
        dragYaw = yaw;
        dragPitch = pitch;
    }

    void mouseDrag (const juce::MouseEvent& ev) override
    {
        yaw   = juce::jlimit (-1.25f, 1.25f, dragYaw + (float) ev.getDistanceFromDragStartX() * 0.008f);
        pitch = juce::jlimit (0.12f, 1.35f, dragPitch + (float) ev.getDistanceFromDragStartY() * 0.006f);
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override             { dragging = false; }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        yaw = defaultYaw;
        pitch = defaultPitch;
        repaint();
    }

private:
    static constexpr int bands = SpectrumEngine::numBands;

    struct Band
    {
        float level, height, mid, inv, sigma, z;
        juce::Colour colour;
    };

    void computeBands()
    {
        const auto& t = ui.theme;
        const auto& e = ui.engine;

        for (int b = 0; b < bands; ++b)
        {
            auto& d = band[(size_t) b];
            const float mix = (float) b / (float) (bands - 1);
            const float corr = e.bandCorr[b], pan = e.bandPan[b];

            d.level  = e.bandLevel[b];
            d.height = std::pow (d.level, 1.8f) * 0.8f;
            d.z      = -1.0f + 2.0f * mix;
            d.mid    = pan * 0.88f;
            d.sigma  = 0.05f + 0.5f * juce::jlimit (0.0f, 1.0f, (1.0f - corr) * 0.5f) * (1.0f - std::abs (pan));
            d.inv    = 1.0f / (d.sigma * d.sigma * 2.0f);
            d.colour = t.a.interpolatedWith (t.b, mix);
            if (corr < 0.0f)
                d.colour = d.colour.interpolatedWith (t.hot, juce::jmin (1.0f, -corr * 1.5f));
        }
    }

    static float profile (const Band& d, float x) noexcept
    {
        return d.height * std::exp (-(x - d.mid) * (x - d.mid) * d.inv);
    }

    /** One band's ridge as a polyline. Stretches lying flat on the floor are
        straight lines in any view, so their inner points are left out. */
    void buildRidge (const Band& d, int steps)
    {
        const float flat = 0.0015f;
        bool started = false;
        path.clear();
        float previous = 0.0f, current = profile (d, -1.0f);
        for (int j = 0; j <= steps; ++j)
        {
            const float x = -1.0f + 2.0f * (float) j / (float) steps;
            const float next = j < steps ? profile (d, -1.0f + 2.0f * (float) (j + 1) / (float) steps) : 0.0f;
            const bool keep = j == 0 || j == steps || current > flat || previous > flat || next > flat;
            if (keep)
            {
                const auto p = project (x, current, d.z);
                if (started) path.lineTo (p); else path.startNewSubPath (p);
                started = true;
            }
            previous = current;
            current = next;
        }
    }

    void drawFloor (juce::Graphics& g) const
    {
        juce::Path floor;
        floor.startNewSubPath (project (-1.0f, 0.0f, -1.0f));
        floor.lineTo (project (1.0f, 0.0f, -1.0f));
        floor.lineTo (project (1.0f, 0.0f, 1.0f));
        floor.lineTo (project (-1.0f, 0.0f, 1.0f));
        floor.closeSubPath();
        floor.startNewSubPath (project (0.0f, 0.0f, -1.0f));
        floor.lineTo (project (0.0f, 0.0f, 1.0f));
        g.setColour (ui.theme.line.withAlpha (0.8f));
        g.strokePath (floor, juce::PathStrokeType (1.0f));
    }

    /** Ridgelines: each band is a filled silhouette that hides what is behind it. */
    void drawRidges (juce::Graphics& g)
    {
        constexpr int steps = 48;

        for (int b = bands - 1; b >= 0; --b)   // painter's order: far to near
        {
            const auto& d = band[(size_t) b];

            if (d.height < 0.004f)
            {
                g.setColour (d.colour.withAlpha (0.16f));
                g.drawLine ({ project (-1.0f, 0.0f, d.z), project (1.0f, 0.0f, d.z) }, 1.0f);
                continue;
            }

            buildRidge (d, steps);

            // opaque: hides what is behind and is the cheapest fill to draw
            g.setColour (ui.theme.panel.interpolatedWith (d.colour, 0.07f + 0.10f * d.level));
            g.fillPath (path);
            strokeBand (g, d);
        }
    }

    /** Wireframe terrain: the same surface, see-through, with lines running front to back. */
    void drawMesh (juce::Graphics& g)
    {
        constexpr int steps = 32;
        std::array<juce::Point<float>, (size_t) (bands * (steps + 1))> grid;

        for (int b = 0; b < bands; ++b)
            for (int j = 0; j <= steps; ++j)
            {
                const float x = -1.0f + 2.0f * (float) j / (float) steps;
                grid[(size_t) (b * (steps + 1) + j)] = project (x, profile (band[(size_t) b], x), band[(size_t) b].z);
            }

        path.clear();
        for (int j = 0; j <= steps; j += 2)
            for (int b = 0; b < bands; ++b)
            {
                const auto p = grid[(size_t) (b * (steps + 1) + j)];
                if (b == 0) path.startNewSubPath (p); else path.lineTo (p);
            }
        g.setColour (ui.theme.a.interpolatedWith (ui.theme.b, 0.5f).withAlpha (0.22f));
        g.strokePath (path, juce::PathStrokeType (1.0f));

        for (int b = bands - 1; b >= 0; --b)
        {
            path.clear();
            for (int j = 0; j <= steps; ++j)
            {
                const auto p = grid[(size_t) (b * (steps + 1) + j)];
                if (j == 0) path.startNewSubPath (p); else path.lineTo (p);
            }
            strokeBand (g, band[(size_t) b]);
        }
    }

    /** Pins: a stem and a dot where each band sits, standing on a bar as wide as the band. */
    void drawPins (juce::Graphics& g)
    {
        for (int b = bands - 1; b >= 0; --b)
        {
            const auto& d = band[(size_t) b];
            g.setColour (d.colour.withAlpha (0.13f));
            g.drawLine ({ project (-1.0f, 0.0f, d.z), project (1.0f, 0.0f, d.z) }, 1.0f);

            if (d.height < 0.004f)
                continue;

            const float alpha = 0.3f + 0.7f * d.level;
            const float left = juce::jmax (-1.0f, d.mid - d.sigma), right = juce::jmin (1.0f, d.mid + d.sigma);
            g.setColour (d.colour.withAlpha (0.55f * alpha));
            g.drawLine ({ project (left, 0.0f, d.z), project (right, 0.0f, d.z) }, 2.5f);

            const auto base = project (d.mid, 0.0f, d.z), top = project (d.mid, d.height, d.z);
            g.setColour (d.colour.withAlpha (0.6f * alpha));
            g.drawLine ({ base, top }, 1.0f);

            const float radius = 2.0f + 3.0f * d.level;
            if (ui.glow && d.level > 0.25f)
            {
                g.setColour (d.colour.withAlpha (0.16f * alpha));
                g.fillEllipse (juce::Rectangle<float> (radius * 4.5f, radius * 4.5f).withCentre (top));
            }
            g.setColour (d.colour.withAlpha (alpha));
            g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (top));
        }
    }

    /** Arcs: the listener sits at the front centre, bass close and air far away;
        each band is an arc from hard left, round the front, to hard right. */
    static void arcPoint (float u, float radius, float& x, float& z) noexcept
    {
        const float angle = (u + 1.0f) * juce::MathConstants<float>::halfPi;
        x = -radius * std::cos (angle);
        z = -1.0f + 2.0f * radius * std::sin (angle);
    }

    static float arcRadius (float mix) noexcept            { return 0.14f + 0.86f * mix; }

    void drawArcs (juce::Graphics& g)
    {
        constexpr int steps = 48;
        float x, z;

        path.clear();
        for (int j = 0; j <= steps; ++j)
        {
            arcPoint (-1.0f + 2.0f * (float) j / (float) steps, 1.0f, x, z);
            if (j == 0) path.startNewSubPath (project (x, 0.0f, z)); else path.lineTo (project (x, 0.0f, z));
        }
        path.closeSubPath();
        path.startNewSubPath (project (0.0f, 0.0f, -1.0f));
        path.lineTo (project (0.0f, 0.0f, 1.0f));
        g.setColour (ui.theme.line.withAlpha (0.8f));
        g.strokePath (path, juce::PathStrokeType (1.0f));

        for (int b = bands - 1; b >= 0; --b)
        {
            const auto& d = band[(size_t) b];
            const float radius = arcRadius ((float) b / (float) (bands - 1));
            juce::Path base;
            path.clear();

            for (int j = 0; j <= steps; ++j)
            {
                const float u = -1.0f + 2.0f * (float) j / (float) steps;
                arcPoint (u, radius, x, z);
                const auto low = project (x, 0.0f, z), high = project (x, profile (d, u), z);
                if (j == 0) { path.startNewSubPath (high); base.startNewSubPath (low); }
                else        { path.lineTo (high);          base.lineTo (low); }
            }

            g.setColour (d.colour.withAlpha (0.14f));
            g.strokePath (base, juce::PathStrokeType (1.0f));

            if (d.height >= 0.004f)
                strokeBand (g, d);
        }
    }

    /** Glass: the ridges as see-through sheets, so nothing hides behind the bass. */
    void drawGlass (juce::Graphics& g)
    {
        constexpr int steps = 48;

        for (int b = bands - 1; b >= 0; --b)
        {
            const auto& d = band[(size_t) b];

            if (d.height < 0.004f)
            {
                g.setColour (d.colour.withAlpha (0.12f));
                g.drawLine ({ project (-1.0f, 0.0f, d.z), project (1.0f, 0.0f, d.z) }, 1.0f);
                continue;
            }

            buildRidge (d, steps);

            g.setColour (d.colour.withAlpha (0.05f + 0.20f * d.level));
            g.fillPath (path);
            g.setColour (d.colour.withAlpha (0.25f + 0.6f * d.level));
            g.strokePath (path, juce::PathStrokeType (1.0f, juce::PathStrokeType::beveled));
        }
    }

    /** Blocks: a slab per band, as wide as the band is spread and as tall as it is loud. */
    void drawBlocks (juce::Graphics& g)
    {
        const float depth = 1.0f / (float) (bands - 1);   // half the spacing between bands

        for (int b = bands - 1; b >= 0; --b)
        {
            const auto& d = band[(size_t) b];

            if (d.height < 0.004f)
            {
                g.setColour (d.colour.withAlpha (0.16f));
                g.drawLine ({ project (-1.0f, 0.0f, d.z), project (1.0f, 0.0f, d.z) }, 1.0f);
                continue;
            }

            const float l = juce::jmax (-1.0f, d.mid - d.sigma), r = juce::jmin (1.0f, d.mid + d.sigma);
            const float alpha = 0.3f + 0.7f * d.level;

            juce::Path top;
            top.startNewSubPath (project (l, d.height, d.z));
            top.lineTo (project (r, d.height, d.z));
            top.lineTo (project (r, d.height, d.z + depth));
            top.lineTo (project (l, d.height, d.z + depth));
            top.closeSubPath();

            path.clear();
            path.startNewSubPath (project (l, 0.0f, d.z));
            path.lineTo (project (l, d.height, d.z));
            path.lineTo (project (r, d.height, d.z));
            path.lineTo (project (r, 0.0f, d.z));
            path.closeSubPath();

            g.setColour (ui.theme.panel.withAlpha (0.93f));   // hide what is behind
            g.fillPath (path);
            g.fillPath (top);

            g.setColour (d.colour.withAlpha (0.30f + 0.45f * d.level));
            g.fillPath (top);
            g.setColour (d.colour.withAlpha (0.10f + 0.22f * d.level));
            g.fillPath (path);
            g.setColour (d.colour.withAlpha (alpha));
            g.strokePath (path, juce::PathStrokeType (1.0f + 0.5f * d.level));
        }
    }

    /** Strokes `path` as one band's outline. */
    void strokeBand (juce::Graphics& g, const Band& d)
    {
        const float alpha = 0.3f + 0.7f * d.level;
        if (ui.glow && d.level > 0.25f)
        {
            g.setColour (d.colour.withAlpha (0.14f * alpha));
            g.strokePath (path, juce::PathStrokeType (4.5f, juce::PathStrokeType::beveled));
        }
        g.setColour (d.colour.withAlpha (alpha));
        g.strokePath (path, juce::PathStrokeType (1.0f + 0.7f * d.level, juce::PathStrokeType::beveled));
    }

    void drawLabels (juce::Graphics& g, bool arcs) const
    {
        g.setFont (capsFont());
        g.setColour (ui.theme.dim);
        const std::pair<float, const char*> marks[] = { { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } };

        if (arcs)
        {
            label (g, "L", project (-1.13f, 0.0f, -1.0f));
            label (g, "C", project (0.0f, 0.0f, 1.14f));
            label (g, "R", project (1.13f, 0.0f, -1.0f));
            for (auto [hz, text] : marks)
                label (g, text, project (arcRadius (bandPosition (hz)), 0.0f, -1.13f));
            return;
        }

        label (g, "L", project (-1.0f, 0.0f, -1.14f));
        label (g, "C", project (0.0f, 0.0f, -1.14f));
        label (g, "R", project (1.0f, 0.0f, -1.14f));

        const float labelX = sinYaw > 0.0f ? -1.13f : 1.13f;   // keep them on the far side
        for (auto [hz, text] : marks)
            label (g, text, project (labelX, 0.0f, -1.0f + 2.0f * bandPosition (hz)));
    }

    /** 0..1 position of a frequency along the band axis. */
    static float bandPosition (float hz) noexcept
    {
        return (float) bands * std::log (hz / 30.0f) / std::log (600.0f) / (float) (bands - 1);
    }

    juce::Point<float> project (float x, float y, float z) const noexcept
    {
        const float x1 = x * cosYaw - z * sinYaw;
        const float z1 = x * sinYaw + z * cosYaw;
        const float y2 = y * cosPitch + z1 * sinPitch;
        const float z2 = z1 * cosPitch - y * sinPitch;
        const float s = focal / (z2 + 4.6f);
        return { centre.x + x1 * s, centre.y - y2 * s };
    }

    static void label (juce::Graphics& g, const char* text, juce::Point<float> p)
    {
        g.drawText (text, juce::Rectangle<float> (40.0f, 12.0f).withCentre (p), juce::Justification::centred, false);
    }

    void drawCorrelation (juce::Graphics& g, juce::Rectangle<float> r) const
    {
        const auto& t = ui.theme;
        const float corr = meter.correlation.load (std::memory_order_relaxed);

        g.setFont (capsFont());
        g.setColour (t.dim);
        g.drawText ("PHASE", r.removeFromLeft (48.0f), juce::Justification::centredLeft, false);

        g.setFont (uiFont (12.0f));
        g.setColour (corr < 0.0f ? t.hot : t.text);
        g.drawText ((corr >= 0.0f ? "+" : "") + juce::String (corr, 2), r.removeFromRight (44.0f),
                    juce::Justification::centredRight, false);

        const auto track = r.reduced (6.0f, 0.0f).withSizeKeepingCentre (r.getWidth() - 12.0f, 3.0f);
        g.setColour (t.line);
        g.fillRoundedRectangle (track, 1.5f);

        const float cx = track.getCentreX();
        const float x = cx + corr * track.getWidth() * 0.5f;
        g.setColour (corr < 0.0f ? t.hot : t.a);
        g.fillRoundedRectangle (juce::Rectangle<float> (juce::jmin (cx, x), track.getY(), std::abs (x - cx), track.getHeight()), 1.5f);
        g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ x, track.getCentreY() }));

        g.setColour (t.dim);
        g.fillRect (cx - 0.5f, track.getY() - 4.0f, 1.0f, 11.0f);
    }

    static constexpr float defaultYaw = -0.34f, defaultPitch = 0.46f;

    Ui& ui;
    LoudnessMeter& meter;
    float yaw = defaultYaw, pitch = defaultPitch, dragYaw = 0.0f, dragPitch = 0.0f, phase = 0.0f;
    float cosYaw = 1.0f, sinYaw = 0.0f, cosPitch = 1.0f, sinPitch = 0.0f, focal = 100.0f;
    juce::Point<float> centre;
    std::array<Band, (size_t) bands> band;
    juce::Path path;
    bool dragging = false;
};

//==============================================================================
/** Slim true-peak meters for left and right, with the held maximum. */
class LevelView final : public juce::Component,
                        public juce::TooltipClient
{
public:
    LevelView (Ui& u, LoudnessMeter& m) : ui (u), meter (m)    { setOpaque (true); }

    juce::String getTooltip() override         { return ui.tooltips ? help::panel (pLevels) : ""; }

    /** Repaints only when a bar moved by a visible amount. */
    void refresh()
    {
        const float l = meter.peakDb[0].load (std::memory_order_relaxed);
        const float r = meter.peakDb[1].load (std::memory_order_relaxed);
        const float h = meter.truePeakMax.load (std::memory_order_relaxed);

        if (std::abs (l - shown[0]) > 0.15f || std::abs (r - shown[1]) > 0.15f || std::abs (h - shown[2]) > 0.05f)
        {
            shown[0] = l; shown[1] = r; shown[2] = h;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        auto area = panel.reduced (0.0f, 10.0f);

        g.setFont (capsFont (9.0f));
        g.setColour (t.dim);
        auto labels = area.removeFromBottom (12.0f);
        const float barW = juce::jlimit (5.0f, 18.0f, panel.getWidth() * 0.14f), gap = barW;
        const float x0 = area.getCentreX() - barW - gap * 0.5f;

        const juce::ColourGradient fill (t.a, 0.0f, area.getBottom(), t.b, 0.0f, area.getY(), false);

        for (int ch = 0; ch < 2; ++ch)
        {
            const auto bar = juce::Rectangle<float> (x0 + (float) ch * (barW + gap), area.getY(), barW, area.getHeight() - 6.0f);
            g.setColour (t.line.withAlpha (0.7f));
            g.fillRoundedRectangle (bar, 2.5f);

            const float y = yFor (bar, shown[ch]);
            if (y < bar.getBottom() - 0.5f)
            {
                g.setGradientFill (fill);
                g.fillRoundedRectangle (bar.withTop (y), 2.5f);

                const float hotY = yFor (bar, -1.0f);
                if (y < hotY)
                {
                    g.setColour (t.hot);
                    g.fillRoundedRectangle (bar.withTop (y).withBottom (hotY), 2.5f);
                }
            }

            g.setColour (t.dim);
            g.drawText (ch == 0 ? "L" : "R", juce::Rectangle<float> (bar.getCentreX() - 6.0f, labels.getY(), 12.0f, 12.0f),
                        juce::Justification::centred, false);
        }

        if (shown[2] > -60.0f)
        {
            const auto span = juce::Rectangle<float> (x0, area.getY(), barW * 2.0f + gap, area.getHeight() - 6.0f);
            g.setColour (shown[2] > -1.0f ? t.hot : t.text);
            g.fillRect (span.getX() - 2.0f, yFor (span, shown[2]) - 0.75f, span.getWidth() + 4.0f, 1.5f);
        }
    }

private:
    static float yFor (juce::Rectangle<float> bar, float db)
    {
        return bar.getY() + bar.getHeight() * juce::jlimit (0.0f, 1.0f, (3.0f - db) / 63.0f);   // +3 .. -60 dB
    }

    Ui& ui;
    LoudnessMeter& meter;
    float shown[3] = { -200.0f, -200.0f, -200.0f };
};

//==============================================================================
/** Two minutes of short-term (bold) and momentary (faint) loudness against the target. */
class HistoryView final : public juce::Component
{
public:
    HistoryView (Ui& u, LoudnessMeter& m) : ui (u), meter (m)   { setOpaque (true); }

    void refresh()
    {
        const auto count = meter.historyCount.load (std::memory_order_acquire);
        if (count != shownCount)
        {
            shownCount = count;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "LOUDNESS HISTORY");

        const auto plot = panel.withTrimmedLeft (38.0f).withTrimmedRight (12.0f).withTrimmedTop (28.0f).withTrimmedBottom (12.0f);
        constexpr float top = 0.0f, bottom = -48.0f;
        auto yFor = [&] (float lufs) { return plot.getY() + plot.getHeight() * juce::jlimit (0.0f, 1.0f, (top - lufs) / (top - bottom)); };

        g.setFont (uiFont (10.0f));
        for (float lufs = top; lufs >= bottom; lufs -= 12.0f)
        {
            const float y = std::round (yFor (lufs));
            g.setColour (t.line.withAlpha (0.75f));
            g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
            g.setColour (t.dim);
            g.drawText (juce::String (juce::roundToInt (lufs)), juce::Rectangle<float> (panel.getX(), y - 6.0f, 28.0f, 12.0f),
                        juce::Justification::centredRight, false);
        }

        g.setColour (t.dim);
        g.setFont (capsFont());
        drawCornerNote (g, panel, t, "2 MIN");

        // target
        const float ty = yFor (ui.targetLufs);
        const float dashes[] = { 4.0f, 4.0f };
        g.setColour (t.a.withAlpha (0.55f));
        g.drawDashedLine ({ plot.getX(), ty, plot.getRight(), ty }, dashes, 2, 1.0f);

        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (plot.expanded (0.0f, 2.0f).toNearestInt());

        buildLine (meter.historyM, plot, yFor);
        g.setColour (t.b.withAlpha (0.45f));
        g.strokePath (line, juce::PathStrokeType (1.0f));

        buildLine (meter.historyS, plot, yFor);
        if (! line.isEmpty())
        {
            g.setGradientFill (juce::ColourGradient (t.a, plot.getX(), 0.0f, t.b, plot.getRight(), 0.0f, false));
            g.strokePath (line, juce::PathStrokeType (1.6f, juce::PathStrokeType::beveled));
        }
    }

private:
    template <typename YFor>
    void buildLine (const std::array<std::atomic<float>, LoudnessMeter::historySize>& data,
                    juce::Rectangle<float> plot, YFor&& yFor)
    {
        constexpr int n = LoudnessMeter::historySize;
        line.clear();
        bool open = false;

        for (int i = 0; i < n; ++i)
        {
            const int64_t entry = (int64_t) shownCount - n + i;
            if (entry < 0)
                continue;

            const float v = data[(size_t) (entry % n)].load (std::memory_order_relaxed);
            if (v < -60.0f)
            {
                open = false;
                continue;
            }

            const float x = plot.getX() + plot.getWidth() * (float) i / (float) (n - 1);
            if (open) line.lineTo (x, yFor (v));
            else      line.startNewSubPath (x, yFor (v));
            open = true;
        }
    }

    Ui& ui;
    LoudnessMeter& meter;
    juce::Path line;
    uint32_t shownCount = 0;
};

//==============================================================================
/** Scrolling waveform coloured by frequency content, as DJ software draws it:
    red where the lows dominate, green for mids, blue for highs, and blends in
    between (a kick with a hi-hat on top reads magenta). Newest audio on the right. */
class WaveformView final : public juce::Component
{
public:
    WaveformView (Ui& u, WaveformHistory& w) : ui (u), wave (w)   { setOpaque (true); }

    /** Repaints when new slices arrived, unless everything on screen is silence. */
    void refresh()
    {
        const auto count = wave.count.load (std::memory_order_acquire);
        if (count == shownCount)
            return;

        for (uint32_t i = juce::jmax (shownCount, count - juce::jmin (count, (uint32_t) WaveformHistory::size)); i != count; ++i)
            silentRun = wave.read (i).peak > 0.0f ? 0 : silentRun + 1;

        shownCount = count;
        if (silentRun <= WaveformHistory::size + 2)
            repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "WAVEFORM");

        drawCornerNote (g, panel, t, "17 S");

        const auto plot = panel.withTrimmedLeft (12.0f).withTrimmedRight (12.0f).withTrimmedTop (26.0f).withTrimmedBottom (8.0f);
        if (plot.getWidth() < 4.0f || plot.getHeight() < 4.0f)
            return;

        const float cy = plot.getCentreY(), half = plot.getHeight() * 0.5f;
        g.setColour (t.line.withAlpha (0.75f));
        g.fillRect (plot.getX(), cy - 0.5f, plot.getWidth(), 1.0f);

        constexpr int n = WaveformHistory::size;
        const int columns = (int) plot.getWidth();
        const auto count = shownCount;

        for (int x = 0; x < columns; ++x)
        {
            // slices covered by this pixel column; the loudest one sets height and colour
            const int first = x * n / columns, last = juce::jmax (first + 1, (x + 1) * n / columns);
            WaveformHistory::Slice loudest { 0.0f, 0.0f, 0.0f, 0.0f };

            for (int k = first; k < last; ++k)
            {
                const int64_t index = (int64_t) count - n + k;
                if (index < 0)
                    continue;
                const auto s = wave.read ((uint32_t) index);
                if (s.peak > loudest.peak)
                    loudest = s;
            }

            if (loudest.peak <= 0.0f)
                continue;

            const float h = juce::jmax (0.5f, half * std::pow (loudest.peak, 0.8f));
            g.setColour (colourFor (loudest));
            g.fillRect (plot.getX() + (float) x, cy - h, 1.0f, h * 2.0f);
        }
    }

private:
    juce::Colour colourFor (const WaveformHistory::Slice& s) const
    {
        const auto& t = ui.theme;
        if (ui.waveTheme)
        {
            const float sum = s.low + s.mid + s.high;
            return t.a.interpolatedWith (t.b, sum > 0.0f ? juce::jlimit (0.0f, 1.0f, (0.5f * s.mid + s.high) / sum * 1.4f) : 0.0f);
        }

        // Squaring pulls the dominant band forward so mixed material does not
        // wash out to white; the small floor stops pure tones looking harsh.
        auto channel = [] (float v) { return (juce::uint8) juce::roundToInt (38.0f + 217.0f * v * v * v); };
        return juce::Colour (channel (s.low), channel (s.mid), channel (s.high));
    }

    Ui& ui;
    WaveformHistory& wave;
    uint32_t shownCount = 0;
    int silentRun = 0;
};

//==============================================================================
/** Triggered oscilloscope. The trace locks to a rising zero crossing so a
    steady tone stands still. Follows the spectrum's channel mode: the sum, or
    left / right, or mid / side as two traces. */
class ScopeView final : public juce::Component
{
public:
    explicit ScopeView (Ui& u) : ui (u)         { setOpaque (true); }

    float windowMs = 20.0f;
    double sampleRate = 48000.0;

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto& e = ui.engine;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "OSCILLOSCOPE");
        drawCornerNote (g, panel, t, juce::String (juce::roundToInt (windowMs)) + " MS");

        const auto plot = panel.withTrimmedLeft (12.0f).withTrimmedRight (12.0f).withTrimmedTop (28.0f).withTrimmedBottom (10.0f);
        if (plot.getWidth() < 8.0f || plot.getHeight() < 8.0f)
            return;

        const float cy = plot.getCentreY(), half = plot.getHeight() * 0.5f;
        g.setColour (t.line.withAlpha (0.75f));
        g.fillRect (plot.getX(), cy - 0.5f, plot.getWidth(), 1.0f);
        g.setColour (t.line.withAlpha (0.35f));
        for (float level : { -1.0f, -0.5f, 0.5f, 1.0f })
            g.fillRect (plot.getX(), cy - level * half - 0.5f, plot.getWidth(), 1.0f);

        // newest samples, plus some extra before them to look for a trigger point in
        const int n = juce::jlimit (64, 4096, juce::roundToInt (windowMs * 0.001 * sampleRate));
        const int search = juce::jmin (2048, SpectrumEngine::maxLatest - n);
        e.copyLatest (a, b, n + search);

        const auto mode = e.getMode();
        for (int i = 0; i < n + search; ++i)
        {
            const float l = a[i], r = b[i];
            if (mode != SpectrumEngine::leftRight)
            {
                a[i] = (l + r) * 0.5f;
                b[i] = (l - r) * 0.5f;
            }
        }

        int offset = search;
        for (int i = search; i >= 1; --i)
            if (a[i - 1] < 0.0f && a[i] >= 0.0f)
            {
                offset = i;
                break;
            }

        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (plot.expanded (0.0f, 2.0f).toNearestInt());

        if (e.hasSecondCurve())
        {
            buildTrace (b + offset, n, plot);
            g.setColour (t.b.withAlpha (0.85f));
            g.strokePath (trace, juce::PathStrokeType (1.2f));
        }

        buildTrace (a + offset, n, plot);
        const juce::ColourGradient sweep (t.a, plot.getX(), 0.0f, t.b, plot.getRight(), 0.0f, false);
        const bool two = e.hasSecondCurve();
        if (ui.glow)
        {
            if (two) g.setColour (t.a.withAlpha (0.13f)); else g.setGradientFill (faded (sweep, 0.13f));
            g.strokePath (trace, juce::PathStrokeType (4.5f, juce::PathStrokeType::beveled));
        }
        if (two) g.setColour (t.a); else g.setGradientFill (sweep);
        g.strokePath (trace, juce::PathStrokeType (1.4f, juce::PathStrokeType::beveled));
    }

private:
    void buildTrace (const float* x, int n, juce::Rectangle<float> plot)
    {
        trace.clear();
        const float cy = plot.getCentreY(), half = plot.getHeight() * 0.5f;
        auto yFor = [=] (float v) { return cy - juce::jlimit (-1.05f, 1.05f, v) * half; };
        const int columns = juce::jmax (2, (int) plot.getWidth());

        if (n <= columns * 2)
        {
            for (int i = 0; i < n; ++i)
            {
                const float px = plot.getX() + plot.getWidth() * (float) i / (float) (n - 1);
                if (i == 0) trace.startNewSubPath (px, yFor (x[i])); else trace.lineTo (px, yFor (x[i]));
            }
            return;
        }

        for (int c = 0; c < columns; ++c)   // more samples than pixels: draw each column's extent
        {
            const int first = c * n / columns, last = juce::jmax (first + 1, (c + 1) * n / columns);
            float lo = x[first], hi = x[first];
            for (int i = first + 1; i < last; ++i)
            {
                lo = juce::jmin (lo, x[i]);
                hi = juce::jmax (hi, x[i]);
            }
            const float px = plot.getX() + (float) c;
            if (c == 0) trace.startNewSubPath (px, yFor (lo)); else trace.lineTo (px, yFor (lo));
            trace.lineTo (px, yFor (hi));
        }
    }

    Ui& ui;
    juce::Path trace;
    float a[SpectrumEngine::maxLatest], b[SpectrumEngine::maxLatest];
};

//==============================================================================
/** Scrolling heat map: frequency across, time running downwards (newest at the
    top), level as colour. About 13 seconds of history. */
class SpectrogramView final : public juce::Component
{
public:
    explicit SpectrogramView (Ui& u) : ui (u)   { setOpaque (true); }

    void invalidate()                           { image = {}; repaint(); }

    /** Called once per analysis frame. */
    void advance (float dt)
    {
        const auto& e = ui.engine;
        for (int i = 0; i < SpectrumEngine::numPoints; ++i)
            rowMax[i] = juce::jmax (rowMax[i], e.curveA[i]);

        rowTime += dt;
        if (rowTime >= rowSeconds)
        {
            rowTime = 0.0f;
            writeRow();
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "SPECTROGRAM");
        drawCornerNote (g, panel, t, "13 S");

        const auto plot = panel.withTrimmedLeft (12.0f).withTrimmedRight (12.0f).withTrimmedTop (28.0f).withTrimmedBottom (22.0f);
        if (plot.getWidth() < 8.0f || plot.getHeight() < 8.0f)
            return;

        g.setFont (uiFont (10.0f));
        g.setColour (t.dim);
        for (auto [hz, text] : { std::pair<float, const char*> { 50.0f, "50" }, { 100.0f, "100" }, { 200.0f, "200" }, { 500.0f, "500" },
                                 { 1000.0f, "1k" }, { 2000.0f, "2k" }, { 5000.0f, "5k" }, { 10000.0f, "10k" } })
        {
            const float x = plot.getX() + plot.getWidth() * std::log (hz / SpectrumEngine::minFreq)
                                                          / std::log (SpectrumEngine::maxFreq / SpectrumEngine::minFreq);
            g.drawText (text, juce::Rectangle<float> (x - 20.0f, plot.getBottom() + 5.0f, 40.0f, 12.0f), juce::Justification::centred, false);
        }

        if (image.isNull())
            return;

        const auto area = plot.toNearestInt();
        const int firstRows = rows - top;
        const int split = area.getHeight() * firstRows / rows;

        // The history is already stored at display resolution, so a plain
        // nearest-pixel draw looks the same as smooth resampling and costs far less.
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        g.drawImage (image, area.getX(), area.getY(), area.getWidth(), split, 0, top, width, firstRows);
        if (top > 0)
            g.drawImage (image, area.getX(), area.getY() + split, area.getWidth(), area.getHeight() - split, 0, 0, width, top);
    }

private:
    static constexpr int   rows = 256;
    static constexpr int   width = 1024;   // columns per row, interpolated from the display points
    static constexpr float rowSeconds = 0.05f;

    void writeRow()
    {
        constexpr int n = SpectrumEngine::numPoints;

        if (image.isNull())
        {
            image = juce::Image (juce::Image::RGB, width, rows, false);
            image.clear (image.getBounds(), ui.theme.panel);
            top = 0;

            // quiet -> loud: panel, deep accent, accent, near-text
            const auto& t = ui.theme;
            juce::ColourGradient map (t.panel, 0.0f, 0.0f, t.a.interpolatedWith (t.text, 0.75f), 1.0f, 0.0f, false);
            map.addColour (0.30, t.b.interpolatedWith (t.panel, 0.55f));
            map.addColour (0.58, t.b);
            map.addColour (0.84, t.a);
            for (int i = 0; i < 256; ++i)
                colourMap[(size_t) i] = map.getColourAtPosition ((double) i / 255.0);
        }

        // The newest row is always `top`; older rows follow, wrapping round.
        top = (top + rows - 1) % rows;
        juce::Image::BitmapData row (image, 0, top, width, 1, juce::Image::BitmapData::writeOnly);

        for (int x = 0; x < width; ++x)
        {
            const float pos = (float) x * (float) (n - 1) / (float) (width - 1);
            const int i = juce::jmin (n - 2, (int) pos);
            const float db = rowMax[i] + (rowMax[i + 1] - rowMax[i]) * (pos - (float) i);

            // stretch the useful part of the range so quiet and loud separate clearly
            float v = juce::jlimit (0.0f, 1.0f, (1.0f + db / ui.rangeDb - 0.28f) / 0.52f);
            v = v * v * (3.0f - 2.0f * v);
            row.setPixelColour (x, 0, colourMap[(size_t) juce::roundToInt (v * 255.0f)]);
        }
        std::fill (std::begin (rowMax), std::end (rowMax), SpectrumEngine::floorDb);
    }

    Ui& ui;
    juce::Image image;
    std::array<juce::Colour, 256> colourMap;
    float rowMax[SpectrumEngine::numPoints] = {};
    float rowTime = 0.0f;
    int top = 0;
};

//==============================================================================
/** A pair of classic needle VU meters. 0 VU is a sine at the reference level
    (-18 dBFS by default); the scale and the ~300 ms needle follow the analogue
    standard, so it reads perceived level, not peaks. */
class VuView final : public juce::Component,
                     public juce::TooltipClient
{
public:
    VuView (Ui& u, LoudnessMeter& m) : ui (u), meter (m)   { setOpaque (true); }

    juce::String getTooltip() override         { return ui.tooltips ? help::panel (pVu) : ""; }

    float referenceDb = -18.0f;

    void invalidate()                           { face = {}; repaint(); }
    void resized() override                     { face = {}; }

    void refresh (float dt)
    {
        const float coef = 1.0f - std::exp (-dt / 0.03f);
        bool moved = false;

        for (int ch = 0; ch < 2; ++ch)
        {
            // a sine's RMS sits 3 dB under its peak, and the reference is a sine level
            const float target = juce::jlimit (-40.0f, 6.0f, meter.vuDb[ch].load (std::memory_order_relaxed) + 3.01f - referenceDb);
            needle[ch] += (target - needle[ch]) * coef;
            moved = moved || std::abs (fraction (needle[ch]) - fraction (shown[ch])) > 0.002f;
        }

        if (moved)
        {
            shown[0] = needle[0];
            shown[1] = needle[1];
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (face.isNull() || ! juce::approximatelyEqual (scale, faceScale))
            renderFace (scale);

        g.drawImage (face, getLocalBounds().toFloat());

        const auto& t = ui.theme;
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto d = dial (ch);
            const auto geo = geometry (d);

            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (d.reduced (1.0f).toNearestInt());

            const float angle = angleFor (shown[ch]);
            const auto tip = geo.point (angle, geo.radius * 0.95f);
            g.setColour (shown[ch] > 0.0f ? t.hot : t.text);
            g.drawLine ({ geo.pivot, tip }, 1.8f);
            g.setColour (t.text);
            g.fillEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre (geo.pivot));
        }
    }

private:
    struct Geometry
    {
        juce::Point<float> pivot;
        float radius = 10.0f;
        juce::Point<float> point (float angle, float r) const   { return { pivot.x + r * std::sin (angle), pivot.y - r * std::cos (angle) }; }
    };

    static constexpr float sweep = 0.82f;   // radians either side of straight up

    /** Needle position 0..1. Linear in voltage, as on a real VU scale. */
    static float fraction (float vu) noexcept
    {
        const float lo = 0.1f, hi = 1.41254f;   // -20 VU and +3 VU as voltage ratios
        return juce::jlimit (-0.04f, 1.03f, (std::pow (10.0f, vu / 20.0f) - lo) / (hi - lo));
    }

    static float angleFor (float vu) noexcept   { return -sweep + 2.0f * sweep * fraction (vu); }

    juce::Rectangle<float> dial (int channel) const
    {
        auto area = getLocalBounds().toFloat().reduced (4.0f).reduced (8.0f).withTrimmedTop (18.0f);
        if (area.getWidth() >= area.getHeight() * 1.3f)
        {
            const float w = (area.getWidth() - 8.0f) * 0.5f;
            return area.withWidth (w).translated (channel == 0 ? 0.0f : w + 8.0f, 0.0f);
        }
        const float h = (area.getHeight() - 8.0f) * 0.5f;
        return area.withHeight (h).translated (0.0f, channel == 0 ? 0.0f : h + 8.0f);
    }

    static Geometry geometry (juce::Rectangle<float> d)
    {
        Geometry geo;
        geo.radius = juce::jmax (20.0f, juce::jmin (d.getWidth() * 0.44f / std::sin (sweep), d.getHeight() - 44.0f));
        geo.pivot = { d.getCentreX(), d.getY() + 30.0f + geo.radius };
        return geo;
    }

    void renderFace (float scale)
    {
        faceScale = scale;
        face = juce::Image (juce::Image::RGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)),
                            juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), false);
        juce::Graphics g (face);
        g.addTransform (juce::AffineTransform::scale (scale));

        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "VU");
        drawCornerNote (g, panel, t, "0 VU = " + juce::String (juce::roundToInt (referenceDb)) + " DBFS");

        for (int ch = 0; ch < 2; ++ch)
        {
            const auto d = dial (ch);
            const auto geo = geometry (d);
            if (d.getWidth() < 40.0f || d.getHeight() < 40.0f)
                continue;

            g.setColour (t.bg.withAlpha (0.55f));
            g.fillRoundedRectangle (d, 6.0f);
            g.setColour (t.line.withAlpha (0.8f));
            g.drawRoundedRectangle (d.reduced (0.5f), 6.0f, 1.0f);

            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (d.reduced (1.0f).toNearestInt());

            const float arc = geo.radius * 0.84f;
            juce::Path normal, over;
            normal.addCentredArc (geo.pivot.x, geo.pivot.y, arc, arc, 0.0f, angleFor (-20.0f), angleFor (0.0f), true);
            over.addCentredArc (geo.pivot.x, geo.pivot.y, arc, arc, 0.0f, angleFor (0.0f), angleFor (3.0f), true);
            g.setColour (t.dim);
            g.strokePath (normal, juce::PathStrokeType (1.5f));
            g.setColour (t.hot);
            g.strokePath (over, juce::PathStrokeType (3.5f));

            const bool roomy = geo.radius > 105.0f;
            g.setFont (uiFont (roomy ? 10.0f : 9.0f));
            for (auto [vu, text, always] : { std::tuple<float, const char*, bool> { -20.0f, "20", true }, { -10.0f, "10", true },
                                             { -7.0f, "7", false }, { -5.0f, "5", true }, { -3.0f, "3", true }, { -2.0f, "2", false },
                                             { -1.0f, "1", false }, { 0.0f, "0", true }, { 1.0f, "1", false }, { 2.0f, "2", false },
                                             { 3.0f, "3", true } })
            {
                const float angle = angleFor (vu);
                g.setColour (vu > 0.0f ? t.hot : t.dim);
                g.drawLine ({ geo.point (angle, arc), geo.point (angle, geo.radius * (always ? 0.93f : 0.90f)) }, always ? 1.4f : 1.0f);
                if (always || roomy)
                    g.drawText (text, juce::Rectangle<float> (22.0f, 12.0f).withCentre (geo.point (angle, geo.radius * 1.02f)),
                                juce::Justification::centred, false);
            }

            g.setColour (t.dim);
            g.setFont (capsFont (10.0f));
            g.drawText ("VU", juce::Rectangle<float> (40.0f, 12.0f).withCentre (geo.point (0.0f, geo.radius * 0.52f)), juce::Justification::centred, false);
            g.drawText (ch == 0 ? "L" : "R", d.reduced (9.0f, 7.0f).removeFromBottom (12.0f), juce::Justification::centredLeft, false);
        }
    }

    Ui& ui;
    LoudnessMeter& meter;
    juce::Image face;
    float faceScale = 0.0f;
    float needle[2] = { -40.0f, -40.0f }, shown[2] = { -40.0f, -40.0f };
};

//==============================================================================
/** The row of mastering numbers along the bottom. */
class StatsView final : public juce::Component,
                        public juce::TooltipClient
{
public:
    StatsView (Ui& u, LoudnessMeter& m) : ui (u), meter (m)
    {
        setOpaque (true);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    LowEnd lowEnd() const                       { return LowEnd::from (ui.engine); }

    /** A plain-text summary of the measurement since the last reset. */
    juce::String report() const
    {
        auto value = [] (float v, float floorValue, const char* unit)
        {
            return v <= floorValue ? juce::String ("--") : juce::String (v, 1) + " " + unit;
        };
        const float i  = meter.integrated.load(), tp = meter.truePeakMax.load();
        const float corr = meter.correlation.load();

        juce::String r;
        r << "FrequenSee loudness report - " << juce::Time::getCurrentTime().toString (true, true, false) << "\n\n"
          << "Integrated       " << value (i, -70.0f, "LUFS") << "\n"
          << "Target           " << juce::String (ui.targetLufs, 1) << " LUFS";
        if (i > -70.0f)
            r << "  (" << (i - ui.targetLufs >= 0.0f ? "+" : "") << juce::String (i - ui.targetLufs, 1) << " LU)";
        r << "\n"
          << "Loudness range   " << (i > -70.0f ? juce::String (meter.range.load(), 1) + " LU" : juce::String ("--")) << "\n"
          << "True peak max    " << value (tp, -100.0f, "dBTP") << "\n"
          << "Overs -1 dBTP    " << (int) meter.overs.load() << "\n"
          << "PLR              " << (i > -70.0f && tp > -100.0f ? juce::String (tp - i, 1) + " dB" : juce::String ("--")) << "\n"
          << "Momentary max    " << value (meter.momentaryMax.load(), -70.0f, "LUFS") << "\n"
          << "Short-term max   " << value (meter.shortTermMax.load(), -70.0f, "LUFS") << "\n"
          << "Correlation      " << (corr >= 0.0f ? "+" : "") << juce::String (corr, 2) << "\n"
          << "Width            " << juce::roundToInt (meter.width.load() * 100.0f) << "%\n";
        const auto low = lowEnd();
        r << "Low end (<" << juce::roundToInt (ui.engine.getLowEndFrequency()) << " Hz) "
          << (! low.present ? juce::String ("--")
                            : (low.correlation >= 0.0f ? "+" : "") + juce::String (low.correlation, 2)
                              + (low.state == LowEnd::mono ? " mono" : (low.state == LowEnd::outOfPhase ? " out of phase" : " wide")))
          << "\n";
        return r;
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! contains (e.getPosition()))
            return;

        juce::PopupMenu menu;
        menu.setLookAndFeel (&getLookAndFeel());
        menu.addItem (1, "Copy loudness report");
        menu.addItem (2, "Reset measurement");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                            [safe = juce::Component::SafePointer<StatsView> (this)] (int result)
                            {
                                if (safe == nullptr)
                                    return;
                                if (result == 1)
                                    juce::SystemClipboard::copyTextToClipboard (safe->report());
                                else if (result == 2 && safe->onReset)
                                    safe->onReset();
                            });
    }

    std::function<void()> onReset;

    juce::String getTooltip() override
    {
        return ui.tooltips ? tooltipAt (getMouseXYRelative()) : juce::String();
    }

    /** The explanation of the readout at a point, plus how to get the report. */
    juce::String tooltipAt (juce::Point<int> p) const
    {
        const int index = tileAt (p);
        if (index < 0)
            return {};
        return juce::String (help::readout (index)) + "\n\nClick for the loudness report.";
    }

    void resized() override
    {
        // Pick the grid whose tiles come closest to a comfortable 2:1, so the
        // readouts work as a strip, a sidebar or a block.
        const auto panel = getLocalBounds().toFloat().reduced (4.0f);   // as drawPanel
        int columns = numTiles;
        float best = 1.0e9f;
        for (int c : { 1, 2, 5, 10 })   // counts that leave no ragged last row
        {
            const int r = (numTiles + c - 1) / c;
            const float tw = panel.getWidth() / (float) c, th = panel.getHeight() / (float) r;
            if (tw < 84.0f || th < 44.0f)
                continue;
            const float score = std::abs (std::log (tw / th / 2.0f));
            if (score < best) { best = score; columns = c; }
        }

        gridArea = panel;
        gridColumns = columns;
        tileWidth = panel.getWidth() / (float) columns;
        tileHeight = panel.getHeight() / (float) ((numTiles + columns - 1) / columns);
    }

    int tileAt (juce::Point<int> p) const
    {
        if (tileWidth <= 0.0f || tileHeight <= 0.0f || ! gridArea.contains (p.toFloat()))
            return -1;
        const int column = (int) ((p.x - gridArea.getX()) / tileWidth);
        const int row = (int) ((p.y - gridArea.getY()) / tileHeight);
        const int index = row * gridColumns + column;
        return index < numTiles ? index : -1;
    }

    /** Rebuilds the readouts and repaints only if any text or colour changed. */
    void refresh (bool force = false)
    {
        const auto& t = ui.theme;
        const float m  = meter.momentary.load (std::memory_order_relaxed);
        const float s  = meter.shortTerm.load (std::memory_order_relaxed);
        const float i  = meter.integrated.load (std::memory_order_relaxed);
        const float tp = meter.truePeakMax.load (std::memory_order_relaxed);
        const float ps = meter.peakShort.load (std::memory_order_relaxed);
        const float corr = meter.correlation.load (std::memory_order_relaxed);
        const bool hasI = i > -70.0f, hasTp = tp > -100.0f;

        std::array<Tile, numTiles> next;
        const float mMax = meter.momentaryMax.load (std::memory_order_relaxed);
        const float sMax = meter.shortTermMax.load (std::memory_order_relaxed);
        const auto overs = meter.overs.load (std::memory_order_relaxed);
        next[0] = { "MOMENTARY",  formatLevel (m, -70.0f), mMax > -70.0f ? "max " + juce::String (mMax, 1) : juce::String ("LUFS"), t.text };
        next[1] = { "SHORT TERM", formatLevel (s, -70.0f), sMax > -70.0f ? "max " + juce::String (sMax, 1) : juce::String ("LUFS"), t.text };

        juce::String delta = "LUFS";
        if (hasI)
        {
            const float d = i - ui.targetLufs;
            delta = (d >= 0.0f ? "+" : "") + juce::String (d, 1) + " to target";
        }
        next[2] = { "INTEGRATED", formatLevel (i, -70.0f), delta, t.a };
        next[3] = { "RANGE",      hasI ? juce::String (meter.range.load (std::memory_order_relaxed), 1) : juce::String ("--"), "LU", t.text };
        next[4] = { "TRUE PEAK",  formatLevel (tp, -100.0f),
                    overs == 0 ? juce::String ("dBTP") : juce::String ((int) overs) + (overs == 1 ? " over -1 dBTP" : " overs -1 dBTP"),
                    tp > -0.05f ? t.hot : (tp > -1.0f ? t.warn : t.text) };
        next[5] = { "PLR",        hasI && hasTp ? juce::String (tp - i, 1) : juce::String ("--"), "dB", t.text };
        next[6] = { "PSR",        s > -70.0f && ps > -100.0f ? juce::String (ps - s, 1) : juce::String ("--"), "dB", t.text };
        next[7] = { "CORRELATION", (corr >= 0.0f ? "+" : "") + juce::String (corr, 2), corr < 0.0f ? "out of phase" : "mono safe",
                    corr < 0.0f ? t.hot : (corr < 0.3f ? t.warn : t.text) };

        const float bal = meter.balance.load (std::memory_order_relaxed);
        const juce::String balText = std::abs (bal) < 0.02f ? juce::String ("centred")
                                                           : juce::String (juce::roundToInt (std::abs (bal) * 100.0f)) + (bal < 0.0f ? "% left" : "% right");
        next[8] = { "WIDTH", juce::String (juce::roundToInt (meter.width.load (std::memory_order_relaxed) * 100.0f)) + "%", balText, t.text };

        const auto low = lowEnd();
        const auto lowHz = juce::String (juce::roundToInt (ui.engine.getLowEndFrequency())) + " Hz";
        next[9] = { "LOW END",
                    low.present ? (low.correlation >= 0.0f ? "+" : "") + juce::String (low.correlation, 2) : juce::String ("--"),
                    ! low.present ? "below " + lowHz : (low.state == LowEnd::mono ? "mono below " + lowHz
                                                     : (low.state == LowEnd::outOfPhase ? "out of phase below " + lowHz : "wide below " + lowHz)),
                    ! low.present || low.state == LowEnd::mono ? t.text : (low.state == LowEnd::outOfPhase ? t.hot : t.warn) };

        if (force || next != tiles)
        {
            tiles = next;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);

        juce::ignoreUnused (panel);
        const int columns = gridColumns;
        const float w = tileWidth, h = tileHeight;
        const bool compact = w < 112.0f;
        const float pad = compact ? 9.0f : 14.0f;
        const float valueSize = juce::jlimit (17.0f, 40.0f, juce::jmin (h * 0.34f, w * 0.2f));
        static const char* shortLabels[numTiles] = { "MOMENT", "SHORT", "INTEGR", "RANGE", "TRUE PK", "PLR", "PSR", "CORREL", "WIDTH", "LOWS" };

        for (int i = 0; i < numTiles; ++i)
        {
            const int column = i % columns, row = i / columns;
            const auto tile = juce::Rectangle<float> (panel.getX() + w * (float) column, panel.getY() + h * (float) row, w, h);
            auto cell = tile.reduced (pad, juce::jmin (9.0f, h * 0.13f));

            g.setColour (t.line.withAlpha (0.6f));
            if (column > 0)
                g.fillRect (tile.getX(), tile.getY() + 12.0f, 1.0f, tile.getHeight() - 24.0f);
            if (row > 0 && column == 0)
                g.fillRect (panel.getX() + 12.0f, tile.getY(), panel.getWidth() - 24.0f, 1.0f);

            // keep label, value and unit together in the middle of tall tiles
            const float content = 12.0f + valueSize * 1.25f + (h >= 56.0f ? 12.0f : 0.0f);
            if (cell.getHeight() > content)
                cell = cell.withSizeKeepingCentre (cell.getWidth(), content);

            g.setColour (t.dim);
            g.setFont (capsFont (compact ? 9.0f : 10.0f));
            g.drawText (w < 96.0f ? juce::String (shortLabels[i]) : tiles[(size_t) i].label,
                        cell.removeFromTop (12.0f), juce::Justification::centredLeft, false);

            if (h >= 56.0f)
            {
                g.setFont (uiFont (10.0f));
                g.drawText (tiles[(size_t) i].sub, cell.removeFromBottom (12.0f), juce::Justification::centredLeft, true);
            }

            g.setColour (tiles[(size_t) i].colour);
            g.setFont (uiFont (valueSize));
            g.drawText (tiles[(size_t) i].value, cell, juce::Justification::centredLeft, false);
        }
    }

private:
    struct Tile
    {
        juce::String label, value, sub;
        juce::Colour colour;
        bool operator== (const Tile& o) const   { return value == o.value && sub == o.sub && colour == o.colour; }
        bool operator!= (const Tile& o) const   { return ! (*this == o); }
    };

    static constexpr int numTiles = 10;

    Ui& ui;
    LoudnessMeter& meter;
    std::array<Tile, numTiles> tiles;

    // where the tiles were last drawn, for tooltips
    juce::Rectangle<float> gridArea;
    float tileWidth = 0.0f, tileHeight = 0.0f;
    int gridColumns = numTiles;
};

} // namespace af
