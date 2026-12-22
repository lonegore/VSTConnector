#pragma once

#include "audio/EndpointCatalog.h"
#include "plugins/EffectInstance.h"
#include "state/Settings.h"

struct DirectDraft
{
    EndpointDirection direction;
    DeviceChoice device;
    juce::String sourceProfile;
    std::vector<EffectRecord> effects;
    bool bypassed = false;
    bool expanded = true;
    juce::String groupId;
    bool effectsOn = true;
    DeviceChoice moveTarget;
};

/** A missing file starts with the current microphone. An explicitly empty list stays empty. */
struct DirectDrafts
{
    enum class Status { missing, loaded, recovered, unreadable, unsupported };
    static Status load (const juce::File& file, std::vector<DirectDraft>& groups);
    static juce::Result save (const juce::File& file, const std::vector<DirectDraft>& groups, bool recovered);
};
