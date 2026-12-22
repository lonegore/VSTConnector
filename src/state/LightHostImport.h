#pragma once

#include "plugins/PluginCatalog.h"
#include "state/ProfileStore.h"

/** Reads the settings file of Light Host 1.2 and proposes a profile. It never writes to the file,
    never loads a plugin and never treats a path from the file as permission to load something. */
namespace lighthost
{

enum class StateStatus
{
    present,
    absent,
    damaged
};

struct Effect
{
    juce::PluginDescription original; // exactly as stored
    bool bypassed = false;
    bool hasOrder = false;
    juce::int64 order = 0;

    /** Several entries share one key, so state, order and bypass cannot be told apart. */
    bool keyConflict = false;

    StateStatus stateStatus = StateStatus::absent;
    juce::MemoryBlock state;
};

struct Chain
{
    std::vector<Effect> effects; // in playing order

    // Names only: a suggestion for the user, never applied automatically.
    juce::String inputDevice;
    juce::String outputDevice;
};

/** %APPDATA%\Light Host\Light Host.settings */
juce::File defaultSettingsFile();

/** Takes a consistent snapshot: reads twice and retries while another program is writing. */
juce::Result readStableText (const juce::File& file, juce::String& text);

juce::Result parse (const juce::String& text, Chain& chain);

enum class MatchStatus
{
    found,        // same plugin, same version
    otherVersion, // same plugin, different version: the user decides
    ambiguous,    // several installed files fit: the user decides
    missing
};

struct Match
{
    MatchStatus status = MatchStatus::missing;
    std::vector<juce::PluginDescription> candidates; // the best one first
};

/** Never proposes a different plugin or the other format. */
Match match (const Effect& effect, const PluginCatalog& catalog);

/** The record keeps the original description when no installed plugin was chosen. */
EffectRecord makeRecord (const Effect& effect, const juce::PluginDescription* chosen);

} // namespace lighthost
