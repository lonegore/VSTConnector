#pragma once

#include <juce_core/juce_core.h>

namespace test
{

/** Runs the Windows message loop for a while, so that plugins, timers and async callbacks work. */
void pumpMessages (int milliseconds);

/** Runs the message loop until the condition holds. False after the timeout. */
bool pumpUntil (const std::function<bool()>& condition, int timeoutMs);

/** An empty directory with a space and Cyrillic letters in its name, removed at the end. */
class TemporaryFolder
{
public:
    TemporaryFolder();
    ~TemporaryFolder();

    juce::File path;

    JUCE_DECLARE_NON_COPYABLE (TemporaryFolder)
};

} // namespace test
