#include "plugins/EffectRack.h"

#include "app/Strings.h"
#include "plugins/PluginHost.h"
#include "plugins/BuiltinEffect.h"
#include "plugins/PluginCatalog.h"
#include "ui/EditorWindow.h"

#include <algorithm>

EffectRack::EffectRack (ChainRunner& audioEngine) : engine (audioEngine) {}

EffectRack::~EffectRack()
{
    jassert (! engine.isProcessing());
}

template <typename Edit>
bool EffectRack::change (Edit&& edit, int fadeFrames)
{
    return engine.editChain ([this, &edit, fadeFrames] (EffectChain& chain)
    {
        edit();
        chain.setEffects (activeProcessors(), engine.isStartingChain() ? effects.size() : 0, fadeFrames);
    });
}

std::vector<juce::AudioProcessor*> EffectRack::activeProcessors() const
{
    std::vector<juce::AudioProcessor*> processors;

    if (! allBypassed)
        for (const auto& effect : effects)
            if (effect->isLoaded() && ! effect->record.bypassed)
                processors.push_back (effect->processor());

    return processors;
}

EffectInstance* EffectRack::find (const juce::String& id) const
{
    const auto index = indexOf (id);
    return index < 0 ? nullptr : effects[static_cast<size_t> (index)].get();
}

int EffectRack::indexOf (const juce::String& id) const
{
    const auto found = std::find_if (effects.begin(), effects.end(), [&id] (const auto& effect) { return effect->record.id == id; });
    return found == effects.end() ? -1 : static_cast<int> (found - effects.begin());
}

bool EffectRack::setRecords (std::vector<EffectRecord> records)
{
    Effects next;

    for (auto& record : records)
        next.push_back (std::make_unique<EffectInstance> (std::move (record)));

    if (! change ([this, &next] { std::swap (effects, next); }))
        return false;

    for (const auto& previous : next)
        if (previous->isLoaded())
            spares.push_back ({ previous->record.plugin, previous->surrender() });

    return true;
}

std::vector<EffectRack::Spare>::const_iterator EffectRack::findSpare (const EffectRecord& record) const
{
    // Without a state to load, a used plugin would keep the settings of the other profile.
    if (record.state.isEmpty() || ! PluginHost::isKnownState (record.plugin, record.state))
        return spares.end();

    return std::find_if (spares.begin(), spares.end(), [&wanted = record.plugin] (const Spare& spare)
    {
        return spare.description.isDuplicateOf (wanted) && spare.description.pluginFormatName == wanted.pluginFormatName;
    });
}

std::unique_ptr<juce::AudioPluginInstance> EffectRack::takeSpare (const EffectRecord& record)
{
    const auto found = findSpare (record);

    if (found == spares.end())
        return nullptr;

    const auto position = spares.begin() + (found - spares.cbegin());
    auto plugin = std::move (position->plugin);
    spares.erase (position);

    // Nothing of the old sound may be left, and the format may have changed meanwhile.
    plugin->releaseResources();
    return plugin;
}

bool EffectRack::nextIsSpare() const
{
    const auto* next = nextToLoad();
    return next != nullptr && findSpare (next->record) != spares.end();
}

bool EffectRack::discardSpare()
{
    if (spares.empty())
        return false;

    spares.pop_back();
    return true;
}

EffectInstance* EffectRack::nextToLoad() const
{
    const bool activeFirst = engine.isStartingChain() && ! allBypassed;
    EffectInstance* deferred = nullptr;
    for (const auto& effect : effects)
    {
        if (effect->isLoaded() || effect->problem.isNotEmpty() || effect->record.suspended || effect->record.unloaded)
            continue;
        if (! activeFirst || ! effect->record.bypassed)
            return effect.get();
        if (! deferred)
            deferred = effect.get();
    }
    return deferred;
}

void EffectRack::loadNext()
{
    if (auto* next = nextToLoad())
        load (*next);
}

void EffectRack::suspend (const juce::String& id)
{
    if (auto* effect = find (id); effect != nullptr && ! effect->isLoaded() && ! effect->record.unloaded)
        effect->record.suspended = true;
}

bool EffectRack::setUnloaded (const juce::String& id, bool unloaded, bool loadNow)
{
    auto* effect = find (id);
    if (! effect || ! effect->record.bypassed || effect->record.suspended || effect->record.unloaded == unloaded)
        return false;

    // Bypass has already detached this processor. Keep the rest of the chain running.
    if (unloaded && effect->isLoaded())
    {
        effect->editorWindow.reset();
        captureState (*effect);
        effect->unload();
    }
    effect->record.unloaded = unloaded;
    effect->problem.clear();
    if (! unloaded && loadNow)
        load (*effect);
    return true;
}

void EffectRack::reload (const juce::String& id, const juce::PluginDescription& plugin)
{
    if (auto* effect = find (id); effect != nullptr && ! effect->isLoaded())
    {
        effect->record.plugin = plugin;
        effect->record.suspended = false;
        effect->record.unloaded = false;
        effect->problem.clear();
        load (*effect);
    }
}

void EffectRack::load (EffectInstance& effect)
{
    risky ("loading", &effect);
    const auto& description = effect.record.plugin;
    juce::String error;
    auto plugin = takeSpare (effect.record);

    if (plugin == nullptr && (BuiltinEffect::resolve (description)
        || (juce::File::isAbsolutePath (description.fileOrIdentifier) && juce::File (description.fileOrIdentifier).exists())))
        plugin = host.create (description, sampleRateHz, blockFrames, error);

    if (plugin == nullptr)
    {
        effect.problem = error.isNotEmpty() ? tr (Text::pluginRefused, { error }) : tr (Text::pluginFileMissing);
    }
    else
    {
        // Some plugins only report their latency and accept a state once they are prepared.
        plugin->prepareToPlay (sampleRateHz, blockFrames);
        effect.adopt (std::move (plugin));
        restoreState (effect);

        if (! prepared)
            effect.processor()->releaseResources();

        // A later stream will prepare and publish the whole loaded prefix. If it is already
        // running, append only at the end: an insertion before a live effect is a normal edit.
        const auto starting = engine.isStartingChain();
        bool connected = allBypassed || effect.record.bypassed || (starting && ! prepared);
        if (! connected && starting)
        {
            const auto last = std::find_if (effects.rbegin(), effects.rend(), [] (const auto& item)
                { return item->isLoaded() && ! item->record.bypassed; });
            connected = last != effects.rend() && last->get() == &effect
                     && engine.append (*effect.processor(), static_cast<int> (sampleRateHz * SignalPath::fadeSeconds));
        }
        if (! connected && ! change ([] {}))
        {
            effect.unload();
            effect.problem = tr (Text::pluginStuck);
        }
    }

    risky (nullptr, nullptr);
}

void EffectRack::restoreState (EffectInstance& effect)
{
    auto& processor = *effect.processor();
    const auto& state = effect.record.state;
    effect.stateTransfer = EffectInstance::StateTransfer::unchecked;
    effect.factoryState.reset();

    if (! state.isEmpty())
    {
        if (PluginHost::isKnownState (effect.record.plugin, state))
        {
            processor.setStateInformation (state.getData(), static_cast<int> (state.getSize()));

            // If the stream started first, VST3 activation used factory settings. Re-arm it
            // with the restored state before connecting it, just as when leaving bypass.
            if (prepared && ! allBypassed && ! effect.record.bypassed && effect.record.plugin.pluginFormatName == PluginHost::vst3FormatName)
                processor.reset();

            if (effect.record.verifyState)
            {
                juce::MemoryBlock returned;
                processor.getStateInformation (returned);
                effect.stateTransfer = returned == state ? EffectInstance::StateTransfer::confirmed
                                                         : EffectInstance::StateTransfer::unconfirmed;
            }
        }
        else if (auto parameters = juce::AudioProcessor::getXmlFromBinary (state.getData(), static_cast<int> (state.getSize()));
                 effect.record.plugin.pluginFormatName == PluginHost::vst2FormatName && parameters && parameters->hasTagName ("EqualizerParameters"))
        {
            std::vector<std::pair<juce::AudioProcessorParameter*, float>> changes;
            for (auto* entry : parameters->getChildIterator())
            {
                juce::AudioProcessorParameter* match = nullptr;
                for (auto* parameter : processor.getParameters())
                    if (parameter->getName (256) == entry->getStringAttribute ("name"))
                    {
                        if (match)
                        {
                            match = nullptr;
                            break;
                        }
                        match = parameter;
                    }
                const auto value = static_cast<float> (entry->getDoubleAttribute ("value", -1));
                if (! match || ! std::isfinite (value) || value < 0 || value > 1)
                {
                    effect.stateTransfer = EffectInstance::StateTransfer::rejected;
                    processor.getStateInformation (effect.factoryState);
                    effect.record.bypassed = true;
                    effect.problem = tr (Text::apoParametersFailed);
                    effect.takeChanged();
                    return;
                }
                changes.emplace_back (match, value);
            }
            for (const auto& [parameter, value] : changes)
                parameter->setValueNotifyingHost (value);
        }
        else
        {
            effect.stateTransfer = EffectInstance::StateTransfer::rejected;
            processor.getStateInformation (effect.factoryState);
        }
    }

    // Loading a state reports parameter changes, which are not edits by the user.
    effect.takeChanged();
}

void EffectRack::insertRecord (EffectRecord record, int index)
{
    const auto position = effects.begin() + juce::jlimit (0, size(), index);
    effects.insert (position, std::make_unique<EffectInstance> (std::move (record)));
}

bool EffectRack::insert (const juce::PluginDescription& plugin, int index, juce::String& error)
{
    EffectRecord record;
    record.plugin = plugin;
    const auto id = record.id;
    insertRecord (std::move (record), index);
    auto& effect = *find (id);
    load (effect);

    if (effect.isLoaded())
    {
        effect.markChanged(); // its first state still has to be captured
        return true;
    }

    error = effect.problem;
    effects.erase (effects.begin() + indexOf (id));
    return false;
}

bool EffectRack::remove (const juce::String& id)
{
    const auto index = indexOf (id);

    if (index < 0)
        return true;

    std::unique_ptr<EffectInstance> removed;
    return change ([this, index, &removed]
    {
        removed = std::move (effects[static_cast<size_t> (index)]);
        effects.erase (effects.begin() + index);
    });
}

bool EffectRack::move (const juce::String& id, int newIndex)
{
    const auto from = indexOf (id);
    const auto to = juce::jlimit (0, juce::jmax (0, size() - 1), newIndex);

    if (from < 0 || from == to)
        return true;

    return change ([this, from, to]
    {
        const auto first = effects.begin();

        if (from < to)
            std::rotate (first + from, first + from + 1, first + to + 1);
        else
            std::rotate (first + to, first + from, first + from + 1);
    });
}

bool EffectRack::setBypassed (const juce::String& id, bool bypassed)
{
    auto* effect = find (id);

    if (effect == nullptr || effect->record.bypassed == bypassed)
        return true;

    return change ([this, effect, bypassed]
    {
        effect->record.bypassed = bypassed;
        if (! bypassed)
            effect->record.unloaded = false;

        // Old echoes must not come back when the effect returns.
        if (! bypassed && prepared && effect->isLoaded())
            effect->processor()->reset();
    });
}

bool EffectRack::setAllBypassed (bool bypassed)
{
    if (allBypassed == bypassed)
        return true;

    return change ([this, bypassed]
    {
        allBypassed = bypassed;

        if (! bypassed && prepared)
            for (auto* processor : activeProcessors())
                processor->reset();
    });
}

void EffectRack::prepare (double newSampleRateHz, int newBlockFrames)
{
    sampleRateHz = newSampleRateHz;
    blockFrames = newBlockFrames;
    prepared = true;

    change ([this]
    {
        // JUCE checks the old format before reconfiguring an active VST3.
        for (const auto& effect : effects)
            if (effect->isLoaded())
                effect->processor()->prepareToPlay (sampleRateHz, blockFrames);
    }, engine.isStartingChain() ? static_cast<int> (sampleRateHz * SignalPath::fadeSeconds) : 0);
}

void EffectRack::release()
{
    jassert (! engine.isProcessing());

    if (prepared)
        for (const auto& effect : effects)
            if (effect->isLoaded())
                effect->processor()->releaseResources();

    prepared = false;
}

int EffectRack::latencySamples() const
{
    auto total = 0;

    for (const auto* processor : activeProcessors())
        total += juce::jmax (0, processor->getLatencySamples());

    return total;
}

int EffectRack::activeCount() const
{
    return static_cast<int> (activeProcessors().size());
}

std::vector<juce::String> EffectRack::namesNotLoaded() const
{
    std::vector<juce::String> names;

    // A bypassed effect is not needed for the sound the user expects.
    for (const auto& effect : effects)
        if (! effect->isLoaded() && ! effect->record.bypassed)
            names.push_back (effect->record.plugin.name);

    return names;
}

void EffectRack::rememberApplicationState (const EffectRecord& record)
{
    if (auto* fx = find (record.id); fx && fx->record.state != record.state)
    {
        // Keep the open editor intact, but never save its old state over a shared update.
        if (fx->editorWindow) fx->refreshAfterClose = true;
        else if (fx->isLoaded() && ! change ([fx] { fx->unload(); })) return;
        fx->record.state = record.state;
        fx->record.verifyState = record.verifyState;
    }
}

bool EffectRack::openApplicationEditor (const juce::String& id)
{
    auto* effect = find (id);
    if (! effect || ! effect->isLoaded()) return false;
    if (! effect->editorWindow && ! engine.editChain ([&] (EffectChain&)
        {
            effect->editorBaseline.reset();
            effect->processor()->getStateInformation (effect->editorBaseline);
            effect->takeChanged();
        })) return false;
    openEditor (id);
    return effect->editorWindow != nullptr;
}

bool EffectRack::captureApplicationEditors (const std::function<void (const EffectRecord&)>& changed)
{
    // Meter notifications from other live processors are not profile edits.
    if (std::ranges::none_of (effects, [] (const auto& fx) { return fx->editorWindow || ! fx->editorBaseline.isEmpty(); }))
        return true;
    std::vector<EffectInstance*> edited;
    if (! engine.editChain ([&] (EffectChain&)
        {
            for (auto& fx : effects)
            {
                if (! fx->isLoaded() || (! fx->editorWindow && fx->editorBaseline.isEmpty())) continue;
                juce::MemoryBlock state;
                fx->processor()->getStateInformation (state);
                fx->takeChanged();
                if (! state.isEmpty() && state != fx->editorBaseline)
                {
                    fx->record.state = std::move (state);
                    fx->record.verifyState = false;
                    fx->stateEdited = true;
                    if (fx->editorWindow) fx->editorBaseline = fx->record.state;
                    edited.push_back (fx.get());
                }
                if (! fx->editorWindow) fx->editorBaseline.reset();
            }
        })) return false;
    for (auto* fx : edited) changed (fx->record);
    for (auto& fx : effects)
        if (fx->refreshAfterClose && ! fx->editorWindow)
        {
            if (! change ([&] { fx->unload(); })) return false;
            fx->refreshAfterClose = false;
        }
    return true;
}

void EffectRack::openEditor (const juce::String& id)
{
    auto* effect = find (id);

    if (effect == nullptr || ! effect->isLoaded())
        return;

    const auto title = displayName (effect->record.plugin);
    if (effect->editorWindow == nullptr)
    {
        risky ("editor", effect);
        effect->editorWindow = std::make_unique<EditorWindow> (*effect->processor(), title,
                                                               [this, id, self = juce::WeakReference<EffectRack> (this)]
        {
            // The window is still handling its close button, so it is destroyed later.
            juce::MessageManager::callAsync ([this, id, self]
            {
                if (self == nullptr)
                    return;

                if (auto* closed = find (id))
                {
                    closed->editorWindow.reset();
                    closed->markChanged(); // not every plugin reports its changes
                }

                if (onEditorClosed)
                    onEditorClosed();
            });
        });
        risky (nullptr, nullptr);
    }

    static_cast<EditorWindow&> (*effect->editorWindow).showEditor (title);
}

void EffectRack::markAllChanged()
{
    for (const auto& effect : effects)
        effect->markChanged();
}

bool EffectRack::hasUncapturedChanges() const
{
    return std::any_of (effects.begin(), effects.end(), [] (const auto& effect) { return effect->isLoaded() && effect->hasChanged(); });
}

bool EffectRack::captureStates()
{
    auto anyChanged = false;

    // Only a plugin that is processing has to be paused.
    engine.editChain ([this, &anyChanged] (EffectChain&)
    {
        for (const auto& effect : effects)
            if (effect->isLoaded() && (effect->hasChanged() || effect->editorWindow != nullptr))
                anyChanged = captureState (*effect) || anyChanged;
    });

    return anyChanged;
}

bool EffectRack::captureState (EffectInstance& effect)
{
    juce::MemoryBlock state;
    effect.processor()->getStateInformation (state);
    effect.takeChanged();

    if (state.isEmpty() || state == effect.record.state || (! effect.factoryState.isEmpty() && state == effect.factoryState))
        return false;

    effect.record.state = std::move (state);
    effect.stateEdited = true;
    effect.record.verifyState = false;
    effect.factoryState.reset();
    return true;
}

std::vector<EffectRecord> EffectRack::records() const
{
    std::vector<EffectRecord> result;

    for (const auto& effect : effects)
        result.push_back (effect->record);

    return result;
}

void EffectRack::risky (const char* stage, const EffectInstance* effect) const
{
    if (onRiskyStage)
        onRiskyStage (stage, effect);
}
