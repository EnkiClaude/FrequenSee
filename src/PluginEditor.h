#pragma once

#include "PluginProcessor.h"
#include "ui/Views.h"
#include "dsp/ReferenceAnalysis.h"
#include "LayoutPresets.h"

class FrequenSeeEditor;

namespace af
{

/** Minimal text button for the header. */
class HeaderButton final : public juce::Component,
                           public juce::TooltipClient
{
public:
    HeaderButton (Ui& u, juce::String text, const char* tooltip = "")
        : ui (u), label (std::move (text)), tip (tooltip)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    juce::String getTooltip() override                  { return ui.tooltips ? tip : juce::String(); }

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
    void setLabel (const juce::String& text)            { if (text != label) { label = text; repaint(); } }

    std::function<void()> onClick;

private:
    Ui& ui;
    juce::String label, tip;
    bool active = false;
};

/** Slide-over list of every view setting. One component, no child widgets. */
class SettingsPanel final : public juce::Component,
                            public juce::TooltipClient
{
public:
    SettingsPanel (Ui& u, FrequenSeeProcessor& p);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    juce::String getTooltip() override;

    std::function<void()> onChange, onResetLayout;

    /** One column normally; two when the list would not fit the height. */
    int preferredWidth (int height) const;

private:
    struct Row
    {
        int setting = -1;           // -1: section heading, -2: "reset layout" action
        juce::String heading;
        juce::Rectangle<int> bounds;
    };

    int rowAt (juce::Point<int>) const;
    float totalUnits() const;
    int columnsFor (int height) const;

    Ui& ui;
    FrequenSeeProcessor& processor;
    std::vector<Row> rows;
    int hovered = -1, columns = 1;
};

//==============================================================================
/** Sits invisibly over the panels and only catches the mouse where the layout
    can be edited: on the dividers between panels (drag to resize) and along
    the top edge of each panel (drag to move it somewhere else). */
class LayoutOverlay final : public juce::Component,
                            public juce::TooltipClient
{
public:
    LayoutOverlay (Ui& u, PanelLayout& l, juce::CriticalSection& lockForLayout)
        : ui (u), layout (l), lock (lockForLayout)   {}

    void update (Arrangement a, const std::array<bool, numPanels>& v, juce::Rectangle<int> layoutArea);

    bool hitTest (int x, int y) override;
    juce::String getTooltip() override;
    juce::String tooltipAt (juce::Point<int>) const;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    /** Where a dragged panel would land. */
    struct Drop
    {
        bool valid = false, edge = false, top = false;
        int target = -1;
        PanelLayout::Side side = PanelLayout::left;
        juce::Rectangle<int> zone;
    };

    Drop dropAt (juce::Point<int> position, int source) const;
    void apply (const Drop&, int source);

    std::function<void()> onLayoutChanged;
    std::function<void (int)> onPopOut;   // the pop-out button of a panel was clicked

private:
    enum class Mode { idle, resizing, pressed, moving };

    int splitterAt (juce::Point<int>) const;
    int handleAt (juce::Point<int>) const;
    juce::Rectangle<int> popButton (int panel) const;
    void setHover (int splitter, int handle, bool onButton);

    Ui& ui;
    PanelLayout& layout;
    juce::CriticalSection& lock;
    Arrangement arrangement;
    std::array<bool, numPanels> visible {};
    juce::Rectangle<int> area;

    Mode mode = Mode::idle;
    int hoverSplitter = -1, hoverHandle = -1, source = -1;
    bool hoverButton = false;
    Splitter active;
    float startA = 0.0f, startB = 0.0f;
    Drop drop;
};

//==============================================================================
/** Everything that is drawn: the shared view state, the analysis timer, all
    the panels and their pop-out windows.

    It belongs to the processor, not the editor, and stays alive while either
    the plugin window or any pop-out window is open. That is what lets a
    popped-out meter stay on screen after the host hides the plugin window. */
class Workspace final : private juce::Timer
{
public:
    explicit Workspace (FrequenSeeProcessor&);
    ~Workspace() override;

    juce::Component& panel (int index);
    static const char* panelName (int index);
    static const char* panelShortName (int index);
    static Setting panelSetting (int index);          // its on / off setting

    bool isPopped (int index) const                     { return windows[(size_t) index] != nullptr; }
    bool isInUse() const;

    /** Panels that are switched on and not in a window of their own. */
    std::array<bool, numPanels> dockedPanels() const;

    void popOut (int index);
    void dock (int index);
    void setEditor (FrequenSeeEditor* e)                { editor = e; }

    void applySettings();

    /** Restarts the loudness measurement and the long-term average spectrum. */
    void resetMeasurement();

    /** The reference spectrum is shared by every FrequenSee in the session:
        capture it on the reference track, compare against it on the master. */
    bool canCaptureReference() const;
    void captureReference();
    void clearReference();

    /** Analyses an audio file in the background and makes it the reference. */
    void loadReferenceFile (const juce::File&);
    void chooseReferenceFile();

    /** The window arrangement and panel switches as they are now. */
    LayoutPreset currentLayout (const juce::String& name) const;
    void applyLayout (const LayoutPreset&);
    void showLayoutMenu (juce::Component& target);
    void saveLayoutAs();
    UserLayouts userLayouts;

    /** Makes `db` the session's reference (from a capture or a file). */
    void applyReference (std::vector<float> db, const juce::String& name, float lufs, const juce::String& path = {},
                         const SpectrumEngine::BandProfile* profile = nullptr);

    /** A/B: play the reference file instead of this track, matched in loudness. */
    bool canListenToReference() const;
    bool isListeningToReference() const;
    void toggleReferenceListen();
    float referencePlaybackGain() const;

    /** What the assessment panels would draw, at the precision they show it. */
    juce::String fingerprintOfAssessment() const;

    /** Listening aids on the output: mono / side / one side, and band solo. */
    void showMonitorMenu (juce::Component& target);
    void setMonitor (int mode, int band);
    void toggleBandSolo (int band);
    juce::String monitorLabel() const;
    bool hasReference() const                           { return ! ui.reference.empty(); }
    void showReferenceMenu (juce::Component& target);

    DynamicsView& getDynamicsView() noexcept   { return dynamics; }

    /** The loudness report with dynamics, checks and tonal balance. */
    juce::String fullReport() const;
    /** Asks for a file and writes: 0 the report, 1 the loudness timeline (CSV), 2 a PNG of the window. */
    void exportFile (int what);

    /** Advances all displays by `dt` seconds. Normally driven by the timer. */
    void advanceFrame (float dt);

    Ui ui;
    juce::String shownAssessment;   // what the tonal panels last drew
    bool assessmentDue = true;      // update the assessment at the next slow tick, not in up to half a second
    LookAndFeel lookAndFeel;
    bool frozen = false;

    /** One tooltip window for every FrequenSee in the process, so two
        instances never show the same tip twice. */
    juce::SharedResourcePointer<juce::TooltipWindow> tooltipWindow;

private:
    class Window;
    class ReferenceLoader;

    void timerCallback() override;
    void closePopout (int index);
    void syncReference();
    void adoptRestoredReference();
    void referenceLoaded (const ReferenceAnalysis&, const juce::File&);
    void setReferenceStatus (const juce::String&, bool isError);
    void updateReferenceOffset();
    void updateAssessment();
    void chooseSaveFile (const juce::String& title, const juce::String& name, const juce::String& pattern,
                         std::function<void (const juce::File&)> write);

    FrequenSeeProcessor& processor;
    FrequenSeeEditor* editor = nullptr;

    SpectrumView spectrum { ui };
    FieldView field;
    LevelView levels;
    HistoryView history;
    WaveformView waveform;
    StatsView stats;
    ScopeView scope { ui };
    SpectrogramView spectrogram { ui };
    VuView vu;
    StreamingView streaming;
    GoniometerView gonio;
    PhaseBandsView phase { ui };
    ChecksView checks { ui };
    DynamicsView dynamics;
    TonalView tonalView { ui };
    CompareView compare { ui };

    std::array<std::unique_ptr<Window>, numPanels> windows;

    double lastTime = 0.0;
    int frame = 0, slowDivider = 6, seenStateVersion = -1, spectrogramLook = -1;
    uint32_t seenReferenceVersion = 0;
    std::unique_ptr<ReferenceLoader> loader;
    std::unique_ptr<juce::FileChooser> chooser;
    double referenceStatusUntil = 0.0;

    JUCE_DECLARE_WEAK_REFERENCEABLE (Workspace)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Workspace)
};

//==============================================================================
/** A row of on / off switches in the header, one per panel. */
class PanelToggles final : public juce::Component,
                           public juce::TooltipClient
{
public:
    PanelToggles (Ui& u, FrequenSeeProcessor& p) : ui (u), processor (p)   {}

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    juce::String getTooltip() override;

    std::function<void (int)> onToggle;

private:
    juce::Rectangle<int> cell (int position) const;
    int positionAt (juce::Point<int>) const;

    Ui& ui;
    FrequenSeeProcessor& processor;
    int hovered = -1;
};

} // namespace af

//==============================================================================
/** The plugin window: header, settings and whichever panels are docked. */
class FrequenSeeEditor final : public juce::AudioProcessorEditor,
                               public juce::FileDragAndDropTarget
{
public:
    FrequenSeeEditor (FrequenSeeProcessor&, af::Workspace&);
    ~FrequenSeeEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override;
    void paintOverChildren (juce::Graphics&) override;

    // Drop an audio file anywhere on the window to use it as the reference.
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

    void advanceFrame (float dt)                        { workspace.advanceFrame (dt); }
    void setSettingsVisible (bool);
    af::LayoutOverlay& getLayoutOverlay()               { return overlay; }
    af::Workspace& getWorkspace()                       { return workspace; }

    /** Called by the workspace when a panel was popped out, docked or toggled. */
    void panelsChanged();

private:
    void applyWindowOptions();

    bool dropHover = false;
    FrequenSeeProcessor& processor;
    af::Workspace& workspace;
    af::Ui& ui;

    af::HeaderButton layoutButton { ui, "LAYOUT", af::help::layoutButton };
    af::HeaderButton abButton { ui, "A/B", af::help::abButton };
    af::HeaderButton monitorButton { ui, "MONITOR", af::help::monitorButton };
    af::HeaderButton refButton { ui, "REF", af::help::refButton }, resetButton { ui, "RESET", af::help::resetButton },
                     freezeButton { ui, "FREEZE", af::help::freezeButton }, settingsButton { ui, "SETTINGS", af::help::settingsBtn };
    af::PanelToggles toggles;
    af::SettingsPanel settingsPanel;
    af::LayoutOverlay overlay;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FrequenSeeEditor)
};
