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
}

void SettingsPanel::resized()
{
    // Rows shrink a little on small windows so the whole list always fits.
    const float available = (float) getHeight() - 20.0f;
    float units = 0.0f;
    for (const auto& r : rows)
        units += r.setting < 0 ? 1.35f : 1.0f;

    const float unit = juce::jlimit (16.0f, 30.0f, available / units);
    float y = 10.0f;
    for (auto& r : rows)
    {
        const float h = unit * (r.setting < 0 ? 1.35f : 1.0f);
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
        if (rows[(size_t) i].setting >= 0 && rows[(size_t) i].bounds.contains (p))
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

} // namespace af

//==============================================================================
namespace
{
constexpr int headerHeight = 40, statsHeight = 76, settingsWidth = 250;
}

FrequenSeeEditor::FrequenSeeEditor (FrequenSeeProcessor& p)
    : AudioProcessorEditor (&p),
      processor (p),
      field (ui, p.meter),
      levels (ui, p.meter),
      history (ui, p.meter),
      stats (ui, p.meter),
      settingsPanel (ui, p)
{
    setOpaque (true);
    setLookAndFeel (&lookAndFeel);

    for (auto* c : std::initializer_list<juce::Component*> { &spectrum, &field, &levels, &history, &stats,
                                                             &resetButton, &freezeButton, &settingsButton })
        addAndMakeVisible (c);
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

    applySettings();

    // (setResizeLimits triggers resized(), which stores the size - so read it first.)
    const int width = processor.editorWidth, height = processor.editorHeight;
    setResizable (true, true);
    setResizeLimits (780, 480, 2600, 1600);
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
    processor.editorWidth = getWidth();
    processor.editorHeight = getHeight();

    auto area = getLocalBounds();
    auto header = area.removeFromTop (headerHeight).reduced (14, 0);
    settingsButton.setBounds (header.removeFromRight (78));
    freezeButton.setBounds (header.removeFromRight (64));
    resetButton.setBounds (header.removeFromRight (56));

    settingsPanel.setBounds (area.removeFromRight (settingsWidth).withTrimmedBottom (4));
    area = getLocalBounds().withTrimmedTop (headerHeight).reduced (6, 0).withTrimmedBottom (6);

    stats.setBounds (area.removeFromBottom (statsHeight));
    field.setBounds (area.removeFromRight (juce::jlimit (270, 620, juce::roundToInt ((float) area.getWidth() * 0.37f))));
    levels.setBounds (area.removeFromRight (40));
    history.setBounds (area.removeFromBottom (juce::roundToInt ((float) area.getHeight() * 0.30f)));
    spectrum.setBounds (area);
}
