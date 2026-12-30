#pragma once

#include "audio/OutputFeed.h"
#include "audio/VoiceSpeed.h"
#include "state/Language.h"

#include <juce_core/juce_core.h>

#include <vector>
#include <map>

/** A device the user has chosen. The label is shown while the device is missing. */
struct DeviceChoice
{
    juce::String id;
    juce::String label;

    bool isSet() const { return id.isNotEmpty(); }
    bool operator== (const DeviceChoice&) const = default;
};

struct PluginFolder
{
    juce::String path;
    bool enabled = true;

    bool operator== (const PluginFolder&) const = default;
};

/** Everything that belongs to the program rather than to a profile. */
struct Settings
{
    Language language = Language::english;

    DeviceChoice input;
    DeviceChoice output;
    DeviceChoice monitor;
    DeviceChoice voiceInput, voiceOutput;
    ChannelChoice inputChannels = ChannelChoice::both;
    ChannelChoice outputChannels = ChannelChoice::both;
    int bufferFrames = 480;
    float monitorLevelDb = -18.0f;
    bool muted = false;
    // Empty key: virtual cable. The enabled switch lives only in the current audio session.
    std::map<juce::String, VoiceSpeed::Options> voices;
    juce::String voiceSource; // Empty until the first choice, then "cable" or an APO endpoint.
    juce::String voicePanelArrangement;
    VoiceSpeed::Options voice (const juce::String& source) const
    {
        const auto it = voices.find (source);
        return it == voices.end() ? VoiceSpeed::Options{} : it->second;
    }

    std::vector<PluginFolder> folders;
    juce::String activeProfileId;

    /** The route and profile the user has started by hand at least once. Unattended starts are
        only allowed for exactly this combination. Empty after a failure or a change of route. */
    juce::String confirmedStart;

    // Settings -> Startup. All off by default and independent of each other. "Start with Windows"
    // is not stored here: the shortcut in the startup folder is the only source of truth.
    bool startMinimised = false;
    bool startProcessing = false;

    bool trayHintShown = false;
    juce::String windowState;
    juce::String panelArrangement; // written by the Workspace; empty: the standard one
    juce::String directPanelArrangement;
    juce::StringArray directRowOrder; // Application paths interleaved with empty slots for devices in draft order.
    juce::String virtualCableArrangement;

    /** Identifies a route and profile for confirmedStart. */
    juce::String startSignature() const;

    /** First start: system language, existing standard folders. */
    static Settings defaults();
    static std::vector<PluginFolder> standardFolders();

    /** Missing file: defaults. Damaged file: the backup, then defaults; the warning explains. */
    static Settings load (const juce::File& file, juce::String& warning);
    juce::Result save (const juce::File& file) const;
};
