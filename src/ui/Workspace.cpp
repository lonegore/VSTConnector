#include "ui/Workspace.h"

#include "app/Strings.h"

namespace
{

constexpr int spacing = 14; // between two panels of a column
constexpr int dragThreshold = 5;
constexpr double slideSeconds = 0.08;

// In pixels: how much closer the mouse has to be before a panel goes to a less suitable place.
constexpr double stackedPenalty = 12.0, squeezedPenalty = 100.0, mostOverflowPenalty = 150.0;
constexpr double hysteresis = 8.0;

std::pair<size_t, size_t> positionOf (const Workspace::Columns& columns, int item)
{
    for (size_t column = 0; column < columns.size(); ++column)
        for (size_t row = 0; row < columns[column].size(); ++row)
            if (columns[column][row] == item)
                return { column, row };

    jassertfalse;
    return {};
}

} // namespace

Workspace::Workspace (std::vector<Item> panels, const juce::String& standardArrangement, int limit)
    : items (std::move (panels)), columnLimit (static_cast<size_t> (juce::jlimit (1, maxColumns, limit))),
      standard (parse (standardArrangement).value()), columns (standard), shown (items.size())
{
    for (const auto& item : items)
    {
        addAndMakeVisible (item.panel);
        item.panel->addMouseListener (this, false);
    }

    for (size_t column = 0; column < scrollBars.size(); ++column)
    {
        auto& bar = scrollBars[column];
        wheels[column].emplace (*this, bar, [this, column] (int y) { setScroll (static_cast<int> (column), y); });
        addChildComponent (bar);
        bar.addListener (this);
    }
}

Workspace::~Workspace()
{
    for (const auto& item : items)
        item.panel->removeMouseListener (this);
}

// --- Arrangement -------------------------------------------------------------------------------

std::optional<Workspace::Columns> Workspace::parse (const juce::String& text) const
{
    Columns result;
    std::vector<int> used (items.size());

    for (const auto& column : juce::StringArray::fromTokens (text, "|", {}))
    {
        auto& rows = result.emplace_back();

        for (const auto& name : juce::StringArray::fromTokens (column, ",", {}))
        {
            const auto found = std::find_if (items.begin(), items.end(), [&name] (const Item& item) { return name == item.name; });
            const auto index = static_cast<size_t> (found - items.begin());

            if (found == items.end() || std::exchange (used[index], 1))
                return {};

            rows.push_back (static_cast<int> (index));
        }

        if (rows.empty())
            return {};
    }

    const auto isComplete = std::find (used.begin(), used.end(), 0) == used.end();
    return isComplete && result.size() <= columnLimit ? std::optional (std::move (result)) : std::nullopt;
}

juce::String Workspace::toText (const Columns& arrangement) const
{
    juce::StringArray texts;

    for (const auto& column : arrangement)
    {
        juce::StringArray names;

        for (const auto item : column)
            names.add (items[static_cast<size_t> (item)].name);

        texts.add (names.joinIntoString (","));
    }

    return texts.joinIntoString ("|");
}

void Workspace::setArrangement (const juce::String& text)
{
    drag.reset();
    use (parse (text).value_or (standard));
}

void Workspace::restoreStandard()
{
    drag.reset();

    if (columns != standard)
    {
        use (standard);

        if (onArranged)
            onArranged();
    }
}

void Workspace::use (Columns arrangement)
{
    columns = std::move (arrangement);
    scroll = {};
    updateSlots();
    startSliding();
    repaint();
}

Workspace::Geometry Workspace::arrange (const Columns& arrangement, const std::array<int, maxColumns>& offsets) const
{
    Geometry result;
    result.slots.resize (items.size());
    std::vector<int> widths;
    auto spare = getWidth() - scrollBarSpace - theme::gap * (static_cast<int> (arrangement.size()) - 1);

    for (const auto& column : arrangement)
    {
        auto width = 0;

        for (const auto index : column)
        {
            const auto& item = items[static_cast<size_t> (index)];

            if (item.width == 0)
            {
                width = 0;
                break;
            }

            width = juce::jmax (width, item.width);
        }

        widths.push_back (width);
        spare -= width;
    }

    auto x = 0;

    for (size_t column = 0; column < arrangement.size(); ++column)
    {
        const auto& rows = arrangement[column];
        const auto width = widths[column] > 0 ? widths[column] : juce::jmax (0, spare);
        auto needed = spacing * (static_cast<int> (rows.size()) - 1), growing = 0;

        for (const auto index : rows)
        {
            needed += items[static_cast<size_t> (index)].minimumHeight;
            growing += items[static_cast<size_t> (index)].growsInHeight ? 1 : 0;
        }

        const auto content = juce::jmax (getHeight(), needed);
        auto extra = content - needed;
        auto y = -juce::jlimit (0, content - getHeight(), offsets[column]);

        for (const auto index : rows)
        {
            const auto& item = items[static_cast<size_t> (index)];
            auto height = item.minimumHeight;

            if (item.growsInHeight)
            {
                const auto share = extra / growing--;
                height += share;
                extra -= share;
            }

            result.slots[static_cast<size_t> (index)] = { x, y, width, height };
            y += height + spacing;
        }

        result.columns.push_back ({ x, 0, width, getHeight() });
        result.contentHeights.push_back (content);
        x += width + theme::gap;
    }

    return result;
}

void Workspace::updateSlots()
{
    geometry = arrange (columns, scroll);

    for (size_t column = 0; column < scrollBars.size(); ++column)
    {
        auto& bar = scrollBars[column];
        const auto isUsed = column < columns.size();
        const auto content = isUsed ? geometry.contentHeights[column] : getHeight();
        scroll[column] = juce::jlimit (0, content - getHeight(), scroll[column]);

        if (isUsed)
            bar.setBounds (geometry.columns[column].getRight() + 2, GroupPanel::titleOverhang, 8, getHeight() - GroupPanel::titleOverhang);

        // A bar without anything to scroll hides itself.
        bar.setSingleStepSize (16.0);
        bar.setRangeLimits (0.0, content, juce::dontSendNotification);
        bar.setCurrentRange (scroll[column], getHeight(), juce::dontSendNotification);
        bar.setVisible (content > getHeight());
    }
}

void Workspace::setPanelHeight (GroupPanel& panel, int height)
{
    for (auto& item : items)
        if (item.panel == &panel && item.minimumHeight != height)
        {
            item.minimumHeight = height;
            updateSlots();
            startSliding();
            return;
        }
}

void Workspace::resized()
{
    for (auto& wheel : wheels)
        wheel->cancel();
    updateSlots();
    slide (1.0);
}

void Workspace::paint (juce::Graphics& g)
{
    if (! drag.has_value() || ! drag->hasStarted)
        return;

    const auto target = geometry.slots[static_cast<size_t> (drag->item)].withTrimmedTop (GroupPanel::titleOverhang);
    g.setColour (theme::accent.withAlpha (0.06f));
    g.fillRect (target);
    g.setColour (theme::accent.withAlpha (0.5f));
    g.drawRect (target);
}

// --- Scrolling ---------------------------------------------------------------------------------

void Workspace::setScroll (int column, int offset)
{
    scroll[static_cast<size_t> (column)] = offset;
    updateSlots();
    slide (1.0);
    repaint();
}

void Workspace::scrollBarMoved (juce::ScrollBar* bar, double start)
{
    for (size_t column = 0; column < scrollBars.size(); ++column)
        if (bar == &scrollBars[column])
            return setScroll (static_cast<int> (column), juce::roundToInt (start));
}

void Workspace::mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    // The title drag listener also receives the original event after propagation.
    if (event.eventComponent != this)
        return;
    const auto x = event.getEventRelativeTo (this).x;

    for (size_t column = 0; column < columns.size(); ++column)
    {
        const auto& area = geometry.columns[column];

        if (x >= area.getX() && x < area.getRight() + scrollBarSpace && ! drag && wheels[column]->move (event, wheel))
            return;
    }

    juce::Component::mouseWheelMove (event, wheel);
}

// --- Moving panels -----------------------------------------------------------------------------

void Workspace::mouseDown (const juce::MouseEvent& event)
{
    const auto found = std::find_if (items.begin(), items.end(), [&event] (const Item& item) { return item.panel == event.eventComponent; });

    if (found == items.end() || drag.has_value() || ! found->panel->isOnTitle (event.getPosition()))
        return;

    if (event.mods.isPopupMenu())
    {
        juce::PopupMenu menu;
        menu.addItem (tr (Text::restorePanels), columns != standard, false,
                      [self = juce::Component::SafePointer<Workspace> (this)]
        {
            if (self != nullptr)
                self->restoreStandard();
        });
        menu.showMenuAsync ({});
        return;
    }

    for (auto& wheel : wheels)
        wheel->cancel();
    drag = Drag { static_cast<int> (found - items.begin()), event.getPosition(), false, columns };
}

void Workspace::mouseDrag (const juce::MouseEvent& event)
{
    if (! drag.has_value() || event.eventComponent != items[static_cast<size_t> (drag->item)].panel)
        return;

    if (! drag->hasStarted)
    {
        if (event.getDistanceFromDragStart() <= dragThreshold)
            return;

        drag->hasStarted = true;
        auto* panel = items[static_cast<size_t> (drag->item)].panel;
        panel->setLifted (true);
        panel->toFront (false);

        // The view receives the Escape key.
        if (isShowing() && getParentComponent() != nullptr)
            getParentComponent()->grabKeyboardFocus();
    }

    moveDragged (event.getEventRelativeTo (this).getPosition());
}

void Workspace::mouseUp (const juce::MouseEvent&)
{
    if (! drag.has_value())
        return;

    const auto hasChanged = drag->before != columns;
    endDrag();

    if (hasChanged && onArranged)
        onArranged();
}

bool Workspace::cancelDrag()
{
    if (! drag.has_value() || ! drag->hasStarted)
        return false;

    columns = drag->before;
    updateSlots();
    endDrag();
    return true;
}

void Workspace::endDrag()
{
    items[static_cast<size_t> (drag->item)].panel->setLifted (false);
    drag.reset();
    startSliding(); // the panel glides from the mouse into its slot
    repaint();
}

void Workspace::moveDragged (juce::Point<int> pointer)
{
    const auto item = drag->item;
    shown[static_cast<size_t> (item)].setPosition ((getLocalBounds().getConstrainedPoint (pointer) - drag->grabbedAt).toFloat());

    auto closest = distanceTo (columns, item) - hysteresis;
    const Columns* best = nullptr;
    const auto candidates = possibilities (item);

    for (const auto& candidate : candidates)
        if (const auto distance = distanceTo (candidate, item); distance < closest)
        {
            closest = distance;
            best = &candidate;
        }

    if (best != nullptr)
        use (*best);
    else
        startSliding();
}

std::vector<Workspace::Columns> Workspace::possibilities (int item) const
{
    std::vector<Columns> result;
    auto others = columns;
    const auto [column, row] = positionOf (others, item);
    others[column].erase (others[column].begin() + static_cast<std::ptrdiff_t> (row));

    if (others[column].empty())
        others.erase (others.begin() + static_cast<std::ptrdiff_t> (column));

    // A column of its own.
    if (others.size() < columnLimit)
        for (size_t index = 0; index <= others.size(); ++index)
        {
            auto& next = result.emplace_back (others);
            next.insert (next.begin() + static_cast<std::ptrdiff_t> (index), std::vector { item });
        }

    // Above, between or below the panels of another column.
    for (size_t index = 0; index < others.size(); ++index)
        for (size_t position = 0; position <= others[index].size(); ++position)
        {
            auto& next = result.emplace_back (others)[index];
            next.insert (next.begin() + static_cast<std::ptrdiff_t> (position), item);
        }

    // Changing places with another panel.
    for (int other = 0; other < static_cast<int> (items.size()); ++other)
        if (other != item)
        {
            auto& next = result.emplace_back (columns);
            const auto [otherColumn, otherRow] = positionOf (columns, other);
            std::swap (next[column][row], next[otherColumn][otherRow]);
        }

    return result;
}

double Workspace::distanceTo (const Columns& arrangement, int item) const
{
    // Only the current arrangement can be scrolled. Without this a panel would jump when grabbed.
    const auto target = arrange (arrangement, arrangement == columns ? scroll : std::array<int, maxColumns> {});
    const auto& neighbours = arrangement[positionOf (arrangement, item).first];
    auto result = shown[static_cast<size_t> (item)].getCentre().getDistanceFrom (target.slots[static_cast<size_t> (item)].toFloat().getCentre())
                + (neighbours.size() > 1 ? stackedPenalty : 0.0);

    const auto growing = std::count_if (neighbours.begin(), neighbours.end(), [this] (int index) { return items[static_cast<size_t> (index)].growsInHeight; });
    const auto tallest = *std::max_element (target.contentHeights.begin(), target.contentHeights.end());

    if (growing > 1)
        result += squeezedPenalty;

    return result + juce::jmin (mostOverflowPenalty, static_cast<double> (tallest - getHeight()));
}

// --- Animation ---------------------------------------------------------------------------------

void Workspace::startSliding()
{
    if (! isShowing() || ! theme::animationsAreEnabled())
    {
        slide (1.0);
        return;
    }

    if (isSliding)
        return;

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

void Workspace::slide (double seconds)
{
    const auto share = seconds >= 1.0 ? 1.0f : static_cast<float> (1.0 - std::exp (-seconds / slideSeconds));
    auto isMoving = false;

    for (size_t index = 0; index < items.size(); ++index)
    {
        auto& now = shown[index];

        if (drag.has_value() && drag->hasStarted && drag->item == static_cast<int> (index))
        {
            isMoving = true; // follows the mouse
        }
        else
        {
            const auto target = geometry.slots[index].toFloat();
            const auto approach = [share] (float from, float to) { return std::abs (to - from) < 0.5f ? to : from + (to - from) * share; };
            now = { approach (now.getX(), target.getX()), approach (now.getY(), target.getY()),
                    approach (now.getWidth(), target.getWidth()), approach (now.getHeight(), target.getHeight()) };
            isMoving = isMoving || now != target;
        }

        items[index].panel->setBounds (now.toNearestInt());
    }

    if (isSliding && ! isMoving)
    {
        // The attachment may be calling this function, so it is released afterwards.
        isSliding = false;
        juce::MessageManager::callAsync ([self = juce::Component::SafePointer<Workspace> (this)]
        {
            if (self != nullptr && ! self->isSliding)
                self->frames = {};
        });
    }
}
