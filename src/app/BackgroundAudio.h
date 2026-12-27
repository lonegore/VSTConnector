#pragma once

#include "app/DirectRoutes.h"

/** Control channel only. Audio goes straight from CaptureHost in the engine to Windows Audio. */
class BackgroundAudio final : private juce::Timer
{
public:
    explicit BackgroundAudio (DirectRoutes&);
    ~BackgroundAudio() override;

    static AppController::Options testOptions (const juce::File& folder, const juce::File& executable);
    bool isEngine() const noexcept { return engine; }
    bool running() const;
    void refresh();
    void showMeters (bool visible);
    void updateControls (bool resetDropouts = false);
    bool setVoice (const juce::String&, VoiceSpeed::Options, bool reset);
    void updateOwnership (DirectRoute&);
    void edit (const juce::String& id, bool open);
    bool flush (bool closeEditors = false, bool stop = false);
    juce::Result write();

private:
    struct Channel;
    void timerCallback() override;
    void runEngine();
    void reload();
    void publish();
    void receive();
    bool readStates();
    void failed();

    DirectRoutes& routes;
    AppController& app;
    const bool engine;
    StartupEntry startup;
    std::unique_ptr<Channel> channel;
    bool requested = false;
    bool meters = false;
    juce::uint32 requestedAt = 0;
};
