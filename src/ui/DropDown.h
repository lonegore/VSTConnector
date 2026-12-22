#pragma once

#include "ui/Theme.h"

/** A combo box whose list unrolls below the field, or above it if there is more room.

    The list lives inside the window and scrolls when it is long. The field stays visible.
*/
class DropDown : public juce::ComboBox
{
public:
    DropDown();
    ~DropDown() override;

    void showPopup() override;

private:
    class List;

    /** itemId is 0 if nothing was chosen. */
    void listFinished (int itemId, const juce::String& itemText);

    std::unique_ptr<List> list;
};
