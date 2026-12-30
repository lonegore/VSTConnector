#pragma once

#include "app/AppController.h"
#include "ui/Widgets.h"

#include <set>

/** The installed plugins, grouped by vendor and searchable. */
class CatalogPanel final : public GroupPanel, private juce::ListBoxModel
{
public:
    explicit CatalogPanel (AppController& controller);
    ~CatalogPanel() override;

    std::function<void()> onFolders;
    std::function<void (const juce::PluginDescription&)> onAdd;

    void refresh();
    void resized() override;

    /** Opens a vendor group; an empty text searches nothing. */
    void setExpanded (const juce::String& vendor, bool expanded);
    void focusSearch() { searchBox.grabKeyboardFocus(); }

    static constexpr int rowHeight = 35;

private:
    struct Row
    {
        juce::String vendor; // shown name of the group
        int count = 0;       // group rows only
        std::optional<juce::PluginDescription> plugin;
        bool isExpanded = false;
    };

    class SearchBox final : public juce::TextEditor
    {
        void paint (juce::Graphics& g) override;
    };

    int getNumRows() override { return static_cast<int> (rows.size()); }
    juce::Component* refreshComponentForRow (int row, bool, juce::Component* existing) override;
    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent& event) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent& event) override;
    void returnKeyPressed (int row) override;
    void selectedRowsChanged (int) override { list.repaint(); } // the row above changes too
    void focusOfChildComponentChanged (FocusChangeType) override { list.repaint(); }
    bool isHighlighted (int row) const { return list.isRowSelected (row) && list.hasKeyboardFocus (true); }
    juce::var getDragSourceDescription (const juce::SparseSet<int>& selected) override;
    juce::String getTooltipForRow (int row) override;
    juce::String getNameForRow (int row) override;

    void rebuildRows();
    void add (int row);
    void toggle (int row);

    AppController& controller;
    SearchBox searchBox;
    juce::ListBox list { {}, this };
    WheelScroll scroll { *list.getViewport() };
    TextLabel emptyLabel { theme::secondaryText, juce::Justification::centred };
    TextLabel progressLabel { theme::secondaryText };
    PushButton foldersButton { theme::Icon::folder };
    PushButton scanButton { theme::Icon::refresh };

    GroupAnimation unrolling { theme::panel };
    std::vector<Row> rows;
    bool showBuiltins = true;
    std::set<juce::String> expandedVendors; // lower case
};
