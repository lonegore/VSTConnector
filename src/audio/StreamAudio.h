#pragma once

#include "audio/ApplicationAudio.h"

namespace liveProfile { class Channel; }
namespace streamAudio
{
inline constexpr auto command = "--sfx-profile";
enum class Probe { ready, initialized, unmatched, noEvents, access, format, unavailable };
struct OutputCheck { Probe playback, communications; juce::String diagnostics; };
OutputCheck checkOutput (const juce::String& endpoint);
int host (const juce::StringArray&);
int watch (const ApplicationAudio::Rule&, liveProfile::Channel&, const std::function<bool (const ApplicationAudio::Reading&)>&);
}
