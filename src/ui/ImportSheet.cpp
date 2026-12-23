#include "ui/ImportSheet.h"

#include "app/Strings.h"
#include "ui/DropDown.h"

namespace
{

enum Column
{
    effectColumn = 1,
    formatColumn,
    bypassColumn,
    stateColumn,
    matchColumn
};

juce::String candidateText (const juce::PluginDescription& plugin)
{
    return plugin.name + " " + plugin.version + "  (" + plugin.fileOrIdentifier + ")";
}

} // namespace

ImportSheet::ImportSheet (AppController& appController, AppController::ProfileUse destination)
    : Sheet (820, 540), controller (appController), use (destination)
{
    for (auto* child : std::initializer_list<juce::Component*> { &introLabel, &statusLabel, &fileButton, &table, &nameLabel, &nameEditor, &createButton,
                                                                 &cancelButton })
        addAndMakeVisible (child);

    auto& header = table.getHeader();
    constexpr auto columnFlags = juce::TableHeaderComponent::visible | juce::TableHeaderComponent::resizable;
    header.addColumn ({}, effectColumn, 210, 80, -1, columnFlags);
    header.addColumn ({}, formatColumn, 70, 50, -1, columnFlags);
    header.addColumn ({}, bypassColumn, 70, 50, -1, columnFlags);
    header.addColumn ({}, stateColumn, 170, 80, -1, columnFlags);
    header.addColumn ({}, matchColumn, 250, 120, -1, columnFlags);
    header.setStretchToFitActive (true);
    header.setColour (juce::TableHeaderComponent::backgroundColourId, theme::fieldTop);
    header.setColour (juce::TableHeaderComponent::textColourId, theme::secondaryText);
    header.setColour (juce::TableHeaderComponent::outlineColourId, theme::border);
    table.setHeaderHeight (28);
    table.setRowHeight (32);
    table.setColour (juce::ListBox::backgroundColourId, theme::workArea);
    table.setColour (juce::ListBox::outlineColourId, theme::border);
    table.setOutlineThickness (1);

    nameEditor.setFont (theme::font());
    nameEditor.setIndents (10, 0);
    nameEditor.setJustification (juce::Justification::centredLeft);
    nameEditor.setText (controller.uniqueProfileName (tr (Text::importProfileName)), false);
    fileButton.onClick = [this] { chooseFile(); };
    createButton.onClick = [this] { createProfile(); };
    cancelButton.onClick = [this] { close(); };
    refresh();
}

void ImportSheet::refresh()
{
    setHeading (tr (Text::importTitle));
    introLabel.setText (tr (use != AppController::ProfileUse::cable ? Text::importLibraryIntro : Text::importIntro), juce::dontSendNotification);
    fileButton.setButtonText (tr (Text::importChooseFile));
    nameLabel.setText (tr (Text::profileName), juce::dontSendNotification);
    nameEditor.setTitle (tr (Text::profileName));
    createButton.setButtonText (tr (Text::importCreate));
    createButton.setEnabled (! items.empty() && ! controller.isScanning());
    cancelButton.setButtonText (tr (Text::cancel));
    table.setTitle (tr (Text::importPreview));

    auto& header = table.getHeader();
    header.setColumnName (effectColumn, tr (Text::columnEffect));
    header.setColumnName (formatColumn, tr (Text::columnFormat));
    header.setColumnName (bypassColumn, tr (Text::columnBypass));
    header.setColumnName (stateColumn, tr (Text::columnState));
    header.setColumnName (matchColumn, tr (Text::columnVersion));

    if (controller.catalog().modules().size() != matchedCatalogSize)
        rematch();

    juce::StringArray remarks;

    if (error.isNotEmpty())
        remarks.add (error);

    if (! items.empty() && controller.catalog().isEmpty())
        remarks.add (tr (Text::importNeedsCatalog));

    if (std::any_of (items.begin(), items.end(), [] (const Item& item) { return ! item.effect.hasOrder; }))
        remarks.add (tr (Text::importOrderMissing));

    if (std::any_of (items.begin(), items.end(), [] (const Item& item) { return item.effect.keyConflict; }))
        remarks.add (tr (Text::importKeyConflict));

    statusLabel.setText (remarks.joinIntoString (" "), juce::dontSendNotification);
}

void ImportSheet::chooseFile()
{
    const auto suggested = lighthost::defaultSettingsFile();
    chooser = std::make_unique<juce::FileChooser> (tr (Text::importChooseFile),
                                                   suggested.existsAsFile() ? suggested : juce::File(), "*.settings;*.xml");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [self = juce::Component::SafePointer<ImportSheet> (this)] (const juce::FileChooser& result)
    {
        if (self != nullptr && result.getResult() != juce::File())
            self->open (result.getResult());
    });
}

void ImportSheet::open (const juce::File& file)
{
    lighthost::Chain chain;
    juce::String text;
    auto result = lighthost::readStableText (file, text);

    if (result.wasOk())
        result = lighthost::parse (text, chain);

    error = result.getErrorMessage();
    items.clear();

    if (result.wasOk())
        for (auto& effect : chain.effects)
            items.push_back ({ std::move (effect), {}, -1 });

    rematch();
    refresh();
}

void ImportSheet::rematch()
{
    matchedCatalogSize = controller.catalog().modules().size();

    for (auto& item : items)
    {
        item.match = lighthost::match (item.effect, controller.catalog());

        // Anything but an exact match waits for the user.
        item.chosen = item.match.status == lighthost::MatchStatus::found ? 0 : -1;
    }

    table.updateContent();
    table.repaint();
}

void ImportSheet::createProfile()
{
    std::vector<EffectRecord> effects;

    for (const auto& item : items)
    {
        auto record = lighthost::makeRecord (item.effect, item.chosen < 0 ? nullptr : &item.match.candidates[static_cast<size_t> (item.chosen)]);

        // Without a confirmed match the path from the file must not be loaded.
        record.suspended = item.chosen < 0;
        record.verifyState = true;
        effects.push_back (std::move (record));
    }

    const auto name = nameEditor.getText().trim();
    if (controller.createProfile (name.isEmpty() ? tr (Text::importProfileName) : name, std::move (effects), use).isNotEmpty())
        controller.report (use == AppController::ProfileUse::cable ? AppController::Page::cable
                           : use == AppController::ProfileUse::asio ? AppController::Page::asio : AppController::Page::direct,
                           tr (use != AppController::ProfileUse::cable ? Text::importLibraryDone : Text::importDone),
                           AppController::NoticeAction::none, false);
    close();
}

juce::String ImportSheet::matchText (const Item& item) const
{
    using Status = lighthost::MatchStatus;

    switch (item.match.status)
    {
        case Status::found:
            return tr (Text::matchFound, { item.match.candidates.front().version });
        case Status::otherVersion:
            return tr (Text::matchOtherVersion, { item.match.candidates.front().version, item.effect.original.version });
        case Status::ambiguous:
            return tr (Text::matchAmbiguous);
        case Status::missing:
            break;
    }

    return tr (Text::matchMissing);
}

void ImportSheet::paintRowBackground (juce::Graphics& g, int, int width, int height, bool)
{
    g.setColour (theme::separator);
    g.fillRect (0, height - 1, width, 1);
}

void ImportSheet::paintCell (juce::Graphics& g, int row, int column, int width, int height, bool)
{
    if (! juce::isPositiveAndBelow (row, items.size()))
        return;

    const auto& item = items[static_cast<size_t> (row)];
    auto colour = theme::text;
    juce::String cellText;

    switch (column)
    {
        case effectColumn:
            cellText = juce::String (row + 1) + ".  " + item.effect.original.name + (item.effect.keyConflict || ! item.effect.hasOrder ? "  !" : "");
            break;

        case formatColumn:
            drawFormatBadge (g, juce::Rectangle<int> (width, height).withSizeKeepingCentre (35, 19).withX (6),
                             PluginHost::displayFormat (item.effect.original));
            return;

        case bypassColumn:
            cellText = tr (item.effect.bypassed ? Text::yes : Text::no);
            colour = theme::secondaryText;
            break;

        case stateColumn:
            cellText = tr (item.effect.stateStatus == lighthost::StateStatus::present  ? Text::statePresent
                           : item.effect.stateStatus == lighthost::StateStatus::absent ? Text::stateAbsent
                                                                                       : Text::stateDamaged);
            colour = item.effect.stateStatus == lighthost::StateStatus::present ? theme::text : theme::warning;
            break;

        case matchColumn:
            cellText = matchText (item);
            colour = item.match.status == lighthost::MatchStatus::found ? theme::accent : theme::warning;
            break;

        default:
            break;
    }

    g.setFont (theme::font (13.0f));
    g.setColour (colour);
    g.drawText (cellText, 6, 0, width - 10, height, juce::Justification::centredLeft, true);
}

juce::Component* ImportSheet::refreshComponentForCell (int row, int column, bool, juce::Component* existing)
{
    const auto needsChoice = column == matchColumn && juce::isPositiveAndBelow (row, items.size())
                          && ! items[static_cast<size_t> (row)].match.candidates.empty()
                          && items[static_cast<size_t> (row)].match.status != lighthost::MatchStatus::found;
    std::unique_ptr<juce::Component> owner (existing);

    if (! needsChoice)
        return nullptr;

    if (owner == nullptr)
        owner = std::make_unique<DropDown>();

    // The user picks the installed plugin, because the file alone does not decide it.
    auto& box = static_cast<DropDown&> (*owner);
    const auto& item = items[static_cast<size_t> (row)];
    box.clear (juce::dontSendNotification);
    box.setTextWhenNothingSelected (tr (Text::importChoose) + "  " + matchText (item));
    box.setTooltip (matchText (item));
    box.addItem (tr (Text::importKeepMissing), 1);

    for (size_t index = 0; index < item.match.candidates.size(); ++index)
        box.addItem (candidateText (item.match.candidates[index]), static_cast<int> (index) + 2);

    if (item.chosen >= 0)
        box.setSelectedId (item.chosen + 2, juce::dontSendNotification);

    box.onChange = [this, row, &box] { items[static_cast<size_t> (row)].chosen = box.getSelectedId() - 2; };
    return owner.release();
}

juce::String ImportSheet::getCellTooltip (int row, int column)
{
    if (! juce::isPositiveAndBelow (row, items.size()))
        return {};

    const auto& item = items[static_cast<size_t> (row)];

    if (column == effectColumn)
        return item.effect.original.name + " " + item.effect.original.version + "\n" + item.effect.original.manufacturerName
             + (item.effect.hasOrder ? juce::String() : "\n" + tr (Text::importOrderMissing))
             + (item.effect.keyConflict ? "\n" + tr (Text::importKeyConflict) : juce::String());

    return column == matchColumn && item.chosen >= 0 ? candidateText (item.match.candidates[static_cast<size_t> (item.chosen)]) : matchText (item);
}

void ImportSheet::resized()
{
    auto area = contentArea();
    auto footer = area.removeFromBottom (theme::controlHeight + 1);
    cancelButton.setBounds (footer.removeFromRight (104));
    footer.removeFromRight (10);
    createButton.setBounds (footer.removeFromRight (200));
    footer.removeFromRight (16);
    nameLabel.setBounds (footer.removeFromLeft (130));
    nameEditor.setBounds (footer);
    area.removeFromBottom (12);

    auto top = area.removeFromTop (38);
    fileButton.setBounds (top.removeFromRight (170).withHeight (theme::controlHeight));
    top.removeFromRight (12);
    introLabel.setBounds (top);
    statusLabel.setBounds (area.removeFromBottom (36));
    area.removeFromBottom (4);
    table.setBounds (area);
}
