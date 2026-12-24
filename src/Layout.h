#pragma once

#include <juce_graphics/juce_graphics.h>

namespace af
{

enum Panel { pSpectrum = 0, pHistory, pField, pLevels, pStats, pWaveform, pScope, pSpectrogram, pVu,
             pStreaming, pGonio, pPhase, pChecks, pDynamics, pTonal, pCompare, numPanels };

/** Where each visual sits. The window is a stack of rows; a row is a line of
    columns; a column is a stack of panels. Every size is a relative weight, so
    the arrangement scales with the window. Hidden panels keep their place. */
struct PanelLayout
{
    struct Item   { int panel = 0; float weight = 1.0f; };
    struct Column { float weight = 1.0f; std::vector<Item> items; };
    struct Row    { float weight = 1.0f; std::vector<Column> columns; };

    enum Side { left, right, above, below };

    std::vector<Row> rows;

    static PanelLayout defaults()
    {
        PanelLayout l;
        l.rows.push_back ({ 0.87f, { { 0.60f, { { pSpectrum, 0.52f }, { pSpectrogram, 0.34f }, { pPhase, 0.28f }, { pWaveform, 0.21f }, { pHistory, 0.27f } } },
                                     { 0.04f, { { pLevels, 1.0f } } },
                                     { 0.36f, { { pField, 0.58f }, { pGonio, 0.5f }, { pScope, 0.34f }, { pVu, 0.34f }, { pStreaming, 0.5f }, { pChecks, 0.6f }, { pTonal, 0.45f }, { pDynamics, 0.45f }, { pCompare, 0.45f } } } } });
        l.rows.push_back ({ 0.13f, { { 1.0f, { { pStats, 1.0f } } } } });
        return l;
    }

    bool locate (int panel, int& row, int& column, int& item) const
    {
        for (row = 0; row < (int) rows.size(); ++row)
            for (column = 0; column < (int) rows[(size_t) row].columns.size(); ++column)
            {
                const auto& items = rows[(size_t) row].columns[(size_t) column].items;
                for (item = 0; item < (int) items.size(); ++item)
                    if (items[(size_t) item].panel == panel)
                        return true;
            }
        return false;
    }

    /** True when every panel appears exactly once and all weights are usable. */
    bool isValid() const
    {
        int seen[numPanels] = {};
        for (const auto& r : rows)
        {
            if (! (r.weight > 0.0f) || r.columns.empty())
                return false;
            for (const auto& c : r.columns)
            {
                if (! (c.weight > 0.0f) || c.items.empty())
                    return false;
                for (const auto& i : c.items)
                {
                    if (i.panel < 0 || i.panel >= numPanels || ! (i.weight > 0.0f))
                        return false;
                    ++seen[i.panel];
                }
            }
        }
        for (int count : seen)
            if (count != 1)
                return false;
        return true;
    }

    /** Puts `panel` next to `target`: above / below in the same stack, or as a
        new column to its left / right. */
    void moveBeside (int panel, int target, Side side)
    {
        if (panel == target)
            return;

        remove (panel);
        int r, c, i;
        if (! locate (target, r, c, i))
        {
            *this = defaults();
            return;
        }

        auto& row = rows[(size_t) r];
        if (side == above || side == below)
        {
            auto& items = row.columns[(size_t) c].items;
            float mean = 0.0f;
            for (const auto& it : items)
                mean += it.weight;
            items.insert (items.begin() + i + (side == below ? 1 : 0), { panel, mean / (float) items.size() });
        }
        else
        {
            float mean = 0.0f;
            for (const auto& col : row.columns)
                mean += col.weight;
            row.columns.insert (row.columns.begin() + c + (side == right ? 1 : 0),
                                { mean / (float) row.columns.size(), { { panel, 1.0f } } });
        }
    }

    /** Gives `panel` a full-width row of its own at the top or bottom. */
    void moveToEdge (int panel, bool top)
    {
        remove (panel);
        float mean = 0.0f;
        for (const auto& r : rows)
            mean += r.weight;
        mean = rows.empty() ? 1.0f : mean / (float) rows.size();
        rows.insert (top ? rows.begin() : rows.end(), { mean * 0.3f, { { 1.0f, { { panel, 1.0f } } } } });
    }

    /** Weight of one element. level 0: a row, 1: a column, 2: a panel in a column. */
    float& weight (int level, int row, int column, int index)
    {
        if (level == 0) return rows[(size_t) index].weight;
        if (level == 1) return rows[(size_t) row].columns[(size_t) index].weight;
        return rows[(size_t) row].columns[(size_t) column].items[(size_t) index].weight;
    }

    //==============================================================================
    std::unique_ptr<juce::XmlElement> toXml() const
    {
        auto xml = std::make_unique<juce::XmlElement> ("Layout");
        for (const auto& r : rows)
        {
            auto* rx = xml->createNewChildElement ("Row");
            rx->setAttribute ("w", (double) r.weight);
            for (const auto& c : r.columns)
            {
                auto* cx = rx->createNewChildElement ("Column");
                cx->setAttribute ("w", (double) c.weight);
                for (const auto& i : c.items)
                {
                    auto* ix = cx->createNewChildElement ("Panel");
                    ix->setAttribute ("id", i.panel);
                    ix->setAttribute ("w", (double) i.weight);
                }
            }
        }
        return xml;
    }

    /** Anything malformed falls back to the default arrangement. */
    static PanelLayout fromXml (const juce::XmlElement& xml)
    {
        PanelLayout l;
        for (auto* rx : xml.getChildWithTagNameIterator ("Row"))
        {
            Row r { (float) rx->getDoubleAttribute ("w", 1.0), {} };
            for (auto* cx : rx->getChildWithTagNameIterator ("Column"))
            {
                Column c { (float) cx->getDoubleAttribute ("w", 1.0), {} };
                for (auto* ix : cx->getChildWithTagNameIterator ("Panel"))
                    c.items.push_back ({ ix->getIntAttribute ("id", -1), (float) ix->getDoubleAttribute ("w", 1.0) });
                r.columns.push_back (std::move (c));
            }
            l.rows.push_back (std::move (r));
        }
        l.addMissing();
        return l.isValid() ? l : defaults();
    }

    /** Layouts saved by an older version lack the newer panels: give each a
        place at the bottom of the last column of the first row. */
    void addMissing()
    {
        if (rows.empty() || rows.front().columns.empty())
            return;

        for (int panel = 0; panel < numPanels; ++panel)
        {
            int r, c, i;
            if (locate (panel, r, c, i))
                continue;

            auto& items = rows.front().columns.back().items;
            float mean = 0.0f;
            for (const auto& it : items)
                mean += it.weight;
            items.push_back ({ panel, items.empty() ? 1.0f : mean / (float) items.size() });
        }
    }

private:
    void remove (int panel)
    {
        int r, c, i;
        if (! locate (panel, r, c, i))
            return;

        auto& columns = rows[(size_t) r].columns;
        auto& items = columns[(size_t) c].items;
        items.erase (items.begin() + i);
        if (items.empty())
            columns.erase (columns.begin() + c);
        if (columns.empty())
            rows.erase (rows.begin() + r);
    }
};

//==============================================================================
/** A draggable boundary between two neighbours. */
struct Splitter
{
    juce::Rectangle<int> hit;
    int level = 0, row = 0, column = 0, a = 0, b = 0;   // see PanelLayout::weight
    float sizeA = 0.0f, sizeB = 0.0f;                   // current size of each neighbour in pixels
    bool isHorizontalDrag() const noexcept              { return level == 1; }
};

struct Arrangement
{
    std::array<juce::Rectangle<int>, numPanels> bounds;
    std::vector<Splitter> splitters;
};

/** Turns a layout into pixel rectangles and the splitters between them. */
inline Arrangement arrange (const PanelLayout& layout, const std::array<bool, numPanels>& visible,
                            juce::Rectangle<int> area)
{
    static constexpr int meterWidth = 40, grab = 4;   // static: usable inside the lambdas below without capture
    Arrangement out;
    if (area.isEmpty())
        return out;

    struct Slot { int index; float weight; int fixed; float start = 0.0f, size = 0.0f; };

    // Shares `total` pixels between the slots: fixed ones first, the rest by weight.
    auto share = [] (std::vector<Slot>& slots, float origin, float total)
    {
        float fixed = 0.0f, weights = 0.0f;
        for (const auto& s : slots)
        {
            if (s.fixed > 0) fixed += (float) s.fixed; else weights += s.weight;
        }
        const float flexible = juce::jmax (0.0f, total - fixed);
        float pos = origin;
        for (auto& s : slots)
        {
            s.start = pos;
            s.size = s.fixed > 0 ? (float) s.fixed : (weights > 0.0f ? flexible * s.weight / weights : 0.0f);
            pos += s.size;
        }
    };

    // Adds a splitter for each pair of neighbouring flexible slots.
    auto addSplitters = [&out] (const std::vector<Slot>& slots, int level, int row, int column,
                                bool vertical, juce::Rectangle<int> span)
    {
        int previous = -1;
        for (int k = 0; k < (int) slots.size(); ++k)
        {
            if (slots[(size_t) k].fixed > 0)
                continue;

            if (previous >= 0)
            {
                const auto& a = slots[(size_t) previous];
                const auto& b = slots[(size_t) k];
                Splitter s;
                s.level = level; s.row = row; s.column = column;
                s.a = a.index; s.b = b.index;
                s.sizeA = a.size; s.sizeB = b.size;

                // With a fixed slot in between there are two edges; both drive the same pair.
                for (float edge : { a.start + a.size, b.start })
                {
                    const int e = juce::roundToInt (edge);
                    s.hit = vertical ? juce::Rectangle<int> (span.getX(), e - grab, span.getWidth(), grab * 2)
                                     : juce::Rectangle<int> (e - grab, span.getY(), grab * 2, span.getHeight());
                    out.splitters.push_back (s);
                    if (k == previous + 1)
                        break;
                }
            }
            previous = k;
        }
    };

    auto columnVisible = [&visible] (const PanelLayout::Column& c)
    {
        for (const auto& i : c.items)
            if (visible[(size_t) i.panel])
                return true;
        return false;
    };

    auto onlyMeters = [&visible] (const PanelLayout::Column& c)
    {
        for (const auto& i : c.items)
            if (visible[(size_t) i.panel] && i.panel != pLevels)
                return false;
        return true;
    };

    std::vector<Slot> rowSlots;
    for (int r = 0; r < (int) layout.rows.size(); ++r)
        for (const auto& c : layout.rows[(size_t) r].columns)
            if (columnVisible (c))
            {
                rowSlots.push_back ({ r, layout.rows[(size_t) r].weight, 0 });
                break;
            }

    share (rowSlots, (float) area.getY(), (float) area.getHeight());
    addSplitters (rowSlots, 0, 0, 0, true, area);

    for (const auto& rs : rowSlots)
    {
        const auto& row = layout.rows[(size_t) rs.index];
        const int top = juce::roundToInt (rs.start), bottom = juce::roundToInt (rs.start + rs.size);

        std::vector<Slot> columnSlots;
        int flexible = 0;
        for (int c = 0; c < (int) row.columns.size(); ++c)
            if (columnVisible (row.columns[(size_t) c]) && ! onlyMeters (row.columns[(size_t) c]))
                ++flexible;

        for (int c = 0; c < (int) row.columns.size(); ++c)
            if (columnVisible (row.columns[(size_t) c]))
                columnSlots.push_back ({ c, row.columns[(size_t) c].weight,
                                         flexible > 0 && onlyMeters (row.columns[(size_t) c]) ? meterWidth : 0 });

        share (columnSlots, (float) area.getX(), (float) area.getWidth());
        addSplitters (columnSlots, 1, rs.index, 0, false, { area.getX(), top, area.getWidth(), bottom - top });

        for (const auto& cs : columnSlots)
        {
            const auto& column = row.columns[(size_t) cs.index];
            const int left = juce::roundToInt (cs.start), right = juce::roundToInt (cs.start + cs.size);

            std::vector<Slot> itemSlots;
            for (int i = 0; i < (int) column.items.size(); ++i)
                if (visible[(size_t) column.items[(size_t) i].panel])
                    itemSlots.push_back ({ i, column.items[(size_t) i].weight, 0 });

            share (itemSlots, (float) top, (float) (bottom - top));
            addSplitters (itemSlots, 2, rs.index, cs.index, true, { left, top, right - left, bottom - top });

            for (const auto& is : itemSlots)
            {
                const int y0 = juce::roundToInt (is.start), y1 = juce::roundToInt (is.start + is.size);
                out.bounds[(size_t) column.items[(size_t) is.index].panel] = { left, y0, right - left, y1 - y0 };
            }
        }
    }

    return out;
}

} // namespace af
