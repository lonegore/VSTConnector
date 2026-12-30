#pragma once

#include "audio/ChainRunner.h"
#include "plugins/EffectInstance.h"
#include "plugins/PluginHost.h"

#include <functional>
#include <vector>

/** The live chain: loads and owns the plugins and hands the active ones to the audio engine.

    Message thread only. Startup can append a new processor. Changes affecting a live processor
    go through ChainRunner::editChain() so it is never modified while processing audio.
*/
class EffectRack
{
public:
    explicit EffectRack (ChainRunner& engine);
    ~EffectRack();

    /** Called around code that may crash: the stage and the effect, or nullptr when it is over. */
    std::function<void (const char* stage, const EffectInstance*)> onRiskyStage;

    /** An editor window was closed by the user. */
    std::function<void()> onEditorClosed;

    int size() const noexcept { return static_cast<int> (effects.size()); }
    const EffectInstance& operator[] (int index) const { return *effects[static_cast<size_t> (index)]; }
    int indexOf (const juce::String& id) const;

    /** Replaces the chain by unloaded positions. Load them one by one with loadNext().

        Creating a plugin can block the window for seconds, so the previous ones are kept as spares:
        loadNext() takes a matching one and only gives it the new state. */
    bool setRecords (std::vector<EffectRecord> records);

    /** The next position has a spare plugin, so loading it takes no noticeable time. */
    bool nextIsSpare() const;

    /** Destroys one plugin that no position has needed. False if there was none left. */
    bool discardSpare();

    /** The next position to load, or nullptr when everything has been tried. */
    EffectInstance* nextToLoad() const;
    void loadNext();

    /** Leaves a position unloaded until reload() is called for it. */
    void suspend (const juce::String& id);

    /** Load leaves bypass on. Live chains load on their usual queue, drafts on demand. */
    bool setUnloaded (const juce::String& id, bool unloaded, bool loadNow = false);

    /** Tries again to load a position that failed or was suspended, from the given plugin file. */
    void reload (const juce::String& id, const juce::PluginDescription& plugin);

    /** Adds a position without instantiating the plugin. */
    void insertRecord (EffectRecord record, int index);

    /** False, with an explanation, if the plugin does not load or the audio thread is stuck. */
    bool insert (const juce::PluginDescription& plugin, int index, juce::String& error);

    // These return false if a plugin is stuck in its audio callback. The chain is then unchanged.
    bool remove (const juce::String& id);
    bool move (const juce::String& id, int newIndex);
    bool setBypassed (const juce::String& id, bool bypassed);
    bool setAllBypassed (bool bypassed);
    bool isAllBypassed() const noexcept { return allBypassed; }

    /** Before the audio starts, or while the chain is being edited. */
    void prepare (double sampleRateHz, int blockFrames);

    /** Lets the plugins free what they only need while processing. The engine must be stopped. */
    void release();

    /** The sum over the plugins that process the signal. */
    int latencySamples() const;

    int activeCount() const;
    std::vector<juce::String> namesNotLoaded() const;

    void openEditor (const juce::String& id);
    bool openApplicationEditor (const juce::String& id);
    bool captureApplicationEditors (const std::function<void (const EffectRecord&)>& changed);
    void rememberApplicationState (const EffectRecord&);

    /** Some plugin has changed since its state was last captured. */
    bool hasUncapturedChanges() const;

    /** Makes the next capture ask every plugin, because not all of them report their changes. */
    void markAllChanged();

    /** Copies the current state of every loaded plugin into the records. The sound pauses for as
        long as the plugins need. True if any record has changed. */
    bool captureStates();

    std::vector<EffectRecord> records() const;

private:
    friend class BackgroundAudio;
    using Effects = std::vector<std::unique_ptr<EffectInstance>>;

    struct Spare
    {
        juce::PluginDescription description;
        std::unique_ptr<juce::AudioPluginInstance> plugin;
    };

    EffectInstance* find (const juce::String& id) const;
    std::vector<Spare>::const_iterator findSpare (const EffectRecord& record) const;
    std::unique_ptr<juce::AudioPluginInstance> takeSpare (const EffectRecord& record);
    void load (EffectInstance& effect);
    void restoreState (EffectInstance& effect);
    bool captureState (EffectInstance& effect);
    std::vector<juce::AudioProcessor*> activeProcessors() const;
    void risky (const char* stage, const EffectInstance* effect) const;

    /** Runs the edit while the audio thread is paused, then passes on the new chain. */
    template <typename Edit>
    bool change (Edit&& edit, int fadeFrames = 0);

    ChainRunner& engine;
    PluginHost host;
    Effects effects;
    std::vector<Spare> spares; // from the previous chain, never processing
    bool allBypassed = false;
    double sampleRateHz = 48000.0;
    int blockFrames = 480;
    bool prepared = false;

    JUCE_DECLARE_WEAK_REFERENCEABLE (EffectRack)
    JUCE_DECLARE_NON_COPYABLE (EffectRack)
};
