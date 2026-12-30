#pragma once

#include "app/AsioRoute.h"
#include "ui/DevicePanels.h"
#include "ui/Sheet.h"

class AsioPanel final : public GroupPanel
{
public:
    explicit AsioPanel (AppController&);
    void refresh();
    void updateMeters (double seconds);
    void resized() override;
    static constexpr int height = 514;
    std::function<void()> onReport;

private:
    void apply();
    AppController& app;
    AsioRoute& route;
    TextLabel driverLabel, inputLabel, outputLabel, rateLabel, bufferLabel, sendLabel;
    DropDown driver, input, output, rate, buffer, send;
    TextLabel levelLabel { theme::secondaryText }, levelValue { theme::secondaryText, juce::Justification::centredRight };
    TrackSlider level;
    PushButton applyLevel;
    juce::String levelDestination;
    juce::StringArray destinations;
    LevelMeter inMeter, outMeter;
    PushButton start, mute { theme::Icon::microphoneOff }, panel, report;
    IconButton refreshButton { theme::Icon::refresh };
};

class AsioDetails final : public Sheet
{
public:
    explicit AsioDetails (const AsioRoute&);
    void refresh() override;
    void resized() override;
private:
    const AsioRoute& route;
    TextLabel hint { theme::secondaryText }, details;
    PushButton copy, done;
};
