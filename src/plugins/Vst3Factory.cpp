// JUCE's public async creation API still calls GetPluginFactory on the message thread.
// Keep access to the pinned JUCE version's private module cache confined to this file.
#include <juce_audio_processors/juce_audio_processors.cpp>

#include "plugins/Vst3Factory.h"

std::function<void()> prepareVst3Factory (const juce::String& path)
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (! juce::File::isAbsolutePath (path) || ! juce::File (path).exists())
        return {};

    juce::VST3PluginFormat format;
    if (! format.fileMightContainThisPluginType (path))
        return {};

    const auto files = juce::getLibraryPaths (format, path);
    if (files.size() != 1)
        return {};

    const juce::File file (files[0]);
    const auto previous = juce::File::getCurrentWorkingDirectory();
    file.getParentDirectory().setAsCurrentWorkingDirectory();
    auto handle = juce::RefCountedDllHandle::getHandle (file.getFullPathName());
    previous.setAsCurrentWorkingDirectory();

    // A module in use already has a factory. Only a new handle can be primed exclusively.
    if (handle->getReferenceCount() != 1)
        return {};

    return [handle] { handle->getPluginFactory(); };
}
