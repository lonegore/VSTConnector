#pragma once

#include "plugins/BuiltinEffect.h"

namespace BuiltinPresets
{
// Set once at startup for both the main window and out-of-process editors.
inline juce::File file;
struct Entry
{
    juce::Uuid id;
    juce::String name;
    BuiltinEffect::Settings values;
    bool operator== (const Entry&) const = default;
};
using List = std::vector<Entry>;
bool decode (const juce::String&, List&);
bool load (List&);
juce::Result edit (const Entry* before, const Entry* after);
juce::String lockName (const juce::File&);
}
