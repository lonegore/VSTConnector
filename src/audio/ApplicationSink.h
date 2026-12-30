#pragma once

#include <juce_core/juce_core.h>

// A render-only SAR endpoint. No recording device, Listen, or access to the mix.
class ApplicationSink
{
public:
    ApplicationSink (const juce::String& path, const juce::String& output);
    ~ApplicationSink();
    juce::String endpoint (const juce::String& output) const;
    static juce::String nameFor (const juce::String& path)
    {
        return "VST Connector - " + juce::File (path).getFileNameWithoutExtension().substring (0, 22);
    }

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
