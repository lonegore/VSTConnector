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

/** Shows a group opening or closing. The list itself already has its new rows; this covers it with
    two pictures, one with the group open and one with it closed, and moves their parts. */
class CatalogPanel::Unrolling final : public juce::Component
{
public:
    struct View
    {
        explicit View (juce::ListBox& list)
            : area (list.getVisibleRowWidth(), list.getHeight()), top (list.getViewport()->getViewPositionY())
        {
            const auto scale = juce::Component::getApproximateScaleFactorForComponent (&list)
                             * static_cast<float> (list.getPeer() != nullptr ? list.getPeer()->getPlatformScaleFactor() : 1.0);
            picture = list.createComponentSnapshot (area, true, scale);
        }

        juce::Rectangle<int> area;
        int top; // the scroll position
        juce::Image picture;
    };

    /** The plugins stand below the position "split" of the content. */
    Unrolling (View before, View after, bool isOpening, int split, int pluginsHeight, std::function<void()> finished)
        : open (isOpening ? after : before), closed (isOpening ? before : after), opens (isOpening), splitAt (split),
          fullHeight (juce::jmin (pluginsHeight, juce::jmax (open.top + open.area.getHeight() - split, open.top - closed.top))),
          onFinished (std::move (finished))
    {
        setOpaque (true);
        setInterceptsMouseClicks (false, false);
        setSize (after.area.getWidth(), after.area.getHeight());
    }

    void start()
    {
        frames = juce::VBlankAttachment (this, [this] (double now)
        {
            if (firstFrame <= 0.0)
                firstFrame = now;

            if (progress >= 1.0)
                return;

            progress = juce::jmin (1.0, (now - firstFrame) / theme::unrollSeconds);
            repaint();

            if (progress >= 1.0)
                onFinished();
        });
    }

    void paint (juce::Graphics& g) override
    {
        const auto openShare = opens ? theme::easedOut (progress) : 1.0 - theme::easedOut (progress);
        const auto top = closed.top + juce::roundToInt ((open.top - closed.top) * openShare);
        const auto height = juce::roundToInt (fullHeight * openShare);
        const auto groupRow = splitAt - rowHeight;

        // From and to are positions in the content of the closed or open list.
        const auto draw = [this, &g, top] (const View& view, int from, int to, int movedBy)
        {
            const juce::Graphics::ScopedSaveState state (g);

            if (g.reduceClipRegion (0, from + movedBy - top, getWidth(), to - from))
                g.drawImage (view.picture, view.area.translated (0, view.top + movedBy - top).toFloat());
        };

        g.fillAll (theme::panel);
        draw (closed, 0, splitAt, 0);
        g.setOpacity (static_cast<float> (openShare));
        draw (open, groupRow, splitAt, 0); // the arrow changes softly
        g.setOpacity (1.0f);
        draw (open, splitAt, splitAt + height, 0);
        draw (closed, splitAt, splitAt + getHeight() + fullHeight, height);
    }

private:
    View open, closed;
    bool opens;
    int splitAt;
    int fullHeight; // only what can be seen, or a long group would be out of sight at once
    std::function<void()> onFinished;
    juce::VBlankAttachment frames;
    double firstFrame = 0.0, progress = 0.0;
};

CatalogPanel::~CatalogPanel() = default;

CatalogPanel::CatalogPanel (AppController& appController) : controller (appController)
{
    for (auto* child : std::initializer_list<juce::Component*> { &searchBox, &list, &emptyLabel, &progressLabel, &foldersButton, &scanButton })
        addAndMakeVisible (child);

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
    unrolling.reset();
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
        controller.addEffect (juce::PluginDescription (*rows[static_cast<size_t> (row)].plugin), controller.chain().size());
}

void CatalogPanel::toggle (int index)
{
    if (searchBox.getText().trim().isNotEmpty())
        return; // a search shows all groups open

    const auto& row = rows[static_cast<size_t> (index)];
    const auto vendor = row.vendor == tr (Text::unknownVendor) ? juce::String() : row.vendor;
    const auto opens = ! row.isExpanded;
    const auto pluginsHeight = row.count * rowHeight;
    unrolling.reset();

    if (! isShowing() || ! theme::animationsAreEnabled())
    {
        setExpanded (vendor, opens);
        return;
    }

    Unrolling::View before (list);
    setExpanded (vendor, opens);
    Unrolling::View after (list);
    unrolling = std::make_unique<Unrolling> (std::move (before), std::move (after), opens, (index + 1) * rowHeight, pluginsHeight,
                                             [self = juce::Component::SafePointer<CatalogPanel> (this)]
    {
        // Called by the component that is to be removed.
        juce::MessageManager::callAsync ([self, finished = self != nullptr ? self->unrolling.get() : nullptr]
        {
            if (self != nullptr && self->unrolling.get() == finished)
                self->unrolling.reset();
        });
    });
    unrolling->setTopLeftPosition (list.getPosition());
    addAndMakeVisible (*unrolling);
    unrolling->start();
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
