#pragma once

#include "audio/ApplicationAudio.h"
#include "ui/DropDown.h"
#include "ui/Sheet.h"

class ApplicationSheet final : public Sheet, private juce::Timer
{
public:
    ApplicationSheet (AppController&, ApplicationAudio&, const juce::String& path = {});
    static juce::String describe (ApplicationAudio::Reading, const juce::String& path = {});
    std::function<void (const juce::String&)> onSaved;
    std::function<bool (const juce::String&)> canEdit;
    std::function<bool (ApplicationAudio::Rule&)> beforeSave;
    void refresh() override;
    void resized() override;

private:
    void scan();
    void select (const juce::String&);
    void commit (bool erase);
    void changeSfx();
    void timerCallback() override;
    AppController& app;
    ApplicationAudio& audio;
    ApplicationAudio::Rule draft;
    juce::StringArray paths, ids;
    appOutputs::Sessions sessions;
    TextLabel step2, step3, sourceLabel, sourceInfo { theme::secondaryText }, outputLabel, profileLabel;
    TextLabel status, before, after;
    DropDown source, output, mode;
    ProfileBox profile;
    LevelMeter inputPeak, outputPeak;
    PushButton mixer, browse, save, remove, done, setup;
    IconButton reload { theme::Icon::refresh };
    TextLabel modeLabel;
    juce::String setupMessage, selectedOutput;
    bool detach = false, confirmingSfx = false, changing = false;
    std::unique_ptr<juce::FileChooser> chooser;
    bool failed = false, confirming = false;
};
