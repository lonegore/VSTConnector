#include "app/Log.h"

Log::Log (juce::File destination) : file (std::move (destination))
{
    file.getParentDirectory().createDirectory();
}

void Log::write (const juce::String& message)
{
    const juce::ScopedLock scope (lock);

    if (file.getSize() > maxBytes)
        file.moveFileTo (file.getSiblingFile (file.getFileNameWithoutExtension() + ".old.txt"));

    file.appendText (juce::Time::getCurrentTime().toISO8601 (true) + "  " + message + "\r\n", false, false, nullptr);
}
