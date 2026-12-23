#pragma once

#include "app/AppController.h"
#include "ui/Widgets.h"

/** The last message with the one action that helps. Invisible while there is none. */
class NoticeBox final : public juce::Component, public juce::SettableTooltipClient
{
public:
    NoticeBox (AppController& controller, AppController::Page page);
    std::function<void (int serial)> onRecoverAudio;

    void refresh();
    void placeAtBottom (juce::Rectangle<int>& area);
    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    bool animate (double share);
    int heightFor (int width) const;
    int buttonWidth() const;
    juce::Rectangle<int> textArea (int width, int height) const;
    juce::AttributedString attributedText() const;

    AppController& controller;
    const AppController::Page page;
    juce::String text;
    juce::Colour colour;
    PushButton actionButton;
    IconButton closeButton { theme::Icon::close };
    bool showing = false;
    double percent = 0;
    RowMotion motion { *this, [this] (double, double share) { return animate (share); } };
};
