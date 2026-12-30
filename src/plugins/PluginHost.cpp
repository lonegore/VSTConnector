#include "plugins/PluginHost.h"
#include "plugins/BuiltinEffect.h"

#include "app/Strings.h"

#include <cstring>

namespace
{

bool tryMainLayout (juce::AudioPluginInstance& plugin, const juce::AudioChannelSet& input,
                    const juce::AudioChannelSet& output, bool disableOtherBuses)
{
    auto layout = plugin.getBusesLayout();

    if (layout.inputBuses.isEmpty() || layout.outputBuses.isEmpty())
        return false;

    if (disableOtherBuses)
    {
        for (auto* buses : { &layout.inputBuses, &layout.outputBuses })
            for (auto& bus : *buses)
                bus = juce::AudioChannelSet::disabled();
    }

    layout.inputBuses.getReference (0) = input;
    layout.outputBuses.getReference (0) = output;

    return plugin.setBusesLayout (layout);
}

/** Prefers stereo and a disabled side-chain; settles for what the plugin insists on. */
bool negotiateVoiceLayout (juce::AudioPluginInstance& plugin)
{
    const auto mono = juce::AudioChannelSet::mono();
    const auto stereo = juce::AudioChannelSet::stereo();

    for (const auto disableOtherBuses : { true, false })
        for (const auto& [input, output] : { std::pair (stereo, stereo), std::pair (mono, mono), std::pair (mono, stereo) })
            if (tryMainLayout (plugin, input, output, disableOtherBuses))
                return true;

    const auto isMonoOrStereo = [] (int channels) { return channels == 1 || channels == 2; };
    return isMonoOrStereo (plugin.getMainBusNumInputChannels()) && isMonoOrStereo (plugin.getMainBusNumOutputChannels());
}

} // namespace

PluginHost::PluginHost()
{
    juce::addDefaultFormatsToManager (formats);
}

std::unique_ptr<juce::AudioPluginInstance> PluginHost::create (const juce::PluginDescription& description,
                                                               double sampleRateHz, int blockFrames, juce::String& error, int width)
{
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    if (description.pluginFormatName == BuiltinEffect::format)
    {
        if (BuiltinEffect::resolve (description))
            plugin = std::make_unique<BuiltinEffect> (BuiltinEffect::Kind (description.uniqueId));
    }
    else plugin = formats.createPluginInstance (description, sampleRateHz, blockFrames, error);

    if (plugin == nullptr)
        return nullptr;

    const auto layout = width == 6 ? juce::AudioChannelSet::create5point1() : juce::AudioChannelSet::create7point1();
    if (width > 2 ? ! tryMainLayout (*plugin, layout, layout, true) : ! negotiateVoiceLayout (*plugin))
    {
        error = tr (Text::pluginNotVoice);
        return nullptr;
    }

    return plugin;
}

void PluginHost::describe (const juce::String& formatName, const juce::String& path,
                           juce::OwnedArray<juce::PluginDescription>& results)
{
    if (auto* format = findFormat (formatName))
        format->findAllTypesForFile (results, path);
}

bool PluginHost::isKnownState (const juce::PluginDescription& description, const juce::MemoryBlock& state)
{
    const auto& formatName = description.pluginFormatName;
    if (formatName == BuiltinEffect::format) return BuiltinEffect::validState (description, state);
    // Both containers are written by JUCE's hosting code: an FXB/FXP file for VST2 and
    // binary XML for VST3.
    if (formatName == vst2FormatName)
        return state.getSize() > 8 && std::memcmp (state.getData(), "CcnK", 4) == 0;

    const auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), static_cast<int> (state.getSize()));
    return xml != nullptr && xml->hasTagName ("VST3PluginState");
}

juce::String PluginHost::displayFormat (const juce::PluginDescription& description)
{
    if (description.pluginFormatName == BuiltinEffect::format) return "DSP";
    return description.pluginFormatName == vst2FormatName ? "VST2" : description.pluginFormatName;
}

juce::AudioPluginFormat* PluginHost::findFormat (const juce::String& name) const
{
    for (auto* format : formats.getFormats())
        if (format->getName() == name)
            return format;

    return nullptr;
}
