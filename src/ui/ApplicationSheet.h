#pragma once

#include "audio/ApplicationAudio.h"
#include "app/CaptureSetup.h"
#include "ui/DropDown.h"
#include "ui/Sheet.h"

class ApplicationSheet final : public Sheet, private juce::Timer
{
public:
    ApplicationSheet (AppController&, ApplicationAudio&, const juce::String& path = {});
    static juce::String describe (ApplicationAudio::Reading, const juce::String& path = {});
    static void runSfx (const juce::String& output, CaptureSetup::Action, std::function<void (CaptureSetup::Outcome)>);
    std::function<void (const juce::String&)> onSaved;
    std::function<bool (const juce::String&)> canEdit;
    std::function<bool (ApplicationAudio::Rule&)> beforeSave;
    void refresh() override;
    void resized() override;

private:
    void scan();
    void select (const juce::String&);
    void commit (bool erase);
    void changeSfx (CaptureSetup::Action);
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
    PushButton mixer, browse, save, remove, done, setup, disconnect;
    IconButton reload { theme::Icon::refresh };
    TextLabel modeLabel;
    juce::String setupMessage, selectedOutput;
    CaptureSetup::Action setupAction = CaptureSetup::Action::streamOn;
    std::optional<CaptureSetup::Action> confirmingSfx;
    bool changing = false;
    std::unique_ptr<juce::FileChooser> chooser;
    bool failed = false, confirming = false;
};
