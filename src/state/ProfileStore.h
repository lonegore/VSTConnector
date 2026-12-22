#pragma once

#include "plugins/EffectInstance.h"

#include <vector>

/** A named chain. Devices, mute and language are not part of it. */
struct Profile
{
    juce::String id = juce::Uuid().toDashedString();
    juce::String name;
    std::vector<EffectRecord> effects;
};

/** One JSON file per profile, so a damaged file cannot affect the others. */
class ProfileStore
{
public:
    struct Entry
    {
        juce::String id;
        juce::String name;
    };

    explicit ProfileStore (juce::File directory);

    /** All readable profiles, sorted by name. */
    std::vector<Entry> list() const;

    /** Falls back to the backup if the file is damaged; the message then says so. */
    juce::Result load (const juce::String& id, Profile& profile, juce::String& warning) const;
    juce::Result save (const Profile& profile) const;

    /** Moves the profile to the recycle bin. */
    juce::Result remove (const juce::String& id) const;

    juce::String uniqueName (const juce::String& wanted) const;

    static juce::String serialise (const Profile& profile);
    static juce::Result parse (const juce::String& text, Profile& profile);
    static juce::var encodeEffects (const std::vector<EffectRecord>& effects);
    static juce::Result decodeEffects (const juce::var& data, std::vector<EffectRecord>& effects);

private:
    juce::File fileFor (const juce::String& id) const;

    juce::File directory;
};
