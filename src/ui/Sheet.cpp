#include "ui/Sheet.h"

Sheet::Sheet (int preferredWidth, int preferredHeight) : wantedWidth (preferredWidth), wantedHeight (preferredHeight)
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setFocusContainerType (FocusContainerType::keyboardFocusContainer);
}

void Sheet::setHeading (const juce::String& text)
{
    heading = text;
    setTitle (text);
    repaint();
}

void Sheet::placeIn (juce::Rectangle<int> window)
{
    setBounds (window.withSizeKeepingCentre (juce::jmin (wantedWidth, window.getWidth() - 40), juce::jmin (wantedHeight, window.getHeight() - 40)));
}

juce::Rectangle<int> Sheet::contentArea() const
{
    return getLocalBounds().reduced (margin).withTrimmedTop (34);
}

void Sheet::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
    g.setColour (theme::popupBorder);
    g.drawRect (getLocalBounds());
    g.setColour (theme::text);
    g.setFont (theme::font (17.0f, true));
    g.drawText (heading, getLocalBounds().reduced (margin, 14).removeFromTop (24), juce::Justification::centredLeft, true);
}

bool Sheet::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && canBeDismissed())
    {
        close();
        return true;
    }

    return false;
}

void Sheet::close()
{
    // The caller may be one of this sheet's own buttons.
    juce::MessageManager::callAsync ([self = juce::Component::SafePointer<Sheet> (this)]
    {
        if (self != nullptr && self->onClose)
            self->onClose();
    });
}
