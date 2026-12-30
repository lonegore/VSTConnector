#pragma once

#include "app/AppPaths.h"
#include "plugins/PluginHost.h"

// Isolated workers only. Only instantiate scanned plug-ins from the user's saved profile.
struct ProfileEffects
{
    static constexpr int empty = 6;
    PluginHost host;
    std::vector<std::unique_ptr<juce::AudioPluginInstance>> effects;
    std::vector<juce::AudioProcessor*> chain;
    unsigned latency = 0;
    int load (const AppPaths&, const juce::String& id, double rate, int frames, int width);
};
