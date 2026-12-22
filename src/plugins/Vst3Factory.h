#pragma once

#include <juce_core/juce_core.h>

/** Call the returned task on a worker. Keep it alive on the message thread through creation
    of the JUCE instance so that the DLL and its cached factory stay loaded. */
std::function<void()> prepareVst3Factory (const juce::String& path);
