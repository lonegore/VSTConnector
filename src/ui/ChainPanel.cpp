#include "ui/ChainPanel.h"

#include "app/Strings.h"

#include <cmath>

namespace
{

constexpr auto slideSeconds = 0.065; // time constant: a row has settled after about three of them
constexpr auto dragThreshold = 4;
constexpr auto scrollZone = 32;
constexpr auto scrollRowsPerSecond = 12.0;
constexpr auto liftMargin = 10; // room for the shadow

juce::String secondaryTextFor (const EffectInstance& effect, bool isLoading)
{
    if (! effect.isLoaded())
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
        addAndMakeVisible (openButton);
        addAndMakeVisible (menuButton);
        enabledButton.setMouseClickGrabsKeyboardFocus (false);
        enabledButton.onClick = [this] { panel.controller.setBypassed (effectId, ! enabledButton.getToggleState()); };
        openButton.onClick = [this] { panel.controller.openEditor (effectId); };
        menuButton.onClick = [this]
        {
            panel.list->selectRow (index);
            panel.showMenu (index);
        };
    }

    void update (int newIndex, bool selected)
    {
        const auto& effect = panel.controller.chain()[newIndex];
        const auto& record = effect.record;
        index = newIndex;
        isSelected = selected;
        effectId = record.id;
        name = record.plugin.name;
        format = PluginHost::displayFormat (record.plugin);
        isActive = effect.isLoaded() && ! record.bypassed;
        secondary = record.bypassed ? tr (Text::bypassed) : secondaryTextFor (effect, panel.controller.loadingEffect().isNotEmpty());
        isWarning = ! record.bypassed && (! effect.isLoaded() || effect.stateTransfer != EffectInstance::StateTransfer::unchecked)
                 && effect.stateTransfer != EffectInstance::StateTransfer::confirmed;

        enabledButton.setToggleState (! record.bypassed, juce::dontSendNotification);
        enabledButton.setTitle (tr (Text::enableEffect, { name }));
        enabledButton.setTooltip (tr (Text::enableEffect, { name }));
        openButton.setButtonText (tr (Text::open));
        openButton.setTitle (tr (Text::open) + " " + name);
        openButton.setEnabled (effect.isLoaded());
        menuButton.setTitle (tr (Text::effectMenu, { name }));
        problem = effect.problem;
        layoutTexts();
        repaint();
    }

    const juce::String& id() const noexcept { return effectId; }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedRight (2);
        menuButton.setBounds (area.removeFromRight (28).withSizeKeepingCentre (28, 26));
        area.removeFromRight (5);
        openButton.setBounds (area.removeFromRight (65).withSizeKeepingCentre (65, 26));
        badge = {};

        // In a narrow window the name is worth more than the format.
        if (getWidth() >= narrowWidth)
        {
            area.removeFromRight (11);
            badge = area.removeFromRight (35).withSizeKeepingCentre (35, 19);
        }

        enabledButton.setBounds (24, 0, 20, getHeight() - 1);
        nameArea = area.withLeft (47).withTrimmedRight (8);
        layoutTexts();
    }

    juce::MouseCursor getMouseCursor() override
    {
        return getMouseXYRelative().x < enabledButton.getX() ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor;
    }

    void paint (juce::Graphics& g) override
    {
        // Opaque, because rows pass over each other while the order changes.
        g.fillAll (isSelected ? theme::selectedRow : theme::panel);

        if (isSelected)
        {
            g.setColour (theme::accent);
            g.fillRect (0, 0, 2, getHeight());
        }

        theme::drawIcon (g, theme::Icon::dragHandle, { 3.0f, static_cast<float> (getHeight()) * 0.5f - 8.0f, 16.0f, 16.0f }, theme::secondaryText);
        const auto nameWidth = juce::GlyphArrangement::getStringWidthInt (theme::font(), shownName);
        g.setFont (theme::font());
        g.setColour (isActive ? theme::text : theme::disabledText.brighter (0.2f));
        g.drawText (shownName, nameArea, juce::Justification::centredLeft, false);
        g.setColour (isWarning ? theme::warning : theme::secondaryText);
        g.drawText (secondary, nameArea.withTrimmedLeft (nameWidth + 11), juce::Justification::centredLeft, true);
        if (! badge.isEmpty())
            drawFormatBadge (g, badge, format);

        g.setColour (theme::separator);
        g.fillRect (0, getHeight() - 1, getWidth(), 1);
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

        if (! panel.drag.has_value() && ! wasDragged && event.getDistanceFromDragStart() > dragThreshold)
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
    void layoutTexts()
    {
        const auto font = theme::font();
        const auto secondaryWidth = secondary.isEmpty() ? 0 : juce::GlyphArrangement::getStringWidthInt (font, secondary) + 12;
        shownName = theme::shortenedInMiddle (name, font, juce::jmax (juce::jmin (60, nameArea.getWidth()), nameArea.getWidth() - secondaryWidth));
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
    bool isSelected = false, isActive = false, isWarning = false;
    bool wasDragged = false; // stays set after a cancelled drag until the button is released
    juce::String effectId, name, shownName, secondary, problem, format;
    juce::Rectangle<int> nameArea, badge;
    juce::ToggleButton enabledButton;
    PushButton openButton;
    IconButton menuButton { theme::Icon::dots };
};

/** The picture of a row that follows the mouse. */
class ChainPanel::LiftedRow final : public juce::Component
{
public:
    explicit LiftedRow (Row& row)
    {
        const auto scale = juce::Component::getApproximateScaleFactorForComponent (&row)
                         * static_cast<float> (row.getPeer() != nullptr ? row.getPeer()->getPlatformScaleFactor() : 1.0);
        picture = row.createComponentSnapshot (row.getLocalBounds(), true, scale);
        setSize (row.getWidth() + 2 * liftMargin, row.getHeight() + 2 * liftMargin);
        setInterceptsMouseClicks (false, false);
        setBufferedToImage (true); // it only moves
    }

    void paint (juce::Graphics& g) override
    {
        const auto card = getLocalBounds().reduced (liftMargin);
        juce::DropShadow (juce::Colours::black.withAlpha (0.7f), liftMargin, { 0, 2 }).drawForRectangle (g, card);
        g.setOpacity (1.0f); // the shadow leaves its own
        g.drawImage (picture, card.toFloat());
        g.setColour (theme::popupBorder);
        g.drawRect (card);
    }

private:
    juce::Image picture;
};

/** The last message with the one action that helps. */
class ChainPanel::NoticeBox final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit NoticeBox (AppController& appController) : controller (appController)
    {
        addAndMakeVisible (actionButton);
        addAndMakeVisible (closeButton);
        actionButton.onClick = [this] { controller.runNoticeAction(); };
        closeButton.onClick = [this] { controller.dismissNotice(); };
        closeButton.iconSize = 13.0f;
    }

    void refresh()
    {
        const auto& notice = controller.notice();
        setVisible (notice.has_value());

        if (! notice.has_value())
            return;

        text = notice->text;
        colour = notice->isError ? theme::danger : notice->isConfirmation ? theme::accent : theme::warning;
        setTooltip (text);
        closeButton.setTitle (tr (Text::dismiss));
        closeButton.setTooltip (tr (Text::dismiss));

        switch (notice->action)
        {
            case AppController::NoticeAction::none:        actionButton.setButtonText ({}); break;
            case AppController::NoticeAction::start:       actionButton.setButtonText (tr (Text::start)); break;
            case AppController::NoticeAction::startAnyway: actionButton.setButtonText (tr (Text::startAnyway)); break;
            case AppController::NoticeAction::loadPlugins: actionButton.setButtonText (tr (Text::retryEffect)); break;
        }

        actionButton.setVisible (notice->action != AppController::NoticeAction::none);
        resized();
        repaint();
    }

    int heightFor (int width) const
    {
        juce::TextLayout layout;
        layout.createLayout (attributedText(), static_cast<float> (textArea (width, 1000).getWidth()));
        return juce::jlimit (44, 120, static_cast<int> (std::ceil (layout.getHeight())) + 18);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (8, 0);
        closeButton.setBounds (area.removeFromRight (24).withSizeKeepingCentre (24, 24));
        actionButton.setBounds (area.removeFromRight (buttonWidth()).withSizeKeepingCentre (buttonWidth(), 27).translated (-6, 0));
    }

    void paint (juce::Graphics& g) override
    {
        theme::drawControl (g, getLocalBounds(), theme::fieldBottom, theme::fieldBottom, theme::border);
        g.setColour (colour);
        g.fillRect (0, 0, 3, getHeight());
        const auto area = textArea (getWidth(), getHeight()).toFloat();
        juce::TextLayout layout;
        layout.createLayout (attributedText(), area.getWidth());
        layout.draw (g, area.withTrimmedTop (juce::jmax (0.0f, (area.getHeight() - layout.getHeight()) * 0.5f)));
    }

private:
    int buttonWidth() const
    {
        return actionButton.isVisible() ? juce::GlyphArrangement::getStringWidthInt (theme::font(), actionButton.getButtonText()) + 26 : 0;
    }

    juce::Rectangle<int> textArea (int width, int height) const
    {
        return juce::Rectangle<int> (width, height).withTrimmedLeft (14).withTrimmedRight (46 + buttonWidth()).reduced (0, 6);
    }

    juce::AttributedString attributedText() const
    {
        juce::AttributedString result;
        result.append (text, theme::font (13.0f), theme::text);
        return result;
    }

    AppController& controller;
    juce::String text;
    juce::Colour colour;
    PushButton actionButton;
    IconButton closeButton { theme::Icon::close };
};

ChainPanel::ChainPanel (AppController& appController)
    : controller (appController), list (std::make_unique<List> (*this)), noticeBox (std::make_unique<NoticeBox> (appController))
{
    for (auto* child : std::initializer_list<juce::Component*> { &countLabel, &bypassAllButton, list.get(), &emptyLabel, noticeBox.get() })
        addAndMakeVisible (child);

    list->setRowHeight (rowHeight);
    list->setMouseMoveSelectsRows (false);
    bypassAllButton.setMouseClickGrabsKeyboardFocus (false);
    bypassAllButton.onClick = [this] { controller.setAllBypassed (bypassAllButton.getToggleState()); };
}

ChainPanel::~ChainPanel() = default;

juce::var ChainPanel::describePlugin (const juce::PluginDescription& plugin)
{
    return plugin.createXml()->toString();
}

void ChainPanel::refresh()
{
    const auto& chain = controller.chain();
    setTitle (tr (Text::effectChain));
    countLabel.setText (tr (Text::activeCount, { juce::String (chain.activeCount()), juce::String (chain.size()) }), juce::dontSendNotification);
    bypassAllButton.setButtonText (tr (Text::bypassAll));
    bypassAllButton.setToggleState (chain.isAllBypassed(), juce::dontSendNotification);
    emptyLabel.setText (tr (Text::emptyChain), juce::dontSendNotification);
    emptyLabel.setVisible (chain.size() == 0);
    list->setTitle (tr (Text::effectChain));
    list->updateContent();

    for (int row = 0; row < chain.size(); ++row)
        if (auto* component = dynamic_cast<Row*> (list->getComponentForRowNumber (row)))
            component->update (row, list->isRowSelected (row));

    noticeBox->refresh();
    resized();
    updatePositions();
    repaint (footer);
}

void ChainPanel::resized()
{
    auto area = contentArea().withTrimmedTop (18);
    auto info = area.removeFromTop (24);
    bypassAllButton.setBounds (info.removeFromRight (juce::GlyphArrangement::getStringWidthInt (theme::font(), bypassAllButton.getButtonText()) + 24));
    countLabel.setBounds (info);
    area.removeFromTop (9); // the separator is painted at the bottom of this gap

    footer = area.removeFromBottom (46);

    if (noticeBox->isVisible())
    {
        noticeBox->setBounds (area.removeFromBottom (noticeBox->heightFor (area.getWidth())));
        area.removeFromBottom (6);
    }

    list->setBounds (area);
    emptyLabel.setBounds (area.withHeight (juce::jmin (area.getHeight(), 120)).reduced (40, 0));
}

void ChainPanel::paint (juce::Graphics& g)
{
    GroupPanel::paint (g);
    g.setColour (theme::border);
    g.fillRect (list->getX(), list->getY() - 1, list->getWidth(), 1);

    auto row = footer;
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
    return row < getNumRows() ? controller.chain()[row].record.plugin.name : juce::String();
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

    if (effect.isLoaded())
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
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (component).withTargetScreenArea (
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
    g.fillRect (list->getX(), juce::jlimit (list->getY(), list->getBottom() - 2, y - 1), list->getWidth(), 2);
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
    const auto highest = juce::jmax (0, juce::jmin (list->getHeight(), getNumRows() * rowHeight) - rowHeight);
    const auto top = juce::jlimit (0, highest, pointerInList - drag->grabbedAt);
    drag->pointer = pointerInList;
    drag->top = top + list->getViewport()->getViewPositionY();
    liftedRow->setTopLeftPosition (list->getX() - liftMargin, list->getY() + top - liftMargin);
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

void ChainPanel::scrollWhileDragging (double seconds)
{
    auto& viewport = *list->getViewport();
    const auto beyond = drag->pointer < scrollZone ? drag->pointer - scrollZone : juce::jmax (0, drag->pointer - (list->getHeight() - scrollZone));

    if (beyond == 0 || ! list->getVerticalScrollBar().isVisible())
        return;

    const auto speed = juce::jlimit (-1.0, 1.0, static_cast<double> (beyond) / scrollZone) * scrollRowsPerSecond * rowHeight;
    viewport.setViewPosition (0, viewport.getViewPositionY() + juce::roundToInt (speed * seconds));
    dragTo (drag->pointer);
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

        if (isSliding && list->isRowSelected (row))
            holder->toFront (false);
    }
}

void ChainPanel::startSliding()
{
    if (! isShowing() || (! drag.has_value() && ! theme::animationsAreEnabled()))
    {
        slide (1.0);
        return;
    }

    if (! isSliding)
    {
        isSliding = true;
        lastFrame = 0.0;
        frames = juce::VBlankAttachment (this, [this] (double now)
        {
            const auto seconds = lastFrame > 0.0 ? juce::jlimit (0.0, 0.05, now - lastFrame) : 0.0;
            lastFrame = now;

            if (isSliding)
                slide (seconds);
        });
    }

    placeRows();
}

void ChainPanel::slide (double seconds)
{
    if (drag.has_value() && isSliding)
    {
        if (isMouseButtonDownAnywhere())
            scrollWhileDragging (seconds);
        else
            endDrag (false); // the release got lost, for example with the row itself
    }

    const auto& chain = controller.chain();
    const auto share = theme::animationsAreEnabled() ? 1.0 - std::exp (-seconds / slideSeconds) : 1.0;
    auto isMoving = drag.has_value();

    for (int row = 0; row < chain.size(); ++row)
    {
        const auto position = positions.find (chain[row].record.id);

        if (position == positions.end())
            continue;

        const auto distance = restingPosition (row) - position->second;
        const auto hasArrived = std::abs (distance) < 0.5;
        position->second += hasArrived ? distance : distance * share;
        isMoving = isMoving || ! hasArrived;
    }

    placeRows();

    if (isSliding && ! isMoving)
    {
        // The attachment is calling this function, so it is released afterwards.
        isSliding = false;
        juce::MessageManager::callAsync ([self = juce::Component::SafePointer<ChainPanel> (this)]
        {
            if (self != nullptr && ! self->isSliding)
                self->frames = {};
        });
    }
}
