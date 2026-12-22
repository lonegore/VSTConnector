#include "ui/FoldersSheet.h"

#include "app/Strings.h"

#include <algorithm>

namespace
{

constexpr int listRowHeight = 28;

juce::String describe (ScanOutcome outcome)
{
    switch (outcome)
    {
        case ScanOutcome::crashed:           return tr (Text::scanCrashed);
        case ScanOutcome::timedOut:          return tr (Text::scanTimedOut);
        case ScanOutcome::invalidAnswer:     return tr (Text::scanInvalid);
        case ScanOutcome::wrongArchitecture: return tr (Text::scanWrongCpu);
        case ScanOutcome::notAPlugin:        return tr (Text::scanNotPlugin);
        case ScanOutcome::ok:                break;
    }

    return {};
}

} // namespace

FoldersSheet::FoldersSheet (AppController& appController) : Sheet (660, 520), controller (appController)
{
    for (auto* child : std::initializer_list<juce::Component*> { &warningLabel, &folderList, &addButton, &removeButton, &restoreButton, &reportHeading,
                                                                 &reportList, &emptyLabel, &retryButton, &fullScanButton, &closeButton })
        addAndMakeVisible (child);

    for (auto* list : { &folderList, &reportList })
    {
        list->setRowHeight (listRowHeight);
        list->setColour (juce::ListBox::backgroundColourId, theme::workArea);
        list->setColour (juce::ListBox::outlineColourId, theme::border);
        list->setOutlineThickness (1);
    }

    reportHeading.setFont (theme::font (14.0f, true));
    addButton.onClick = [this] { addFolder(); };
    removeButton.onClick = [this] { removeSelected(); };
    restoreButton.onClick = [this]
    {
        auto next = folders();

        for (const auto& standard : Settings::standardFolders())
            if (std::none_of (next.begin(), next.end(), [&standard] (const PluginFolder& folder) { return folder.path.equalsIgnoreCase (standard.path); }))
                next.push_back (standard);

        controller.setFolders (std::move (next));
    };
    retryButton.onClick = [this]
    {
        if (const auto row = reportList.getSelectedRow(); juce::isPositiveAndBelow (row, problems.size()))
            controller.rescanFile (PluginCandidate (problems[static_cast<size_t> (row)].file));
    };
    fullScanButton.onClick = [this]
    {
        if (controller.isScanning())
            controller.cancelScan();
        else
            controller.scan (PluginScanner::Mode::everything);
    };
    closeButton.onClick = [this] { close(); };
    refresh();
}

void FoldersSheet::refresh()
{
    problems = controller.catalog().problems();
    setHeading (tr (Text::foldersTitle));
    warningLabel.setText (tr (Text::foldersWarning), juce::dontSendNotification);
    addButton.setButtonText (tr (Text::addFolder));
    removeButton.setButtonText (tr (Text::removeFolder));
    restoreButton.setButtonText (tr (Text::restoreFolders));
    reportHeading.setText (tr (Text::scanReport), juce::dontSendNotification);
    emptyLabel.setText (tr (Text::reportEmpty), juce::dontSendNotification);
    emptyLabel.setVisible (problems.empty());
    retryButton.setButtonText (tr (Text::retryFile));
    fullScanButton.setButtonText (tr (controller.isScanning() ? Text::cancel : Text::fullScan));
    closeButton.setButtonText (tr (Text::close));
    folderList.setTitle (tr (Text::foldersTitle));
    reportList.setTitle (tr (Text::scanReport));
    folderList.updateContent();
    folderList.repaint();
    reportList.updateContent();
    reportList.repaint();
    updateButtons();
}

void FoldersSheet::updateButtons()
{
    removeButton.setEnabled (juce::isPositiveAndBelow (folderList.getSelectedRow(), folders().size()));
    retryButton.setEnabled (juce::isPositiveAndBelow (reportList.getSelectedRow(), problems.size()) && ! controller.isScanning());
}

void FoldersSheet::toggle (int row)
{
    if (! juce::isPositiveAndBelow (row, folders().size()))
        return;

    auto next = folders();
    auto& folder = next[static_cast<size_t> (row)];
    folder.enabled = ! folder.enabled;
    controller.setFolders (std::move (next));
}

void FoldersSheet::removeSelected()
{
    if (const auto row = folderList.getSelectedRow(); juce::isPositiveAndBelow (row, folders().size()))
    {
        auto next = folders();
        next.erase (next.begin() + row);
        folderList.deselectAllRows();
        controller.setFolders (std::move (next));
    }
}

void FoldersSheet::addFolder()
{
    chooser = std::make_unique<juce::FileChooser> (tr (Text::chooseFolder), juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory));
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [self = juce::Component::SafePointer<FoldersSheet> (this)] (const juce::FileChooser& result)
    {
        const auto folder = result.getResult();

        if (self == nullptr || folder == juce::File())
            return;

        auto next = self->folders();
        const auto path = folder.getFullPathName();

        if (isWholeDrive (folder))
        {
            self->controller.report (tr (Text::folderIsDrive));
            self->warningLabel.setText (tr (Text::folderIsDrive), juce::dontSendNotification);
        }
        else if (std::none_of (next.begin(), next.end(), [&path] (const PluginFolder& known) { return known.path.equalsIgnoreCase (path); }))
        {
            next.push_back ({ path, true });
            self->controller.setFolders (std::move (next));
        }
    });
}

void FoldersSheet::listBoxItemClicked (int row, const juce::MouseEvent& event)
{
    if (event.x < 28)
        toggle (row);
}

juce::String FoldersSheet::getTooltipForRow (int row)
{
    return juce::isPositiveAndBelow (row, folders().size()) ? folders()[static_cast<size_t> (row)].path : juce::String();
}

void FoldersSheet::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected)
{
    if (! juce::isPositiveAndBelow (row, folders().size()))
        return;

    const auto& folder = folders()[static_cast<size_t> (row)];
    auto area = juce::Rectangle<int> (width, height);

    if (isSelected)
        g.fillAll (theme::selectedRow);

    theme::drawSquare (g, area.removeFromLeft (28).toFloat().withSizeKeepingCentre (10.0f, 10.0f), folder.enabled);
    g.setFont (theme::font (13.0f));
    g.setColour (folder.enabled ? theme::text : theme::disabledText);
    g.drawText (theme::shortenedInMiddle (folder.path, theme::font (13.0f), area.getWidth() - 8), area, juce::Justification::centredLeft, false);
}

juce::String FoldersSheet::ReportModel::getTooltipForRow (int row)
{
    if (! juce::isPositiveAndBelow (row, sheet.problems.size()))
        return {};

    const auto& module = sheet.problems[static_cast<size_t> (row)];
    return module.file.path + "\n" + describe (module.outcome);
}

void FoldersSheet::ReportModel::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected)
{
    if (! juce::isPositiveAndBelow (row, sheet.problems.size()))
        return;

    const auto& module = sheet.problems[static_cast<size_t> (row)];
    auto area = juce::Rectangle<int> (width, height).reduced (10, 0);

    if (isSelected)
        g.fillAll (theme::selectedRow);

    g.setFont (theme::font (13.0f));
    g.setColour (theme::warning);
    const auto reason = area.removeFromRight (280);
    g.drawText (describe (module.outcome), reason, juce::Justification::centredRight, true);
    g.setColour (theme::text);
    g.drawText (theme::shortenedInMiddle (juce::File (module.file.path).getFileName(), theme::font (13.0f), area.getWidth() - 8), area,
                juce::Justification::centredLeft, false);
}

void FoldersSheet::resized()
{
    auto area = contentArea();
    auto footer = area.removeFromBottom (theme::controlHeight + 1);
    closeButton.setBounds (footer.removeFromRight (104));
    fullScanButton.setBounds (footer.removeFromLeft (170));
    footer.removeFromLeft (10);
    retryButton.setBounds (footer.removeFromLeft (150));
    area.removeFromBottom (12);

    warningLabel.setBounds (area.removeFromTop (38));
    folderList.setBounds (area.removeFromTop (juce::jmax (90, (area.getHeight() - 90) / 2)));
    area.removeFromTop (8);
    auto buttons = area.removeFromTop (theme::controlHeight);
    addButton.setBounds (buttons.removeFromLeft (110));
    buttons.removeFromLeft (10);
    removeButton.setBounds (buttons.removeFromLeft (150));
    buttons.removeFromLeft (10);
    restoreButton.setBounds (buttons.removeFromLeft (190));
    area.removeFromTop (10);
    reportHeading.setBounds (area.removeFromTop (26));
    reportList.setBounds (area);
    emptyLabel.setBounds (area.reduced (12, 0).removeFromTop (36));
}
