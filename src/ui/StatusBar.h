#pragma once

#include "app/AppController.h"
#include "ui/Widgets.h"

/** Audio mode, rate, buffer, plugin latency, dropouts and the language. */
class StatusBar final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit StatusBar (AppController& controller);

    std::function<void()> onDetails;

    void refresh (bool showDirect, bool asio = false, const class VoicePanel* voice = nullptr, bool virtualCable = false);
    void resized() override;
    void paint (juce::Graphics& g) override;
    void mouseUp (const juce::MouseEvent& event) override;

    static constexpr int height = 46;
    static juce::String timerResolution();

private:
    struct Item
    {
        juce::String label;
        juce::String value;
        bool isWarning = false;

        bool operator== (const Item&) const = default;
    };

    AppController& controller;
    std::vector<Item> items;
    juce::TextButton russianButton, englishButton;
    bool hasDetails = false;
};
