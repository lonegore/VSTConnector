#pragma once

#include <juce_core/juce_core.h>

/** Tracks an unfinished plugin operation within the current Windows sign-in. */
class SessionGuard
{
public:
    struct Interruption
    {
        juce::String stage;     // for example "loading"
        juce::String effectId;
        juce::String effectName;
    };

    explicit SessionGuard (juce::File marker);

    const std::optional<Interruption>& previousInterruption() const noexcept { return interruption; }

    /** Call before something that may take the process down. */
    void enter (const juce::String& stage, const juce::String& effectId, const juce::String& effectName);

    void settled() { marker.deleteFile(); }

private:
    juce::File marker;
    std::optional<Interruption> interruption;
};
