#pragma once

#include "app/AppPaths.h"
#include "audio/SarHandle.h"
#include "plugins/EffectRack.h"
#include "plugins/PluginCatalog.h"
#include "ui/Theme.h"

namespace liveProfile
{
// Per row. Only controls and VST state are shared, never audio or the observer's handles.
struct Controls;
class Channel
{
public:
    Channel (const juce::String& name, bool create);
    explicit Channel (HANDLE inherited);
    ~Channel();
    HANDLE handle() const { return mapping.get(); }
    explicit operator bool() const { return data != nullptr; }
    bool bypass (const juce::String& id, bool value);
    bool unload (const juce::String& id, bool value);
    bool apply (const EffectRecord& effect);
    bool open (const juce::String& id, DWORD host);
    bool collect (std::vector<EffectRecord>&, bool flush);
    bool changed() const;
    DWORD editing() const;
    bool failed() const;

private:
    friend class Host;
    sar::Handle mapping;
    Controls* data = nullptr;
    unsigned collected = 0;
};

class Host
{
public:
    Host (ChainRunner&, Channel&);
    bool load (const AppPaths&, const juce::String& profile, int frames);
    void update();
    void reset();
    bool empty() const { return rack.size() == 0; }
    void release();

private:
    bool ensureLoaded (int index);
    void capture();
    ChainRunner& engine;
    Controls& controls;
    theme::LookAndFeel look;
    EffectRack rack;
    PluginCatalog catalog;
    std::vector<juce::uint64> keys;
    std::vector<unsigned> applied;
    unsigned revision = 0, captured = 0;
};
}
