#pragma once

#include "PluginProcessor.h"
#include "ui/Views.h"

namespace af
{

/** Minimal text button for the header. */
class HeaderButton final : public juce::Component
{
public:
    HeaderButton (Ui& u, juce::String text) : ui (u), label (std::move (text))
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = ui.theme;
        g.setColour (active ? t.a : (isMouseOver() ? t.text : t.dim));
        g.setFont (capsFont());
        g.drawText (label, getLocalBounds(), juce::Justification::centred, false);
    }

    void mouseEnter (const juce::MouseEvent&) override  { repaint(); }
    void mouseExit (const juce::MouseEvent&) override   { repaint(); }
    void mouseUp (const juce::MouseEvent& e) override   { if (contains (e.getPosition()) && onClick) onClick(); }

    void setActive (bool on)                            { active = on; repaint(); }

    std::function<void()> onClick;

private:
    Ui& ui;
    juce::String label;
    bool active = false;
};

/** Slide-over list of every view setting. One component, no child widgets. */
class SettingsPanel final : public juce::Component
{
public:
    SettingsPanel (Ui& u, AnalysisFreqProcessor& p);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    std::function<void()> onChange;

private:
    struct Row
    {
        int setting = -1;           // -1: section heading
        juce::String heading;
        juce::Rectangle<int> bounds;
    };

    int rowAt (juce::Point<int>) const;

    Ui& ui;
    AnalysisFreqProcessor& processor;
    std::vector<Row> rows;
    int hovered = -1;
};

} // namespace af

//==============================================================================
class AnalysisFreqEditor final : public juce::AudioProcessorEditor,
                                 private juce::Timer
{
public:
    explicit AnalysisFreqEditor (AnalysisFreqProcessor&);
    ~AnalysisFreqEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Advances all displays by `dt` seconds. Normally driven by the timer. */
    void advanceFrame (float dt);
    void setSettingsVisible (bool);

private:
    void timerCallback() override;
    void applySettings();

    AnalysisFreqProcessor& processor;
    af::Ui ui;
    juce::LookAndFeel_V4 lookAndFeel;

    af::SpectrumView spectrum { ui };
    af::FieldView field;
    af::LevelView levels;
    af::HistoryView history;
    af::StatsView stats;
    af::HeaderButton resetButton { ui, "RESET" }, freezeButton { ui, "FREEZE" }, settingsButton { ui, "SETTINGS" };
    af::SettingsPanel settingsPanel;

    double lastTime = 0.0;
    int frame = 0, slowDivider = 6, seenStateVersion = -1;
    bool frozen = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AnalysisFreqEditor)
};
