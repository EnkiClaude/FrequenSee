#pragma once

#include "Common.h"
#include "../dsp/LoudnessMeter.h"

namespace af
{

//==============================================================================
/** Log-frequency spectrum analyser. The grid is cached in an image, so each
    frame only costs one blit plus one or two paths. */
class SpectrumView final : public juce::Component
{
public:
    explicit SpectrumView (Ui& u) : ui (u)      { setOpaque (true); }

    void invalidate()                           { grid = {}; repaint(); }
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
                case 2:   // bars
                    drawBars (g, plot, e.curveA, two ? solidA : sweep, 0.9f, 4);
                    if (two)
                        drawBars (g, plot, e.curveB, solidB, 0.55f, 4);
                    break;

                case 3:   // segments: bars seen through a row of slots
                {
                    juce::Graphics::ScopedSaveState slots (g);
                    juce::RectangleList<int> list;
                    const int pitch = juce::jmax (4, juce::roundToInt (plot.getHeight() / 36.0f));
                    for (int y = (int) plot.getBottom() - pitch; y > (int) plot.getY() - pitch; y -= pitch)
                        list.addWithoutMerging ({ (int) plot.getX(), y + 1, (int) plot.getWidth() + 1, pitch - 2 });
                    g.reduceClipRegion (list);

                    drawBars (g, plot, e.curveA, two ? solidA : sweep, 0.95f, 5);
                    if (two)
                        drawBars (g, plot, e.curveB, solidB, 0.6f, 5);
                    break;
                }

                case 4:   // mirror
                    drawMirror (g, plot, two, sweep);
                    break;

                case 5:   // stems
                    drawStems (g, plot, e.curveA, two ? solidA : sweep, 0.0f);
                    if (two)
                        drawStems (g, plot, e.curveB, solidB, 0.5f);
                    break;

                default:  // filled / line
                    drawCurves (g, plot, two, sweep);
                    break;
            }

            if (showPeaks && ui.style != 4)
            {
                buildCurve (curveB, plot, e.peakA);
                g.setColour (t.text.withAlpha (0.28f));
                g.strokePath (curveB, juce::PathStrokeType (1.0f));
            }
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

        for (int i = 1; i < SpectrumEngine::numPoints; ++i)
        {
            const float x = plot.getX() + dx * (float) i, y = yForDb (plot, db[i]);
            p.quadraticTo (px, py, (px + x) * 0.5f, (py + y) * 0.5f);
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

            if (two) g.setColour (t.a.withAlpha (0.20f));
            else     g.setGradientFill (faded (sweep, 0.30f));
            g.fillPath (fill);

            // fade the fill out towards the floor
            g.setGradientFill (juce::ColourGradient (t.panel.withAlpha (0.0f), 0.0f, plot.getY() + plot.getHeight() * 0.25f,
                                                     t.panel.withAlpha (0.9f), 0.0f, plot.getBottom(), false));
            g.fillPath (fill);
        }

        if (two)
        {
            buildCurve (curveB, plot, e.curveB);
            g.setColour (t.b.withAlpha (0.9f));
            g.strokePath (curveB, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved));
        }

        if (ui.glow)
        {
            if (two) g.setColour (t.a.withAlpha (0.13f));
            else     g.setGradientFill (faded (sweep, 0.13f));
            g.strokePath (curve, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved));
        }

        if (two) g.setColour (t.a);
        else     g.setGradientFill (sweep);
        g.strokePath (curve, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved));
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
                g.strokePath (p, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved));
            }
            if (useSolid) g.setColour (solid); else g.setGradientFill (sweep);
            g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));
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

    void drawBars (juce::Graphics& g, juce::Rectangle<float> plot, const float* db,
                   juce::ColourGradient fill, float alpha, int group) const
    {
        const int bars = SpectrumEngine::numPoints / group;
        const float w = plot.getWidth() / (float) bars;
        juce::Path p;

        for (int b = 0; b < bars; ++b)
        {
            float v = db[b * group];
            for (int j = 1; j < group; ++j)
                v = juce::jmax (v, db[b * group + j]);

            const float y = yForDb (plot, v);
            if (y < plot.getBottom() - 0.5f)
                p.addRoundedRectangle (plot.getX() + w * (float) b + 1.0f, y, w - 2.0f, plot.getBottom() - y + 3.0f, 1.5f);
        }

        fill.point1 = { plot.getX(), 0.0f };
        fill.point2 = { plot.getRight(), 0.0f };
        g.setGradientFill (faded (fill, alpha));
        g.fillPath (p);
    }

    void drawLegend (juce::Graphics& g, juce::Rectangle<float> plot, const char* first, const char* second) const
    {
        auto row = juce::Rectangle<float> (plot.getRight() - 130.0f, 13.0f, 130.0f, 12.0f);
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

        const juce::String text = formatFrequency (hz) + "   " + noteName (hz) + "   "
                                + (db < -ui.rangeDb - 10.0f ? juce::String ("--") : juce::String (db, 1) + " dB");
        auto box = juce::Rectangle<float> (170.0f, 22.0f)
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
                g.setColour (t.line.withAlpha (major ? 0.75f : 0.3f));
                g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());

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
        for (int i = 0; i <= 5 && ui.style != 4; ++i)
        {
            const float db = -step * (float) i;
            const float y = std::round (yForDb (plot, db));
            g.setColour (t.line.withAlpha (0.75f));
            g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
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
        const auto& e = ui.engine;
        const auto panel = drawPanel (g, getLocalBounds(), t);
        drawTitle (g, panel, t, "STEREO FIELD");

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

            path.clear();
            for (int j = 0; j <= steps; ++j)
            {
                const float x = -1.0f + 2.0f * (float) j / (float) steps;
                const auto p = project (x, profile (d, x), d.z);
                if (j == 0) path.startNewSubPath (p); else path.lineTo (p);
            }

            g.setColour (ui.theme.panel.interpolatedWith (d.colour, 0.07f + 0.10f * d.level).withAlpha (0.93f));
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

    /** Strokes `path` as one band's outline. */
    void strokeBand (juce::Graphics& g, const Band& d)
    {
        const float alpha = 0.3f + 0.7f * d.level;
        if (ui.glow && d.level > 0.25f)
        {
            g.setColour (d.colour.withAlpha (0.14f * alpha));
            g.strokePath (path, juce::PathStrokeType (4.5f, juce::PathStrokeType::curved));
        }
        g.setColour (d.colour.withAlpha (alpha));
        g.strokePath (path, juce::PathStrokeType (1.0f + 0.7f * d.level, juce::PathStrokeType::curved));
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
class LevelView final : public juce::Component
{
public:
    LevelView (Ui& u, LoudnessMeter& m) : ui (u), meter (m)    { setOpaque (true); }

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
        const float barW = 5.0f, gap = 5.0f;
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
        g.drawText ("2 MIN", panel.reduced (12.0f, 9.0f).removeFromTop (12.0f), juce::Justification::centredRight, false);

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
            g.strokePath (line, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved));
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
/** The row of mastering numbers along the bottom. */
class StatsView final : public juce::Component
{
public:
    StatsView (Ui& u, LoudnessMeter& m) : ui (u), meter (m)     { setOpaque (true); }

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
        next[0] = { "MOMENTARY",  formatLevel (m, -70.0f), "LUFS", t.text };
        next[1] = { "SHORT TERM", formatLevel (s, -70.0f), "LUFS", t.text };

        juce::String delta = "LUFS";
        if (hasI)
        {
            const float d = i - ui.targetLufs;
            delta = (d >= 0.0f ? "+" : "") + juce::String (d, 1) + " to target";
        }
        next[2] = { "INTEGRATED", formatLevel (i, -70.0f), delta, t.a };
        next[3] = { "RANGE",      hasI ? juce::String (meter.range.load (std::memory_order_relaxed), 1) : juce::String ("--"), "LU", t.text };
        next[4] = { "TRUE PEAK",  formatLevel (tp, -100.0f), "dBTP", tp > -0.05f ? t.hot : (tp > -1.0f ? t.warn : t.text) };
        next[5] = { "PLR",        hasI && hasTp ? juce::String (tp - i, 1) : juce::String ("--"), "dB", t.text };
        next[6] = { "PSR",        s > -70.0f && ps > -100.0f ? juce::String (ps - s, 1) : juce::String ("--"), "dB", t.text };
        next[7] = { "CORRELATION", (corr >= 0.0f ? "+" : "") + juce::String (corr, 2), corr < 0.0f ? "out of phase" : "mono safe",
                    corr < 0.0f ? t.hot : (corr < 0.3f ? t.warn : t.text) };

        const float bal = meter.balance.load (std::memory_order_relaxed);
        const juce::String balText = std::abs (bal) < 0.02f ? juce::String ("centred")
                                                           : juce::String (juce::roundToInt (std::abs (bal) * 100.0f)) + (bal < 0.0f ? "% left" : "% right");
        next[8] = { "WIDTH", juce::String (juce::roundToInt (meter.width.load (std::memory_order_relaxed) * 100.0f)) + "%", balText, t.text };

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
        const float w = panel.getWidth() / (float) numTiles;
        const bool compact = w < 112.0f;
        const float pad = compact ? 9.0f : 14.0f;
        static const char* shortLabels[numTiles] = { "MOMENT", "SHORT", "INTEGR", "RANGE", "TRUE PK", "PLR", "PSR", "CORREL", "WIDTH" };

        for (int i = 0; i < numTiles; ++i)
        {
            auto cell = juce::Rectangle<float> (panel.getX() + w * (float) i, panel.getY(), w, panel.getHeight()).reduced (pad, 9.0f);

            if (i > 0)
            {
                g.setColour (t.line.withAlpha (0.6f));
                g.fillRect (cell.getX() - pad, panel.getY() + 14.0f, 1.0f, panel.getHeight() - 28.0f);
            }

            g.setColour (t.dim);
            g.setFont (capsFont (compact ? 9.0f : 10.0f));
            g.drawText (w < 96.0f ? juce::String (shortLabels[i]) : tiles[(size_t) i].label,
                        cell.removeFromTop (12.0f), juce::Justification::centredLeft, false);

            g.setFont (uiFont (10.0f));
            g.drawText (tiles[(size_t) i].sub, cell.removeFromBottom (12.0f), juce::Justification::centredLeft, true);

            g.setColour (tiles[(size_t) i].colour);
            g.setFont (uiFont (compact ? 19.0f : 23.0f));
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

    static constexpr int numTiles = 9;

    Ui& ui;
    LoudnessMeter& meter;
    std::array<Tile, numTiles> tiles;
};

} // namespace af
