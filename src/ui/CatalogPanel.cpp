#include "ui/CatalogPanel.h"

#include "app/Strings.h"
#include "ui/ChainPanel.h"

namespace
{

constexpr int addButtonWidth = 34;
constexpr int rowPadding = 8; // between the edge of the highlight and the texts

} // namespace

void CatalogPanel::SearchBox::paint (juce::Graphics& g)
{
    TextEditor::paint (g);
    theme::drawIcon (g, theme::Icon::search, { 11.0f, static_cast<float> (getHeight()) * 0.5f - 8.0f, 16.0f, 16.0f }, theme::secondaryText);
}

CatalogPanel::~CatalogPanel() = default;

CatalogPanel::CatalogPanel (AppController& appController) : controller (appController)
{
    for (auto* child : std::initializer_list<juce::Component*> { &searchBox, &list, &emptyLabel, &progressLabel, &foldersButton, &scanButton })
        addAndMakeVisible (child);

    addChildComponent (unrolling);
    searchBox.setFont (theme::font());
    searchBox.setIndents (36, 0);
    searchBox.setJustification (juce::Justification::centredLeft);
    searchBox.setEscapeAndReturnKeysConsumed (false);
    searchBox.onTextChange = [this] { rebuildRows(); };
    list.setRowHeight (rowHeight);
    foldersButton.onClick = [this] { onFolders(); };
    scanButton.onClick = [this]
    {
        if (controller.isScanning())
            controller.cancelScan();
        else
            controller.scan (PluginScanner::Mode::changedFiles);
    };
}

void CatalogPanel::refresh()
{
    setTitle (tr (Text::plugins));
    searchBox.setTitle (tr (Text::searchHint));
    searchBox.setTextToShowWhenEmpty (tr (Text::searchHint), theme::secondaryText);
    list.setTitle (tr (Text::plugins));

    const auto& folders = controller.appSettings().folders;
    const auto enabled = std::count_if (folders.begin(), folders.end(), [] (const PluginFolder& folder) { return folder.enabled; });
    foldersButton.setButtonText (tr (Text::folders, { juce::String (static_cast<int> (enabled)) }));

    const auto isScanning = controller.isScanning();
    scanButton.setButtonText (tr (isScanning ? Text::cancel : Text::scan));

    if (isScanning != progressLabel.isVisible())
    {
        progressLabel.setVisible (isScanning);
        resized();
    }

    if (isScanning)
    {
        const auto progress = controller.scanProgress();
        progressLabel.setText (tr (Text::scanProgress, { juce::String (progress.done), juce::String (progress.total), progress.current }),
                               juce::dontSendNotification);
    }

    rebuildRows();
}

void CatalogPanel::rebuildRows()
{
    const auto isSearching = searchBox.getText().trim().isNotEmpty();
    rows.clear();

    for (auto& vendor : controller.catalog().vendors (searchBox.getText()))
    {
        const auto isExpanded = isSearching || expandedVendors.contains (vendor.name.toLowerCase());
        rows.push_back ({ vendor.name.isEmpty() ? tr (Text::unknownVendor) : vendor.name, static_cast<int> (vendor.plugins.size()), {}, isExpanded });

        if (isExpanded)
            for (auto& plugin : vendor.plugins)
                rows.push_back ({ vendor.name, 0, std::move (plugin), false });
    }

    emptyLabel.setText (tr (isSearching ? Text::nothingFound : Text::emptyCatalog), juce::dontSendNotification);
    emptyLabel.setVisible (rows.empty() && ! controller.isScanning());
    list.updateContent();
    list.repaint();
}

void CatalogPanel::resized()
{
    unrolling.finish();
    auto area = contentArea().withTrimmedTop (21);
    searchBox.setBounds (area.removeFromTop (32));
    area.removeFromTop (13);

    auto buttons = area.removeFromBottom (47).removeFromTop (theme::controlHeight + 1);
    foldersButton.setBounds (buttons.removeFromLeft ((buttons.getWidth() - 10) / 2));
    scanButton.setBounds (buttons.withTrimmedLeft (10));

    if (progressLabel.isVisible())
        progressLabel.setBounds (area.removeFromBottom (26));

    area.removeFromBottom (8);
    list.setBounds (area.expanded (rowPadding, 0)); // the texts stay in line with the search box
    emptyLabel.setBounds (area.withHeight (juce::jmin (area.getHeight(), 120)).reduced (20, 0));
}

void CatalogPanel::setExpanded (const juce::String& vendor, bool expanded)
{
    if (expanded)
        expandedVendors.insert (vendor.toLowerCase());
    else
        expandedVendors.erase (vendor.toLowerCase());

    rebuildRows();
}

juce::Component* CatalogPanel::refreshComponentForRow (int index, bool, juce::Component* existing)
{
    // ListBox handles the wheel in its private viewport before it reaches the list.
    // Keep selection, clicks and drag-and-drop on JUCE's own row.
    struct WheelRow final : juce::Component, juce::TooltipClient
    {
        explicit WheelRow (CatalogPanel& panel) : catalog (panel) {}
        void mouseDown (const juce::MouseEvent& e) override { getParentComponent()->mouseDown (e); }
        void mouseUp (const juce::MouseEvent& e) override { getParentComponent()->mouseUp (e); }
        void mouseDrag (const juce::MouseEvent& e) override { getParentComponent()->mouseDrag (e); }
        void mouseDoubleClick (const juce::MouseEvent& e) override { getParentComponent()->mouseDoubleClick (e); }
        juce::String getTooltip() override { return catalog.getTooltipForRow (row); }
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (! catalog.scroll.move (e, wheel))
                juce::Component::mouseWheelMove (e, wheel);
        }
        CatalogPanel& catalog;
        int row = 0;
    };

    auto* component = existing ? static_cast<WheelRow*> (existing) : new WheelRow (*this);
    component->row = index;
    return component;
}

void CatalogPanel::paintListBoxItem (int index, juce::Graphics& g, int width, int height, bool)
{
    if (! juce::isPositiveAndBelow (index, rows.size()))
        return;

    const auto& row = rows[static_cast<size_t> (index)];
    auto area = juce::Rectangle<int> (width, height);

    if (isHighlighted (index))
        g.fillAll (theme::selectedRow);

    area.reduce (rowPadding, 0);
    const auto separator = area.removeFromBottom (1);

    // A line along the edge of the highlight would look like a flaw.
    if (! isHighlighted (index) && ! isHighlighted (index + 1))
    {
        g.setColour (theme::separator);
        g.fillRect (separator);
    }

    g.setFont (theme::font());

    if (! row.plugin.has_value())
    {
        const auto chevron = area.removeFromLeft (20).toFloat().withSizeKeepingCentre (13.0f, 13.0f).translated (-5.0f, 0.0f);
        theme::drawIcon (g, row.isExpanded ? theme::Icon::chevronDown : theme::Icon::chevronRight, chevron,
                         row.isExpanded ? theme::accent : theme::secondaryText);
        g.setColour (theme::secondaryText);
        g.drawText (juce::String (row.count), area.removeFromRight (30), juce::Justification::centredRight, false);
        g.setColour (theme::text);
        g.drawText (row.vendor, area, juce::Justification::centredLeft, true);
        return;
    }

    theme::drawIcon (g, theme::Icon::plus, area.removeFromRight (addButtonWidth).toFloat().withSizeKeepingCentre (15.0f, 15.0f).translated (7.0f, 0.0f),
                     theme::accent);
    drawFormatBadge (g, area.removeFromRight (35).withSizeKeepingCentre (35, 19).translated (4, 0), PluginHost::displayFormat (*row.plugin));
    area.removeFromLeft (20);
    area.removeFromRight (4);
    g.setFont (theme::font());
    g.setColour (theme::text);
    g.drawText (theme::shortenedInMiddle (shortName (*row.plugin), theme::font(), area.getWidth()), area, juce::Justification::centredLeft, false);
}

void CatalogPanel::add (int row)
{
    if (juce::isPositiveAndBelow (row, rows.size()) && rows[static_cast<size_t> (row)].plugin.has_value())
        onAdd (juce::PluginDescription (*rows[static_cast<size_t> (row)].plugin));
}

void CatalogPanel::toggle (int index)
{
    if (searchBox.getText().trim().isNotEmpty())
        return; // a search shows all groups open

    const auto& row = rows[static_cast<size_t> (index)];
    const auto vendor = row.vendor == tr (Text::unknownVendor) ? juce::String() : row.vendor;
    const auto opens = ! row.isExpanded;
    const auto pluginsHeight = row.count * rowHeight;
    unrolling.toggle (*list.getViewport(), index * rowHeight, rowHeight, pluginsHeight, opens,
                      [this, vendor, opens] { setExpanded (vendor, opens); });
}

void CatalogPanel::listBoxItemClicked (int row, const juce::MouseEvent& event)
{
    if (! juce::isPositiveAndBelow (row, rows.size()) || event.getNumberOfClicks() > 1)
        return;

    if (! rows[static_cast<size_t> (row)].plugin.has_value())
        toggle (row);
    else if (event.eventComponent->getWidth() - event.x <= addButtonWidth + rowPadding && ! event.mouseWasDraggedSinceMouseDown())
        add (row);
}

void CatalogPanel::listBoxItemDoubleClicked (int row, const juce::MouseEvent& event)
{
    if (! juce::isPositiveAndBelow (row, rows.size()))
        return;

    // Two quick clicks on "+" mean two effects; the first click has already added one.
    if (rows[static_cast<size_t> (row)].plugin.has_value())
        add (row);
    else if (event.eventComponent != nullptr)
        toggle (row);
}

void CatalogPanel::returnKeyPressed (int row)
{
    if (! juce::isPositiveAndBelow (row, rows.size()))
        return;

    if (rows[static_cast<size_t> (row)].plugin.has_value())
        add (row);
    else
        toggle (row);
}

juce::var CatalogPanel::getDragSourceDescription (const juce::SparseSet<int>& selected)
{
    const auto row = selected.isEmpty() ? -1 : selected[0];

    if (! juce::isPositiveAndBelow (row, rows.size()) || ! rows[static_cast<size_t> (row)].plugin.has_value())
        return {};

    return ChainPanel::describePlugin (*rows[static_cast<size_t> (row)].plugin);
}

juce::String CatalogPanel::getTooltipForRow (int row)
{
    if (! juce::isPositiveAndBelow (row, rows.size()) || ! rows[static_cast<size_t> (row)].plugin.has_value())
        return {};

    const auto& plugin = *rows[static_cast<size_t> (row)].plugin;
    return displayName (plugin) + " " + plugin.version + "\n" + plugin.fileOrIdentifier;
}

juce::String CatalogPanel::getNameForRow (int row)
{
    if (! juce::isPositiveAndBelow (row, rows.size()))
        return {};

    const auto& item = rows[static_cast<size_t> (row)];
    return item.plugin.has_value() ? displayName (*item.plugin) + " " + PluginHost::displayFormat (*item.plugin) : item.vendor;
}
