#pragma once

#include "audio/ApplicationAudio.h"

namespace liveProfile { class Channel; }
namespace streamAudio
{
inline constexpr auto command = "--sfx-profile";
int host (const juce::StringArray&);
int watch (const ApplicationAudio::Rule&, liveProfile::Channel&, const std::function<bool (const ApplicationAudio::Reading&)>&);
}
