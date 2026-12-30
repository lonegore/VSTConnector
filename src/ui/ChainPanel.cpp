#include "ui/ChainPanel.h"

#include "app/Strings.h"

namespace
{

juce::String secondaryTextFor (const EffectInstance& effect, bool isLoading)
{
    if (! effect.isAvailable())
        return isLoading && effect.problem.isEmpty() && ! effect.record.suspended ? juce::String() : tr (Text::notLoaded);

    switch (effect.stateTransfer)
    {
        case EffectInstance::StateTransfer::confirmed:   return tr (Text::importConfirmed);
        case EffectInstance::StateTransfer::unconfirmed: return tr (Text::importTransferred);
        case EffectInstance::StateTransfer::rejected:    return tr (Text::stateDamaged);
        case EffectInstance::StateTransfer::unchecked:   break;
    }

    return {};
}

} // namespace

/** Adds the keys of an effect to the standard list keys. */
class ChainPanel::List final : public juce::ListBox
{
public:
    explicit List (ChainPanel& owner) : ListBox ({}, &owner), panel (owner) {}

    WheelScroll scroll { *getViewport() };

    bool keyPressed (const juce::KeyPress& key) override
    {
        const auto row = getSelectedRow();

        if (panel.drag.has_value())
        {
            if (key == juce::KeyPress::escapeKey)
                panel.endDrag (false);

            return true; // the order must not change under the pointer
        }

        if (row >= 0 && row < panel.getNumRows())
        {
            if (key == juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::altModifier, 0))
            {
                panel.moveSelected (-1);
                return true;
            }

            if (key == juce::KeyPress (juce::KeyPress::downKey, juce::ModifierKeys::altModifier, 0))
            {
                panel.moveSelected (1);
                return true;
            }

            if (key == juce::KeyPress::spaceKey)
            {
                const auto& record = panel.controller.chain()[row].record;
                panel.controller.setBypassed (record.id, ! record.bypassed);
                return true;
            }

            if (key == juce::KeyPress (juce::KeyPress::F10Key, juce::ModifierKeys::shiftModifier, 0))
            {
                panel.showMenu (row);
                return true;
            }
        }

        return ListBox::keyPressed (key);
    }

private:
    ChainPanel& panel;
};

/** One effect: handle, switch, name, format, editor and menu. */
class ChainPanel::Row final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit Row (ChainPanel& owner) : panel (owner)
    {
        addAndMakeVisible (enabledButton);
        addChildComponent (unloadLink);
        addAndMakeVisible (openButton);
        addAndMakeVisible (menuButton);
        enabledButton.setMouseClickGrabsKeyboardFocus (false);
        enabledButton.onClick = [this] { panel.controller.setBypassed (effectId, ! enabledButton.getToggleState()); };
        unloadLink.setMouseCursor (juce::MouseCursor::PointingHandCursor);
        unloadLink.setMouseClickGrabsKeyboardFocus (false);
        unloadLink.onClick = [this] { panel.controller.setUnloaded (effectId, true); };
        openButton.onClick = [this]
        {
            if (unloaded)
                panel.controller.setUnloaded (effectId, false);
            else
                panel.controller.openEditor (effectId);
        };
        menuButton.onClick = [this]
        {
            panel.list->selectRow (index);
            panel.showMenu (index);
        };
    }

    void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
    {
        if (! panel.list->scroll.move (event, wheel))
            juce::Component::mouseWheelMove (event, wheel);
    }

    void update (int newIndex, bool selected)
    {
        const auto& effect = panel.controller.chain()[newIndex];
        const auto& record = effect.record;
        index = newIndex;
        isSelected = selected;
        effectId = record.id;
        name = displayName (record.plugin);
        format = PluginHost::displayFormat (record.plugin);
        const auto available = panel.controller.canOpen (effect);
        isActive = available && ! record.bypassed;
        unloaded = record.unloaded;
        secondary = unloaded ? tr (Text::unloaded) : record.bypassed ? tr (Text::bypass)
                    : secondaryTextFor (effect, available || panel.controller.loadingEffect().isNotEmpty());
        isWarning = ! record.bypassed && (! available || effect.stateTransfer != EffectInstance::StateTransfer::unchecked)
                 && effect.stateTransfer != EffectInstance::StateTransfer::confirmed;

        enabledButton.setToggleState (! record.bypassed, juce::dontSendNotification);
        const auto hint = tr (unloaded ? Text::enableUnloadedHint : record.bypassed ? Text::enableEffect : Text::bypassHint, { name });
        enabledButton.setTitle (hint);
        enabledButton.setTooltip (hint);
        unloadLink.setVisible (record.bypassed && available && ! record.suspended
                               && (effect.isAvailable() || panel.controller.hasRemoteHost()));
        unloadLink.setButtonText (tr (Text::unloadEffect));
        unloadLink.setTitle (unloadLink.getButtonText() + " " + name);
        unloadLink.setTooltip (tr (Text::unloadHint, { name }));
        openButton.setButtonText (tr (unloaded ? Text::loadEffect : Text::open));
        openButton.setTitle (openButton.getButtonText() + " " + name);
        openButton.setTooltip (unloaded ? tr (Text::loadHint, { name }) : openButton.getTitle());
        openButton.setEnabled (available || unloaded);
        menuButton.setTitle (tr (Text::effectMenu, { name }));
        problem = effect.problem;
        resized();
        repaint();
    }

    const juce::String& id() const noexcept { return effectId; }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedRight (2);
        menuButton.setBounds (area.removeFromRight (28).withSizeKeepingCentre (28, 26));
        area.removeFromRight (5);
        const auto openWidth = currentLanguage() == Language::russian ? 84 : 65;
        const auto twoLines = unloadLink.isVisible() && getWidth() < narrowWidth + 20;
        auto editor = area.removeFromRight (openWidth);
        openButton.setBounds (twoLines ? editor.withHeight (22) : editor.withSizeKeepingCentre (openWidth, 26));
        badge = {};

        // In a narrow window the name is worth more than the format.
        if (getWidth() >= narrowWidth + (unloadLink.isVisible() ? 80 : 0))
        {
            area.removeFromRight (11);
            badge = area.removeFromRight (35).withSizeKeepingCentre (35, 19);
        }

        enabledButton.setBounds (24, 0, 20, getHeight() - 1);
        nameArea = area.withLeft (47).withTrimmedRight (8);
        layoutTexts (twoLines);
    }

    juce::MouseCursor getMouseCursor() override
    {
        return getMouseXYRelative().x < enabledButton.getX() ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor;
    }

    void paint (juce::Graphics& g) override
    {
        RowMotion::paint (g, getLocalBounds(), isSelected);
        g.setFont (theme::font());
        g.setColour (isActive ? theme::text : theme::disabledText.brighter (0.2f));
        g.drawText (shownName, nameArea, juce::Justification::centredLeft, false);
        g.setColour (isWarning ? theme::warning : theme::secondaryText);
        g.drawText (secondary, secondaryArea, juce::Justification::centredLeft, true);
        if (! badge.isEmpty())
            drawFormatBadge (g, badge, format);
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        panel.list->selectRow (index);
        panel.list->grabKeyboardFocus();

        if (event.mods.isPopupMenu())
            panel.showMenu (index);
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (! event.mods.isLeftButtonDown())
            return;

        if (! panel.drag.has_value() && ! wasDragged && event.getDistanceFromDragStart() > RowMotion::dragThreshold)
        {
            wasDragged = true;
            panel.beginDrag (*this, event.getMouseDownY());
        }

        if (panel.drag.has_value())
            panel.dragTo (event.getEventRelativeTo (panel.list.get()).y);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        wasDragged = false;

        if (panel.drag.has_value())
            panel.endDrag (true);
    }

    void mouseDoubleClick (const juce::MouseEvent&) override { panel.controller.openEditor (effectId); }

private:
    /** The name needs a tooltip only where it had to be shortened. */
    void layoutTexts (bool twoLines)
    {
        const auto font = theme::font();
        const auto width = [&font] (const juce::String& text) { return juce::GlyphArrangement::getStringWidthInt (font, text); };
        const auto linkWidth = unloadLink.isVisible() ? width (unloadLink.getButtonText()) + 18 : 0;
        const auto reserved = twoLines || secondary.isEmpty() ? 0 : width (secondary) + 12 + linkWidth;
        const auto minimum = unloadLink.isVisible() ? 0 : juce::jmin (60, nameArea.getWidth());
        shownName = theme::shortenedInMiddle (name, font, juce::jmax (minimum, nameArea.getWidth() - reserved));
        if (twoLines)
        {
            secondaryArea = nameArea.withRight (menuButton.getX()).withTop (22);
            nameArea.setHeight (22);
        }
        else
            secondaryArea = nameArea.withTrimmedLeft (width (shownName) + 11);
        if (unloadLink.isVisible())
            unloadLink.setBounds (secondaryArea.withX (secondaryArea.getX() + width (secondary) + 1).withWidth (linkWidth));
        juce::StringArray tip;

        if (shownName != name)
            tip.add (name);

        if (problem.isNotEmpty())
            tip.add (problem);

        setTooltip (tip.joinIntoString ("\n"));
    }

    static constexpr int narrowWidth = 320;

    ChainPanel& panel;
    int index = 0;
    bool isSelected = false, isActive = false, isWarning = false, unloaded = false;
    bool wasDragged = false; // stays set after a cancelled drag until the button is released
    juce::String effectId, name, shownName, secondary, problem, format;
    juce::Rectangle<int> nameArea, secondaryArea, badge;
    juce::ToggleButton enabledButton;
    struct UnloadLink final : juce::TextButton
    {
        void paintButton (juce::Graphics& g, bool isOver, bool isDown) override
        {
            auto font = theme::font();
            font.setUnderline (isOver || hasKeyboardFocus (false));
            g.setFont (font);
            g.setColour (isDown ? theme::accentDark : theme::accent);
            g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred, false);
        }
    } unloadLink;
    PushButton openButton;
    IconButton menuButton { theme::Icon::dots };
};

ChainPanel::ChainPanel (AppController& appController)
    : ChainPanel (appController, appController, AppController::Page::cable)
{}

ChainPanel::ChainPanel (AppController& appController, ChainController& target, AppController::Page page)
    : ChainPanel (target)
{
    noticeBox = std::make_unique<NoticeBox> (appController, page);
    addChildComponent (*noticeBox);
}

ChainPanel::ChainPanel (ChainController& target)
    : controller (target), list (std::make_unique<List> (*this))
{
    for (auto* child : std::initializer_list<juce::Component*> { &countLabel, &bypassAllButton, list.get(), &emptyLabel })
        addAndMakeVisible (child);

    list->setRowHeight (rowHeight);
    list->setMouseMoveSelectsRows (false);
    bypassAllButton.setMouseClickGrabsKeyboardFocus (false);
    bypassAllButton.onClick = [this] { controller.setAllBypassed (bypassAllButton.getToggleState()); };
}

ChainPanel::~ChainPanel() = default;

void ChainPanel::clearSelection()
{
    list->deselectAllRows();
    list->getViewport()->setViewPosition (0, 0);
}

juce::MouseCursor ChainPanel::getMouseCursor()
{
    return noticeBox ? GroupPanel::getMouseCursor() : juce::MouseCursor::NormalCursor;
}

juce::var ChainPanel::describePlugin (const juce::PluginDescription& plugin)
{
    return plugin.createXml()->toString();
}

void ChainPanel::refresh()
{
    const auto& chain = controller.chain();
    setTitle (tr (Text::effectChain));
    auto active = 0;
    if (! controller.effectsStopped() && ! chain.isAllBypassed())
        for (int i = 0; i < chain.size(); ++i)
            if (! chain[i].record.bypassed && controller.canOpen (chain[i]))
                ++active;
    countLabel.setText (tr (Text::activeCount, { juce::String (active), juce::String (chain.size()) }), juce::dontSendNotification);
    bypassAllButton.setButtonText (tr (Text::bypassAll));
    bypassAllButton.setToggleState (chain.isAllBypassed(), juce::dontSendNotification);
    emptyLabel.setText (tr (Text::emptyChain), juce::dontSendNotification);
    emptyLabel.setVisible (chain.size() == 0);
    list->setTitle (tr (Text::effectChain));
    list->updateContent();

    for (int row = 0; row < chain.size(); ++row)
        if (auto* component = dynamic_cast<Row*> (list->getComponentForRowNumber (row)))
            component->update (row, list->isRowSelected (row));

    if (noticeBox)
        noticeBox->refresh();
    resized();
    updatePositions();
    repaint (footer);
}

void ChainPanel::resized()
{
    auto area = noticeBox ? contentArea().withTrimmedTop (18) : getLocalBounds().reduced (theme::gap, 0).withTrimmedTop (embeddedHeader - 33);
    auto info = area.removeFromTop (24);
    bypassAllButton.setBounds (info.removeFromRight (juce::GlyphArrangement::getStringWidthInt (theme::font(), bypassAllButton.getButtonText()) + 24));
    countLabel.setBounds (info);
    area.removeFromTop (9); // the separator is painted at the bottom of this gap

    if (noticeBox)
        noticeBox->placeAtBottom (area.withTrimmedBottom (theme::gap));

    footer = area.removeFromBottom (noticeBox ? 46 : 0);
    list->setBounds (area);
    repaint (area.getX(), area.getY() - 1, area.getWidth(), 1);
    emptyLabel.setBounds (area.withHeight (juce::jmin (area.getHeight(), 120)).reduced (40, 0));
}

void ChainPanel::paint (juce::Graphics& g)
{
    if (noticeBox)
        GroupPanel::paint (g);
    g.setColour (theme::border);
    g.fillRect (list->getX(), list->getY() - 1, list->getVisibleContentWidth(), 1);

    if (footer.isEmpty())
        return;

    // Keep descenders above the bottom inset of the notification overlay.
    auto row = footer.withTrimmedBottom (6);
    const auto output = tr (Text::chainOutput);
    const auto font = theme::font();
    g.setFont (font);
    g.setColour (theme::secondaryText);
    const auto outputArea = row.removeFromRight (juce::GlyphArrangement::getStringWidthInt (font, output) + 2);
    g.drawText (output, outputArea, juce::Justification::centredRight, false);
    theme::drawIcon (g, theme::Icon::arrowDown, row.removeFromRight (24).toFloat().withSizeKeepingCentre (14.0f, 14.0f), theme::accent);
    g.setColour (theme::secondaryText);
    g.drawText (tr (Text::dragHint), row, juce::Justification::centredLeft, true);
}

juce::Component* ChainPanel::refreshComponentForRow (int row, bool isSelected, juce::Component* existing)
{
    std::unique_ptr<juce::Component> owner (existing);

    if (row >= getNumRows())
        return nullptr;

    if (owner == nullptr)
        owner = std::make_unique<Row> (*this);

    static_cast<Row&> (*owner).update (row, isSelected);
    return owner.release();
}

juce::String ChainPanel::getNameForRow (int row)
{
    return row < getNumRows() ? displayName (controller.chain()[row].record.plugin) : juce::String();
}

void ChainPanel::returnKeyPressed (int row)
{
    controller.openEditor (controller.chain()[row].record.id);
}

void ChainPanel::deleteKeyPressed (int row)
{
    if (juce::isPositiveAndBelow (row, getNumRows()))
        controller.removeEffect (juce::String (controller.chain()[row].record.id));
}

void ChainPanel::selectEffect (const juce::String& id)
{
    list->updateContent();
    list->selectRow (controller.chain().indexOf (id));
    updatePositions();
}

void ChainPanel::moveSelected (int distance)
{
    const auto row = list->getSelectedRow();
    const auto id = controller.chain()[row].record.id;

    if (juce::isPositiveAndBelow (row + distance, getNumRows()))
    {
        controller.moveEffect (id, row + distance);
        selectEffect (id);
    }
}

void ChainPanel::showMenu (int row)
{
    const auto& effect = controller.chain()[row];
    const auto id = effect.record.id;
    auto& target = controller;
    juce::PopupMenu menu;

    if (effect.record.unloaded)
        menu.addItem (tr (Text::loadEffect), [&target, id] { target.setUnloaded (id, false); });
    else if (controller.canOpen (effect))
        menu.addItem (tr (Text::open), [&target, id] { target.openEditor (id); });
    else
        menu.addItem (tr (Text::reload), [&target, id] { target.reloadEffect (id); });

    menu.addItem (tr (Text::bypass), true, effect.record.bypassed,
                  [&target, id, bypassed = effect.record.bypassed] { target.setBypassed (id, ! bypassed); });
    menu.addSeparator();
    menu.addItem (tr (Text::moveUp), row > 0, false, [&target, id, row] { target.moveEffect (id, row - 1); });
    menu.addItem (tr (Text::moveDown), row + 1 < getNumRows(), false, [&target, id, row] { target.moveEffect (id, row + 1); });
    menu.addSeparator();
    menu.addItem (tr (Text::removeEffect), [&target, id] { target.removeEffect (id); });

    auto* component = list->getComponentForRowNumber (row);
    menu.showMenuAsync (juce::PopupMenu::Options().withDeletionCheck (*this).withTargetComponent (component).withTargetScreenArea (
        component->localAreaToGlobal (component->getLocalBounds().removeFromRight (30))));
}

bool ChainPanel::isInterestedInDragSource (const SourceDetails& details)
{
    return details.description.isString();
}

int ChainPanel::insertionIndexAt (juce::Point<int> position) const
{
    const auto y = position.y - list->getY() + list->getViewport()->getViewPositionY();
    return juce::jlimit (0, controller.chain().size(), (y + rowHeight / 2) / rowHeight);
}

void ChainPanel::setInsertionIndex (int index)
{
    if (insertionIndex != index)
    {
        insertionIndex = index;
        repaint();
    }
}

void ChainPanel::itemDragMove (const SourceDetails& details)
{
    setInsertionIndex (insertionIndexAt (details.localPosition));
}

void ChainPanel::itemDragExit (const SourceDetails&)
{
    setInsertionIndex (-1);
}

void ChainPanel::itemDropped (const SourceDetails& details)
{
    const auto target = insertionIndexAt (details.localPosition);
    const auto description = details.description.toString();
    setInsertionIndex (-1);

    if (const auto xml = juce::parseXML (description))
        if (juce::PluginDescription plugin; plugin.loadFromXml (*xml))
            controller.addEffect (plugin, target);
}

void ChainPanel::paintOverChildren (juce::Graphics& g)
{
    if (insertionIndex < 0)
        return;

    const auto y = list->getY() + insertionIndex * rowHeight - list->getViewport()->getViewPositionY();
    g.setColour (theme::accent);
    g.fillRect (list->getX(), juce::jlimit (list->getY(), list->getBottom() - 2, y - 1), list->getVisibleContentWidth(), 2);
}

// --- Moving rows -------------------------------------------------------------------------------

void ChainPanel::beginDrag (Row& row, int grabbedAt)
{
    const auto position = positions.find (row.id());

    if (position == positions.end())
        return;

    liftedRow = std::make_unique<LiftedRow> (row);
    addAndMakeVisible (*liftedRow);
    drag = Drag { row.id(), grabbedAt, 0, position->second };
}

void ChainPanel::dragTo (int pointerInList)
{
    const auto top = RowMotion::visibleTop (pointerInList - drag->grabbedAt, rowHeight, getNumRows() * rowHeight, list->getHeight());
    drag->pointer = pointerInList;
    drag->top = top + list->getViewport()->getViewPositionY();
    liftedRow->moveTo (list->getX(), list->getY() + top);
    startSliding();
}

int ChainPanel::dropIndex() const
{
    return juce::jlimit (0, juce::jmax (0, controller.chain().size() - 1), juce::roundToInt (drag->top / rowHeight));
}

void ChainPanel::endDrag (bool move)
{
    const auto id = drag->id;
    const auto target = dropIndex();

    // The row itself takes over where its picture was and slides into its place.
    positions[id] = drag->top;
    drag.reset();
    liftedRow.reset();

    if (move && target != controller.chain().indexOf (id))
        controller.moveEffect (id, target);

    selectEffect (id);
}

double ChainPanel::restingPosition (int row) const
{
    if (drag.has_value())
        if (const auto source = controller.chain().indexOf (drag->id); source >= 0 && row != source)
        {
            // The others close the old gap and leave a new one.
            const auto position = row < source ? row : row - 1;
            row = position < dropIndex() ? position : position + 1;
        }

    return static_cast<double> (row) * rowHeight;
}

void ChainPanel::updatePositions()
{
    const auto& chain = controller.chain();

    if (drag.has_value() && chain.indexOf (drag->id) < 0)
    {
        drag.reset();
        liftedRow.reset();
    }

    std::map<juce::String, double> next;

    for (int row = 0; row < chain.size(); ++row)
    {
        const auto& id = chain[row].record.id;
        const auto known = positions.find (id);
        next[id] = known != positions.end() ? known->second : restingPosition (row);
    }

    positions = std::move (next);
    startSliding();
}

void ChainPanel::placeRows()
{
    if (list == nullptr) // the list box already reports while it is being constructed
        return;

    for (int row = 0; row < getNumRows(); ++row)
    {
        auto* component = dynamic_cast<Row*> (list->getComponentForRowNumber (row));

        if (component == nullptr)
            continue;

        const auto position = positions.find (component->id());

        if (position == positions.end())
            continue;

        // The list box owns a holder around each row and puts it back whenever it updates.
        auto* holder = component->getParentComponent();
        holder->setTopLeftPosition (0, juce::roundToInt (position->second));
        component->setAlpha (drag.has_value() && drag->id == position->first ? 0.0f : 1.0f);

        if (motion.active() && list->isRowSelected (row))
            holder->toFront (false);
    }
}

void ChainPanel::startSliding()
{
    motion.start (drag.has_value());
    if (motion.active())
        placeRows();
}

bool ChainPanel::slide (double seconds, double share)
{
    if (drag.has_value() && motion.active())
    {
        if (! isMouseButtonDownAnywhere())
            endDrag (false); // the release got lost, for example with the row itself
        else if (RowMotion::scroll (*list->getViewport(), drag->pointer, seconds))
            dragTo (drag->pointer);
    }

    const auto& chain = controller.chain();
    auto isMoving = drag.has_value();

    for (int row = 0; row < chain.size(); ++row)
    {
        const auto position = positions.find (chain[row].record.id);

        if (position == positions.end())
            continue;

        isMoving |= RowMotion::approach (position->second, restingPosition (row), share);
    }

    placeRows();

    return isMoving;
}
