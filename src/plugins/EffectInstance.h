#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <memory>

/** What a profile stores about one position in the chain. */
struct EffectRecord
{
    juce::String id = juce::Uuid().toDashedString(); // of this position, not of the plugin
    juce::PluginDescription plugin;
    bool bypassed = false;

    /** Not loaded until the user asks for it, for example after a crash. */
    bool suspended = false;
    bool unloaded = false; // Deliberately unloaded while bypassed, independent of crash recovery.

    /** The last known state, exactly as the plugin produced it. It is kept even when the plugin
        is missing or refuses to load, so nothing is lost until the plugin returns. */
    juce::MemoryBlock state;

    /** Compare the state after loading. Set by the import and never stored. */
    bool verifyState = false;
};

/** One position in the live chain: the record plus the loaded plugin, if there is one. */
class EffectInstance final : private juce::AudioProcessorListener
{
public:
    enum class StateTransfer
    {
        unchecked,
        confirmed,  // the plugin returned exactly the state it was given
        unconfirmed,
        rejected    // the data was not passed to the plugin and is kept in the record
    };

    explicit EffectInstance (EffectRecord initial) : record (std::move (initial)) {}
    ~EffectInstance() override { unload(); }

    EffectRecord record;

    /** Why the plugin is not loaded. Empty when it is, or when it has not been tried yet. */
    juce::String problem;
    StateTransfer stateTransfer = StateTransfer::unchecked;

    void adopt (std::unique_ptr<juce::AudioPluginInstance> newPlugin)
    {
        unload();
        plugin = std::move (newPlugin);
        plugin->addListener (this);
        problem.clear();
    }

    void unload()
    {
        editorWindow.reset();

        if (plugin != nullptr)
            plugin->removeListener (this);

        plugin.reset();
    }

    /** Hands over the plugin, with its editor closed, for use at another position. */
    std::unique_ptr<juce::AudioPluginInstance> surrender()
    {
        editorWindow.reset();

        if (plugin != nullptr)
            plugin->removeListener (this);

        return std::move (plugin);
    }

    juce::AudioPluginInstance* processor() const noexcept { return plugin.get(); }
    bool isLoaded() const noexcept { return plugin != nullptr; }
    bool isAvailable() const noexcept { return isLoaded() || loadedInEngine; }
    bool loadedInEngine = false;
    bool stateEdited = false;

    /** The plugin has reported a change since the last call. Any thread may have caused it. */
    bool takeChanged() noexcept { return changed.exchange (false); }
    bool hasChanged() const noexcept { return changed.load(); }
    void markChanged() noexcept { changed.store (true); }

    /** The state right after loading when record.state was rejected. As long as the plugin still
        returns it, the rejected data is not overwritten. */
    juce::MemoryBlock factoryState;

    // The state returned by a freshly loaded plug-in can differ from the saved chunk.
    juce::MemoryBlock editorBaseline;
    bool refreshAfterClose = false;

    /** Belongs to the plugin and is destroyed before it. */
    std::unique_ptr<juce::Component> editorWindow;

private:
    // Plugins may call these on the audio thread, so they only set a flag.
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { markChanged(); }
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override { markChanged(); }

    std::unique_ptr<juce::AudioPluginInstance> plugin;
    std::atomic<bool> changed { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectInstance)
};
