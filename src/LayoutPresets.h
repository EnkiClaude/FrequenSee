#pragma once

#include "Layout.h"

namespace af
{

/** A named window arrangement: where each panel sits and which are shown. */
struct LayoutPreset
{
    juce::String name;
    PanelLayout layout;
    std::array<bool, numPanels> visible {};
};

namespace detail
{
inline std::array<bool, numPanels> panels (std::initializer_list<int> on)
{
    std::array<bool, numPanels> v {};
    for (int p : on)
        v[(size_t) p] = true;
    return v;
}

using Item = PanelLayout::Item;
using Column = PanelLayout::Column;
using Row = PanelLayout::Row;
}

/** The arrangements that ship with FrequenSee. Every layout places all
    panels, so a hidden one appears somewhere sensible when switched on. */
inline const std::vector<LayoutPreset>& builtInLayouts()
{
    using namespace detail;
    static const std::vector<LayoutPreset> presets = []
    {
        std::vector<LayoutPreset> v;

        v.push_back ({ "Default", PanelLayout::defaults(),
                       panels ({ pSpectrum, pWaveform, pHistory, pField, pLevels, pStats }) });

        {   // spectrum and its history on the left, stereo image and waveform shape on the right
            PanelLayout l;
            l.rows.push_back ({ 0.86f, { Column { 0.58f, { Item { pSpectrum, 0.55f }, Item { pSpectrogram, 0.25f }, Item { pPhase, 0.20f }, Item { pWaveform, 0.25f }, Item { pHistory, 0.25f } } },
                                         Column { 0.04f, { Item { pLevels, 1.0f } } },
                                         Column { 0.38f, { Item { pField, 0.55f }, Item { pGonio, 0.45f }, Item { pScope, 0.40f }, Item { pVu, 0.35f }, Item { pStreaming, 0.4f }, Item { pTonal, 0.45f }, Item { pChecks, 0.5f }, Item { pDynamics, 0.4f }, Item { pCompare, 0.4f } } } } });
            l.rows.push_back ({ 0.14f, { Column { 1.0f, { Item { pStats, 1.0f } } } } });
            v.push_back ({ "Mixing", l, panels ({ pSpectrum, pSpectrogram, pPhase, pField, pGonio, pTonal, pLevels, pStats }) });
        }
        {   // loudness first: readouts as a block, history under the spectrum, the whole track below
            PanelLayout l;
            l.rows.push_back ({ 0.82f, { Column { 0.56f, { Item { pSpectrum, 0.55f }, Item { pSpectrogram, 0.40f }, Item { pPhase, 0.3f }, Item { pHistory, 0.45f } } },
                                         Column { 0.04f, { Item { pLevels, 1.0f } } },
                                         Column { 0.40f, { Item { pStats, 0.60f }, Item { pChecks, 0.62f }, Item { pStreaming, 0.50f }, Item { pTonal, 0.45f }, Item { pCompare, 0.45f }, Item { pDynamics, 0.45f }, Item { pField, 0.48f }, Item { pGonio, 0.4f }, Item { pScope, 0.4f }, Item { pVu, 0.4f } } } } });
            l.rows.push_back ({ 0.18f, { Column { 1.0f, { Item { pWaveform, 1.0f } } } } });
            v.push_back ({ "Mastering", l, panels ({ pSpectrum, pHistory, pLevels, pStats, pChecks, pTonal, pWaveform }) });
        }
        {   // just the essentials
            PanelLayout l;
            l.rows.push_back ({ 0.85f, { Column { 0.70f, { Item { pSpectrum, 0.70f }, Item { pSpectrogram, 0.3f }, Item { pWaveform, 0.3f }, Item { pHistory, 0.3f } } },
                                         Column { 0.04f, { Item { pLevels, 1.0f } } },
                                         Column { 0.26f, { Item { pField, 0.5f }, Item { pScope, 0.5f }, Item { pVu, 0.5f }, Item { pGonio, 0.5f }, Item { pPhase, 0.5f }, Item { pStreaming, 0.5f }, Item { pChecks, 0.5f }, Item { pTonal, 0.5f }, Item { pDynamics, 0.5f }, Item { pCompare, 0.5f } } } } });
            l.rows.push_back ({ 0.15f, { Column { 1.0f, { Item { pStats, 1.0f } } } } });
            v.push_back ({ "Minimal", l, panels ({ pSpectrum, pLevels, pStats }) });
        }
        {   // meters only: VU and loudness history beside the readouts
            PanelLayout l;
            l.rows.push_back ({ 1.0f, { Column { 0.56f, { Item { pVu, 0.50f }, Item { pHistory, 0.50f }, Item { pDynamics, 0.45f }, Item { pSpectrum, 0.5f }, Item { pSpectrogram, 0.4f }, Item { pWaveform, 0.3f } } },
                                        Column { 0.04f, { Item { pLevels, 1.0f } } },
                                        Column { 0.40f, { Item { pStats, 0.55f }, Item { pGonio, 0.45f }, Item { pField, 0.6f }, Item { pScope, 0.5f }, Item { pPhase, 0.4f }, Item { pStreaming, 0.5f }, Item { pChecks, 0.5f }, Item { pTonal, 0.4f }, Item { pCompare, 0.4f } } } } });
            v.push_back ({ "Meters", l, panels ({ pVu, pHistory, pDynamics, pLevels, pStats, pGonio }) });
        }

        v.push_back ({ "Everything", PanelLayout::defaults(),
                       panels ({ pSpectrum, pSpectrogram, pWaveform, pHistory, pField, pScope, pVu, pLevels, pStats,
                                 pStreaming, pGonio, pPhase, pChecks, pDynamics, pTonal, pCompare }) });

        return v;   // the self-test checks that every layout is valid
    }();
    return presets;
}

/** Layouts the user saved, kept in one file shared by every project. */
class UserLayouts
{
public:
    explicit UserLayouts (juce::File storage = defaultFile()) : file (std::move (storage))   { load(); }

    static juce::File defaultFile()
    {
        auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
       #if JUCE_MAC
        dir = dir.getChildFile ("Application Support");
       #endif
        return dir.getChildFile ("FrequenSee").getChildFile ("Layouts.xml");
    }

    const std::vector<LayoutPreset>& all() const        { return presets; }

    /** Adds or replaces the layout with this name, then saves the file. */
    bool save (const LayoutPreset& preset)
    {
        load();   // another instance may have saved one meanwhile
        auto existing = std::find_if (presets.begin(), presets.end(), [&] (const auto& p) { return p.name == preset.name; });
        if (existing != presets.end()) *existing = preset;
        else                           presets.push_back (preset);
        return write();
    }

    bool remove (const juce::String& name)
    {
        load();
        presets.erase (std::remove_if (presets.begin(), presets.end(), [&] (const auto& p) { return p.name == name; }), presets.end());
        return write();
    }

    void load()
    {
        presets.clear();
        auto xml = juce::XmlDocument::parse (file);
        if (xml == nullptr || ! xml->hasTagName ("FrequenSeeLayouts"))
            return;

        for (auto* p : xml->getChildWithTagNameIterator ("Preset"))
        {
            LayoutPreset preset;
            preset.name = p->getStringAttribute ("name").trim();
            auto* layout = p->getChildByName ("Layout");
            if (preset.name.isEmpty() || layout == nullptr)
                continue;

            preset.layout = PanelLayout::fromXml (*layout);
            const auto flags = juce::StringArray::fromTokens (p->getStringAttribute ("panels"), ",", {});
            for (int i = 0; i < numPanels; ++i)
                preset.visible[(size_t) i] = i < flags.size() ? flags[i].getIntValue() != 0 : true;
            presets.push_back (std::move (preset));
        }
    }

private:
    bool write() const
    {
        juce::XmlElement xml ("FrequenSeeLayouts");
        for (const auto& preset : presets)
        {
            auto* p = xml.createNewChildElement ("Preset");
            p->setAttribute ("name", preset.name);
            juce::StringArray flags;
            for (bool on : preset.visible)
                flags.add (on ? "1" : "0");
            p->setAttribute ("panels", flags.joinIntoString (","));
            p->addChildElement (preset.layout.toXml().release());
        }
        return file.getParentDirectory().createDirectory() && xml.writeTo (file);
    }

    juce::File file;
    std::vector<LayoutPreset> presets;
};

} // namespace af
