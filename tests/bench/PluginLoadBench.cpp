// Times what a profile costs: creating, preparing, restoring and destroying each of its plugins.
//
//   vstc_load_bench <profile.vcprofile> [switch]    opens no audio device and writes nothing

#include "plugins/EffectRack.h"
#include "state/ProfileStore.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <iostream>

namespace
{

/** What the program does when the user changes the profile: the longest step is how long the window hangs. */
void switchProfiles (const std::vector<EffectRecord>& records)
{
    AudioEngine engine;
    EffectRack rack (engine);
    auto reordered = records;
    std::reverse (reordered.begin(), reordered.end());

    for (const auto& [name, chain] : { std::pair ("first load", records), std::pair ("same plugins, other order", reordered),
                                       std::pair ("back", records), std::pair ("empty profile", std::vector<EffectRecord>()), std::pair ("back", records) })
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        auto last = start, longest = 0.0;
        const auto endStep = [&]
        {
            const auto now = juce::Time::getMillisecondCounterHiRes();
            longest = juce::jmax (longest, now - last);
            last = now;
        };
        rack.setRecords (chain);
        endStep();

        while (rack.nextToLoad() != nullptr)
        {
            rack.loadNext();
            endStep();
        }

        const auto usable = juce::Time::getMillisecondCounterHiRes() - start;

        while (rack.discardSpare())
            endStep();

        std::cout << name << ": ready after " << juce::roundToInt (usable) << " ms, longest step " << juce::roundToInt (longest) << " ms, "
                  << rack.namesNotLoaded().size() << " not loaded" << std::endl;
    }
}

} // namespace

int main (int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI initialiser;
    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (juce::CharPointer_UTF8 (argc > 1 ? argv[1] : ""));
    Profile profile;
    juce::String warning;

    if (const auto result = ProfileStore (file.getParentDirectory()).load (file.getFileNameWithoutExtension(), profile, warning); result.failed())
    {
        std::cerr << result.getErrorMessage() << "\n";
        return 1;
    }

    if (argc > 2 && juce::String (argv[2]) == "switch")
    {
        switchProfiles (profile.effects);
        return 0;
    }

    PluginHost host;
    std::cout << "ms: load file, create, prepare, set state, get state, destroy\n";

    for (const auto* round : { "first", "second" })
    {
        std::vector<std::unique_ptr<juce::AudioPluginInstance>> plugins;
        std::vector<juce::String> lines;

        for (const auto& effect : profile.effects)
        {
            auto last = juce::Time::getMillisecondCounterHiRes();
            juce::String line, error;
            const auto lap = [&]
            {
                const auto now = juce::Time::getMillisecondCounterHiRes();
                line << juce::String (juce::roundToInt (now - last)).paddedLeft (' ', 7);
                last = now;
            };
            // Loading the file on its own shows how much of the creation is not the plugin's own work.
            const juce::File path (effect.plugin.fileOrIdentifier);
            const auto inner = path.getChildFile ("Contents/x86_64-win/" + path.getFileName());
            juce::DynamicLibrary library ((path.isDirectory() ? inner : path).getFullPathName());
            lap();
            auto plugin = host.create (effect.plugin, 48000.0, 480, error);
            lap();

            if (plugin != nullptr)
            {
                plugin->prepareToPlay (48000.0, 480);
                lap();
                plugin->setStateInformation (effect.state.getData(), static_cast<int> (effect.state.getSize()));
                lap();
                juce::MemoryBlock state;
                plugin->getStateInformation (state);
                lap();
            }

            lines.push_back (line);
            plugins.push_back (std::move (plugin));
        }

        std::cout << round << "\n";

        for (size_t index = 0; index < plugins.size(); ++index)
        {
            const auto start = juce::Time::getMillisecondCounterHiRes();
            plugins[index].reset();
            std::cout << lines[index] << juce::String (juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - start)).paddedLeft (' ', 7) << "  "
                      << profile.effects[index].plugin.name << std::endl;
        }
    }

    return 0;
}
