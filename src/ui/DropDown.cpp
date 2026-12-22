#include "ui/DropDown.h"
#include "app/AppController.h"
#include "app/Strings.h"

#include <cmath>
#include <optional>
#include <vector>

namespace
{

constexpr int rowHeight = 27;
constexpr int maxVisibleRows = 14;
constexpr int comfortableRows = 6; // enough below the field not to turn the list upwards
constexpr int windowMargin = 8;
constexpr int gapToField = 2;
constexpr int borderWidth = 1;
constexpr auto fadeOutMs = 90;

/** The outermost component inside the window, so that no panel can cut the list off. */
juce::Component& layerFor (juce::Component& component)
{
    auto* layer = &component;

    while (layer->getParentComponent() != nullptr && dynamic_cast<juce::TopLevelWindow*> (layer->getParentComponent()) == nullptr)
        layer = layer->getParentComponent();

    return *layer;
}

} // namespace

class DropDown::List final : public juce::Component, private juce::ListBoxModel
{
public:
    explicit List (DropDown& field) : owner (field)
    {
        for (int index = 0; index < field.getNumItems(); ++index)
        {
            const auto id = field.getItemId (index);
            items.push_back ({ id, field.getItemText (index), field.isItemEnabled (id) });
        }

        if (items.empty())
            items.push_back ({ 0, field.getTextWhenNoChoicesAvailable(), false });

        setOpaque (true);
        rows.setModel (this);
        rows.setRowHeight (rowHeight);
        rows.setTitle (field.getTitle());
        rows.addMouseListener (this, true);
        addAndMakeVisible (rows);
    }

    ~List() override { rows.setModel (nullptr); }

    void open (juce::Component& layer)
    {
        layer.addAndMakeVisible (this);
        place (layer.getLocalArea (&owner, owner.getLocalBounds()), layer.getLocalBounds().reduced (windowMargin));
        rows.setSize (finalBounds.getWidth() - 2 * borderWidth, finalBounds.getHeight() - 2 * borderWidth);
        rows.updateContent();

        if (const auto selected = owner.getSelectedItemIndex(); selected >= 0)
        {
            rows.selectRow (selected, true);
            rows.getViewport()->setViewPosition (0, selected * rowHeight - (rows.getHeight() - rowHeight) / 2);
        }

        if (getPeer() != nullptr && theme::animationsAreEnabled())
        {
            unroll (0.0);
            frames = juce::VBlankAttachment (this, [this] (double now) { showFrame (now); });
        }
        else
        {
            unroll (1.0);
        }

        enterModalState (false);
        rows.grabKeyboardFocus();
    }

    void inputAttemptWhenModal() override { finish (-1); }
    void parentSizeChanged() override { finish (-1); }

    void focusOfChildComponentChanged (FocusChangeType) override
    {
        if (! hasKeyboardFocus (true))
            finish (-1);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key != juce::KeyPress::escapeKey && key != juce::KeyPress::tabKey)
            return false;

        finish (-1);
        return true;
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        const auto position = event.getEventRelativeTo (&rows).getPosition();

        if (const auto row = rows.getRowContainingPosition (position.x, position.y); row >= 0 && row != rows.getSelectedRow())
            rows.selectRow (row, true);
    }

    void paint (juce::Graphics& g) override { g.fillAll (theme::panel); }

    void paintOverChildren (juce::Graphics& g) override
    {
        g.setColour (theme::popupBorder);
        g.drawRect (getLocalBounds(), borderWidth);
    }

private:
    struct Item
    {
        int id = 0;
        juce::String text;
        bool isEnabled = true;
    };

    void place (juce::Rectangle<int> field, juce::Rectangle<int> area)
    {
        auto width = field.getWidth();

        for (const auto& item : items)
        {
            auto itemWidth = 0, itemHeight = 0;
            getLookAndFeel().getIdealPopupMenuItemSize (item.text, false, rowHeight, itemWidth, itemHeight);
            width = juce::jmax (width, itemWidth);
        }

        const auto wanted = juce::jmin (getNumRows(), maxVisibleRows) * rowHeight + 2 * borderWidth;
        const auto below = area.getBottom() - field.getBottom() - gapToField;
        const auto above = field.getY() - area.getY() - gapToField;
        opensUpwards = below < juce::jmin (wanted, comfortableRows * rowHeight) && above > below;
        const auto height = juce::jmin (wanted, opensUpwards ? above : below);
        width = juce::jmin (width, area.getWidth());

        finalBounds = { juce::jmin (field.getX(), area.getRight() - width),
                        opensUpwards ? field.getY() - gapToField - height : field.getBottom() + gapToField, width, height };
    }

    void showFrame (double now)
    {
        if (! started.has_value())
            started = now;

        if (shown < 1.0)
            unroll (juce::jlimit (0.0, 1.0, (now - *started) / theme::unrollSeconds));
    }

    /** The rows keep their place next to the field while the free edge moves away from it. */
    void unroll (double progress)
    {
        shown = progress;
        const auto eased = theme::easedOut (progress);
        const auto height = juce::jmax (2 * borderWidth, juce::roundToInt (eased * finalBounds.getHeight()));
        setBounds (opensUpwards ? finalBounds.withTop (finalBounds.getBottom() - height) : finalBounds.withHeight (height));
        rows.setTopLeftPosition (borderWidth, opensUpwards ? height - finalBounds.getHeight() + borderWidth : borderWidth);
    }

    /** The row may be in the middle of a mouse callback, so the list is destroyed later. */
    void finish (int row)
    {
        if (isFinished)
            return;

        isFinished = true;
        const auto item = juce::isPositiveAndBelow (row, items.size()) ? items[static_cast<size_t> (row)] : Item();
        juce::MessageManager::callAsync ([field = juce::Component::SafePointer<DropDown> (&owner), item]
        {
            if (field != nullptr)
                field->listFinished (item.id, item.text);
        });
    }

    void choose (int row)
    {
        if (juce::isPositiveAndBelow (row, items.size()) && items[static_cast<size_t> (row)].isEnabled)
            finish (row);
    }

    int getNumRows() override { return static_cast<int> (items.size()); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected) override
    {
        if (! juce::isPositiveAndBelow (row, items.size()))
            return;

        const auto& item = items[static_cast<size_t> (row)];
        getLookAndFeel().drawPopupMenuItem (g, { width, height }, false, item.isEnabled, isSelected, item.id != 0 && item.id == owner.getSelectedId(),
                                            false, item.text, {}, nullptr, nullptr);
    }

    juce::String getNameForRow (int row) override
    {
        return juce::isPositiveAndBelow (row, items.size()) ? items[static_cast<size_t> (row)].text : juce::String();
    }

    void listBoxItemClicked (int row, const juce::MouseEvent&) override { choose (row); }
    void returnKeyPressed (int row) override { choose (row); }

    DropDown& owner;
    std::vector<Item> items;
    juce::ListBox rows;
    juce::Rectangle<int> finalBounds;
    bool opensUpwards = false;
    bool isFinished = false;
    double shown = 0.0;
    std::optional<double> started;
    juce::VBlankAttachment frames;
};

DropDown::DropDown() = default;
DropDown::~DropDown() = default;

void DropDown::showPopup()
{
    if (! isEnabled() || list != nullptr)
        return;

    list = std::make_unique<List> (*this);
    list->open (layerFor (*this));
}

void DropDown::listFinished (int itemId, const juce::String& itemText)
{
    if (list == nullptr)
        return;

    const auto hadFocus = list->hasKeyboardFocus (true);

    if (list->isShowing() && theme::animationsAreEnabled())
        juce::Desktop::getInstance().getAnimator().fadeOut (list.get(), fadeOutMs);

    list.reset();
    hidePopup();

    if (hadFocus)
        grabKeyboardFocus();

    // The items may have changed while the list was open.
    if (itemId != 0 && getItemText (indexOfItemId (itemId)) == itemText)
        setSelectedId (itemId);
}

ProfileBox::ProfileBox()
{
    onChange = [this]
    {
        const auto index = getSelectedItemIndex();
        if (juce::isPositiveAndBelow (index, ids.size()) && onChoose)
        {
            const auto id = ids[index];
            onChoose (id);
        }
    };
}

void ProfileBox::refresh (const AppController& controller, const juce::String& selected, bool allowNone)
{
    setTitle (tr (Text::profile));
    setTextWhenNothingSelected (tr (Text::noProfile));
    juce::StringArray newIds, newNames;
    if (allowNone)
    {
        newIds.add ({});
        newNames.add (tr (Text::noProfile));
    }
    for (const auto& entry : controller.profiles())
    {
        newIds.add (entry.id);
        newNames.add (entry.name);
    }
    if (ids != newIds || names != newNames)
    {
        ids = std::move (newIds);
        names = std::move (newNames);
        clear (juce::dontSendNotification);
        addItemList (names, 1);
    }
    setSelectedItemIndex (ids.indexOf (selected), juce::dontSendNotification);
}
