#pragma once

#include <juce_core/juce_core.h>

/** 64 lower-case hexadecimal digits. Empty if Windows cannot calculate it. */
juce::String sha256 (const juce::MemoryBlock& bytes);
