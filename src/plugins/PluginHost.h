#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <memory>

/** Creates plugin instances of both supported formats.

    Lives on the message thread. Differences between VST2 and VST3 end here: the rest
    of the program only sees juce::AudioPluginInstance.
*/
class PluginHost
{
public:
    static constexpr auto vst2FormatName = "VST";
    static constexpr auto vst3FormatName = "VST3";

    PluginHost();

    /** Creates an instance with a mono or stereo main bus and its other buses switched off.
        Returns nullptr and fills in the error if the plugin cannot process a voice signal. */
    std::unique_ptr<juce::AudioPluginInstance> create (const juce::PluginDescription& description,
                                                       double sampleRateHz, int blockFrames, juce::String& error, int width = 2);

    /** Loads the module and lists every class it contains. This runs third-party code. */
    void describe (const juce::String& formatName, const juce::String& path,
                   juce::OwnedArray<juce::PluginDescription>& results);

    /** Checks the container around a saved state, before a plugin has to parse it. */
    static bool isKnownState (const juce::String& formatName, const juce::MemoryBlock& state);

    /** The name shown to the user: JUCE calls the VST2 format plain "VST". */
    static juce::String displayFormat (const juce::PluginDescription& description);

private:
    juce::AudioPluginFormat* findFormat (const juce::String& name) const;

    juce::AudioPluginFormatManager formats;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginHost)
};
