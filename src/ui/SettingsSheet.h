#pragma once

#include "app/AppController.h"
#include "ui/DropDown.h"
#include "ui/Sheet.h"

/** Startup, audio channels and language. Every change applies immediately. */
class SettingsSheet final : public Sheet, private juce::Timer
{
public:
    explicit SettingsSheet (AppController& controller);

    /** Asks and then takes our effect out of all microphones. This sheet closes before. */
    std::function<void()> onDisableMicrophones;

    void refresh() override;
    void resized() override;

private:

    void fillChannels (juce::ComboBox& box, int channels, ChannelChoice chosen);
    void refreshUpdate();
    void timerCallback() override;

    AppController& controller;
    GroupPanel startupPanel, audioPanel, interfacePanel, aboutPanel;
    juce::ToggleButton withWindowsButton, minimisedButton, processingButton;
    TextLabel withWindowsHint { theme::secondaryText }, minimisedHint { theme::secondaryText }, processingHint { theme::secondaryText };
    TextLabel modeLabel, modeValue { theme::secondaryText }, inputLabel, outputLabel, languageLabel;
    DropDown inputBox, outputBox, languageBox;
    juce::ImageComponent logo;
    TextLabel versionLabel, authorLabel { theme::secondaryText };
    juce::HyperlinkButton authorLink { "Ayore", juce::URL ("https://github.com/lonegore") };
    struct ProjectLink final : juce::HyperlinkButton
    {
        using juce::HyperlinkButton::HyperlinkButton;
        void paintButton (juce::Graphics&, bool, bool) override;
    };
    ProjectLink projectLink { "GitHub", juce::URL ("https://github.com/lonegore/VSTConnector") };
    PushButton updateButton, downloadButton;
    updates::Status updateStatus = updates::Status::idle;
    updates::Release release;
    TextLabel aboutLabel { theme::secondaryText, juce::Justification::topLeft };
    PushButton folderButton { theme::Icon::folder }, microphonesButton, closeButton;
};
