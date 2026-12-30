#pragma once

#include "ui/Widgets.h"

/** A dialog inside the main window. Escape or a click beside it closes it. */
class Sheet : public juce::Component
{
public:
    /** Called when the sheet wants to disappear. The owner destroys it afterwards. */
    std::function<void()> onClose;

    /** The model has changed. */
    virtual void refresh() = 0;

    /** Centred in the window, never larger than it. */
    void placeIn (juce::Rectangle<int> window);
    void fadeIn() { opening.start(); }

    void paint (juce::Graphics& g) override;
    bool keyPressed (const juce::KeyPress& key) override;

    /** False for a question that needs an answer. */
    virtual bool canBeDismissed() const { return true; }

protected:
    Sheet (int preferredWidth, int preferredHeight);

    void setHeading (const juce::String& text);
    void close();

    /** Below the heading, inside the margins. */
    juce::Rectangle<int> contentArea() const;

    static constexpr int margin = 20;

private:
    juce::String heading;
    int wantedWidth, wantedHeight;
    FadeIn opening { *this };
};
