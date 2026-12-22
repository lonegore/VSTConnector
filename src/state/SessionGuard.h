#pragma once

#include <juce_core/juce_core.h>

/** Notices that the previous run did not end properly.

    The marker names the last stage that was entered. That is a hint for the user, not proof
    that the named plugin caused the crash.
*/
class SessionGuard
{
public:
    struct Interruption
    {
        juce::String stage;     // for example "loading"
        juce::String effectId;  // may be empty
        juce::String effectName;
    };

    explicit SessionGuard (juce::File marker);

    /** Empty after a clean exit. */
    const std::optional<Interruption>& previousInterruption() const noexcept { return interruption; }

    /** Call before something that may take the process down. */
    void enter (const juce::String& stage, const juce::String& effectId = {}, const juce::String& effectName = {});

    /** The program is running normally; a later crash no longer points at an effect. */
    void settled() { enter ("running"); }

    void finishedCleanly();

private:
    juce::File marker;
    std::optional<Interruption> interruption;
};
