#pragma once

#include "Common.h"
#include "../dsp/LoudnessMeter.h"
#include "../dsp/WaveformHistory.h"
#include "../dsp/Audition.h"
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

    void invalidate()                           { grid = {}; fillImage = {}; filled = {}; repaint(); }

    void resized() override                     { grid = {}; }

    void paint (juce::Graphics& g) override
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (grid.isNull() || ! juce::approximatelyEqual (scale, gridScale))
            renderGrid (scale);

        const auto& t = ui.theme;
        const auto& e = ui.engine;
        const auto plot = plotArea();
        const bool two = e.hasSecondCurve();

        // The filled style: the background with the fill already blended in is
        // cached as a second opaque image, copied in below the curve, so no
        // pixel is blended per frame.
        fillComposited = false;
        if (ui.style == 0 && plot.getWidth() > 4.0f && plot.getHeight() > 4.0f)
        {
            ensureFillImages (plot, two, scale);
            buildCurve (fillEdge, plot, e.curveA, true);
            fillEdge.lineTo (plot.getRight(), plot.getBottom());
            fillEdge.lineTo (plot.getX(), plot.getBottom());
            fillEdge.closeSubPath();

            g.drawImage (grid, getLocalBounds().toFloat());   // a plain copy with a rectangle clip is the fastest draw
            {
                juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (fillEdge);
                g.drawImage (filled, getLocalBounds().toFloat());
            }
            fillComposited = true;
        }
        else
        {
            g.drawImage (grid, getLocalBounds().toFloat());
        }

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

    void buildCurve (juce::Path& p, juce::Rectangle<float> plot, const float* db, bool insidePlot = false) const
    {
        p.clear();
        const float dx = plot.getWidth() / (float) (SpectrumEngine::numPoints - 1);
        auto yForDb = [&] (juce::Rectangle<float> r, float v)
        {
            const float y = this->yForDb (r, v);
            return insidePlot ? juce::jlimit (r.getY(), r.getBottom(), y) : y;
        };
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

        if (ui.style == 0 && ! fillComposited)
        {
            // drawn without the cached composite (too small a plot): blend the fill
            juce::Path fill (curve);
            fill.lineTo (plot.getRight(), plot.getBottom() + 4.0f);
            fill.lineTo (plot.getX(), plot.getBottom() + 4.0f);
            fill.closeSubPath();
            g.setColour (two ? t.a.withAlpha (0.20f) : t.a.withAlpha (0.25f));
            g.fillPath (fill);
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

    /** The fill colour (sweep and fade) as an image over the plot, and the
        background with it blended in. Rebuilt only when the size, scale, theme
        or the number of curves changes. */
    void ensureFillImages (juce::Rectangle<float> plot, bool two, float scale)
    {
        const auto& t = ui.theme;
        const auto fillArea = plot.withHeight (plot.getHeight() + 4.0f).getSmallestIntegerContainer();
        const auto size = (fillArea.toFloat() * scale).getSmallestIntegerContainer();
        if (! fillImage.isNull() && fillImage.getWidth() == size.getWidth() && fillImage.getHeight() == size.getHeight()
            && fillTwo == two && ! filled.isNull() && filled.getBounds() == grid.getBounds())
            return;

        fillTwo = two;
        fillImage = juce::Image (juce::Image::ARGB, juce::jmax (1, size.getWidth()), juce::jmax (1, size.getHeight()), true);
        {
            juce::Graphics f (fillImage);
            const float w = (float) fillImage.getWidth(), h = (float) fillImage.getHeight(), plotH = plot.getHeight() * scale;
            if (two) f.setColour (t.a.withAlpha (0.20f));
            else     f.setGradientFill (faded (juce::ColourGradient (t.a, 0.0f, 0.0f, t.b, w, 0.0f, false), 0.30f));
            f.fillAll();
            f.setGradientFill (juce::ColourGradient (t.panel.withAlpha (0.0f), 0.0f, plotH * 0.25f,
                                                     t.panel.withAlpha (0.9f), 0.0f, plotH, false));
            f.fillRect (0.0f, 0.0f, w, h);
        }

        filled = grid.createCopy();
        juce::Graphics f (filled);
        f.addTransform (juce::AffineTransform::scale (scale));
        f.reduceClipRegion (plot.toNearestInt());
        f.drawImage (fillImage, fillArea.toFloat());
    }

    void renderGrid (float scale)
    {
        gridScale = scale;
        const int w = juce::jmax (1, juce::roundToInt ((float) getWidth() * scale));
        const int h = juce::jmax (1, juce::roundToInt ((float) getHeight() * scale));
        grid = juce::Image (juce::Image::RGB, w, h, false);
        filled = {};   // the composite is made from this background
        fillImage = {};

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
    juce::Image fillImage, filled;   // the fill colour, and the background with it blended in
    bool fillTwo = false, fillComposited = false;
    juce::Path fillEdge;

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

    juce::String getTooltip() override
    {
        if (! ui.tooltips)
            return {};
        if (ui.meterScale == 0)
            return help::panel (pLevels);
        return juce::String ("K-system meters: average (RMS) level of the left and right channels, with 0 at ")
             + juce::String (kZero()) + " dBFS; the thin line on each bar is its true peak. Sit around 0 with peaks in "
               "the amber, rarely the red. The number at the top is the highest true peak since reset. "
               "Change the scale in Settings > Meters.";
    }

    /** Repaints only when a bar moved by a visible amount. */
    void refresh()
    {
        const bool k = ui.meterScale != 0;
        float next[5] = { meter.peakDb[0].load (std::memory_order_relaxed), meter.peakDb[1].load (std::memory_order_relaxed),
                          meter.truePeakMax.load (std::memory_order_relaxed),
                          k ? meter.rmsDb[0].load (std::memory_order_relaxed) : -200.0f,
                          k ? meter.rmsDb[1].load (std::memory_order_relaxed) : -200.0f };
        bool changed = std::abs (next[2] - shown[2]) > 0.05f;
        for (int i : { 0, 1, 3, 4 })
            changed = changed || std::abs (next[i] - shown[i]) > 0.15f;
        if (changed)
        {
            std::copy (std::begin (next), std::end (next), std::begin (shown));
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        auto area = panel.reduced (0.0f, 10.0f);
        const bool k = ui.meterScale != 0;
        const bool roomy = panel.getWidth() >= 52.0f;

        // highest true peak since reset, at the top
        g.setFont (uiFont (roomy ? 10.5f : 9.0f, true));
        g.setColour (shown[2] > -1.0f ? t.hot : t.dim);
        g.drawText (shown[2] > -100.0f ? juce::String (shown[2], 1) : juce::String ("--"), area.removeFromTop (14.0f),
                    juce::Justification::centred, false);
        if (k)
        {
            g.setFont (capsFont (8.5f));
            g.setColour (t.dim);
            g.drawText ("K-" + juce::String (-kZero()), area.removeFromTop (12.0f), juce::Justification::centred, false);
        }
        area.removeFromTop (4.0f);

        g.setFont (capsFont (9.0f));
        g.setColour (t.dim);
        auto labels = area.removeFromBottom (12.0f);
        const float barW = juce::jlimit (5.0f, 18.0f, panel.getWidth() * 0.14f), gap = barW;
        const float ticksW = roomy ? 18.0f : 0.0f;
        const float x0 = area.getCentreX() - barW - gap * 0.5f + ticksW * 0.5f;
        const auto scaleArea = juce::Rectangle<float> (x0, area.getY(), barW * 2.0f + gap, area.getHeight() - 6.0f);

        if (roomy)
        {
            g.setFont (uiFont (8.5f));
            for (float mark : k ? std::initializer_list<float> { 4.0f, 0.0f, -10.0f, -20.0f } : std::initializer_list<float> { 0.0f, -6.0f, -12.0f, -24.0f, -48.0f })
            {
                const float y = yFor (scaleArea, k ? mark + kZero() : mark);
                g.setColour (t.dim);
                g.drawText ((mark > 0.0f ? "+" : "") + juce::String ((int) mark), juce::Rectangle<float> (x0 - ticksW - 4.0f, y - 6.0f, ticksW, 12.0f),
                            juce::Justification::centredRight, false);
                g.setColour (t.line.withAlpha (0.8f));
                g.fillRect (x0 - 3.0f, y, 2.0f, 1.0f);
            }
        }

        const juce::ColourGradient fill (t.a, 0.0f, area.getBottom(), t.b, 0.0f, area.getY(), false);

        for (int ch = 0; ch < 2; ++ch)
        {
            const auto bar = juce::Rectangle<float> (x0 + (float) ch * (barW + gap), scaleArea.getY(), barW, scaleArea.getHeight());
            g.setColour (t.line.withAlpha (0.7f));
            g.fillRoundedRectangle (bar, 2.5f);

            const float level = k ? shown[3 + ch] : shown[ch];
            const float y = yFor (bar, level);
            if (y < bar.getBottom() - 0.5f)
            {
                g.setGradientFill (fill);
                g.fillRoundedRectangle (bar.withTop (y), 2.5f);

                // K-system: amber from 0 to +4, red above; true peak: red above -1 dBTP
                const float warnY = yFor (bar, k ? kZero() : -1.0f);
                const float hotY = k ? yFor (bar, kZero() + 4.0f) : warnY;
                if (k && y < warnY)
                {
                    g.setColour (t.warn);
                    g.fillRect (bar.withTop (juce::jmax (y, hotY)).withBottom (warnY));
                }
                if (y < hotY)
                {
                    g.setColour (t.hot);
                    g.fillRoundedRectangle (bar.withTop (y).withBottom (hotY), 2.5f);
                }
            }

            if (k && shown[ch] > -60.0f)   // the peak of this channel as a thin line
            {
                g.setColour (shown[ch] > -1.0f ? t.hot : t.text.withAlpha (0.8f));
                g.fillRect (bar.getX(), yFor (bar, shown[ch]) - 0.75f, bar.getWidth(), 1.5f);
            }

            g.setColour (t.dim);
            g.setFont (capsFont (9.0f));
            g.drawText (ch == 0 ? "L" : "R", juce::Rectangle<float> (bar.getCentreX() - 6.0f, labels.getY(), 12.0f, 12.0f),
                        juce::Justification::centred, false);
        }

        if (k)   // the K-system 0 across both bars
        {
            g.setColour (t.text.withAlpha (0.45f));
            g.fillRect (scaleArea.getX() - 2.0f, yFor (scaleArea, kZero()) - 0.5f, scaleArea.getWidth() + 4.0f, 1.0f);
        }

        if (! k && shown[2] > -60.0f)
        {
            g.setColour (shown[2] > -1.0f ? t.hot : t.text);
            g.fillRect (scaleArea.getX() - 2.0f, yFor (scaleArea, shown[2]) - 0.75f, scaleArea.getWidth() + 4.0f, 1.5f);
        }
    }

private:
    float kZero() const noexcept                { return std::array<float, 4> { 0.0f, -20.0f, -14.0f, -12.0f }[(size_t) juce::jlimit (0, 3, ui.meterScale)]; }

    float yFor (juce::Rectangle<float> bar, float db) const
    {
        // true peak: +3 .. -60 dBFS; K-system: 0 dBFS (or +4 over K-zero, whichever is higher) down to 40 dB below K-zero
        const float top = ui.meterScale == 0 ? 3.0f : 0.0f;
        const float bottom = ui.meterScale == 0 ? -60.0f : kZero() - 40.0f;
        return bar.getY() + bar.getHeight() * juce::jlimit (0.0f, 1.0f, (top - db) / (top - bottom));
    }

    Ui& ui;
    LoudnessMeter& meter;
    float shown[5] = { -200.0f, -200.0f, -200.0f, -200.0f, -200.0f };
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
        const auto start = meter.historyStart.load (std::memory_order_relaxed);
        if (count != shownCount || start != shownStart || ui.historySpan != shownSpan)
        {
            shownCount = count;
            shownStart = start;
            shownSpan = ui.historySpan;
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

        // Which entries to show, and over how wide a span.
        constexpr int n = LoudnessMeter::historySize;
        const bool whole = ui.historySpan == 3;
        const int64_t count = (int64_t) shownCount;
        int64_t first, span;
        if (whole)
        {
            first = juce::jmax ((int64_t) shownStart, count - n);
            span = juce::jmax ((int64_t) 1, count - first);
        }
        else
        {
            span = std::array<int64_t, 3> { 600, 1200, 3000 }[(size_t) juce::jlimit (0, 2, ui.historySpan)];
            first = count - span;
        }
        first = juce::jmax (first, count - n);

        drawCornerNote (g, panel, t, whole ? "WHOLE SONG  " + timeText (span) + ((int64_t) shownStart < count - n ? " (LAST 30 MIN)" : "")
                                           : std::array<const char*, 3> { "1 MIN", "2 MIN", "5 MIN" }[(size_t) juce::jlimit (0, 2, ui.historySpan)]);

        // target
        const float ty = yFor (ui.targetLufs);
        const float dashes[] = { 4.0f, 4.0f };
        g.setColour (t.a.withAlpha (0.55f));
        g.drawDashedLine ({ plot.getX(), ty, plot.getRight(), ty }, dashes, 2, 1.0f);

        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (plot.expanded (0.0f, 2.0f).toNearestInt());

        // Reduce to one value per pixel column: the loudest entry in each.
        const int columns = juce::jmax (2, (int) plot.getWidth());
        colM.assign ((size_t) columns, LoudnessMeter::silence);
        colS.assign ((size_t) columns, LoudnessMeter::silence);
        colOver.assign ((size_t) columns, false);
        colClip.assign ((size_t) columns, false);
        colPhase.assign ((size_t) columns, false);
        int64_t loudestEntry = -1;
        float loudest = -1000.0f;

        for (int64_t e = juce::jmax ((int64_t) 0, juce::jmax (first, count - span)); e < count; ++e)
        {
            const auto idx = (size_t) (e % n);
            const int c = juce::jlimit (0, columns - 1, (int) ((e - (count - span)) * columns / span));
            const float m = meter.historyM[idx].load (std::memory_order_relaxed);
            const float sTerm = meter.historyS[idx].load (std::memory_order_relaxed);
            colM[(size_t) c] = juce::jmax (colM[(size_t) c], m);
            colS[(size_t) c] = juce::jmax (colS[(size_t) c], sTerm);
            if (meter.historyP[idx].load (std::memory_order_relaxed) > -1.0f)
                colOver[(size_t) c] = true;
            if (meter.historyClip[idx].load (std::memory_order_relaxed) != 0)
                colClip[(size_t) c] = true;
            if (meter.historyC[idx].load (std::memory_order_relaxed) < -0.2f)
                colPhase[(size_t) c] = true;
            if (whole && sTerm > loudest && e - (int64_t) shownStart >= 30)   // short-term needs 3 s to settle
            {
                loudest = sTerm;
                loudestEntry = e;
            }
        }

        auto columnX = [&] (int c) { return plot.getX() + plot.getWidth() * ((float) c + 0.5f) / (float) columns; };

        buildLine (colM, plot, columnX, yFor);
        g.setColour (t.b.withAlpha (0.45f));
        g.strokePath (line, juce::PathStrokeType (1.0f));

        buildLine (colS, plot, columnX, yFor);
        if (! line.isEmpty())
        {
            g.setGradientFill (juce::ColourGradient (t.a, plot.getX(), 0.0f, t.b, plot.getRight(), 0.0f, false));
            g.strokePath (line, juce::PathStrokeType (1.6f, juce::PathStrokeType::beveled));
        }

        // true-peak overs (above -1 dBTP) as red ticks along the top
        g.setColour (t.hot);
        for (int c = 0; c < columns; ++c)
            if (colOver[(size_t) c])
                g.fillRect (columnX (c) - 0.75f, plot.getY(), 1.5f, 6.0f);

        // clips as taller red ticks, out-of-phase stretches as a band along the bottom
        for (int c = 0; c < columns; ++c)
        {
            if (colClip[(size_t) c])
            {
                g.setColour (t.hot);
                g.fillRect (columnX (c) - 1.0f, plot.getY(), 2.0f, 12.0f);
            }
            if (colPhase[(size_t) c])
            {
                g.setColour (t.hot.withAlpha (0.55f));
                g.fillRect (columnX (c) - 0.6f, plot.getBottom() - 4.0f, 1.2f, 4.0f);
            }
        }

        if (whole)
        {
            // integrated loudness of the whole song
            const float integrated = meter.integrated.load (std::memory_order_relaxed);
            if (integrated > -70.0f)
            {
                const float iy = yFor (integrated);
                const float dots[] = { 1.5f, 3.0f };
                g.setColour (t.text.withAlpha (0.6f));
                g.drawDashedLine ({ plot.getX(), iy, plot.getRight(), iy }, dots, 2, 1.0f);
                g.setFont (capsFont (9.0f));
                g.drawText ("INTEGRATED " + juce::String (integrated, 1), juce::Rectangle<float> (plot.getX() + 6.0f, iy + 2.0f, 160.0f, 11.0f),
                            juce::Justification::centredLeft, false);
            }

            // the loudest 3 seconds
            if (loudestEntry >= 0)
            {
                const int c = juce::jlimit (0, columns - 1, (int) ((loudestEntry - (count - span)) * columns / span));
                const juce::Point<float> p (columnX (c), yFor (loudest));
                g.setColour (t.text);
                g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (p));
                g.setFont (capsFont (9.0f));
                const auto label = "LOUDEST " + juce::String (loudest, 1) + " AT " + timeText (loudestEntry - (int64_t) shownStart);
                auto box = juce::Rectangle<float> (170.0f, 11.0f).withPosition (p.x + 6.0f, p.y - 15.0f);
                if (box.getRight() > plot.getRight())
                    box.setX (p.x - 6.0f - box.getWidth());
                g.drawText (label, box, box.getX() < p.x ? juce::Justification::centredRight : juce::Justification::centredLeft, false);
            }
        }
    }

private:
    /** 100 ms entries as m:ss. */
    static juce::String timeText (int64_t entries)
    {
        const int seconds = (int) (entries / 10);
        return juce::String (seconds / 60) + ":" + juce::String (seconds % 60).paddedLeft ('0', 2);
    }

    template <typename XFor, typename YFor>
    void buildLine (const std::vector<float>& values, juce::Rectangle<float>, XFor&& xFor, YFor&& yFor)
    {
        line.clear();
        bool open = false;
        for (int c = 0; c < (int) values.size(); ++c)
        {
            const float v = values[(size_t) c];
            if (v < -60.0f)
            {
                open = false;
                continue;
            }
            if (open) line.lineTo (xFor (c), yFor (v));
            else      line.startNewSubPath (xFor (c), yFor (v));
            open = true;
        }
    }

    Ui& ui;
    LoudnessMeter& meter;
    juce::Path line;
    std::vector<float> colM, colS;
    std::vector<bool> colOver, colClip, colPhase;
    uint32_t shownCount = 0, shownStart = 0;
    int shownSpan = -1;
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
/** How streaming services would play the track back, from its integrated
    loudness and true peak. Values were checked in December 2026; services
    change them, and most figures apart from Spotify's are not published. */
struct StreamingService
{
    const char* name;
    float target;          // LUFS
    bool  turnsUp;         // also raises quiet tracks
    float upPeakCap;       // when raising: stop where the true peak reaches this (dBTP); > 0 means no cap
    bool  limiter;         // raises regardless and a limiter catches peaks above -1 dB
    bool  approximate;     // not officially published

    /** Gain the service applies, in dB. */
    float gainFor (float integrated, float truePeak) const noexcept
    {
        float gain = target - integrated;
        if (gain > 0.0f)
        {
            if (! turnsUp)
                gain = 0.0f;
            else if (upPeakCap <= 0.0f && truePeak > -100.0f)
                gain = juce::jmax (0.0f, juce::jmin (gain, upPeakCap - truePeak));
        }
        return gain;
    }
};

inline const std::array<StreamingService, 7>& streamingServices()
{
    static const std::array<StreamingService, 7> services {{
        { "Spotify",         -14.0f, true,  -1.0f, false, false },
        { "Spotify Loud",    -11.0f, true,   1.0f, true,  false },
        { "Apple Music",     -16.0f, true,  -1.0f, false, true  },
        { "YouTube",         -14.0f, false,  1.0f, false, false },
        { "Tidal",           -14.0f, false,  1.0f, false, false },
        { "Amazon Music",    -14.0f, false,  1.0f, false, true  },
        { "Deezer",          -15.0f, false,  1.0f, false, true  },
    }};
    return services;
}

/** Normalisation preview: how much each service turns this track up or down,
    and a LISTEN switch that plays it back at that level. */
class StreamingView final : public juce::Component,
                            public juce::TooltipClient
{
public:
    StreamingView (Ui& u, LoudnessMeter& m, Audition& a) : ui (u), meter (m), audition (a)
    {
        setOpaque (true);
    }

    /** Called ~10 times a second: keeps the audition gain in step with the measurement. */
    void refresh()
    {
        const float i = meter.integrated.load (std::memory_order_relaxed);
        const float tp = meter.truePeakMax.load (std::memory_order_relaxed);
        const int service = audition.service.load();
        if (audition.on.load() && service >= 0 && i > -70.0f)
            audition.gainDb.store (streamingServices()[(size_t) service].gainFor (i, tp));

        // shown to 0.1 dB: repaint only when that changes
        auto tenths = [] (float v) { return juce::roundToInt (v * 10.0f); };
        if (tenths (i) != tenths (shownI) || tenths (tp) != tenths (shownTp) || service != shownService)
        {
            shownI = i;
            shownTp = tp;
            shownService = service;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "STREAMING");

        const bool measured = shownI > -70.0f;
        drawCornerNote (g, panel, t, measured ? "YOUR TRACK " + juce::String (shownI, 1) + " LUFS  " + juce::String (shownTp, 1) + " DBTP"
                                              : "PLAY THE TRACK TO MEASURE IT");

        auto area = panel.reduced (12.0f, 0.0f).withTrimmedTop (28.0f).withTrimmedBottom (20.0f);
        const auto& services = streamingServices();
        const float rowH = juce::jlimit (16.0f, 30.0f, area.getHeight() / (float) services.size());
        const bool narrow = area.getWidth() < 360.0f;
        rows.clear();

        for (int s = 0; s < (int) services.size(); ++s)
        {
            const auto& svc = services[(size_t) s];
            auto row = area.removeFromTop (rowH);
            rows.push_back (row);
            const bool listening = audition.on.load() && audition.service.load() == s;

            if (listening)
            {
                g.setColour (t.a.withAlpha (0.12f));
                g.fillRoundedRectangle (row.reduced (-4.0f, 1.0f), 5.0f);
            }
            else if (s == hovered)
            {
                g.setColour (t.text.withAlpha (0.05f));
                g.fillRoundedRectangle (row.reduced (-4.0f, 1.0f), 5.0f);
            }

            const float fs = juce::jmin (12.5f, rowH * 0.6f);
            g.setFont (uiFont (fs));
            auto cells = row;
            g.setColour (t.text);
            g.drawText (juce::String (svc.name) + (svc.approximate ? juce::String::fromUTF8 (" \xe2\x89\x88") : juce::String()), cells.removeFromLeft (narrow ? 104.0f : 130.0f),
                        juce::Justification::centredLeft, false);
            g.setColour (t.dim);
            g.drawText (juce::String (juce::roundToInt (svc.target)), cells.removeFromLeft (narrow ? 30.0f : 44.0f), juce::Justification::centredLeft, false);

            auto listen = cells.removeFromRight (narrow ? 52.0f : 64.0f);
            g.setFont (capsFont (9.5f));
            g.setColour (listening ? t.a : (s == hovered ? t.text : t.dim));
            g.drawText (listening ? "LISTENING" : "LISTEN", listen, juce::Justification::centredRight, false);

            if (! measured)
                continue;

            const float gain = svc.gainFor (shownI, shownTp);
            const bool limited = svc.limiter && shownTp + gain > -1.0f;
            const bool capped = svc.turnsUp && ! svc.limiter && svc.target - shownI > 0.05f && gain < svc.target - shownI - 0.05f;

            g.setFont (uiFont (fs, true));
            g.setColour (std::abs (gain) < 0.05f ? t.text : (gain < 0.0f ? t.warn : t.a));
            const auto gainText = std::abs (gain) < 0.05f ? juce::String ("0.0 dB") : (gain > 0.0f ? "+" : "") + juce::String (gain, 1) + " dB";
            g.drawText (gainText, cells.removeFromLeft (narrow ? 64.0f : 76.0f), juce::Justification::centredLeft, false);

            if (! narrow)
            {
                g.setFont (uiFont (juce::jmin (11.0f, fs)));
                g.setColour (limited ? t.hot : t.dim);
                const auto note = limited ? juce::String ("limiter will catch peaks")
                                : capped  ? juce::String ("raise capped by peak")
                                : gain < -0.05f ? juce::String ("turned down")
                                : gain > 0.05f  ? juce::String ("turned up")
                                : svc.target > shownI && ! svc.turnsUp ? juce::String ("quieter: left as is") : juce::String ("no change");
                g.drawText (note, cells, juce::Justification::centredLeft, true);
            }
        }

        g.setFont (uiFont (9.5f));
        g.setColour (t.dim);
        g.drawText (juce::String::fromUTF8 ("\xe2\x89\x88 reported, not officially published  \xc2\xb7  values as of Dec 2026"),
                    panel.reduced (12.0f, 4.0f).removeFromBottom (14.0f), juce::Justification::centredLeft, true);
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const int r = rowAt (e.position);
        if (r != hovered)
        {
            hovered = r;
            setMouseCursor (r >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void mouseExit (const juce::MouseEvent&) override   { hovered = -1; repaint(); }

    void mouseUp (const juce::MouseEvent& e) override
    {
        const int r = rowAt (e.position);
        if (r < 0)
            return;
        const bool same = audition.on.load() && audition.service.load() == r;
        toggleListen (same ? -1 : r);
    }

    /** Plays the output at service `index`'s level, or normally with -1. */
    void toggleListen (int index)
    {
        if (index < 0)
        {
            audition.on.store (false);
            audition.service.store (-1);
        }
        else
        {
            audition.service.store (index);
            const float i = meter.integrated.load(), tp = meter.truePeakMax.load();
            audition.gainDb.store (i > -70.0f ? streamingServices()[(size_t) index].gainFor (i, tp) : 0.0f);
            audition.on.store (true);
        }
        shownService = -2;
        refresh();
    }

    juce::String getTooltip() override
    {
        if (! ui.tooltips)
            return {};
        const int r = rowAt (getMouseXYRelative().toFloat());
        if (r < 0)
            return help::panel (pStreaming);
        const auto& svc = streamingServices()[(size_t) r];
        juce::String tip;
        tip << svc.name << ": plays at " << juce::String (juce::roundToInt (svc.target)) << " LUFS. ";
        if (svc.limiter)
            tip << "Quiet tracks are raised regardless of peaks and a limiter catches anything above -1 dB. ";
        else if (svc.turnsUp)
            tip << "Quiet tracks are raised too, but only until the true peak reaches -1 dBTP. ";
        else
            tip << "Loud tracks are turned down; quieter ones are left as they are. ";
        if (svc.approximate)
            tip << "The service does not publish these figures; they are as reported by engineers. ";
        tip << "Click to hear your track at this level (the plugin's output changes while LISTENING).";
        return tip;
    }

private:
    int rowAt (juce::Point<float> p) const
    {
        for (int i = 0; i < (int) rows.size(); ++i)
            if (rows[(size_t) i].expanded (4.0f, 0.0f).contains (p))
                return i;
        return -1;
    }

    Ui& ui;
    LoudnessMeter& meter;
    Audition& audition;
    std::vector<juce::Rectangle<float>> rows;
    float shownI = -200.0f, shownTp = -200.0f;
    int shownService = -2, hovered = -1;
};

//==============================================================================
/** Goniometer (vectorscope): every sample plotted with mid upwards and side
    sideways, so mono is a vertical line, wide material a broad cloud and
    out-of-phase content a horizontal one. Points fade over a few frames. */
class GoniometerView final : public juce::Component,
                             public juce::TooltipClient
{
public:
    GoniometerView (Ui& u, LoudnessMeter& m) : ui (u), meter (m)   { setOpaque (true); }

    juce::String getTooltip() override         { return ui.tooltips ? help::panel (pGonio) : ""; }

    /** Called once per analysis frame. */
    void advance (float dt)
    {
        const int size = image.isNull() ? 0 : image.getWidth();
        if (size <= 0)
            return;

        // fade what is there
        const float keep = std::exp (-dt / 0.12f);
        const auto fade = (juce::uint8) juce::jlimit (0, 255, juce::roundToInt (keep * 255.0f));
        {
            juce::Image::BitmapData data (image, juce::Image::BitmapData::readWrite);
            for (int y = 0; y < size; ++y)
            {
                auto* row = data.getLinePointer (y);
                for (int x = 0; x < size; ++x)
                {
                    auto* px = reinterpret_cast<juce::PixelARGB*> (row + x * data.pixelStride);
                    px->multiplyAlpha (fade);
                }
            }
        }

        // plot the newest samples
        constexpr int n = 1024;
        ui.engine.copyLatest (l, r, n);
        float peak = 1.0e-6f;   // largest mid or side excursion
        for (int i = 0; i < n; ++i)
            peak = juce::jmax (peak, std::abs (l[i] + r[i]) * 0.5f, std::abs (l[i] - r[i]) * 0.5f);
        // gentle automatic gain, so quiet material still fills the display
        const float wanted = juce::jlimit (1.0f, 30.0f, 1.0f / peak);
        gain += (wanted - gain) * (wanted < gain ? 0.5f : 0.03f);

        const float half = (float) size * 0.5f, scale = half * 0.92f * gain;
        juce::Image::BitmapData data (image, juce::Image::BitmapData::readWrite);
        const auto colour = juce::PixelARGB (255, ui.theme.a.getRed(), ui.theme.a.getGreen(), ui.theme.a.getBlue());
        for (int i = 0; i < n; ++i)
        {
            const float mid = (l[i] + r[i]) * 0.5f, side = (l[i] - r[i]) * 0.5f;
            const int x = juce::roundToInt (half - side * scale);   // left to the left
            const int y = juce::roundToInt (half - mid * scale);
            if (x >= 0 && y >= 0 && x < size && y < size)
                *reinterpret_cast<juce::PixelARGB*> (data.getPixelPointer (x, y)) = colour;
        }
        repaint();
    }

    void resized() override
    {
        const int size = juce::jmax (8, (int) plotArea().getWidth());
        image = juce::Image (juce::Image::ARGB, size, size, true);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "GONIOMETER");
        const float corr = meter.correlation.load (std::memory_order_relaxed);
        drawCornerNote (g, panel, t, "CORRELATION " + juce::String (corr >= 0.0f ? "+" : "") + juce::String (corr, 2));

        const auto plot = plotArea();
        const auto c = plot.getCentre();
        const float half = plot.getWidth() * 0.5f;

        // axes: L and R diagonals, M vertical, S horizontal
        g.setColour (t.line.withAlpha (0.8f));
        g.drawEllipse (plot.reduced (plot.getWidth() * 0.04f), 1.0f);
        g.drawLine (c.x, plot.getY(), c.x, plot.getBottom(), 1.0f);
        g.drawLine (plot.getX(), c.y, plot.getRight(), c.y, 1.0f);
        g.setColour (t.line.withAlpha (0.45f));
        g.drawLine (c.x - half * 0.68f, c.y - half * 0.68f, c.x + half * 0.68f, c.y + half * 0.68f, 1.0f);
        g.drawLine (c.x + half * 0.68f, c.y - half * 0.68f, c.x - half * 0.68f, c.y + half * 0.68f, 1.0f);

        g.setFont (capsFont (9.5f));
        g.setColour (t.dim);
        g.drawText ("M", juce::Rectangle<float> (20.0f, 12.0f).withCentre ({ c.x + 10.0f, plot.getY() + 8.0f }), juce::Justification::centred, false);
        g.drawText ("L", juce::Rectangle<float> (20.0f, 12.0f).withCentre ({ c.x - half * 0.72f, c.y - half * 0.76f }), juce::Justification::centred, false);
        g.drawText ("R", juce::Rectangle<float> (20.0f, 12.0f).withCentre ({ c.x + half * 0.72f, c.y - half * 0.76f }), juce::Justification::centred, false);
        g.drawText ("S", juce::Rectangle<float> (20.0f, 12.0f).withCentre ({ plot.getRight() - 6.0f, c.y - 9.0f }), juce::Justification::centred, false);

        if (! image.isNull())
        {
            if (ui.glow)
            {
                g.setOpacity (0.35f);
                g.drawImage (image, plot.expanded (1.5f), juce::RectanglePlacement::stretchToFit);
            }
            g.setOpacity (1.0f);
            g.drawImage (image, plot, juce::RectanglePlacement::stretchToFit);
        }
    }

private:
    juce::Rectangle<float> plotArea() const
    {
        const auto area = getLocalBounds().toFloat().reduced (4.0f).withTrimmedTop (28.0f).reduced (12.0f, 8.0f);
        const float size = juce::jmax (8.0f, juce::jmin (area.getWidth(), area.getHeight()));
        return juce::Rectangle<float> (size, size).withCentre (area.getCentre()).getSmallestIntegerContainer().toFloat();
    }

    Ui& ui;
    LoudnessMeter& meter;
    juce::Image image;
    float l[1024] {}, r[1024] {};
    float gain = 1.0f;
};

//==============================================================================
/** Phase by frequency: correlation of each band, so you can see which part
    of the spectrum is wide, mono or out of phase. Quiet bands are dimmed. */
class PhaseBandsView final : public juce::Component,
                             public juce::TooltipClient
{
public:
    explicit PhaseBandsView (Ui& u) : ui (u)   { setOpaque (true); }

    juce::String getTooltip() override
    {
        if (! ui.tooltips)
            return {};
        const int b = bandAt (getMouseXYRelative().toFloat());
        if (b < 0)
            return help::panel (pPhase);
        const auto& e = ui.engine;
        return juce::String (bandLow (b), 0) + " - " + juce::String (bandLow (b + 1), 0) + " Hz: correlation "
             + (e.bandCorr[b] >= 0.0f ? "+" : "") + juce::String (e.bandCorr[b], 2)
             + (e.bandLevel[b] < 0.05f ? " (very quiet)" : "");
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto& e = ui.engine;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "PHASE BY FREQUENCY");

        const auto plot = plotArea();
        const float zero = plot.getCentreY();
        auto yFor = [&] (float corr) { return zero - corr * plot.getHeight() * 0.5f; };

        g.setFont (uiFont (10.0f));
        for (float v : { 1.0f, 0.5f, 0.0f, -0.5f, -1.0f })
        {
            g.setColour (t.line.withAlpha (juce::exactlyEqual (v, 0.0f) ? 1.0f : 0.5f));
            g.drawHorizontalLine (juce::roundToInt (yFor (v)), plot.getX(), plot.getRight());
            g.setColour (t.dim);
            g.drawText ((v > 0.0f ? "+" : "") + juce::String (v, 1), juce::Rectangle<float> (panel.getX(), yFor (v) - 6.0f, 30.0f, 12.0f),
                        juce::Justification::centredRight, false);
        }
        for (auto [hz, text] : { std::pair<float, const char*> { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
        {
            const float x = xFor (plot, hz);
            g.setColour (t.line.withAlpha (0.5f));
            g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
            g.setColour (t.dim);
            g.drawText (text, juce::Rectangle<float> (40.0f, 12.0f).withCentre ({ x, plot.getBottom() + 9.0f }), juce::Justification::centred, false);
        }

        constexpr int bands = SpectrumEngine::numBands;
        for (int b = 0; b < bands; ++b)
        {
            const float x0 = xFor (plot, bandLow (b)), x1 = xFor (plot, bandLow (b + 1));
            const float corr = e.bandCorr[b], level = e.bandLevel[b];
            if (level <= 0.0f)
                continue;
            const auto colour = corr < 0.0f ? t.hot : (corr < 0.5f ? t.warn : t.a);
            const float y = yFor (corr);
            g.setColour (colour.withAlpha (0.25f + 0.7f * juce::jmin (1.0f, level * 1.4f)));
            g.fillRect (juce::Rectangle<float> (x0 + 1.0f, juce::jmin (y, zero), juce::jmax (1.0f, x1 - x0 - 2.0f), std::abs (y - zero)).withHeight (juce::jmax (1.5f, std::abs (y - zero))));
        }
    }

private:
    juce::Rectangle<float> plotArea() const
    {
        return getLocalBounds().toFloat().reduced (4.0f).withTrimmedLeft (38.0f).withTrimmedRight (12.0f)
                                         .withTrimmedTop (28.0f).withTrimmedBottom (20.0f);
    }

    /** Lower edge of band b; the bands span 30 Hz to 18 kHz evenly in log frequency. */
    static float bandLow (int b)    { return 30.0f * std::pow (600.0f, (float) b / (float) SpectrumEngine::numBands); }

    static float xFor (juce::Rectangle<float> plot, float hz)
    {
        return plot.getX() + plot.getWidth() * std::log (hz / 30.0f) / std::log (600.0f);
    }

    int bandAt (juce::Point<float> p) const
    {
        const auto plot = plotArea();
        if (! plot.contains (p))
            return -1;
        return juce::jlimit (0, SpectrumEngine::numBands - 1,
                             (int) ((p.x - plot.getX()) / plot.getWidth() * (float) SpectrumEngine::numBands));
    }

    Ui& ui;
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
          << "Width            " << juce::roundToInt (meter.width.load() * 100.0f) << "%\n"
          << "Sample peak max  " << value (meter.samplePeakMax.load(), -100.0f, "dBFS") << "\n"
          << "Clipped passages " << (int) meter.clips.load() << "\n"
          << "DC offset        " << juce::String (meter.dcOffset.load() * 100.0f, 3) << "%\n";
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
        menu.addSeparator();
        menu.addItem (3, "Export report...");
        menu.addItem (4, "Export loudness timeline (CSV)...");
        menu.addItem (6, "Export moments (CSV)...");
        menu.addItem (5, "Save window snapshot (PNG)...");
        menu.addSeparator();
        menu.addItem (2, "Reset measurement");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                            [safe = juce::Component::SafePointer<StatsView> (this)] (int result)
                            {
                                if (safe == nullptr)
                                    return;
                                if (result == 1)
                                    juce::SystemClipboard::copyTextToClipboard (safe->onFullReport ? safe->onFullReport() : safe->report());
                                else if (result == 2 && safe->onReset)
                                    safe->onReset();
                                else if (result >= 3 && safe->onExport)
                                    safe->onExport (result - 3);
                            });
    }

    std::function<void()> onReset;
    std::function<juce::String()> onFullReport;   // the report with checks and tonal balance added
    std::function<void (int)> onExport;           // 0 report, 1 timeline, 2 snapshot, 3 moments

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
        return juce::String (help::readout (index)) + "\n\nClick to copy the loudness report, export it, the loudness timeline or the moments (CSV), save a snapshot, or reset.";
    }

    void resized() override
    {
        // Pick the grid whose tiles come closest to a comfortable 2:1, so the
        // readouts work as a strip, a sidebar or a block.
        const auto panel = getLocalBounds().toFloat().reduced (4.0f);   // as drawPanel
        int columns = numTiles;
        float best = 1.0e9f, bestFit = 0.0f;
        for (int c : { 1, 2, 5, 10 })   // counts that leave no ragged last row
        {
            const int r = (numTiles + c - 1) / c;
            const float tw = panel.getWidth() / (float) c, th = panel.getHeight() / (float) r;
            if (tw < 84.0f || th < 44.0f)
            {
                // too small for any comfortable grid: fall back to the least cramped one
                const float fit = juce::jmin (tw / 84.0f, th / 44.0f);
                if (best >= 1.0e9f && fit > bestFit) { bestFit = fit; columns = c; }
                continue;
            }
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
        juce::String peakNote = "dBTP";
        if (overs > 0)
            peakNote = juce::String ((int) overs) + (overs == 1 ? " over -1 dBTP" : " overs -1 dBTP");
        else if (hasTp)
        {
            // headroom to the ceiling the mastering checks use for the chosen profile
            const float ceiling = checks::truePeakCeiling (ui.checkProfile);
            peakNote = tp <= ceiling ? juce::String (ceiling - tp, 1) + " dB under " + juce::String (ceiling, 1)
                                     : juce::String (tp - ceiling, 1) + " dB over " + juce::String (ceiling, 1);
        }
        next[4] = { "TRUE PEAK",  formatLevel (tp, -100.0f), peakNote,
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


//==============================================================================
inline juce::Colour statusColour (const Theme& t, checks::Status s)
{
    switch (s)
    {
        case checks::pass: return t.a;
        case checks::warn: return t.warn;
        case checks::fail: return t.hot;
        case checks::notYet: default: return t.dim;
    }
}

/** Mastering checklist: each measurement judged pass / check / fail for the
    chosen kind of delivery, with a short piece of advice. */
class ChecksView final : public juce::Component,
                         public juce::TooltipClient
{
public:
    explicit ChecksView (Ui& u) : ui (u)       { setOpaque (true); }

    void refresh()
    {
        if (ui.assessment.version != shownVersion)
        {
            shownVersion = ui.assessment.version;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "CHECKS");
        profileArea = panel.reduced (12.0f, 9.0f).withTrimmedRight (22.0f).removeFromTop (12.0f);
        drawCornerNote (g, panel, t, juce::String ("FOR ") + juce::String (checks::profileName (ui.checkProfile)).toUpperCase());

        const auto& results = ui.assessment.results;
        auto area = panel.reduced (12.0f, 0.0f).withTrimmedTop (26.0f).withTrimmedBottom (8.0f);

        checks::Status worst = checks::notYet;
        const auto verdict = checks::summary (results, worst);
        g.setColour (statusColour (t, worst));
        g.setFont (uiFont (13.0f, true));
        g.drawText (worst == checks::pass ? "All clear: " + verdict : verdict, area.removeFromTop (20.0f), juce::Justification::centredLeft, true);
        area.removeFromTop (4.0f);

        rows.clear();
        if (results.empty())
            return;
        // two columns (without the advice) when one is too short for every row
        const int n = (int) results.size();
        const int columnsCount = area.getHeight() / (float) n < 15.0f && area.getWidth() >= 330.0f ? 2 : 1;
        const int perColumn = (n + columnsCount - 1) / columnsCount;
        const float rowH = juce::jlimit (13.0f, 24.0f, area.getHeight() / (float) perColumn);
        const float fs = juce::jmin (12.0f, rowH * 0.66f);
        const float colW = area.getWidth() / (float) columnsCount;
        const bool wide = columnsCount == 1 && area.getWidth() >= 380.0f;
        const float nameW = juce::jmin (140.0f, colW * (wide ? 0.3f : 0.5f));
        const float valueW = juce::jmin (110.0f, colW * (wide ? 0.22f : 0.42f));
        const auto top = area;

        for (int index = 0; index < n; ++index)
        {
            const auto& r = results[(size_t) index];
            const int column = index / perColumn, line = index % perColumn;
            auto row = juce::Rectangle<float> (top.getX() + colW * (float) column, top.getY() + rowH * (float) line, colW - 8.0f, rowH);
            if (row.getBottom() > top.getBottom() + 1.0f)
            {
                rows.push_back ({});   // keeps rows[i] matching results[i] for tooltips
                continue;
            }
            rows.push_back (row);
            const auto c = statusColour (t, r.status);
            const float d = juce::jmin (8.0f, rowH * 0.4f);
            g.setColour (c);
            if (r.status == checks::notYet)
                g.drawEllipse (row.getX() + 1.0f, row.getCentreY() - d * 0.5f, d, d, 1.2f);
            else
                g.fillEllipse (row.getX() + 1.0f, row.getCentreY() - d * 0.5f, d, d);

            auto cells = row.withTrimmedLeft (d + 8.0f);
            g.setFont (uiFont (fs));
            g.setColour (t.text);
            g.drawText (r.name, cells.removeFromLeft (nameW), juce::Justification::centredLeft, true);
            g.setFont (uiFont (fs, true));
            g.setColour (r.status == checks::notYet ? t.dim : c);
            g.drawText (r.value, cells.removeFromLeft (valueW), juce::Justification::centredLeft, true);
            if (wide)
            {
                g.setFont (uiFont (juce::jmin (11.0f, fs)));
                g.setColour (t.dim);
                g.drawText (r.advice, cells, juce::Justification::centredLeft, true);
            }
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! profileArea.expanded (0.0f, 4.0f).contains (e.position) || ! onProfile)
            return;
        juce::PopupMenu menu;
        menu.setLookAndFeel (&getLookAndFeel());
        menu.addSectionHeader ("Check for");
        for (int p = 0; p < checks::numProfiles; ++p)
            menu.addItem (p + 1, checks::profileName (p), true, p == ui.checkProfile);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                            [safe = juce::Component::SafePointer<ChecksView> (this)] (int result)
                            {
                                if (safe != nullptr && result > 0 && safe->onProfile)
                                    safe->onProfile (result - 1);
                            });
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        setMouseCursor (profileArea.expanded (0.0f, 4.0f).contains (e.position) ? juce::MouseCursor::PointingHandCursor
                                                                                  : juce::MouseCursor::NormalCursor);
    }

    std::function<void (int)> onProfile;

    juce::String getTooltip() override
    {
        if (! ui.tooltips)
            return {};
        const auto p = getMouseXYRelative().toFloat();
        if (profileArea.expanded (0.0f, 4.0f).contains (p))
            return "Check for: click to choose what the checks judge against (mix, streaming master, loud master, broadcast).";
        for (size_t i = 0; i < rows.size() && i < ui.assessment.results.size(); ++i)
            if (rows[i].contains (p))
            {
                const auto& r = ui.assessment.results[i];
                auto tip = r.name + ": " + explain (r.name) + (r.status == checks::notYet ? juce::String() : "\n\nNow: " + r.value + ", " + r.advice + ".");
                const auto& moments = ui.assessment.moments;
                auto when = [&] (exporting::Moment::Kind kind, const char* what)
                {
                    const auto list = exporting::momentsList (moments, kind);
                    if (list.isNotEmpty())
                        tip << "\n" << what << " " << list << " (time since reset).";
                };
                if (r.name == "True peak")          when (exporting::Moment::over, "Over -1 dBTP at");
                if (r.name == "Clipping")           when (exporting::Moment::clip, "Clipped at");
                if (r.name == "Mono compatibility") when (exporting::Moment::phase, "Out of phase at");
                if (r.name == "Loudness")           when (exporting::Moment::loudest, "Loudest 3 seconds at");
                return tip;
            }
        return help::panel (pChecks);
    }

private:
    juce::String explain (const juce::String& name) const
    {
        const int p = ui.checkProfile;
        if (name == "Loudness")
            return p == checks::mixing ? "integrated loudness of the mix. Passes at -16 LUFS or quieter, so mastering has room to work."
                 : p == checks::broadcast ? "integrated loudness against the target, within 0.5 LU (1 LU is the outer limit)."
                 : "integrated loudness against the target in Settings, within 1 LU (2.5 LU is worth a look).";
        if (name == "True peak")
            return p == checks::mixing ? "the highest inter-sample peak. A mix should peak at -3 dBTP or lower."
                 : p == checks::loud ? "the highest inter-sample peak. Loud masters pass up to -0.3 dBTP; over 0 fails."
                 : "the highest inter-sample peak. Passes at -1 dBTP or lower, so lossy encoding does not clip.";
        if (name == "Clipping")
            return "passages where three or more samples in a row sit at full scale, or any sample goes over it. Counts each passage once.";
        if (name == "Dynamics (PLR)")
            return p == checks::mixing || p == checks::broadcast ? "true peak minus integrated loudness. 12 dB or more passes; under 9 dB fails."
                 : p == checks::loud ? "true peak minus integrated loudness. 6 dB or more passes; under 4.5 dB fails."
                 : "true peak minus integrated loudness. 8 dB or more passes; under 6 dB fails.";
        if (name == "Loudness range")
            return p == checks::broadcast ? "how much the loudness moves (LRA). Over 20 LU is worth a look." : "how much the loudness moves (LRA). Over 15 LU, or under 2 LU, is worth a look.";
        if (name == "Mono compatibility")
            return "correlation over the whole measurement. Below 0 fails (parts cancel in mono); under +0.2, or a passage below -0.3, is worth a look.";
        if (name == "Low end")
            return "whether the bass below the mono-check frequency is mono. Wide bass is worth a look; out of phase fails.";
        if (name == "Balance")
            return "energy of left against right over the whole measurement. Under 0.5 dB passes; over 1.5 dB fails.";
        if (name == "DC offset")
            return "the average of the waveform. Under 0.1% (-60 dB) passes; over 1% (-40 dB) fails.";
        if (name == "Tonal balance")
            return "the six bands of the tonal balance panel against its target. Passes when every band is within the target range.";
        return {};
    }

    Ui& ui;
    std::vector<juce::Rectangle<float>> rows;
    juce::Rectangle<float> profileArea;
    int shownVersion = -1;
};

//==============================================================================
/** Dynamics: a histogram of PSR over the measurement, plus crest factor and
    the other numbers that describe how hard a track is limited. */
class DynamicsView final : public juce::Component,
                           public juce::TooltipClient
{
public:
    static constexpr int numBins = 50;            // 0.5 dB steps
    static constexpr float binWidth = 0.5f;

    DynamicsView (Ui& u, LoudnessMeter& m) : ui (u), meter (m)   { setOpaque (true); }

    /** Folds new history into the histogram and repaints if anything changed. */
    void refresh()
    {
        const uint32_t start = meter.historyStart.load (std::memory_order_relaxed);
        const uint32_t count = meter.historyCount.load (std::memory_order_acquire);
        if (start != seenStart)
        {
            seenStart = start;
            processed = start;
            histogram.fill (0);
            loudness.fill (0);
            total = 0;
        }

        constexpr uint32_t window = 30;   // 3 s of 100 ms true peaks
        const uint32_t oldest = count > (uint32_t) LoudnessMeter::historySize - window ? count - ((uint32_t) LoudnessMeter::historySize - window) : 0;
        processed = juce::jmax (processed, oldest, start + window - 1);
        bool changed = false;
        for (; processed < count; ++processed)
        {
            const float s = meter.historyS[processed % LoudnessMeter::historySize].load (std::memory_order_relaxed);
            if (s <= -70.0f)
                continue;
            float peak = -200.0f;
            for (uint32_t k = processed + 1 - window; k <= processed; ++k)
                peak = juce::jmax (peak, meter.historyP[k % LoudnessMeter::historySize].load (std::memory_order_relaxed));
            const float psr = peak - s;
            histogram[(size_t) juce::jlimit (0, numBins - 1, (int) (psr / binWidth))] += 1;
            loudness[(size_t) juce::jlimit (0, loudBins - 1, (int) std::floor (s - loudLow))] += 1;
            ++total;
            changed = true;
        }

        Readings next;
        next.psr = readDiff (meter.peakShort, meter.shortTerm, -100.0f, -70.0f);
        next.crest = readDiff (meter.samplePeakShort, meter.rmsShort, -100.0f, -100.0f);
        next.plr = readDiff (meter.truePeakMax, meter.integrated, -100.0f, -70.0f);
        next.samplePeak = meter.samplePeakMax.load (std::memory_order_relaxed);
        next.rms = meter.rmsShort.load (std::memory_order_relaxed);
        next.dc = meter.dcOffset.load (std::memory_order_relaxed);
        next.clips = meter.clips.load (std::memory_order_relaxed);
        next.integrated = meter.integrated.load (std::memory_order_relaxed);
        next.shortTerm = meter.shortTerm.load (std::memory_order_relaxed);
        if (changed || ! (next == shown))
        {
            shown = next;
            repaint();
        }
    }

    float medianPsr() const
    {
        if (total == 0)
            return -1.0f;
        uint32_t cum = 0;
        for (int b = 0; b < numBins; ++b)
        {
            cum += histogram[(size_t) b];
            if (cum * 2 >= total)
                return ((float) b + 0.5f) * binWidth;
        }
        return (float) numBins * binWidth;
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "DYNAMICS");
        const float median = medianPsr();
        if (showLoudness)
            drawCornerNote (g, panel, t, shown.integrated > -70.0f ? "SHORT-TERM LOUDNESS  INTEGRATED " + juce::String (shown.integrated, 1) : juce::String ("SHORT-TERM LOUDNESS"));
        else
            drawCornerNote (g, panel, t, median >= 0.0f ? "TYPICAL PSR " + juce::String (median, 1) + " DB" : juce::String ("PLAY TO MEASURE"));

        auto area = panel.reduced (12.0f, 0.0f).withTrimmedTop (28.0f).withTrimmedBottom (10.0f);
        const bool side = area.getWidth() > area.getHeight() * 1.6f;
        auto numbers = side ? area.removeFromRight (juce::jmin (210.0f, area.getWidth() * 0.42f))
                            : area.removeFromBottom (juce::jmin (64.0f, area.getHeight() * 0.42f));
        if (side)
            area.removeFromRight (12.0f);
        else
            area.removeFromBottom (6.0f);

        histogramArea = area;
        if (showLoudness)
            drawLoudness (g, area);
        else
            drawHistogram (g, area, median);
        drawNumbers (g, numbers, side);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (histogramArea.contains (e.position))
        {
            showLoudness = ! showLoudness;
            repaint();
        }
    }

    bool isShowingLoudness() const noexcept   { return showLoudness; }
    void setShowLoudness (bool b)             { showLoudness = b; repaint(); }

    juce::String getTooltip() override
    {
        if (! ui.tooltips)
            return {};
        const auto p = getMouseXYRelative().toFloat();
        for (const auto& c : cells)
            if (c.area.contains (p))
                return c.tip;
        if (histogramArea.contains (p))
            return showLoudness
                ? juce::String ("Short-term loudness over the song: how much time it spent at each level (1 LU steps). A narrow hill means "
                                "even loudness, a wide one big changes between parts. The dashed line is your target, the solid one the "
                                "integrated loudness, the triangle the loudness now. Click to show PSR.")
                : juce::String ("PSR over the song: how much time it spent at each peak-to-loudness ratio. Below 6 dB sounds squashed, "
                                "above 9 dB open. The line is the typical (median) PSR, the triangle PSR now. Click to show short-term loudness.");
        return help::panel (pDynamics);
    }

private:
    struct Readings
    {
        float psr = -1.0f, crest = -1.0f, plr = -1.0f, samplePeak = -120.0f, rms = -120.0f, dc = 0.0f;
        float integrated = -100.0f, shortTerm = -100.0f;
        uint32_t clips = 0;
        bool operator== (const Readings& o) const
        {
            auto same = [] (float a, float b) { return std::abs (a - b) < 0.05f; };
            return same (psr, o.psr) && same (crest, o.crest) && same (plr, o.plr) && same (samplePeak, o.samplePeak)
                && same (rms, o.rms) && std::abs (dc - o.dc) < 1.0e-5f && clips == o.clips
                && same (integrated, o.integrated) && same (shortTerm, o.shortTerm);
        }
    };

    struct Cell { juce::Rectangle<float> area; juce::String tip; };

    static float readDiff (const std::atomic<float>& a, const std::atomic<float>& b, float floorA, float floorB)
    {
        const float x = a.load (std::memory_order_relaxed), y = b.load (std::memory_order_relaxed);
        return x > floorA && y > floorB ? x - y : -1.0f;
    }

    void drawHistogram (juce::Graphics& g, juce::Rectangle<float> r, float median)
    {
        const auto& t = ui.theme;
        if (r.getHeight() < 30.0f || r.getWidth() < 60.0f)
            return;

        auto labels = r.removeFromBottom (12.0f);
        const float maxPsr = 20.0f;
        const int bins = (int) (maxPsr / binWidth);
        auto xFor = [&] (float psr) { return r.getX() + r.getWidth() * juce::jlimit (0.0f, 1.0f, psr / maxPsr); };

        // zones: squashed / dense / open
        g.setColour (t.hot.withAlpha (0.06f));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (r.getX(), r.getY(), xFor (6.0f), r.getBottom()));
        g.setColour (t.warn.withAlpha (0.05f));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xFor (6.0f), r.getY(), xFor (9.0f), r.getBottom()));

        g.setFont (capsFont (9.0f));
        g.setColour (t.dim);
        for (int db = 0; db <= 20; db += 4)
        {
            const float x = xFor ((float) db);
            g.setColour (t.line.withAlpha (0.6f));
            g.fillRect (x, r.getY(), 1.0f, r.getHeight());
            g.setColour (t.dim);
            g.drawText (juce::String (db), juce::Rectangle<float> (x - 14.0f, labels.getY(), 28.0f, 12.0f), juce::Justification::centred, false);
        }
        g.drawText ("SQUASHED", r.withWidth (xFor (6.0f) - r.getX()).removeFromTop (12.0f).reduced (3.0f, 0.0f), juce::Justification::centredLeft, false);
        g.drawText ("OPEN", r.removeFromTop (12.0f).reduced (3.0f, 0.0f), juce::Justification::centredRight, false);

        uint32_t peak = 1;
        for (int b = 0; b < bins; ++b)
            peak = juce::jmax (peak, histogram[(size_t) b]);
        if (total == 0)
        {
            g.setColour (t.dim);
            g.setFont (uiFont (11.0f));
            g.drawText ("PSR over the song appears here", r, juce::Justification::centred, false);
            return;
        }

        const float w = r.getWidth() / (float) bins;
        for (int b = 0; b < bins; ++b)
        {
            const uint32_t n = histogram[(size_t) b] + (b == bins - 1 ? overflow (bins) : 0u);
            if (n == 0)
                continue;
            const float psr = ((float) b + 0.5f) * binWidth;
            const float h = r.getHeight() * juce::jmin (1.0f, (float) n / (float) peak);
            g.setColour ((psr < 6.0f ? t.hot : (psr < 9.0f ? t.warn : t.a)).withAlpha (0.85f));
            g.fillRect (r.getX() + w * (float) b + 0.5f, r.getBottom() - h, juce::jmax (1.0f, w - 1.0f), h);
        }

        if (median >= 0.0f)
        {
            g.setColour (t.text);
            g.fillRect (xFor (median) - 0.5f, r.getY(), 1.5f, r.getHeight());
        }
        if (shown.psr >= 0.0f)   // live PSR
        {
            const float x = xFor (shown.psr);
            juce::Path p;
            p.addTriangle (x - 4.0f, r.getBottom() + 1.0f, x + 4.0f, r.getBottom() + 1.0f, x, r.getBottom() - 6.0f);
            g.setColour (t.text);
            g.fillPath (p);
        }
    }

    void drawLoudness (juce::Graphics& g, juce::Rectangle<float> r)
    {
        const auto& t = ui.theme;
        if (r.getHeight() < 30.0f || r.getWidth() < 60.0f)
            return;

        auto labels = r.removeFromBottom (12.0f);
        auto xFor = [&] (float lufs) { return r.getX() + r.getWidth() * juce::jlimit (0.0f, 1.0f, (lufs - loudLow) / (float) loudBins); };

        g.setFont (capsFont (9.0f));
        for (int db = (int) loudLow; db <= (int) loudLow + loudBins; db += 8)
        {
            const float x = xFor ((float) db);
            g.setColour (t.line.withAlpha (0.6f));
            g.fillRect (x, r.getY(), 1.0f, r.getHeight());
            g.setColour (t.dim);
            g.drawText (juce::String (db), juce::Rectangle<float> (x - 14.0f, labels.getY(), 28.0f, 12.0f), juce::Justification::centred, false);
        }

        if (total == 0)
        {
            g.setColour (t.dim);
            g.setFont (uiFont (11.0f));
            g.drawText ("Short-term loudness over the song appears here", r, juce::Justification::centred, false);
            return;
        }

        uint32_t peak = 1;
        for (auto n : loudness)
            peak = juce::jmax (peak, n);
        const float w = r.getWidth() / (float) loudBins;
        const float target = ui.targetLufs;
        for (int b = 0; b < loudBins; ++b)
        {
            const uint32_t n = loudness[(size_t) b];
            if (n == 0)
                continue;
            const float lufs = loudLow + (float) b + 0.5f;
            const float h = r.getHeight() * (float) n / (float) peak;
            g.setColour ((lufs > target + 3.0f ? t.warn : t.a).withAlpha (0.85f));
            g.fillRect (r.getX() + w * (float) b + 0.5f, r.getBottom() - h, juce::jmax (1.0f, w - 1.0f), h);
        }

        // target (dashed) and integrated (solid)
        {
            const float x = xFor (target);
            const float dash[] = { 3.0f, 3.0f };
            g.setColour (t.dim);
            g.drawDashedLine (juce::Line<float> (x, r.getY(), x, r.getBottom()), dash, 2, 1.0f);
        }
        if (shown.integrated > -70.0f)
        {
            g.setColour (t.text);
            g.fillRect (xFor (shown.integrated) - 0.5f, r.getY(), 1.5f, r.getHeight());
        }
        if (shown.shortTerm > -70.0f)
        {
            const float x = xFor (shown.shortTerm);
            juce::Path p;
            p.addTriangle (x - 4.0f, r.getBottom() + 1.0f, x + 4.0f, r.getBottom() + 1.0f, x, r.getBottom() - 6.0f);
            g.setColour (t.text);
            g.fillPath (p);
        }
    }

    uint32_t overflow (int bins) const
    {
        uint32_t n = 0;
        for (int b = bins; b < numBins; ++b)
            n += histogram[(size_t) b];
        return n;
    }

    void drawNumbers (juce::Graphics& g, juce::Rectangle<float> r, bool side)
    {
        const auto& t = ui.theme;
        cells.clear();
        const float dcPercent = shown.dc * 100.0f;
        struct Item { const char* label; juce::String value; juce::Colour colour; const char* tip; };
        const Item items[] = {
            { "PSR NOW", shown.psr >= 0.0f ? juce::String (shown.psr, 1) + " dB" : juce::String ("--"),
              shown.psr >= 0.0f && shown.psr < 6.0f ? t.hot : t.text,
              "PSR now: true peak of the last 3 seconds minus short-term loudness. The triangle under the histogram." },
            { "CREST", shown.crest >= 0.0f ? juce::String (shown.crest, 1) + " dB" : juce::String ("--"), t.text,
              "Crest factor: sample peak minus RMS over the last 3 seconds. A sine wave is 3 dB; open mixes 12-18 dB; loud masters 6-9 dB." },
            { "PLR", shown.plr >= 0.0f ? juce::String (shown.plr, 1) + " dB" : juce::String ("--"), t.text,
              "PLR: highest true peak minus integrated loudness, over the whole measurement." },
            { "SAMPLE PEAK", formatLevel (shown.samplePeak, -100.0f) + (shown.samplePeak > -100.0f ? " dB" : ""),
              shown.samplePeak > -0.01f ? t.hot : t.text,
              "Sample peak: the highest sample value since reset, in dBFS. Unlike true peak, it ignores peaks between samples." },
            { "RMS 3 S", formatLevel (shown.rms, -100.0f) + (shown.rms > -100.0f ? " dB" : ""), t.text,
              "RMS: unweighted average level of the last 3 seconds, in dBFS (a full-scale sine reads -3 dB)." },
            { "DC OFFSET", dcPercent < 0.001f ? juce::String ("none") : (dcPercent < 0.01f ? juce::String ("<0.01%") : juce::String (dcPercent, 2) + "%"),
              shown.dc > 0.01f ? t.hot : (shown.dc > 0.001f ? t.warn : t.text),
              "DC offset: how far the waveform's average sits from zero. Anything over 0.1% wastes headroom; a high-pass filter removes it." },
            { "CLIPS", shown.clips == 0 ? juce::String ("0") : juce::String ((int) shown.clips), shown.clips > 0 ? t.hot : t.text,
              "Clips: passages since reset where three or more samples in a row hit full scale, or a sample went over it." },
        };
        const int n = (int) std::size (items);
        const int columns = side ? 1 : 4;
        const int rowsCount = (n + columns - 1) / columns;
        const float cw = r.getWidth() / (float) columns, ch = r.getHeight() / (float) rowsCount;
        const float fs = juce::jlimit (10.0f, 13.0f, ch * 0.62f);
        for (int i = 0; i < n; ++i)
        {
            auto cell = juce::Rectangle<float> (r.getX() + cw * (float) (i % columns), r.getY() + ch * (float) (i / columns), cw, ch);
            cells.push_back ({ cell, items[i].tip });
            auto label = side ? cell.removeFromLeft (cell.getWidth() * 0.5f) : cell.removeFromLeft (juce::jmin (76.0f, cell.getWidth() * 0.55f));
            g.setColour (t.dim);
            g.setFont (capsFont (9.0f));
            g.drawText (items[i].label, label, juce::Justification::centredLeft, true);
            g.setColour (items[i].colour);
            g.setFont (uiFont (fs, true));
            g.drawText (items[i].value, cell, side ? juce::Justification::centredRight : juce::Justification::centredLeft, true);
        }
    }

    Ui& ui;
    LoudnessMeter& meter;
    static constexpr int loudBins = 40;          // 1 LU steps
    static constexpr float loudLow = -40.0f;     // LUFS at the left edge
    std::array<uint32_t, numBins> histogram {};
    std::array<uint32_t, loudBins> loudness {};
    uint32_t total = 0, processed = 0, seenStart = 0xffffffffu;
    bool showLoudness = false;
    juce::Rectangle<float> histogramArea;
    Readings shown;
    std::vector<Cell> cells;
};

//==============================================================================
/** Tonal balance: six broad bands of the average spectrum against a target
    range, from a reference or a rough genre curve. */
class TonalView final : public juce::Component,
                        public juce::TooltipClient
{
public:
    explicit TonalView (Ui& u) : ui (u)        { setOpaque (true); }

    void refresh()
    {
        if (ui.assessment.tonalVersion != shownVersion)
        {
            shownVersion = ui.assessment.tonalVersion;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto& a = ui.assessment;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "TONAL BALANCE");
        drawCornerNote (g, panel, t, a.hasTarget ? "VS " + a.targetName.toUpperCase() : juce::String());

        auto area = panel.reduced (12.0f, 0.0f).withTrimmedTop (28.0f).withTrimmedBottom (8.0f);
        auto labels = area.removeFromBottom (14.0f);
        auto values = area.removeFromTop (14.0f);
        constexpr float span = 12.0f;   // dB either side of the target
        auto yFor = [&] (float db) { return area.getCentreY() - area.getHeight() * 0.5f * juce::jlimit (-1.0f, 1.0f, db / span); };

        g.setColour (t.line.withAlpha (0.7f));
        g.fillRect (area.getX(), area.getCentreY(), area.getWidth(), 1.0f);
        g.setFont (capsFont (8.5f));
        for (float db : { -6.0f, 6.0f })
        {
            g.setColour (t.line.withAlpha (0.35f));
            g.fillRect (area.getX(), yFor (db), area.getWidth(), 1.0f);
        }

        columns.clear();
        const float cw = area.getWidth() / (float) tonal::numBands;
        for (int b = 0; b < tonal::numBands; ++b)
        {
            const auto col = juce::Rectangle<float> (area.getX() + cw * (float) b, area.getY(), cw, area.getHeight());
            columns.push_back (col.withY (panel.getY()).withBottom (labels.getBottom()));
            if (ui.soloBand == b)
            {
                g.setColour (t.warn.withAlpha (0.10f));
                g.fillRoundedRectangle (col.withTop (values.getY()).withBottom (labels.getBottom()).reduced (2.0f, -2.0f), 5.0f);
            }
            const auto inner = col.reduced (juce::jmin (12.0f, cw * 0.18f), 0.0f);
            const float target = a.hasTarget ? a.target[(size_t) b] : 0.0f;
            const float tol = a.hasTarget ? a.tolerance[(size_t) b] : 0.0f;

            if (a.hasTarget)
            {
                // the target range, drawn relative to the middle line
                const float top = yFor (tol), bottom = yFor (-tol);
                g.setColour (t.text.withAlpha (0.07f));
                g.fillRoundedRectangle (inner.withTop (top).withBottom (bottom), 3.0f);
                g.setColour (t.text.withAlpha (0.18f));
                g.drawRoundedRectangle (inner.withTop (top).withBottom (bottom), 3.0f, 1.0f);
            }

            g.setFont (capsFont (9.0f));
            g.setColour (t.dim);
            g.drawText (cw < 64.0f ? tonal::bands()[(size_t) b].shortName : juce::String (tonal::bands()[(size_t) b].name).toUpperCase(),
                        labels.withX (col.getX()).withWidth (cw), juce::Justification::centred, false);

            if (! a.hasLevels)
                continue;

            const float d = a.levels[(size_t) b] - target;
            const float outside = std::abs (d) - tol;
            const auto c = ! a.hasTarget ? t.a : (outside <= 0.0f ? t.a : (outside <= 3.0f || ! a.targetIsReference ? t.warn : t.hot));
            const float y = yFor (d);
            g.setColour (c.withAlpha (0.35f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (inner.getCentreX() - 1.5f, juce::jmin (y, area.getCentreY()),
                                                                    inner.getCentreX() + 1.5f, juce::jmax (y, area.getCentreY())));
            g.setColour (c);
            g.fillRoundedRectangle (inner.getX(), y - 2.5f, inner.getWidth(), 5.0f, 2.5f);

            g.setFont (uiFont (11.0f, true));
            g.drawText ((d >= 0.0f ? "+" : "") + juce::String (d, 1), values.withX (col.getX()).withWidth (cw), juce::Justification::centred, false);
        }

        if (! a.hasLevels)
        {
            g.setColour (t.dim);
            g.setFont (uiFont (11.5f));
            g.drawText ("Play a few seconds of the track", area, juce::Justification::centred, false);
        }
    }

    std::function<void (int)> onSoloBand;

    void mouseUp (const juce::MouseEvent& e) override
    {
        for (int b = 0; b < (int) columns.size(); ++b)
            if (columns[(size_t) b].contains (e.position) && onSoloBand)
                onSoloBand (b);
    }

    juce::String getTooltip() override
    {
        if (! ui.tooltips)
            return {};
        const auto p = getMouseXYRelative().toFloat();
        const auto& a = ui.assessment;
        for (int b = 0; b < (int) columns.size(); ++b)
            if (columns[(size_t) b].contains (p) && a.hasLevels)
            {
                const auto& band = tonal::bands()[(size_t) b];
                juce::String tip;
                tip << band.name << " (" << formatFrequency (band.lo) << " - " << formatFrequency (band.hi) << "): ";
                if (a.hasTarget)
                {
                    const float d = a.levels[(size_t) b] - a.target[(size_t) b];
                    tip << juce::String (std::abs (d), 1) << " dB " << (d >= 0.0f ? "above " : "below ") << a.targetName
                        << ", which allows +/-" << juce::String (a.tolerance[(size_t) b], 1) << " dB here.";
                }
                else
                {
                    tip << juce::String (a.levels[(size_t) b], 1) << " dB against the middle of the spectrum.";
                }
                tip << (ui.soloBand == b ? " Click to stop soloing it." : " Click to solo this band on the output.");
                return tip;
            }
        return help::panel (pTonal);
    }

private:
    Ui& ui;
    std::vector<juce::Rectangle<float>> columns;
    int shownVersion = -1;
};


//==============================================================================
/** This track against the reference in six broad bands: tone, stereo width
    and punch (dynamics), each as a difference from the reference. */
class CompareView final : public juce::Component,
                          public juce::TooltipClient
{
public:
    explicit CompareView (Ui& u) : ui (u)      { setOpaque (true); }

    void refresh()
    {
        if (ui.assessment.tonalVersion != shownVersion)
        {
            shownVersion = ui.assessment.tonalVersion;
            repaint();
        }
    }

    enum Row { tone = 0, width, punch, numRows };

    /** Difference from the reference for a row and band; false if either side is missing. */
    bool difference (int row, int band, float& mine, float& theirs) const
    {
        const auto& a = ui.assessment;
        if (row == tone)
        {
            if (! a.hasLevels || ! a.hasReferenceLevels)
                return false;
            mine = a.levels[(size_t) band];
            theirs = a.referenceLevels[(size_t) band];
            return true;
        }
        if (! a.hasProfile || ! ui.hasReferenceProfile)
            return false;
        mine = row == width ? a.profile.width[band] * 100.0f : a.profile.dynamics[band];
        theirs = row == width ? ui.referenceProfile.width[band] * 100.0f : ui.referenceProfile.dynamics[band];
        return true;
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "REFERENCE COMPARE");
        const bool hasRef = ! ui.reference.empty();
        drawCornerNote (g, panel, t, hasRef ? "VS " + ui.referenceName.upToLastOccurrenceOf (".", false, false).toUpperCase()
                                            : juce::String ("NO REFERENCE"));

        auto area = panel.reduced (12.0f, 0.0f).withTrimmedTop (28.0f).withTrimmedBottom (8.0f);
        auto header = area.removeFromBottom (14.0f);
        const float labelW = juce::jmin (64.0f, area.getWidth() * 0.16f);
        const float cw = (area.getWidth() - labelW) / (float) tonal::numBands;
        const float rh = area.getHeight() / (float) numRows;
        cells.clear();

        g.setFont (capsFont (9.0f));
        g.setColour (t.dim);
        for (int b = 0; b < tonal::numBands; ++b)
            g.drawText (cw < 64.0f ? tonal::bands()[(size_t) b].shortName : juce::String (tonal::bands()[(size_t) b].name).toUpperCase(),
                        juce::Rectangle<float> (area.getX() + labelW + cw * (float) b, header.getY(), cw, 14.0f), juce::Justification::centred, false);

        static const char* rowNames[numRows] = { "TONE", "WIDTH", "PUNCH" };
        static const float spans[numRows] = { 6.0f, 25.0f, 6.0f };      // full bar: dB, % points, dB
        static const float okay[numRows] = { 2.0f, 8.0f, 1.5f };
        static const float far[numRows] = { 4.0f, 15.0f, 3.0f };

        for (int row = 0; row < numRows; ++row)
        {
            auto r = juce::Rectangle<float> (area.getX(), area.getY() + rh * (float) row, area.getWidth(), rh);
            g.setColour (t.dim);
            g.setFont (capsFont (9.0f));
            g.drawText (rowNames[row], r.removeFromLeft (labelW), juce::Justification::centredLeft, false);
            if (row > 0)
            {
                g.setColour (t.line.withAlpha (0.5f));
                g.fillRect (r.getX(), r.getY(), r.getWidth(), 1.0f);
            }

            for (int b = 0; b < tonal::numBands; ++b)
            {
                const auto cell = juce::Rectangle<float> (r.getX() + cw * (float) b, r.getY(), cw, rh);
                cells.push_back ({ cell, row, b });
                if (ui.soloBand == b)
                {
                    g.setColour (t.warn.withAlpha (0.10f));
                    g.fillRect (cell.reduced (2.0f, 0.0f));
                }
                auto inner = cell.reduced (juce::jmin (8.0f, cw * 0.1f), juce::jmin (6.0f, rh * 0.14f));
                float mine = 0.0f, theirs = 0.0f;
                const bool both = difference (row, b, mine, theirs);

                if (! both)
                {
                    // no reference: this track's own value, plainly
                    const auto& a = ui.assessment;
                    const bool have = row == tone ? a.hasLevels : a.hasProfile;
                    if (! have)
                        continue;
                    const float v = row == tone ? a.levels[(size_t) b] : (row == width ? a.profile.width[b] * 100.0f : a.profile.dynamics[b]);
                    g.setColour (t.text.withAlpha (0.8f));
                    g.setFont (uiFont (juce::jmin (12.0f, rh * 0.4f)));
                    g.drawText (row == width ? juce::String (juce::roundToInt (v)) + "%" : (row == tone && v >= 0.0f ? "+" : "") + juce::String (v, 1),
                                inner, juce::Justification::centred, false);
                    continue;
                }

                const float d = mine - theirs;
                const auto c = std::abs (d) <= okay[row] ? t.a : (std::abs (d) <= far[row] ? t.warn : t.hot);
                auto bar = inner.removeFromBottom (juce::jmin (6.0f, inner.getHeight() * 0.3f));
                g.setColour (t.line.withAlpha (0.8f));
                g.fillRoundedRectangle (bar, 2.0f);
                const float half = bar.getWidth() * 0.5f * juce::jlimit (-1.0f, 1.0f, d / spans[row]);
                g.setColour (c);
                g.fillRoundedRectangle (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (bar.getCentreX(), bar.getCentreX() + half), bar.getY(),
                                                                                    juce::jmax (bar.getCentreX(), bar.getCentreX() + half), bar.getBottom()), 2.0f);
                g.setColour (t.text.withAlpha (0.6f));
                g.fillRect (bar.getCentreX() - 0.5f, bar.getY() - 2.0f, 1.0f, bar.getHeight() + 4.0f);

                g.setColour (c);
                g.setFont (uiFont (juce::jmin (12.0f, inner.getHeight() * 0.6f), true));
                const auto text = row == width ? (d >= 0.0f ? "+" : "") + juce::String (juce::roundToInt (d)) + "%"
                                               : (d >= 0.0f ? "+" : "") + juce::String (d, 1);
                g.drawText (text, inner, juce::Justification::centred, false);
            }
        }

        if (! hasRef)
        {
            g.setColour (t.dim);
            g.setFont (uiFont (10.5f));
            g.drawText ("Load a reference to compare against it", panel.reduced (12.0f, 6.0f).removeFromBottom (12.0f).translated (0.0f, -14.0f),
                        juce::Justification::centredRight, false);
        }
    }

    std::function<void (int)> onSoloBand;

    void mouseUp (const juce::MouseEvent& e) override
    {
        for (const auto& c : cells)
            if (c.area.contains (e.position) && onSoloBand)
                onSoloBand (c.band);
    }

    juce::String getTooltip() override
    {
        if (! ui.tooltips)
            return {};
        const auto p = getMouseXYRelative().toFloat();
        for (const auto& c : cells)
            if (c.area.contains (p))
            {
                const auto& band = tonal::bands()[(size_t) c.band];
                juce::String tip;
                tip << band.name << " (" << formatFrequency (band.lo) << " - " << formatFrequency (band.hi) << "), ";
                float mine = 0.0f, theirs = 0.0f;
                const bool both = difference (c.row, c.band, mine, theirs);
                if (c.row == tone)
                    tip << "tone: " << (both ? "this track is " + juce::String (std::abs (mine - theirs), 1) + " dB "
                                                + (mine >= theirs ? "louder" : "quieter") + " here than the reference, with overall loudness matched."
                                             : juce::String ("level against the middle of the spectrum."));
                else if (c.row == width)
                    tip << "width: the share of the band's energy in the side signal (0% mono, 50% fully wide)."
                        << (both ? " This track " + juce::String (juce::roundToInt (mine)) + "%, reference " + juce::String (juce::roundToInt (theirs)) + "%." : juce::String());
                else
                    tip << "punch: how far the band's loud moments rise above its typical level, a sign of how much it is compressed."
                        << (both ? " This track " + juce::String (mine, 1) + " dB, reference " + juce::String (theirs, 1) + " dB." : juce::String());
                tip << (ui.soloBand == c.band ? " Click to stop soloing the band." : " Click to solo the band on the output.");
                return tip;
            }
        return help::panel (pCompare);
    }

private:
    struct Cell { juce::Rectangle<float> area; int row, band; };

    Ui& ui;
    std::vector<Cell> cells;
    int shownVersion = -1;
};

} // namespace af
