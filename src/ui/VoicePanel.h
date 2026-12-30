#pragma once

#include "ui/DevicePanels.h"
#include "ui/NoticeBox.h"
#include "ui/Workspace.h"

class DirectRoute;

class VoicePanel final : public juce::Component
{
public:
    explicit VoicePanel (AppController&);
    std::function<void()> onSpeedChanged;
    bool usesApo() const { return sourceId.isNotEmpty(); }
    DirectRoute* selected() const;
    AppController::Status effectStatus() const;
    juce::String speedText() const { return speedValue.getText(); }
    juce::String delayText() const { return delayValue.getText(); }
    bool cancelDrag() { return workspace.cancelDrag(); }
    void refresh();
    void updateMeter (double seconds);
    void resized() override { workspace.setBounds (getLocalBounds()); }

private:
    struct Section final : GroupPanel
    {
        explicit Section (VoicePanel& panel) : owner (panel) {}
        void resized() override { owner.layoutSection (*this); }
        VoicePanel& owner;
    };
    void layoutSection (Section&);
    void updateControls();
    void updateStatus();
    AppController& app;
    juce::String sourceId;
    juce::StringArray ids;
    Section controls { *this }, signal { *this };
    MonitorPanel monitor;
    Workspace workspace;
    NoticeBox notice;
    DropDown source;
    DeviceBox input, output;
    TextLabel inputLabel { theme::secondaryText }, outputLabel { theme::secondaryText };
    TextLabel sourceLabel { theme::secondaryText }, speedLabel, hint { theme::secondaryText }, limitLabel, sensitivityLabel;
    TextLabel speedValue { theme::accent, juce::Justification::centredRight },
              limitValue { theme::text, juce::Justification::centredRight },
              sensitivityValue { theme::text, juce::Justification::centredRight };
    TrackSlider speed, limit, sensitivity;
    PushButton enable { theme::Icon::power }, clear, mute { theme::Icon::microphoneOff };
    LevelMeter meter;
    TextLabel status, delayLabel { theme::secondaryText }, delayValue { theme::text, juce::Justification::centredRight };
    double delayFraction = 0;
    juce::ProgressBar delayBar { delayFraction };
};
