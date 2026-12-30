#pragma once

#include "app/AppController.h"
#include "ui/DropDown.h"
#include "ui/Widgets.h"

void openRecordingDevices();

/** A list of audio devices that keeps showing the chosen one while it is disconnected. */
class DeviceBox final : public DropDown
{
public:
    /** Called when the user picks a device. */
    std::function<void (const Endpoint&)> onChoose;

    void show (const EndpointCatalog& catalog, EndpointDirection direction, const DeviceChoice& chosen, const juce::String& exceptId = {});

private:
    std::vector<Endpoint> shownDevices;
    juce::String shownLabels;
};

/** Input, output, buffer, start and mute. */
class AudioPanel final : public GroupPanel
{
public:
    explicit AudioPanel (AppController& controller);

    void refresh();
    void updateMeters (AudioEngine::Peaks peaks, double seconds);
    void resized() override;

    static constexpr int height = 358;

private:
    void refreshBufferSizes();

    AppController& controller;
    TextLabel inputLabel { theme::secondaryText }, outputLabel { theme::secondaryText }, rateLabel { theme::secondaryText },
        bufferLabel { theme::secondaryText };
    DeviceBox inputBox, outputBox;
    DropDown rateBox, bufferBox;
    std::vector<int> bufferSizes;
    LevelMeter inputMeter, outputMeter;
    PushButton startButton;
    PushButton muteButton { theme::Icon::microphoneOff };
};

/** Listening to the processed voice on a second device. */
class MonitorPanel final : public GroupPanel
{
public:
    explicit MonitorPanel (AppController& controller, std::function<const Endpoint*()> directInput = {});
    void useVoiceSource (bool useCable) { page = AppController::Page::voice; cable = useCable; }

    void refresh();
    void resized() override;

    static constexpr int height = 155;

private:
    AppController& controller;
    std::function<const Endpoint*()> directInput;
    bool cable = false;
    AppController::Page page = AppController::Page::cable;
    DeviceBox deviceBox;
    TrackSlider levelSlider;
    PushButton applyLevel;
    juce::String levelDevice;
    TextLabel levelLabel { theme::secondaryText, juce::Justification::centredRight };
    PushButton listenButton { theme::Icon::headphones };
};
