#pragma once

#include "ui/Widgets.h"

/** A combo box whose list unrolls below the field, or above it if there is more room.

    The list lives inside the window and scrolls when it is long. The field stays visible.
*/
class DropDown : public juce::ComboBox
{
public:
    DropDown();
    ~DropDown() override;

    void showPopup() override;
    std::function<void()> onReselect;
    // Commands in a popup don't change the selected value of the field.
    struct Action
    {
        juce::String label;
        std::function<void()> invoke;
        std::function<bool()> hasSignal;
        std::function<bool()> checked;
        juce::String status;
    };
    std::function<std::vector<Action>()> extraActions;
    class ActionButton;

private:
    class List;

    /** itemId is 0 if nothing was chosen. */
    void listFinished (int itemId, const juce::String& itemText, bool fromKeyboard);

    std::unique_ptr<List> list;
};

class DropDown::ActionButton final : public PushButton
{
public:
    explicit ActionButton (theme::Icon);
    ~ActionButton() override;
    std::function<std::vector<Action>()> actions;

private:
    friend class List;
    std::unique_ptr<List> list;
};

/** Device chains may keep their own settings without a named profile. */
class ProfileBox final : public DropDown
{
public:
    ProfileBox();
    void refresh (const class AppController&, const juce::String& selected, bool allowNone);
    std::function<void (const juce::String&)> onChoose;

private:
    juce::StringArray ids, names;
};
