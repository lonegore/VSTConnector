#include "app/AppPaths.h"
#include "plugins/PluginCatalog.h"
#include "plugins/PluginHost.h"
#include "plugins/EffectChain.h"
#include "state/ProfileStore.h"
#include "audio/CableService.h"
#include "audio/ProfileEffects.h"
#include <avrt.h>

int cableService::runProfile (const juce::StringArray& args)
{
    if (args.size() != 5 || ! installed())
        return 1;
    const auto parentId = static_cast<DWORD> (args[1].getLargeIntValue());
    const auto session = static_cast<unsigned> (args[3].getLargeIntValue());
    sar::Handle parent (OpenProcess (SYNCHRONIZE, FALSE, parentId));
    if (! session || ! parent || parentId != currentHost())
        return 1;
    const auto paths = AppPaths::forCurrentUser();
    CableStore::List cables;
    if (CableStore::load (paths.cables(), cables) != CableStore::Status::loaded)
        return 1;
    const auto c = std::ranges::find (cables, args[2], &VirtualCable::id);
    if (c == cables.end() || ! c->enabled || c->isolatedProfile.isEmpty() || args[4] != c->isolatedProfile)
        return 1;
    auto link = Link::open (*c, process());
    if (! link || link->data->profile.requested != session)
        return 1;
    auto& block = link->data->profile;
    juce::ScopedJuceInitialiser_GUI gui;
    const auto format = c->range.selected();
    const auto frames = static_cast<int> (format.framesPerBlock (static_cast<unsigned> (c->bufferMs)));
    const auto width = static_cast<int> (c->downmix || format.count <= 2 ? 2 : format.count);
    ProfileEffects plugins;
    if (const auto error = plugins.load (paths, c->isolatedProfile, format.hz, frames, width)) return error;
    if (block.requested != session) return 6;
    auto& effects = plugins.effects;
    EffectChain stereo;
    stereo.prepare (frames);
    if (width == 2) stereo.setEffects (std::move (plugins.chain));
    juce::AudioBuffer<float> audio (width, frames);
    juce::MidiBuffer midi;
    DWORD task = 0;
    const auto priority = AvSetMmThreadCharacteristicsW (L"Pro Audio", &task);
    block.latency = plugins.latency;
    block.channels = static_cast<unsigned> (width);
    block.blockFrames = static_cast<unsigned> (frames);
    block.phase = sar::CableBlock::idle;
    block.ready = session;
    HANDLE handles[] { parent.get(), link->profileEvent.get() };
    while (! link->data->closed && block.requested == session)
    {
        block.heartbeat = GetTickCount64();
        const auto event = MsgWaitForMultipleObjects (2, handles, FALSE, 100, QS_ALLINPUT);
        if (event == WAIT_OBJECT_0 || event == WAIT_FAILED) break;
        if (event == WAIT_OBJECT_0 + 2)
        {
            MSG msg {};
            for (int i = 0; i < 32 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE); ++i)
            {
                TranslateMessage (&msg);
                DispatchMessageW (&msg);
            }
        }
        if (link->data->closed || ! block.accepts (session, width, frames)) break;
        unsigned queued = sar::CableBlock::queued;
        if (! block.phase.compare_exchange_strong (queued, sar::CableBlock::processing)) continue;
        if (block.token != session || block.requested != session)
        {
            block.phase = sar::CableBlock::queued;
            break;
        }
        const auto start = juce::Time::getHighResolutionTicks();
        for (int ch = 0; ch < width; ++ch)
            audio.copyFrom (ch, 0, block.samples[static_cast<size_t> (ch)].data(), frames);
        if (width == 2)
            stereo.process (audio);
        else
            for (auto& fx : effects)
            {
                midi.clear();
                fx->processBlock (audio, midi);
            }
        if (block.requested != session) break;
        for (int ch = 0; ch < width; ++ch)
            std::copy_n (audio.getReadPointer (ch), frames, block.samples[static_cast<size_t> (ch)].data());
        const auto load = static_cast<float> (juce::Time::highResolutionTicksToSeconds (
            juce::Time::getHighResolutionTicks() - start) * format.hz * 100 / frames);
        block.load = block.load * 0.95f + load * 0.05f;
        block.maximum = std::max (block.maximum.load(), load);
        block.phase = sar::CableBlock::answered;
    }
    if (priority) AvRevertMmThreadCharacteristics (priority);
    for (auto& fx : effects) fx->releaseResources();
    return 0;
}

int ProfileEffects::load (const AppPaths& paths, const juce::String& id, double rate, int frames, int width)
{
    Profile profile;
    juce::String error;
    if (ProfileStore (paths.profiles()).load (id, profile, error).failed() || profile.id != id)
        return 2;
    const auto catalog = PluginCatalog::load (paths.catalog());
    for (const auto& effect : profile.effects)
    {
        if (effect.bypassed || effect.unloaded) continue;
        const auto* found = catalog.resolve (effect.plugin);
        if (effect.suspended || ! found) return 3;
        auto plugin = host.create (*found, rate, frames, error, width);
        if (! plugin) return 4;
        plugin->prepareToPlay (rate, frames);
        if (! effect.state.isEmpty())
        {
            if (! PluginHost::isKnownState (found->pluginFormatName, effect.state)) return 5;
            plugin->setStateInformation (effect.state.getData(), static_cast<int> (effect.state.getSize()));
            plugin->reset();
        }
        if (width > 2 && (plugin->getTotalNumInputChannels() != width || plugin->getTotalNumOutputChannels() != width))
            return 4;
        latency += static_cast<unsigned> (std::max (0, plugin->getLatencySamples()));
        chain.push_back (plugin.get());
        effects.push_back (std::move (plugin));
    }
    return effects.empty() ? empty : 0;
}
