#include "PluginEditor.h"

namespace af
{

SettingsPanel::SettingsPanel (Ui& u, FrequenSeeProcessor& p) : ui (u), processor (p)
{
    setOpaque (true);

    const auto& infos = settingInfos();
    const char* section = nullptr;
    for (int i = 0; i < sCount; ++i)
    {
        if (section == nullptr || std::strcmp (section, infos[(size_t) i].section) != 0)
        {
            section = infos[(size_t) i].section;
            rows.push_back ({ -1, juce::String (section).toUpperCase(), {} });
        }
        rows.push_back ({ i, {}, {} });
    }
    rows.push_back ({ -2, "Reset layout", {} });
}

void SettingsPanel::resized()
{
    // Rows shrink a little on small windows so the whole list always fits.
    const float available = (float) getHeight() - 20.0f;
    float units = 0.0f;
    for (const auto& r : rows)
        units += r.setting == -1 ? 1.35f : 1.0f;

    const float unit = juce::jlimit (16.0f, 30.0f, available / units);
    float y = 10.0f;
    for (auto& r : rows)
    {
        const float h = unit * (r.setting == -1 ? 1.35f : 1.0f);
        r.bounds = juce::Rectangle<float> (0.0f, y, (float) getWidth(), h).toNearestInt();
        y += h;
    }
}

void SettingsPanel::paint (juce::Graphics& g)
{
    const auto& t = ui.theme;
    const auto& infos = settingInfos();

    g.fillAll (t.panel);
    g.setColour (t.line);
    g.fillRect (0, 0, 1, getHeight());

    for (int i = 0; i < (int) rows.size(); ++i)
    {
        const auto& r = rows[(size_t) i];
        const auto inner = r.bounds.reduced (16, 0);

        if (r.setting == -2)
        {
            g.setFont (uiFont (juce::jmin (12.5f, (float) r.bounds.getHeight() * 0.62f)));
            g.setColour (i == hovered ? t.text : t.dim);
            g.drawText (r.heading, inner, juce::Justification::centredLeft, false);
            g.setColour (t.a);
            g.drawText ("Default", inner, juce::Justification::centredRight, false);
            continue;
        }

        if (r.setting < 0)
        {
            g.setColour (t.a);
            g.setFont (capsFont());
            g.drawText (r.heading, inner.withTrimmedBottom (4), juce::Justification::bottomLeft, false);
            continue;
        }

        if (i == hovered)
        {
            g.setColour (t.text.withAlpha (0.06f));
            g.fillRoundedRectangle (r.bounds.reduced (8, 1).toFloat(), 5.0f);
        }

        const auto& info = infos[(size_t) r.setting];
        const float size = juce::jmin (12.5f, (float) r.bounds.getHeight() * 0.62f);
        g.setFont (uiFont (size));
        g.setColour (t.dim);
        g.drawText (info.label, inner, juce::Justification::centredLeft, false);
        g.setColour (t.text);
        g.drawText (info.options[processor.getSetting ((Setting) r.setting)], inner, juce::Justification::centredRight, false);
    }
}

int SettingsPanel::rowAt (juce::Point<int> p) const
{
    for (int i = 0; i < (int) rows.size(); ++i)
        if (rows[(size_t) i].setting != -1 && rows[(size_t) i].bounds.contains (p))
            return i;
    return -1;
}

void SettingsPanel::mouseMove (const juce::MouseEvent& e)
{
    const int row = rowAt (e.getPosition());
    if (row != hovered)
    {
        hovered = row;
        setMouseCursor (row >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void SettingsPanel::mouseExit (const juce::MouseEvent&)
{
    hovered = -1;
    repaint();
}

void SettingsPanel::mouseUp (const juce::MouseEvent& e)
{
    const int row = rowAt (e.getPosition());
    if (row < 0)
        return;

    if (rows[(size_t) row].setting == -2)
    {
        if (onResetLayout)
            onResetLayout();
        return;
    }

    const auto setting = (Setting) rows[(size_t) row].setting;
    const auto& info = settingInfos()[(size_t) setting];
    const int current = processor.getSetting (setting);

    auto choose = [this, setting] (int index)
    {
        processor.setSetting (setting, index);
        repaint();
        if (onChange)
            onChange();
    };

    if (info.options.size() <= 2)   // on / off: just flip it
    {
        choose (1 - current);
        return;
    }

    juce::PopupMenu menu;
    menu.setLookAndFeel (&getLookAndFeel());
    for (int i = 0; i < info.options.size(); ++i)
        menu.addItem (i + 1, info.options[i], true, i == current);

    const auto area = localAreaToGlobal (rows[(size_t) row].bounds.reduced (8, 0));
    menu.showMenuAsync (juce::PopupMenu::Options()
                            .withParentComponent (getParentComponent())
                            .withTargetScreenArea (area)
                            .withMinimumWidth (150),
                        [safe = juce::Component::SafePointer<SettingsPanel> (this), choose] (int result)
                        {
                            if (safe != nullptr && result > 0)
                                choose (result - 1);
                        });
}

//==============================================================================
namespace
{
constexpr int handleHeight = 22, minPanelWidth = 110, minPanelHeight = 56;
}

void LayoutOverlay::update (Arrangement a, const std::array<bool, numPanels>& v, juce::Rectangle<int> layoutArea)
{
    arrangement = std::move (a);
    visible = v;
    area = layoutArea;
}

int LayoutOverlay::splitterAt (juce::Point<int> p) const
{
    for (int i = 0; i < (int) arrangement.splitters.size(); ++i)
        if (arrangement.splitters[(size_t) i].hit.contains (p))
            return i;
    return -1;
}

int LayoutOverlay::handleAt (juce::Point<int> p) const
{
    for (int i = 0; i < numPanels; ++i)
        if (visible[(size_t) i] && arrangement.bounds[(size_t) i].reduced (4).removeFromTop (handleHeight).contains (p))
            return i;
    return -1;
}

bool LayoutOverlay::hitTest (int x, int y)
{
    return mode != Mode::idle || splitterAt ({ x, y }) >= 0 || handleAt ({ x, y }) >= 0;
}

void LayoutOverlay::setHover (int splitter, int handle)
{
    if (splitter == hoverSplitter && handle == hoverHandle)
        return;

    hoverSplitter = splitter;
    hoverHandle = handle;

    if (splitter >= 0)
        setMouseCursor (arrangement.splitters[(size_t) splitter].isHorizontalDrag() ? juce::MouseCursor::LeftRightResizeCursor
                                                                                   : juce::MouseCursor::UpDownResizeCursor);
    else
        setMouseCursor (handle >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);

    repaint();
}

void LayoutOverlay::mouseMove (const juce::MouseEvent& e)
{
    const int splitter = splitterAt (e.getPosition());
    setHover (splitter, splitter >= 0 ? -1 : handleAt (e.getPosition()));
}

void LayoutOverlay::mouseExit (const juce::MouseEvent&)
{
    if (mode == Mode::idle)
        setHover (-1, -1);
}

void LayoutOverlay::mouseDown (const juce::MouseEvent& e)
{
    const int splitter = splitterAt (e.getPosition());
    if (splitter >= 0)
    {
        mode = Mode::resizing;
        active = arrangement.splitters[(size_t) splitter];
        startA = layout.weight (active.level, active.row, active.column, active.a);
        startB = layout.weight (active.level, active.row, active.column, active.b);
        return;
    }

    source = handleAt (e.getPosition());
    if (source >= 0)
        mode = Mode::pressed;
}

void LayoutOverlay::mouseDrag (const juce::MouseEvent& e)
{
    if (mode == Mode::resizing)
    {
        const float total = active.sizeA + active.sizeB;
        const float minimum = (float) (active.isHorizontalDrag() ? minPanelWidth : minPanelHeight);
        if (total < minimum * 2.0f)
            return;

        const float delta = (float) (active.isHorizontalDrag() ? e.getDistanceFromDragStartX() : e.getDistanceFromDragStartY());
        const float sizeA = juce::jlimit (minimum, total - minimum, active.sizeA + delta);
        const float weights = startA + startB;
        layout.weight (active.level, active.row, active.column, active.a) = weights * sizeA / total;
        layout.weight (active.level, active.row, active.column, active.b) = weights * (total - sizeA) / total;

        if (onLayoutChanged)
            onLayoutChanged();
        return;
    }

    if (mode == Mode::pressed && e.getDistanceFromDragStart() > 6)
        mode = Mode::moving;

    if (mode == Mode::moving)
    {
        drop = dropAt (e.getPosition(), source);
        repaint();
    }
}

void LayoutOverlay::mouseUp (const juce::MouseEvent&)
{
    const bool moved = mode == Mode::moving && drop.valid;
    if (moved)
        apply (drop, source);

    mode = Mode::idle;
    drop = {};
    source = -1;
    hoverSplitter = hoverHandle = -1;
    setMouseCursor (juce::MouseCursor::NormalCursor);

    if (moved && onLayoutChanged)
        onLayoutChanged();
    repaint();
}

LayoutOverlay::Drop LayoutOverlay::dropAt (juce::Point<int> p, int sourcePanel) const
{
    Drop d;
    if (! area.contains (p))
        return d;

    // The very top or bottom edge: a full-width row of its own.
    constexpr int edge = 14;
    if (p.y < area.getY() + edge || p.y >= area.getBottom() - edge)
    {
        d.valid = d.edge = true;
        d.top = p.y < area.getY() + edge;
        d.zone = d.top ? area.withHeight (44) : area.withTop (area.getBottom() - 44);
        return d;
    }

    for (int i = 0; i < numPanels; ++i)
    {
        const auto b = arrangement.bounds[(size_t) i];
        if (i == sourcePanel || ! visible[(size_t) i] || ! b.contains (p))
            continue;

        // Nearest edge of the panel under the mouse decides the side.
        const float fx = (float) (p.x - b.getX()) / (float) b.getWidth();
        const float fy = (float) (p.y - b.getY()) / (float) b.getHeight();
        const float nearest = juce::jmin (fx, 1.0f - fx, juce::jmin (fy, 1.0f - fy));

        d.valid = true;
        d.target = i;
        if (juce::exactlyEqual (nearest, fx))              { d.side = PanelLayout::left;  d.zone = b.withWidth (b.getWidth() / 2); }
        else if (juce::exactlyEqual (nearest, 1.0f - fx))  { d.side = PanelLayout::right; d.zone = b.withLeft (b.getCentreX()); }
        else if (juce::exactlyEqual (nearest, fy))         { d.side = PanelLayout::above; d.zone = b.withHeight (b.getHeight() / 2); }
        else                                               { d.side = PanelLayout::below; d.zone = b.withTop (b.getCentreY()); }
        return d;
    }

    return d;
}

void LayoutOverlay::apply (const Drop& d, int sourcePanel)
{
    if (! d.valid || sourcePanel < 0)
        return;

    if (d.edge) layout.moveToEdge (sourcePanel, d.top);
    else        layout.moveBeside (sourcePanel, d.target, d.side);

    if (! layout.isValid())
        layout = PanelLayout::defaults();
}

void LayoutOverlay::paint (juce::Graphics& g)
{
    const auto& t = ui.theme;

    if (mode == Mode::moving)
    {
        g.setColour (t.text.withAlpha (0.35f));
        g.drawRoundedRectangle (arrangement.bounds[(size_t) source].toFloat().reduced (4.5f), 8.0f, 1.0f);

        if (drop.valid)
        {
            const auto zone = drop.zone.toFloat().reduced (5.0f);
            g.setColour (t.a.withAlpha (0.16f));
            g.fillRoundedRectangle (zone, 7.0f);
            g.setColour (t.a.withAlpha (0.9f));
            g.drawRoundedRectangle (zone, 7.0f, 1.5f);
        }
        return;
    }

    const int splitter = mode == Mode::resizing ? splitterAt (active.hit.getCentre()) : hoverSplitter;
    if (splitter >= 0 && splitter < (int) arrangement.splitters.size())
    {
        const auto hit = arrangement.splitters[(size_t) splitter].hit.toFloat();
        const bool horizontal = arrangement.splitters[(size_t) splitter].isHorizontalDrag();
        g.setColour (t.a.withAlpha (0.75f));
        g.fillRoundedRectangle (horizontal ? hit.withSizeKeepingCentre (2.0f, hit.getHeight() - 24.0f)
                                           : hit.withSizeKeepingCentre (hit.getWidth() - 24.0f, 2.0f), 1.0f);
    }
    else if (hoverHandle >= 0)
    {
        // a small grip so it is clear the panel can be picked up
        const auto b = arrangement.bounds[(size_t) hoverHandle].toFloat().reduced (4.0f);
        g.setColour (t.dim);
        for (int i = -1; i <= 1; ++i)
            for (int j = 0; j < 2; ++j)
                g.fillEllipse (b.getCentreX() + (float) i * 6.0f - 1.25f, b.getY() + 6.0f + (float) j * 5.0f, 2.5f, 2.5f);
    }
}

} // namespace af

//==============================================================================
namespace
{
constexpr int headerHeight = 40, settingsWidth = 250;
}

FrequenSeeEditor::FrequenSeeEditor (FrequenSeeProcessor& p)
    : AudioProcessorEditor (&p),
      processor (p),
      field (ui, p.meter),
      levels (ui, p.meter),
      history (ui, p.meter),
      waveform (ui, p.waveform),
      stats (ui, p.meter),
      settingsPanel (ui, p),
      overlay (ui, p.layout)
{
    setOpaque (true);
    setLookAndFeel (&lookAndFeel);

    for (auto* c : std::initializer_list<juce::Component*> { &spectrum, &field, &levels, &history, &stats, &waveform,
                                                             &resetButton, &freezeButton, &settingsButton })
        addAndMakeVisible (c);
    addAndMakeVisible (overlay);
    addChildComponent (settingsPanel);

    resetButton.onClick = [this]
    {
        processor.meter.requestReset();
    };
    freezeButton.onClick = [this]
    {
        frozen = ! frozen;
        freezeButton.setActive (frozen);
    };
    settingsButton.onClick = [this] { setSettingsVisible (! settingsPanel.isVisible()); };
    settingsPanel.onChange = [this] { applySettings(); };
    settingsPanel.onResetLayout = [this]
    {
        processor.layout = af::PanelLayout::defaults();
        resized();
        repaint();
    };
    overlay.onLayoutChanged = [this]
    {
        resized();
        repaint();
    };

    // Read the saved size first: anything below that lays the window out stores its size.
    const int width = processor.editorWidth, height = processor.editorHeight;
    applySettings();
    setResizable (true, true);
    setResizeLimits (780, 600, 3200, 2000);
    setSize (width, height);

    processor.editorOpen.store (true);
    lastTime = juce::Time::getMillisecondCounterHiRes();
}

FrequenSeeEditor::~FrequenSeeEditor()
{
    stopTimer();
    processor.editorOpen.store (false);
    setLookAndFeel (nullptr);
}

void FrequenSeeEditor::applySettings()
{
    using namespace af;
    seenStateVersion = processor.stateVersion.load();
    auto get = [this] (Setting s) { return processor.getSetting (s); };

    ui.theme   = themeFor (get (sTheme));
    ui.style   = get (sStyle);
    ui.fieldStyle = get (sFieldStyle);
    ui.waveTheme = get (sWaveColour) != 0;
    ui.glow    = get (sGlow) != 0;
    ui.drift   = get (sAutoRotate) != 0;
    ui.rangeDb = std::array<float, 3> { 60.0f, 90.0f, 120.0f }[(size_t) get (sRange)];
    ui.targetLufs = std::array<float, 4> { -9.0f, -14.0f, -16.0f, -23.0f }[(size_t) get (sTarget)];

    auto& e = ui.engine;
    e.setOrder (11 + get (sFft));
    e.setMode ((SpectrumEngine::Mode) get (sChannels));
    e.setReleaseSeconds (std::array<float, 3> { 0.7f, 0.28f, 0.09f }[(size_t) get (sSpeed)]);
    e.setSmoothingPoints (std::array<int, 3> { 0, 2, 4 }[(size_t) get (sSmooth)]);
    e.setTilt (std::array<float, 3> { 0.0f, 3.0f, 4.5f }[(size_t) get (sTilt)]);
    e.setPeakHold (get (sPeakHold) != 0);

    spectrum.showPeaks = get (sPeakHold) != 0;
    spectrum.midSideLegend = get (sChannels) == SpectrumEngine::midSide;

    const auto& t = ui.theme;
    lookAndFeel.setColour (juce::PopupMenu::backgroundColourId, t.panel.brighter (0.04f));
    lookAndFeel.setColour (juce::PopupMenu::textColourId, t.text);
    lookAndFeel.setColour (juce::PopupMenu::highlightedBackgroundColourId, t.a.withAlpha (0.18f));
    lookAndFeel.setColour (juce::PopupMenu::highlightedTextColourId, t.text);
    lookAndFeel.setColour (juce::ResizableWindow::backgroundColourId, t.bg);

    const int fps = get (sFps) == 0 ? 30 : 60;
    slowDivider = fps / 10;
    startTimerHz (fps);

    spectrum.invalidate();
    stats.refresh (true);
    resized();   // panels may have been switched on or off
    repaint();
}

void FrequenSeeEditor::setSettingsVisible (bool show)
{
    settingsPanel.setVisible (show);
    settingsButton.setActive (show);
    if (show)
        settingsPanel.toFront (false);
}

void FrequenSeeEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const float dt = (float) juce::jlimit (0.001, 0.1, (now - lastTime) * 0.001);
    lastTime = now;
    advanceFrame (dt);
}

void FrequenSeeEditor::advanceFrame (float dt)
{
    if (processor.stateVersion.load() != seenStateVersion)
        applySettings();

    // Nothing is repainted while the signal is silent and the displays have settled.
    if (! frozen && ui.engine.update (processor.fifo, processor.analysisRate.load(), dt))
    {
        field.advance (dt);
        spectrum.advance (dt);
        spectrum.repaint();
        field.repaint();
    }

    levels.refresh();
    if (! frozen)
        waveform.refresh();

    if (++frame % slowDivider == 0)
    {
        stats.refresh();
        history.refresh();
    }
}

void FrequenSeeEditor::paint (juce::Graphics& g)
{
    const auto& t = ui.theme;
    g.fillAll (t.bg);

    auto header = getLocalBounds().removeFromTop (headerHeight).reduced (18, 0);
    g.setFont (af::uiFont (13.0f, true).withExtraKerningFactor (0.22f));
    g.setColour (t.text);
    g.drawText ("FREQUEN", header.removeFromLeft (80), juce::Justification::centredLeft, false);
    g.setColour (t.a);
    g.drawText ("SEE", header.removeFromLeft (60), juce::Justification::centredLeft, false);
}

void FrequenSeeEditor::resized()
{
    if (getWidth() <= 0 || getHeight() <= 0)
        return;

    processor.editorWidth = getWidth();
    processor.editorHeight = getHeight();

    auto area = getLocalBounds();
    auto header = area.removeFromTop (headerHeight).reduced (14, 0);
    settingsButton.setBounds (header.removeFromRight (78));
    freezeButton.setBounds (header.removeFromRight (64));
    resetButton.setBounds (header.removeFromRight (56));

    settingsPanel.setBounds (area.removeFromRight (settingsWidth).withTrimmedBottom (4));
    area = getLocalBounds().withTrimmedTop (headerHeight).reduced (6, 0).withTrimmedBottom (6);

    using namespace af;
    const std::array<bool, numPanels> visible { processor.getSetting (sShowSpectrum) != 0,
                                                processor.getSetting (sShowHistory) != 0,
                                                processor.getSetting (sShowField) != 0,
                                                processor.getSetting (sShowLevels) != 0,
                                                processor.getSetting (sShowStats) != 0,
                                                processor.getSetting (sShowWaveform) != 0 };
    juce::Component* const panels[numPanels] = { &spectrum, &history, &field, &levels, &stats, &waveform };

    auto arrangement = arrange (processor.layout, visible, area);
    for (int i = 0; i < numPanels; ++i)
    {
        panels[i]->setVisible (visible[(size_t) i]);
        panels[i]->setBounds (arrangement.bounds[(size_t) i]);
    }

    overlay.setBounds (getLocalBounds());
    overlay.update (std::move (arrangement), visible, area);
}
