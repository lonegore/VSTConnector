#pragma once

#include "app/AppController.h"
#include "ui/Widgets.h"

/** The last message with the one action that helps. Invisible while there is none. */
class NoticeBox final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit NoticeBox (AppController& controller);

    void refresh();
    int heightFor (int width) const;
    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    int buttonWidth() const;
    juce::Rectangle<int> textArea (int width, int height) const;
    juce::AttributedString attributedText() const;

    AppController& controller;
    juce::String text;
    juce::Colour colour;
    PushButton actionButton;
    IconButton closeButton { theme::Icon::close };
};
