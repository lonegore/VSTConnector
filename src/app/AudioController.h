#pragma once

#include "audio/AudioEngine.h"
#include "plugins/EffectRack.h"
#include "state/Settings.h"

/** Everything the user can do with the sound: devices, buffer, start, stop, mute and listening.

    It owns no plugins and shows nothing. Results describe what went wrong in the user's language.
*/
class AudioController
{
public:
    AudioController (Settings& settings, AudioEngine& engine, EndpointCatalog& endpoints, EffectRack& rack);

    /** What the chosen devices offer. Empty formats mean that a device is missing. */
    struct Route
    {
        EndpointFormat input;
        EndpointFormat output;
        std::vector<int> bufferSizes;
    };

    const Route& route() const noexcept { return currentRoute; }

    /** Queries the devices again, for example after one has been plugged in. */
    void refreshRoute();
    bool devicesAreReady() const;

    /** The chosen devices that are not present, for messages. */
    juce::String missingDevices() const;

    juce::Result start();

    /** False if a plugin hangs. Nothing has changed then. */
    bool stop();
    bool isRunning() const noexcept { return engine.isOpen(); }

    // Another device means another destination for the voice: the sound stops.
    juce::Result chooseInput (const Endpoint& endpoint);
    juce::Result chooseOutput (const Endpoint& endpoint);

    // These keep the devices, so running audio continues. If the new value fails, the previous
    // one is restored and the result says so.
    juce::Result setBufferFrames (int frames);
    juce::Result setChannels (ChannelChoice input, ChannelChoice output);

    void setMuted (bool muted);

    /** Silences the outputs while the chain is incomplete. Independent of the user's mute. */
    void setHeld (bool held);

    juce::Result startListening (const juce::String& directInput = {});
    void stopListening() { engine.stopMonitor(); }
    bool isListening() const noexcept { return engine.isMonitorOpen(); }
    void chooseMonitor (const Endpoint& endpoint);
    void setMonitorLevel (float decibels);

    /** Stops what has ended by itself. Call regularly. */
    struct Problems
    {
        juce::Result main = juce::Result::ok();
        juce::Result monitor = juce::Result::ok();
    };

    Problems collectProblems();

private:
    juce::Result applyWhileRunning (const Settings& previous);
    void applyMute() noexcept { applyMute (engine.monitoredInput()); }
    void applyMute (const juce::String& directInput) noexcept
    {
        // A deferred cable profile can stay on hold for the entire APO session.
        engine.setMuted (settings.muted || held, settings.muted || (held && directInput.isEmpty()));
    }

    Settings& settings;
    AudioEngine& engine;
    EndpointCatalog& endpoints;
    EffectRack& rack;
    Route currentRoute;
    bool held = false;
};
