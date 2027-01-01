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

namespace
{
constexpr int settingsColumnWidth = 250;
constexpr float headingUnits = 1.35f;
}

float SettingsPanel::totalUnits() const
{
    float units = 0.0f;
    for (const auto& r : rows)
        units += r.setting == -1 ? headingUnits : 1.0f;
    return units;
}

int SettingsPanel::columnsFor (int height) const
{
    return ((float) height - 20.0f) / totalUnits() < 17.0f ? 2 : 1;
}

int SettingsPanel::preferredWidth (int height) const
{
    return settingsColumnWidth * columnsFor (height);
}

void SettingsPanel::resized()
{
    columns = columnsFor (getHeight());

    // With two columns, break at the section heading nearest the half-way point.
    int breakRow = (int) rows.size();
    if (columns == 2)
    {
        const float half = totalUnits() * 0.5f;
        float units = 0.0f, best = 1.0e9f;
        for (int i = 0; i < (int) rows.size(); ++i)
        {
            if (rows[(size_t) i].setting == -1 && i > 0 && std::abs (units - half) < best)
            {
                best = std::abs (units - half);
                breakRow = i;
            }
            units += rows[(size_t) i].setting == -1 ? headingUnits : 1.0f;
        }
    }

    float tallest = 0.0f, units = 0.0f;
    for (int i = 0; i < (int) rows.size(); ++i)
    {
        if (i == breakRow) { tallest = units; units = 0.0f; }
        units += rows[(size_t) i].setting == -1 ? headingUnits : 1.0f;
    }
    tallest = juce::jmax (tallest, units);

    // Rows shrink a little on small windows so the whole list always fits.
    const float unit = juce::jlimit (14.0f, 30.0f, ((float) getHeight() - 20.0f) / tallest);
    const float width = (float) getWidth() / (float) columns;
    float x = 0.0f, y = 10.0f;

    for (int i = 0; i < (int) rows.size(); ++i)
    {
        if (i == breakRow) { x = width; y = 10.0f; }
        auto& r = rows[(size_t) i];
        const float h = unit * (r.setting == -1 ? headingUnits : 1.0f);
        r.bounds = juce::Rectangle<float> (x, y, width, h).toNearestInt();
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
    if (columns == 2)
        g.fillRect (getWidth() / 2, 12, 1, getHeight() - 24);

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

juce::String SettingsPanel::getTooltip()
{
    if (! ui.tooltips)
        return {};
    const int row = rowAt (getMouseXYRelative());
    if (row < 0)
        return {};
    const int setting = rows[(size_t) row].setting;
    if (setting == -2)
        return help::resetLayout;
    return help::setting (settingInfos()[(size_t) setting].id);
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

juce::Rectangle<int> LayoutOverlay::popButton (int panel) const
{
    return arrangement.bounds[(size_t) panel].reduced (4).removeFromTop (handleHeight).removeFromRight (26);
}

juce::String LayoutOverlay::getTooltip()
{
    return ui.tooltips && mode == Mode::idle ? tooltipAt (getMouseXYRelative()) : juce::String();
}

juce::String LayoutOverlay::tooltipAt (juce::Point<int> p) const
{
    if (splitterAt (p) >= 0)
        return help::resizeHint;

    const int handle = handleAt (p);
    if (handle < 0)
        return {};
    if (popButton (handle).contains (p))
        return help::popOutHint;
    return juce::String (help::panel (handle)) + "\n\n" + help::moveHint;
}

bool LayoutOverlay::hitTest (int x, int y)
{
    return mode != Mode::idle || splitterAt ({ x, y }) >= 0 || handleAt ({ x, y }) >= 0;
}

void LayoutOverlay::setHover (int splitter, int handle, bool onButton)
{
    if (splitter == hoverSplitter && handle == hoverHandle && onButton == hoverButton)
        return;

    hoverSplitter = splitter;
    hoverHandle = handle;
    hoverButton = onButton;

    if (splitter >= 0)
        setMouseCursor (arrangement.splitters[(size_t) splitter].isHorizontalDrag() ? juce::MouseCursor::LeftRightResizeCursor
                                                                                   : juce::MouseCursor::UpDownResizeCursor);
    else
        setMouseCursor (onButton ? juce::MouseCursor::PointingHandCursor
                                 : (handle >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor));

    repaint();
}

void LayoutOverlay::mouseMove (const juce::MouseEvent& e)
{
    const int splitter = splitterAt (e.getPosition());
    const int handle = splitter >= 0 ? -1 : handleAt (e.getPosition());
    setHover (splitter, handle, handle >= 0 && popButton (handle).contains (e.getPosition()));
}

void LayoutOverlay::mouseExit (const juce::MouseEvent&)
{
    if (mode == Mode::idle)
        setHover (-1, -1, false);
}

void LayoutOverlay::mouseDown (const juce::MouseEvent& e)
{
    const int splitter = splitterAt (e.getPosition());
    if (splitter >= 0)
    {
        mode = Mode::resizing;
        active = arrangement.splitters[(size_t) splitter];
        const juce::ScopedLock sl (lock);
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
        const juce::ScopedLock sl (lock);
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

void LayoutOverlay::mouseUp (const juce::MouseEvent& e)
{
    const bool moved = mode == Mode::moving && drop.valid;
    if (moved)
        apply (drop, source);

    // a plain click (no drag) on the corner button pops the panel out
    const int popped = mode == Mode::pressed && source >= 0 && popButton (source).contains (e.getPosition()) ? source : -1;

    mode = Mode::idle;
    drop = {};
    source = -1;
    hoverSplitter = hoverHandle = -1;
    hoverButton = false;
    setMouseCursor (juce::MouseCursor::NormalCursor);

    if (moved && onLayoutChanged)
        onLayoutChanged();
    repaint();

    if (popped >= 0 && onPopOut)
        onPopOut (popped);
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

    const juce::ScopedLock sl (lock);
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

        // pop-out button: a little window with an arrow leaving its corner
        const auto icon = popButton (hoverHandle).toFloat().withSizeKeepingCentre (11.0f, 11.0f).translated (0.0f, 1.0f);
        g.setColour (hoverButton ? t.a : t.dim);
        juce::Path p;
        p.startNewSubPath (icon.getX() + 5.0f, icon.getY() + 2.0f);
        p.lineTo (icon.getX(), icon.getY() + 2.0f);
        p.lineTo (icon.getX(), icon.getBottom());
        p.lineTo (icon.getRight() - 2.0f, icon.getBottom());
        p.lineTo (icon.getRight() - 2.0f, icon.getBottom() - 5.0f);
        p.startNewSubPath (icon.getX() + 5.0f, icon.getBottom() - 5.0f);
        p.lineTo (icon.getRight(), icon.getY());
        p.startNewSubPath (icon.getRight() - 4.5f, icon.getY());
        p.lineTo (icon.getRight(), icon.getY());
        p.lineTo (icon.getRight(), icon.getY() + 4.5f);
        g.strokePath (p, juce::PathStrokeType (1.3f));
    }
}

} // namespace af

//==============================================================================
namespace af
{

namespace
{
struct PanelInfo
{
    const char* name;
    const char* shortName;
    Setting show;
    int width, height, minWidth, minHeight;   // of its pop-out window
};

const PanelInfo& panelInfo (int index)
{
    static const PanelInfo infos[numPanels] = {
        { "Spectrum", "SPEC",         sShowSpectrum,    680, 380, 320, 180 },
        { "Loudness history", "HIST", sShowHistory,     620, 240, 280, 130 },
        { "Stereo field", "FIELD",     sShowField,       440, 460, 240, 220 },
        { "Levels", "PEAK",           sShowLevels,      110, 380,  70, 160 },
        { "Readouts", "STATS",         sShowStats,       900, 120, 180,  70 },
        { "Waveform", "WAVE",         sShowWaveform,    720, 180, 260, 100 },
        { "Oscilloscope", "SCOPE",     sShowScope,       520, 300, 220, 140 },
        { "Spectrogram", "SGRAM",      sShowSpectrogram, 620, 340, 260, 160 },
        { "VU meters", "VU",        sShowVu,          520, 260, 200, 150 },
        { "Streaming", "STREAM",       sShowStreaming,   520, 280, 300, 170 },
        { "Goniometer", "GONIO",       sShowGonio,       360, 400, 180, 200 },
        { "Phase by frequency", "PHASE", sShowPhase,     620, 240, 260, 130 },
        { "Mastering checks", "CHECK", sShowChecks,     560, 320, 260, 200 },
        { "Dynamics", "DYN",           sShowDynamics,   560, 240, 260, 140 },
        { "Tonal balance", "TONAL",    sShowTonal,      520, 260, 240, 150 },
        { "Reference compare", "MATCH", sShowCompare,   560, 280, 280, 170 },
    };
    return infos[index];
}
}

/** A floating window holding one panel. Closing it puts the panel back. */
class Workspace::Window final : public juce::DocumentWindow
{
public:
    Window (Workspace& w, int panelIndex, juce::Colour background)
        : DocumentWindow (juce::String ("FrequenSee - ") + panelInfo (panelIndex).name, background, DocumentWindow::closeButton),
          owner (w), index (panelIndex)
    {
        setUsingNativeTitleBar (true);
        setResizable (true, false);
        const auto& info = panelInfo (panelIndex);
        setResizeLimits (info.minWidth, info.minHeight, 4000, 3000);
    }

    void closeButtonPressed() override
    {
        // Not from inside this callback: docking deletes this window.
        juce::MessageManager::callAsync ([weak = juce::WeakReference<Workspace> (&owner), panelIndex = index]
        {
            if (weak != nullptr)
                weak->closePopout (panelIndex);
        });
    }

private:
    Workspace& owner;
    int index;
};

//==============================================================================
namespace
{
/** One reference for every FrequenSee loaded in this host process. */
struct SharedReference
{
    std::vector<float> db;
    juce::String name;
    float lufs = -120.0f;
    juce::String path;      // the file, when it came from one
    SpectrumEngine::BandProfile profile;
    bool hasProfile = false;
    uint32_t version = 0;   // 0: never set
};

SharedReference& sharedReference()
{
    static SharedReference shared;   // only ever touched on the message thread
    return shared;
}
}

//==============================================================================
Workspace::Workspace (FrequenSeeProcessor& p)
    : processor (p),
      field (ui, p.meter),
      levels (ui, p.meter),
      history (ui, p.meter),
      waveform (ui, p.waveform),
      stats (ui, p.meter),
      vu (ui, p.meter),
      streaming (ui, p.meter, p.audition),
      gonio (ui, p.meter),
      dynamics (ui, p.meter)
{
    for (int i = 0; i < numPanels; ++i)
        panel (i).setLookAndFeel (&lookAndFeel);

    // A project saved with a reference brings it back for the whole session,
    // unless another instance already holds a newer one.
    auto& shared = sharedReference();
    const juce::ScopedLock lock (processor.stateLock);
    if (! processor.reference.empty() && shared.db.empty())
    {
        shared.db = processor.reference;
        shared.name = processor.referenceName;
        shared.lufs = processor.referenceLufs;
        shared.path = processor.referencePath;
        shared.profile = processor.referenceProfile;
        shared.hasProfile = processor.hasReferenceProfile;
        ++shared.version;
    }
    syncReference();

    // Audio queued while no window was open is stale: start from now.
    processor.fifo.discardAll();

    stats.onReset = [this] { resetMeasurement(); };
    stats.onFullReport = [this] { return fullReport(); };
    stats.onExport = [this] (int what) { exportFile (what); };
    tonalView.onSoloBand = [this] (int band) { toggleBandSolo (band); };
    compare.onSoloBand = [this] (int band) { toggleBandSolo (band); };
    checks.onProfile = [this] (int profile)
    {
        processor.setSetting (sCheckProfile, profile);
        applySettings();
    };

    applySettings();
    processor.editorOpen.store (true);
    lastTime = juce::Time::getMillisecondCounterHiRes();
}

void Workspace::resetMeasurement()
{
    processor.meter.requestReset();
    ui.engine.resetAverage();
}

bool Workspace::canCaptureReference() const
{
    float db[SpectrumEngine::numPoints];
    return ui.engine.averageSpectrum (db);
}

void Workspace::captureReference()
{
    std::vector<float> db ((size_t) SpectrumEngine::numPoints);
    SpectrumEngine::BandProfile profile;
    const bool hasProfile = ui.engine.bandProfile (profile);
    if (ui.engine.averageSpectrum (db.data()))
        applyReference (std::move (db), "captured", processor.meter.integrated.load(), {}, hasProfile ? &profile : nullptr);
}

void Workspace::applyReference (std::vector<float> db, const juce::String& name, float lufs, const juce::String& path,
                                const SpectrumEngine::BandProfile* profile)
{
    auto& shared = sharedReference();
    shared.db = std::move (db);
    shared.name = name;
    shared.lufs = lufs;
    shared.path = path;
    shared.hasProfile = profile != nullptr;
    if (profile != nullptr)
        shared.profile = *profile;
    ++shared.version;
    setReferenceStatus ({}, false);
    syncReference();
}

void Workspace::clearReference()
{
    auto& shared = sharedReference();
    shared.db.clear();
    shared.name = {};
    shared.lufs = -120.0f;
    shared.path = {};
    shared.hasProfile = false;
    ++shared.version;
    syncReference();
}

/** Analyses a reference file off the message thread, then hands the result back. */
class Workspace::ReferenceLoader final : public juce::Thread
{
public:
    ReferenceLoader (Workspace& w, const juce::File& f)
        : juce::Thread ("FrequenSee reference"), owner (&w), file (f)   {}

    void run() override
    {
        auto result = std::make_shared<ReferenceAnalysis> (analyseReferenceFile (file, [this] { return threadShouldExit(); }));
        if (threadShouldExit())
            return;

        juce::MessageManager::callAsync ([weak = owner, result, f = file]
        {
            if (weak != nullptr)
                weak->referenceLoaded (*result, f);
        });
    }

private:
    juce::WeakReference<Workspace> owner;
    juce::File file;
};

void Workspace::loadReferenceFile (const juce::File& file)
{
    if (loader != nullptr)
        loader->stopThread (4000);

    setReferenceStatus ("analysing " + file.getFileName() + " ...", false);
    loader = std::make_unique<ReferenceLoader> (*this, file);
    loader->startThread (juce::Thread::Priority::low);
}

void Workspace::referenceLoaded (const ReferenceAnalysis& result, const juce::File& file)
{
    const auto name = file.getFileName();
    if (loader != nullptr)
    {
        loader->stopThread (1000);   // already finished: this only joins it
        loader.reset();
    }

    if (result.ok)
        applyReference (result.db, name, result.lufs, file.getFullPathName(), result.hasProfile ? &result.profile : nullptr);
    else
        setReferenceStatus ("could not use " + name + ": " + result.error, true);
}

void Workspace::setReferenceStatus (const juce::String& text, bool isError)
{
    ui.referenceStatus = text;
    ui.referenceStatusIsError = isError;
    referenceStatusUntil = isError ? juce::Time::getMillisecondCounterHiRes() + 8000.0 : 0.0;
    spectrum.repaint();
}

void Workspace::chooseReferenceFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a reference track", juce::File(),
                                                   "*.wav;*.wave;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.m4a;*.aac;*.caf");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [weak = juce::WeakReference<Workspace> (this)] (const juce::FileChooser& fc)
                          {
                              if (weak != nullptr && fc.getResult().existsAsFile())
                                  weak->loadReferenceFile (fc.getResult());
                          });
}

/** A project or preset restored while the window is open may carry its own
    reference: make it the session's reference. */
void Workspace::adoptRestoredReference()
{
    std::vector<float> db;
    juce::String name, path;
    float lufs = -120.0f;
    SpectrumEngine::BandProfile profile;
    bool hasProfile = false;
    {
        const juce::ScopedLock lock (processor.stateLock);
        if (processor.reference.empty() || processor.reference == ui.reference)
            return;
        db = processor.reference;
        name = processor.referenceName;
        lufs = processor.referenceLufs;
        path = processor.referencePath;
        profile = processor.referenceProfile;
        hasProfile = processor.hasReferenceProfile;
    }
    applyReference (std::move (db), name, lufs, path, hasProfile ? &profile : nullptr);
}

void Workspace::syncReference()
{
    const auto& shared = sharedReference();
    if (shared.version == seenReferenceVersion)
        return;

    seenReferenceVersion = shared.version;
    {
        const juce::ScopedLock lock (processor.stateLock);
        processor.reference = shared.db;
        processor.referenceName = shared.name;
        processor.referenceLufs = shared.lufs;
        processor.referencePath = shared.path;
        processor.referenceProfile = shared.profile;
        processor.hasReferenceProfile = shared.hasProfile;
    }
    ui.referenceProfile = shared.profile;
    ui.hasReferenceProfile = shared.hasProfile;
    ui.reference = shared.db;
    ui.referenceName = shared.name;
    ui.referenceLufs = shared.lufs;
    if (ui.referencePath != shared.path)
    {
        // a different reference: stop listening to the old one
        processor.listenReference.store (false);
        processor.referencePlayer.clear();
    }
    ui.referencePath = shared.path;
    updateReferenceOffset();
    assessmentDue = true;
    spectrum.repaint();
    if (editor != nullptr)
        editor->resized();   // updates the REF button
}

juce::String Workspace::fullReport() const
{
    juce::String r = stats.report();
    const auto& m = processor.meter;
    const float crest = m.samplePeakShort.load() > -100.0f && m.rmsShort.load() > -100.0f ? m.samplePeakShort.load() - m.rmsShort.load() : -1.0f;
    const float psr = dynamics.medianPsr();
    r << "Typical PSR      " << (psr >= 0.0f ? juce::String (psr, 1) + " dB" : juce::String ("--")) << "\n"
      << "Crest (last 3 s) " << (crest >= 0.0f ? juce::String (crest, 1) + " dB" : juce::String ("--")) << "\n"
      << "Measured         " << juce::String (ui.assessment.input.seconds, 1) << " s\n\n";

    r << exporting::checksText (ui.assessment.results, ui.checkProfile);
    if (! ui.assessment.moments.empty())
        r << "\n" << exporting::momentsText (ui.assessment.moments);

    const auto& a = ui.assessment;
    if (a.hasLevels)
    {
        r << "\nTonal balance" << (a.hasTarget ? " against " + a.targetName : juce::String()) << " (dB)\n";
        for (int b = 0; b < tonal::numBands; ++b)
        {
            const float d = a.levels[(size_t) b] - (a.hasTarget ? a.target[(size_t) b] : 0.0f);
            r << "  " << juce::String (tonal::bands()[(size_t) b].name).paddedRight (' ', 10)
              << (d >= 0.0f ? "+" : "") << juce::String (d, 1)
              << (a.hasTarget && std::abs (d) > a.tolerance[(size_t) b] ? "  (outside the range)" : "") << "\n";
        }
    }
    if (! ui.reference.empty())
        r << "\nReference: " << ui.referenceName
          << (ui.referenceLufs > -70.0f ? ", " + juce::String (ui.referenceLufs, 1) + " LUFS" : juce::String()) << "\n";
    return r;
}

void Workspace::chooseSaveFile (const juce::String& title, const juce::String& name, const juce::String& pattern,
                                std::function<void (const juce::File&)> write)
{
    static juce::File lastFolder;
    const auto folder = lastFolder.isDirectory() ? lastFolder : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    chooser = std::make_unique<juce::FileChooser> (title, folder.getChildFile (name), pattern);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [weak = juce::WeakReference<Workspace> (this), write = std::move (write)] (const juce::FileChooser& fc)
                          {
                              const auto file = fc.getResult();
                              if (weak == nullptr || file == juce::File())
                                  return;
                              lastFolder = file.getParentDirectory();
                              write (file);
                          });
}

void Workspace::exportFile (int what)
{
    auto fail = [] (const juce::File& f)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "FrequenSee",
                                                "Could not write " + f.getFullPathName());
    };

    if (what == 0)
    {
        const auto text = fullReport();
        chooseSaveFile ("Export loudness report", exporting::defaultName ("report", ".txt"), "*.txt",
                        [text, fail] (const juce::File& f) { if (! f.replaceWithText (text)) fail (f); });
    }
    else if (what == 1)
    {
        const auto csv = exporting::timelineCsv (processor.meter);
        chooseSaveFile ("Export loudness timeline", exporting::defaultName ("loudness", ".csv"), "*.csv",
                        [csv, fail] (const juce::File& f) { if (! f.replaceWithText (csv)) fail (f); });
    }
    else if (what == 3)
    {
        const auto csv = exporting::momentsCsv (exporting::findMoments (processor.meter));
        chooseSaveFile ("Export moments", exporting::defaultName ("moments", ".csv"), "*.csv",
                        [csv, fail] (const juce::File& f) { if (! f.replaceWithText (csv)) fail (f); });
    }
    else if (what == 2 && editor != nullptr)
    {
        const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
        chooseSaveFile ("Save window snapshot", exporting::defaultName ("snapshot", ".png"), "*.png",
                        [image, fail] (const juce::File& f)
                        {
                            f.deleteFile();
                            juce::FileOutputStream stream (f);
                            if (! stream.openedOk() || ! juce::PNGImageFormat().writeImageToStream (image, stream))
                                fail (f);
                        });
    }
}

bool Workspace::canListenToReference() const
{
    return ui.referencePath.isNotEmpty() && juce::File (ui.referencePath).existsAsFile();
}

bool Workspace::isListeningToReference() const
{
    return processor.listenReference.load();
}

float Workspace::referencePlaybackGain() const
{
    const float i = processor.meter.integrated.load();
    return ui.referenceMatched && i > -70.0f && ui.referenceLufs > -70.0f ? i - ui.referenceLufs : 0.0f;
}

void Workspace::toggleReferenceListen()
{
    if (processor.listenReference.load())
    {
        processor.listenReference.store (false);
    }
    else if (canListenToReference())
    {
        const juce::File file (ui.referencePath);
        if (processor.referencePlayer.getFile() != file && ! processor.referencePlayer.load (file))
        {
            setReferenceStatus ("could not play " + file.getFileName(), true);
            return;
        }
        processor.referenceGainDb.store (referencePlaybackGain());
        processor.listenReference.store (true);
    }
    if (editor != nullptr)
        editor->resized();
}

void Workspace::setMonitor (int mode, int band)
{
    processor.monitor.mode.store (juce::jlimit (0, Monitor::numModes - 1, mode));
    processor.monitor.band.store (juce::jlimit (-1, SpectrumEngine::profileBands - 1, band));
    ui.soloBand = processor.monitor.band.load();
    tonalView.repaint();
    compare.repaint();
    if (editor != nullptr)
        editor->resized();
}

void Workspace::toggleBandSolo (int band)
{
    setMonitor (processor.monitor.mode.load(), processor.monitor.band.load() == band ? -1 : band);
}

juce::String Workspace::monitorLabel() const
{
    static const char* modes[] = { "", "MONO", "SIDE", "LEFT", "RIGHT" };
    const int mode = processor.monitor.mode.load(), band = processor.monitor.band.load();
    juce::StringArray parts;
    if (mode > 0)
        parts.add (modes[mode]);
    if (band >= 0)
        parts.add (tonal::bands()[(size_t) band].shortName);
    return parts.isEmpty() ? juce::String ("MONITOR") : parts.joinIntoString (" ");
}

void Workspace::showMonitorMenu (juce::Component& target)
{
    const int mode = processor.monitor.mode.load(), band = processor.monitor.band.load();
    juce::PopupMenu menu;
    menu.setLookAndFeel (&lookAndFeel);
    menu.addSectionHeader ("Listen to");
    for (int m = 0; m < Monitor::numModes; ++m)
        menu.addItem (1 + m, Monitor::modeName (m), true, m == mode);
    menu.addSectionHeader ("Solo a band");
    menu.addItem (20, "Full range", true, band < 0);
    for (int b = 0; b < tonal::numBands; ++b)
    {
        const auto& info = tonal::bands()[(size_t) b];
        menu.addItem (21 + b, juce::String (info.name) + "  (" + formatFrequency (info.lo) + " - " + formatFrequency (info.hi) + ")", true, b == band);
    }
    menu.addSeparator();
    menu.addItem (40, "Back to normal", processor.monitor.isActive());

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target).withMinimumWidth (220),
                        [weak = juce::WeakReference<Workspace> (this), mode, band] (int result)
                        {
                            if (weak == nullptr || result <= 0)
                                return;
                            if (result <= Monitor::numModes) weak->setMonitor (result - 1, band);
                            else if (result >= 20 && result < 20 + 1 + tonal::numBands) weak->setMonitor (mode, result - 21);
                            else if (result == 40) weak->setMonitor (Monitor::stereo, -1);
                        });
}

juce::String Workspace::fingerprintOfAssessment() const
{
    const auto& a = ui.assessment;
    juce::String f;
    f.preallocateBytes (512);
    f << (int) a.hasLevels << (int) a.hasTarget << (int) a.targetIsReference << (int) a.hasProfile << (int) a.hasReferenceLevels
      << a.targetName << "|";
    auto add = [&f] (float v, float step) { f << juce::roundToInt (v / step) << ","; };
    for (size_t b = 0; b < (size_t) tonal::numBands; ++b)
    {
        add (a.levels[b], 0.1f);
        add (a.target[b], 0.1f);
        add (a.tolerance[b], 0.1f);
        add (a.referenceLevels[b], 0.1f);
        add (a.profile.width[b], 0.01f);
        add (a.profile.dynamics[b], 0.1f);
    }
    return f;
}

void Workspace::updateAssessment()
{
    auto& a = ui.assessment;
    const auto& m = processor.meter;

    // tonal balance against the reference or a generic curve
    float mine[SpectrumEngine::numPoints];
    a.hasLevels = ui.engine.averageSpectrum (mine) && tonal::fromSpectrum (mine, a.levels);
    a.hasTarget = false;
    a.targetIsReference = false;
    if (ui.tonalTarget == 0 && ui.reference.size() == (size_t) SpectrumEngine::numPoints
        && tonal::fromSpectrum (ui.reference.data(), a.target))
    {
        a.hasTarget = a.targetIsReference = true;
        a.tolerance.fill (2.0f);
        a.targetName = ui.referenceName == "captured" ? juce::String ("captured reference") : ui.referenceName.upToLastOccurrenceOf (".", false, false);
        if (a.targetName.isEmpty())
            a.targetName = "reference";
    }
    else
    {
        const auto& curve = tonal::genericTargets()[(size_t) juce::jlimit (0, 3, ui.tonalTarget - 1)];
        a.target = curve.level;
        a.tolerance = curve.tolerance;
        a.targetName = curve.name;
        a.hasTarget = true;
    }

    a.hasProfile = ui.engine.bandProfile (a.profile);
    a.hasReferenceLevels = ui.reference.size() == (size_t) SpectrumEngine::numPoints
                        && tonal::fromSpectrum (ui.reference.data(), a.referenceLevels);

    auto& in = a.input;
    const uint32_t hops = m.historyCount.load() - m.historyStart.load();
    in.seconds = (float) hops * 0.1f;
    in.integrated = m.integrated.load();
    in.target = ui.targetLufs;
    in.truePeak = m.truePeakMax.load();
    in.samplePeak = m.samplePeakMax.load();
    in.range = m.range.load();
    in.clips = m.clips.load();
    in.overs = m.overs.load();
    in.correlation = m.correlationOverall.load();
    in.correlationMin = m.correlationMin.load();
    in.balance = m.balanceOverall.load();
    in.dcOffset = m.dcOffset.load();
    in.stereo = processor.getTotalNumInputChannels() > 1;
    const auto low = LowEnd::from (ui.engine);
    in.lowEnd = ! low.present ? -1 : (low.state == LowEnd::mono ? 0 : (low.state == LowEnd::wide ? 1 : 2));
    in.lowHz = ui.engine.getLowEndFrequency();
    in.tonalDeviation = -1.0f;
    if (a.hasLevels && a.hasTarget)
    {
        int worst = -1;
        in.tonalDeviation = tonal::deviation (a.levels, a.target, a.tolerance, worst);
        in.tonalBand = worst >= 0 ? juce::String (tonal::bands()[(size_t) worst].name) : juce::String();
        in.tonalTarget = a.targetIsReference ? "the reference" : "the " + a.targetName + " curve";
        in.tonalIsReference = a.targetIsReference;
    }

    a.moments = exporting::findMoments (m);
    auto results = checks::evaluate (in, ui.checkProfile);
    bool changed = results.size() != a.results.size();
    for (size_t i = 0; ! changed && i < results.size(); ++i)
        changed = results[i].value != a.results[i].value || results[i].status != a.results[i].status
               || results[i].advice != a.results[i].advice;
    a.results = std::move (results);

    // The panels repaint only when their version moves, so move it only when
    // something would look different: the checks' text, and the tonal values at
    // the 0.1 dB (or 1%) they are shown with.
    if (changed)
        ++a.version;
    const auto shown = fingerprintOfAssessment();
    if (shown != shownAssessment)
    {
        shownAssessment = shown;
        ++a.tonalVersion;
    }
}

void Workspace::updateReferenceOffset()
{
    ui.referenceOffset = 0.0f;
    if (! ui.referenceMatched || ui.reference.empty())
        return;

    // Shift the reference so its level from 100 Hz to 10 kHz equals this
    // track's: a louder reference then shows tonal differences, not volume.
    float mine[SpectrumEngine::numPoints];
    const bool haveAverage = ui.engine.averageSpectrum (mine);
    double a = 0.0, b = 0.0;
    for (int i = 0; i < SpectrumEngine::numPoints; ++i)
    {
        const float hz = SpectrumEngine::pointFrequency (i);
        if (hz < 100.0f || hz > 10000.0f)
            continue;
        const float own = haveAverage ? mine[i] : ui.engine.curveA[i] - ui.engine.getTilt() * SpectrumEngine::tiltFactor (i);
        a += std::pow (10.0, own / 10.0);
        b += std::pow (10.0, ui.reference[(size_t) i] / 10.0);
    }
    if (a > 1.0e-12 && b > 1.0e-12)
        ui.referenceOffset = (float) (10.0 * std::log10 (a / b));
}

LayoutPreset Workspace::currentLayout (const juce::String& name) const
{
    const juce::ScopedLock lock (processor.stateLock);
    LayoutPreset preset { name, processor.layout, {} };
    for (int i = 0; i < numPanels; ++i)
        preset.visible[(size_t) i] = processor.getSetting (panelSetting (i)) != 0;
    return preset;
}

void Workspace::applyLayout (const LayoutPreset& preset)
{
    {
        const juce::ScopedLock lock (processor.stateLock);
        processor.layout = preset.layout.isValid() ? preset.layout : PanelLayout::defaults();
    }
    for (int i = 0; i < numPanels; ++i)
        processor.setSetting (panelSetting (i), preset.visible[(size_t) i] ? 1 : 0);
    applySettings();   // docks any popped-out panel the layout switches off, and lays out the window
}

void Workspace::showLayoutMenu (juce::Component& target)
{
    const auto& builtIn = builtInLayouts();
    userLayouts.load();   // pick up layouts saved from another instance
    const auto& saved = userLayouts.all();

    juce::PopupMenu menu, remove;
    menu.setLookAndFeel (&lookAndFeel);
    menu.addSectionHeader ("Layouts");
    for (int i = 0; i < (int) builtIn.size(); ++i)
        menu.addItem (100 + i, builtIn[(size_t) i].name);

    if (! saved.empty())
    {
        menu.addSectionHeader ("Your layouts");
        for (int i = 0; i < (int) saved.size(); ++i)
        {
            menu.addItem (200 + i, saved[(size_t) i].name);
            remove.addItem (300 + i, saved[(size_t) i].name);
        }
    }

    menu.addSeparator();
    menu.addItem (1, "Save current layout...");
    if (! saved.empty())
        menu.addSubMenu ("Delete a saved layout", remove);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target).withMinimumWidth (200),
                        [weak = juce::WeakReference<Workspace> (this)] (int result)
                        {
                            if (weak == nullptr || result == 0)
                                return;
                            const auto& builtInList = builtInLayouts();
                            const auto& user = weak->userLayouts.all();
                            if (result == 1)
                                weak->saveLayoutAs();
                            else if (result >= 100 && result < 100 + (int) builtInList.size())
                                weak->applyLayout (builtInList[(size_t) (result - 100)]);
                            else if (result >= 200 && result < 200 + (int) user.size())
                                weak->applyLayout (user[(size_t) (result - 200)]);
                            else if (result >= 300 && result < 300 + (int) user.size())
                                weak->userLayouts.remove (user[(size_t) (result - 300)].name);
                        });
}

void Workspace::saveLayoutAs()
{
    auto* dialog = new juce::AlertWindow ("Save layout", "Saved layouts are available in every project.",
                                          juce::MessageBoxIconType::NoIcon);
    dialog->setLookAndFeel (&lookAndFeel);
    dialog->addTextEditor ("name", "My layout " + juce::String ((int) userLayouts.all().size() + 1), "Name");
    dialog->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    dialog->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    dialog->enterModalState (true, juce::ModalCallbackFunction::create (
        [weak = juce::WeakReference<Workspace> (this), dialog] (int result)
        {
            const auto name = dialog->getTextEditorContents ("name").trim();
            dialog->setLookAndFeel (nullptr);
            if (weak != nullptr && result == 1 && name.isNotEmpty())
                weak->userLayouts.save (weak->currentLayout (name));
        }), true);
}

void Workspace::showReferenceMenu (juce::Component& target)
{
    const bool ready = canCaptureReference();
    juce::PopupMenu menu;
    menu.setLookAndFeel (&lookAndFeel);
    menu.addSectionHeader ("Reference spectrum");
    menu.addItem (1, ready ? "Capture this track's average" : "Capture (play a few seconds first)", ready);
    menu.addItem (5, "Load reference file...");
    menu.addItem (2, "Clear reference", hasReference());
    menu.addSeparator();
    menu.addItem (6, canListenToReference() ? "Listen to the reference (A/B)" : "Listen to the reference (load a file first)",
                  canListenToReference(), isListeningToReference());
    menu.addItem (3, "Match level to this track", true, processor.getSetting (sRefMatch) != 0);
    menu.addItem (4, "Restart this track's average");

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target).withMinimumWidth (220),
                        [weak = juce::WeakReference<Workspace> (this)] (int result)
                        {
                            if (weak == nullptr)
                                return;
                            if (result == 1) weak->captureReference();
                            if (result == 2) weak->clearReference();
                            if (result == 4) weak->ui.engine.resetAverage();
                            if (result == 5) weak->chooseReferenceFile();
                            if (result == 6) weak->toggleReferenceListen();
                            if (result == 3)
                            {
                                weak->processor.setSetting (sRefMatch, weak->processor.getSetting (sRefMatch) != 0 ? 0 : 1);
                                weak->applySettings();
                            }
                        });
}

Workspace::~Workspace()
{
    stopTimer();
    // Never leave the output turned down with no window open to show it.
    processor.audition.on.store (false);
    processor.audition.service.store (-1);
    processor.listenReference.store (false);
    processor.monitor.resetToNormal();
    if (loader != nullptr)
        loader->stopThread (4000);
    if (&tooltipWindow->getLookAndFeel() == &lookAndFeel)
        tooltipWindow->setLookAndFeel (nullptr);   // it may outlive this workspace
    processor.editorOpen.store (false);

    for (int i = 0; i < numPanels; ++i)
    {
        if (auto& window = windows[(size_t) i])
        {
            processor.popoutBounds[(size_t) i] = window->getBounds();
            window->clearContentComponent();
            window.reset();
        }
        panel (i).setLookAndFeel (nullptr);
    }
}

juce::Component& Workspace::panel (int index)
{
    juce::Component* const panels[numPanels] = { &spectrum, &history, &field, &levels, &stats, &waveform, &scope, &spectrogram, &vu,
                                                 &streaming, &gonio, &phase, &checks, &dynamics, &tonalView, &compare };
    return *panels[index];
}

const char* Workspace::panelName (int index)            { return panelInfo (index).name; }
const char* Workspace::panelShortName (int index)       { return panelInfo (index).shortName; }
Setting Workspace::panelSetting (int index)             { return panelInfo (index).show; }

bool Workspace::isInUse() const
{
    if (editor != nullptr)
        return true;
    for (const auto& w : windows)
        if (w != nullptr)
            return true;
    return false;
}

std::array<bool, numPanels> Workspace::dockedPanels() const
{
    std::array<bool, numPanels> docked {};
    for (int i = 0; i < numPanels; ++i)
        docked[(size_t) i] = processor.getSetting (panelInfo (i).show) != 0 && ! isPopped (i);
    return docked;
}

void Workspace::popOut (int index)
{
    if (isPopped (index))
    {
        windows[(size_t) index]->toFront (true);
        return;
    }

    auto& content = panel (index);
    if (auto* parent = content.getParentComponent())
        parent->removeChildComponent (&content);

    auto window = std::make_unique<Window> (*this, index, ui.theme.bg);
    content.setVisible (true);
    window->setContentNonOwned (&content, false);

    const auto saved = processor.popoutBounds[(size_t) index];
    if (saved.isEmpty())
        window->centreWithSize (panelInfo (index).width, panelInfo (index).height);
    else
        window->setBoundsConstrained (saved);

    window->setAlwaysOnTop (processor.getSetting (sPopTop) != 0);
    window->setVisible (true);
    windows[(size_t) index] = std::move (window);

    if (editor != nullptr)
        editor->panelsChanged();
}

void Workspace::dock (int index)
{
    auto& window = windows[(size_t) index];
    if (window == nullptr)
        return;

    processor.popoutBounds[(size_t) index] = window->getBounds();
    window->clearContentComponent();
    window.reset();
    panel (index).setVisible (false);

    if (editor != nullptr)
        editor->panelsChanged();
}

void Workspace::closePopout (int index)
{
    dock (index);

    // With the plugin window closed too, nothing is left to show.
    if (! isInUse())
        processor.releaseWorkspaceIfUnused();   // deletes this: must stay the last statement
}

void Workspace::applySettings()
{
    seenStateVersion = processor.stateVersion.load();
    auto get = [this] (Setting s) { return processor.getSetting (s); };

    ui.theme   = themeFor (get (sTheme));
    ui.style   = get (sStyle);
    ui.fieldStyle = get (sFieldStyle);
    ui.waveTheme = get (sWaveColour) != 0;
    ui.historySpan = get (sHistorySpan);
    ui.glow    = get (sGlow) != 0;
    ui.tooltips = get (sTooltips) != 0;
    ui.drift   = get (sAutoRotate) != 0;
    ui.rangeDb = std::array<float, 3> { 60.0f, 90.0f, 120.0f }[(size_t) get (sRange)];
    ui.targetLufs = std::array<float, 6> { -9.0f, -14.0f, -16.0f, -23.0f, -24.0f, -11.0f }[(size_t) get (sTarget)];
    ui.referenceMatched = get (sRefMatch) != 0;
    assessmentDue = true;   // a new profile or target shows at the next tick
    ui.checkProfile = get (sCheckProfile);
    ui.meterScale = get (sMeterScale);
    levels.repaint();
    ui.tonalTarget = get (sTonalTarget);
    updateReferenceOffset();

    auto& e = ui.engine;
    e.setOrder (11 + get (sFft));
    e.setMode ((SpectrumEngine::Mode) get (sChannels));
    e.setReleaseSeconds (std::array<float, 3> { 0.7f, 0.28f, 0.09f }[(size_t) get (sSpeed)]);
    e.setSmoothingPoints (std::array<int, 3> { 0, 2, 4 }[(size_t) get (sSmooth)]);
    e.setTilt (std::array<float, 3> { 0.0f, 3.0f, 4.5f }[(size_t) get (sTilt)]);
    e.setPeakHold (get (sPeakHold) != 0);
    e.setLowEndFrequency (std::array<float, 4> { 80.0f, 120.0f, 150.0f, 200.0f }[(size_t) get (sLowFreq)]);

    spectrum.showPeaks = get (sPeakHold) != 0;
    spectrum.midSideLegend = get (sChannels) == SpectrumEngine::midSide;
    scope.windowMs = std::array<float, 4> { 5.0f, 20.0f, 50.0f, 100.0f }[(size_t) get (sScopeTime)];
    vu.referenceDb = std::array<float, 3> { -14.0f, -18.0f, -20.0f }[(size_t) get (sVuRef)];

    const auto& t = ui.theme;
    lookAndFeel.setColour (juce::PopupMenu::backgroundColourId, t.panel.brighter (0.04f));
    lookAndFeel.setColour (juce::PopupMenu::textColourId, t.text);
    lookAndFeel.setColour (juce::PopupMenu::highlightedBackgroundColourId, t.a.withAlpha (0.18f));
    lookAndFeel.setColour (juce::PopupMenu::highlightedTextColourId, t.text);
    lookAndFeel.setColour (juce::ResizableWindow::backgroundColourId, t.bg);
    lookAndFeel.setColour (juce::TooltipWindow::backgroundColourId, t.panel.brighter (0.06f));
    lookAndFeel.setColour (juce::TooltipWindow::textColourId, t.text);
    lookAndFeel.setColour (juce::TooltipWindow::outlineColourId, t.line);
    lookAndFeel.accent = t.a;
    lookAndFeel.setColour (juce::AlertWindow::backgroundColourId, t.panel);
    lookAndFeel.setColour (juce::AlertWindow::textColourId, t.text);
    lookAndFeel.setColour (juce::AlertWindow::outlineColourId, t.line);
    lookAndFeel.setColour (juce::TextEditor::backgroundColourId, t.bg);
    lookAndFeel.setColour (juce::TextEditor::textColourId, t.text);
    lookAndFeel.setColour (juce::TextEditor::outlineColourId, t.line);
    lookAndFeel.setColour (juce::TextEditor::focusedOutlineColourId, t.a);
    lookAndFeel.setColour (juce::TextButton::buttonColourId, t.line);
    lookAndFeel.setColour (juce::TextButton::textColourOffId, t.text);
    tooltipWindow->setLookAndFeel (&lookAndFeel);   // the most recently styled instance wins
    tooltipWindow->setMillisecondsBeforeTipAppears (650);

    const int fps = get (sFps) == 0 ? 30 : 60;
    slowDivider = fps / 10;
    startTimerHz (fps);

    spectrum.invalidate();
    vu.invalidate();

    // The spectrogram's history is drawn in theme colours at a fixed range,
    // so it only has to start again when one of those changes.
    const int look = get (sTheme) * 8 + get (sRange);
    if (look != spectrogramLook)
    {
        spectrogramLook = look;
        spectrogram.invalidate();
    }
    stats.refresh (true);

    for (int i = 0; i < numPanels; ++i)
    {
        panel (i).repaint();
        if (! isPopped (i))
            continue;

        if (get (panelInfo (i).show) == 0)   // switched off while popped out
        {
            dock (i);
            continue;
        }
        windows[(size_t) i]->setBackgroundColour (t.bg);
        windows[(size_t) i]->setAlwaysOnTop (get (sPopTop) != 0);
    }

    if (editor != nullptr)
        editor->panelsChanged();
}

void Workspace::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const float dt = (float) juce::jlimit (0.001, 0.1, (now - lastTime) * 0.001);
    lastTime = now;
    advanceFrame (dt);
}

void Workspace::advanceFrame (float dt)
{
    if (processor.stateVersion.load() != seenStateVersion)
    {
        adoptRestoredReference();
        applySettings();
    }

    const double rate = processor.analysisRate.load();
    scope.sampleRate = rate;

    // Nothing is repainted while the signal is silent and the displays have settled.
    if (! frozen && ui.engine.update (processor.fifo, rate, dt))
    {
        field.advance (dt);
        if (gonio.isVisible())
            gonio.advance (dt);
        if (phase.isVisible())
            phase.repaint();
        spectrogram.advance (dt);
        spectrum.repaint();
        field.repaint();
        scope.repaint();
    }

    levels.refresh();
    vu.refresh (dt);
    if (! frozen)
        waveform.refresh();

    if (++frame % slowDivider == 0)
    {
        stats.refresh();
        streaming.refresh();
        history.refresh();
        // checks, tonal balance and compare describe the whole song so far: twice a second is plenty
        if (assessmentDue || frame % (slowDivider * 5) == 0)
        {
            assessmentDue = false;
            updateAssessment();
            checks.refresh();
            tonalView.refresh();
            compare.refresh();
        }
        processor.referenceGainDb.store (referencePlaybackGain());
        dynamics.refresh();
        syncReference();   // picks up a capture made in another instance

        if (referenceStatusUntil > 0.0 && juce::Time::getMillisecondCounterHiRes() > referenceStatusUntil)
            setReferenceStatus ({}, false);

        const float before = ui.referenceOffset;
        updateReferenceOffset();
        if (std::abs (before - ui.referenceOffset) > 0.05f)
            spectrum.repaint();
    }
}

//==============================================================================
namespace
{
// left to right in the header: the analysers, then the meters, then the numbers
constexpr int toggleOrder[numPanels] = { pSpectrum, pSpectrogram, pWaveform, pScope, pField, pGonio, pPhase, pTonal, pCompare,
                                         pHistory, pVu, pLevels, pDynamics, pStats, pChecks, pStreaming };
}

/** Too narrow for a switch per panel: show one PANELS menu instead. */
static bool compactToggles (int width)    { return width / numPanels < 46; }

juce::Rectangle<int> PanelToggles::cell (int position) const
{
    const int width = juce::jmin (62, getWidth() / numPanels);
    const int left = (getWidth() - width * numPanels) / 2;
    return { left + width * position, 0, width, getHeight() };
}

int PanelToggles::positionAt (juce::Point<int> p) const
{
    if (compactToggles (getWidth()))
        return getLocalBounds().withSizeKeepingCentre (180, getHeight()).contains (p) ? 0 : -1;

    for (int i = 0; i < numPanels; ++i)
        if (cell (i).contains (p))
            return i;
    return -1;
}

void PanelToggles::paint (juce::Graphics& g)
{
    const auto& t = ui.theme;
    if (compactToggles (getWidth()))
    {
        int on = 0;
        for (int i = 0; i < numPanels; ++i)
            on += processor.getSetting (Workspace::panelSetting (i)) != 0 ? 1 : 0;
        g.setFont (capsFont());
        g.setColour (hovered >= 0 ? t.text : t.dim);
        g.drawText ("PANELS (" + juce::String (on) + " OF " + juce::String (numPanels) + ")",
                    getLocalBounds(), juce::Justification::centred, false);
        return;
    }

    g.setFont (capsFont (cell (0).getWidth() < 52 ? 8.5f : 9.5f).withExtraKerningFactor (0.08f));

    for (int i = 0; i < numPanels; ++i)
    {
        const int panel = toggleOrder[i];
        const bool on = processor.getSetting (Workspace::panelSetting (panel)) != 0;
        const auto area = cell (i);

        g.setColour (on ? t.text : t.dim.withAlpha (i == hovered ? 1.0f : 0.55f));
        g.drawText (Workspace::panelShortName (panel), area, juce::Justification::centred, false);

        if (on)
        {
            g.setColour (t.a.withAlpha (i == hovered ? 1.0f : 0.8f));
            g.fillRoundedRectangle (juce::Rectangle<float> (14.0f, 2.0f).withCentre ({ (float) area.getCentreX(), (float) area.getCentreY() + 11.0f }), 1.0f);
        }
    }
}

void PanelToggles::mouseMove (const juce::MouseEvent& e)
{
    const int position = positionAt (e.getPosition());
    if (position != hovered)
    {
        hovered = position;
        setMouseCursor (position >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void PanelToggles::mouseExit (const juce::MouseEvent&)
{
    hovered = -1;
    repaint();
}

juce::String PanelToggles::getTooltip()
{
    if (! ui.tooltips)
        return {};
    const int position = positionAt (getMouseXYRelative());
    if (position < 0)
        return {};
    if (compactToggles (getWidth()))
        return "Show or hide panels. Widen the window to get a switch for each panel here.";
    const int panel = toggleOrder[position];
    const bool on = processor.getSetting (Workspace::panelSetting (panel)) != 0;
    return juce::String (on ? "Click to hide: " : "Click to show: ") + help::panel (panel);
}

void PanelToggles::mouseUp (const juce::MouseEvent& e)
{
    if (compactToggles (getWidth()))
    {
        if (positionAt (e.getPosition()) < 0)
            return;
        juce::PopupMenu menu;
        menu.setLookAndFeel (&getLookAndFeel());
        menu.addSectionHeader ("Panels");
        for (int i = 0; i < numPanels; ++i)
            menu.addItem (1 + toggleOrder[i], Workspace::panelName (toggleOrder[i]), true,
                          processor.getSetting (Workspace::panelSetting (toggleOrder[i])) != 0);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMinimumWidth (190),
                            [safe = juce::Component::SafePointer<PanelToggles> (this)] (int result)
                            {
                                if (safe != nullptr && result > 0 && safe->onToggle)
                                {
                                    safe->onToggle (result - 1);
                                    safe->repaint();
                                }
                            });
        return;
    }

    const int position = positionAt (e.getPosition());
    if (position >= 0 && onToggle)
        onToggle (toggleOrder[position]);
}

} // namespace af

//==============================================================================
namespace
{
constexpr int headerHeight = 40;
}

FrequenSeeEditor::FrequenSeeEditor (FrequenSeeProcessor& p, af::Workspace& w)
    : AudioProcessorEditor (&p),
      processor (p),
      workspace (w),
      ui (w.ui),
      toggles (ui, p),
      settingsPanel (ui, p),
      overlay (ui, p.layout, p.stateLock)
{
    setOpaque (true);
    setLookAndFeel (&workspace.lookAndFeel);

    for (auto* c : std::initializer_list<juce::Component*> { &layoutButton, &monitorButton, &abButton, &refButton, &resetButton, &freezeButton, &settingsButton, &toggles, &overlay })
        addAndMakeVisible (c);
    addChildComponent (settingsPanel);

    resetButton.onClick = [this] { workspace.resetMeasurement(); };
    refButton.onClick = [this] { workspace.showReferenceMenu (refButton); };
    abButton.onClick = [this] { workspace.toggleReferenceListen(); };
    monitorButton.onClick = [this] { workspace.showMonitorMenu (monitorButton); };
    freezeButton.setActive (workspace.frozen);
    freezeButton.onClick = [this]
    {
        workspace.frozen = ! workspace.frozen;
        freezeButton.setActive (workspace.frozen);
    };
    settingsButton.onClick = [this] { setSettingsVisible (! settingsPanel.isVisible()); };
    settingsPanel.onChange = [this] { workspace.applySettings(); };
    settingsPanel.onResetLayout = [this] { workspace.applyLayout (af::builtInLayouts().front()); };
    layoutButton.onClick = [this] { workspace.showLayoutMenu (layoutButton); };
    overlay.onLayoutChanged = [this] { panelsChanged(); };
    overlay.onPopOut = [this] (int panel) { workspace.popOut (panel); };
    toggles.onToggle = [this] (int panel)
    {
        const auto setting = af::Workspace::panelSetting (panel);
        processor.setSetting (setting, processor.getSetting (setting) != 0 ? 0 : 1);
        workspace.applySettings();   // also docks the panel if it was popped out
    };

    // Read the saved size first: laying the window out stores its size.
    int width, height;
    {
        const juce::ScopedLock lock (processor.stateLock);
        width = processor.editorWidth;
        height = processor.editorHeight;
    }
    workspace.setEditor (this);
    panelsChanged();
    setResizable (true, true);
    setResizeLimits (780, 600, 3200, 2000);
    setSize (width, height);
}

FrequenSeeEditor::~FrequenSeeEditor()
{
    for (int i = 0; i < af::numPanels; ++i)
        if (! workspace.isPopped (i))
            removeChildComponent (&workspace.panel (i));

    workspace.setEditor (nullptr);
    setLookAndFeel (nullptr);
    processor.releaseWorkspaceIfUnused();   // pop-out windows, if any, keep it alive
}

void FrequenSeeEditor::panelsChanged()
{
    for (int i = 0; i < af::numPanels; ++i)
    {
        auto& panel = workspace.panel (i);
        if (! workspace.isPopped (i) && panel.getParentComponent() != this)
            addChildComponent (panel);
    }

    overlay.toFront (false);
    toggles.toFront (false);   // the header stays clickable above the layout overlay
    if (settingsPanel.isVisible())
        settingsPanel.toFront (false);

    applyWindowOptions();
    resized();
    repaint();
}

void FrequenSeeEditor::parentHierarchyChanged()
{
    applyWindowOptions();
}

void FrequenSeeEditor::applyWindowOptions()
{
    // A host owns the plugin window, so "keep on top" can only apply to it
    // when running as the standalone app. Pop-out windows are always ours.
    if (juce::JUCEApplicationBase::isStandaloneApp())
        if (auto* top = getTopLevelComponent(); top != nullptr && top != this)
            top->setAlwaysOnTop (processor.getSetting (af::sPopTop) != 0);
}

bool FrequenSeeEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() == 1 && af::isReferenceFile (juce::File (files[0]));
}

void FrequenSeeEditor::fileDragEnter (const juce::StringArray&, int, int)
{
    dropHover = true;
    repaint();
}

void FrequenSeeEditor::fileDragExit (const juce::StringArray&)
{
    dropHover = false;
    repaint();
}

void FrequenSeeEditor::filesDropped (const juce::StringArray& files, int, int)
{
    dropHover = false;
    repaint();
    if (files.size() == 1)
        workspace.loadReferenceFile (juce::File (files[0]));
}

void FrequenSeeEditor::paintOverChildren (juce::Graphics& g)
{
    if (workspace.isListeningToReference() || processor.monitor.isActive())
    {
        // a strip across the top: what you hear is not this track
        g.setColour (ui.theme.warn);
        g.fillRect (getLocalBounds().removeFromTop (3));
    }
    if (! dropHover)
        return;

    const auto& t = ui.theme;
    const auto area = getLocalBounds().withTrimmedTop (headerHeight).reduced (10).toFloat();
    g.setColour (t.bg.withAlpha (0.82f));
    g.fillRoundedRectangle (area, 10.0f);

    juce::Path outline;
    outline.addRoundedRectangle (area.reduced (1.0f), 10.0f);
    juce::Path dashed;
    const float dashes[] = { 8.0f, 6.0f };
    juce::PathStrokeType (1.5f).createDashedStroke (dashed, outline, dashes, 2);
    g.setColour (t.a);
    g.fillPath (dashed);

    g.setColour (t.text);
    g.setFont (af::uiFont (18.0f));
    g.drawText ("Drop to use as the reference", area.withTrimmedBottom (28.0f), juce::Justification::centred, false);
    g.setColour (t.dim);
    g.setFont (af::uiFont (12.5f));
    g.drawText ("its average spectrum is shown as a dashed line in every FrequenSee",
                area.withTrimmedTop (34.0f), juce::Justification::centred, false);
}

void FrequenSeeEditor::setSettingsVisible (bool show)
{
    settingsPanel.setVisible (show);
    settingsButton.setActive (show);
    if (show)
        settingsPanel.toFront (false);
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

    af::PanelLayout layout;
    {
        const juce::ScopedLock lock (processor.stateLock);
        processor.editorWidth = getWidth();
        processor.editorHeight = getHeight();
        layout = processor.layout;
    }

    auto area = getLocalBounds();
    auto header = area.removeFromTop (headerHeight).reduced (14, 0);
    settingsButton.setBounds (header.removeFromRight (78));
    freezeButton.setBounds (header.removeFromRight (64));
    resetButton.setBounds (header.removeFromRight (56));
    const bool canListen = workspace.canListenToReference(), listening = workspace.isListeningToReference();
    abButton.setVisible (canListen || listening);
    abButton.setBounds (abButton.isVisible() ? header.removeFromRight (52) : juce::Rectangle<int>());
    abButton.setActive (listening);
    abButton.setLabel (listening ? "B: REF" : "A/B");
    refButton.setBounds (header.removeFromRight (40));
    const auto monitorText = workspace.monitorLabel();
    monitorButton.setLabel (monitorText);
    monitorButton.setActive (processor.monitor.isActive());
    monitorButton.setBounds (header.removeFromRight (juce::jmax (70, monitorText.length() * 8 + 16)));
    layoutButton.setBounds (header.removeFromRight (62));
    refButton.setActive (workspace.hasReference());
    repaint (getLocalBounds().removeFromTop (3));
    toggles.setBounds (header.withTrimmedLeft (150).withTrimmedRight (10));

    settingsPanel.setBounds (area.removeFromRight (settingsPanel.preferredWidth (area.getHeight() - 4)).withTrimmedBottom (4));
    area = getLocalBounds().withTrimmedTop (headerHeight).reduced (6, 0).withTrimmedBottom (6);

    const auto visible = workspace.dockedPanels();
    auto arrangement = af::arrange (layout, visible, area);
    for (int i = 0; i < af::numPanels; ++i)
    {
        if (workspace.isPopped (i))
            continue;
        workspace.panel (i).setVisible (visible[(size_t) i]);
        workspace.panel (i).setBounds (arrangement.bounds[(size_t) i]);
    }

    overlay.setBounds (getLocalBounds());
    overlay.update (std::move (arrangement), visible, area);
}
