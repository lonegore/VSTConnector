#pragma once

#include "audio/StreamAudio.h"
#include "app/CaptureSetup.h"
#include "ui/DropDown.h"
#include "ui/Sheet.h"

class ApplicationSheet final : public Sheet, private juce::Timer
{
public:
    ApplicationSheet (AppController&, ApplicationAudio&, const juce::String& path = {});
    static juce::String describe (ApplicationAudio::Reading, const ApplicationAudio::Rule& = {});
    static bool isWarning (ApplicationAudio::Reading, const ApplicationAudio::Rule&);
    std::function<void (const juce::String&)> onSaved;
    std::function<void (std::function<void (bool)>)> onInstallDriver;
    std::function<std::optional<ApplicationAudio::State>()> checkDriver;
    std::function<CaptureSetup::StreamState (const juce::String&)> checkSfx;
    std::function<void (const juce::String&)> copyReport = juce::SystemClipboard::copyTextToClipboard;
    std::function<void (const juce::String&, std::function<void (streamAudio::OutputCheck)>)> probeSfx;
    std::function<bool (const juce::String&)> canEdit;
    std::function<bool (ApplicationAudio::Rule&)> beforeSave;
    void refresh() override;
    void resized() override;

private:
    void scan();
    void select (const juce::String&);
    void commit (bool erase);
    void changeSfx (CaptureSetup::Action);
    void showProbeResult (const streamAudio::OutputCheck&);
    void installSar();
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
    PushButton mixer, browse, save, remove, done, setup, disconnect, install, useSar, probe;
    PushButton copy;
    struct OutputProbe
    {
        ApplicationAudio::Rule rule;
        std::optional<streamAudio::OutputCheck> result;
    };
    std::optional<OutputProbe> outputProbe;
    IconButton reload { theme::Icon::refresh };
    TextLabel modeLabel;
    juce::String setupMessage, selectedOutput;
    CaptureSetup::Action setupAction = CaptureSetup::Action::streamOn;
    std::optional<CaptureSetup::Action> confirmingSfx;
    std::optional<ApplicationAudio::State> driverProblem;
    double nextDriverCheck = 0;
    unsigned probeGeneration = 0;
    bool downloading = false, installerOpen = false, downloadFailed = false;
    bool changing = false;
    std::unique_ptr<juce::FileChooser> chooser;
    bool failed = false, confirming = false;
};
