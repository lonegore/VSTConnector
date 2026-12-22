#pragma once

#include <juce_core/juce_core.h>

/** A small local log. It never contains audio, plugin state or file contents.

    When the file reaches its limit it becomes log.old.txt, so at most two files exist.
    Must not be used on the audio thread.
*/
class Log
{
public:
    explicit Log (juce::File destination);

    void write (const juce::String& message);

private:
    static constexpr juce::int64 maxBytes = 512 * 1024;

    juce::CriticalSection lock;
    juce::File file;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Log)
};
