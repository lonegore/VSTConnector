#pragma once

#include <juce_core/juce_core.h>

/** Replaces a file so that a crash or a full disk leaves either the old or the new version.

    The text goes to a temporary file next to the target, is flushed, read back and compared, and
    then swapped in by the file system. The previous version is kept as "<name>.bak".
*/
juce::Result writeFileAtomically (const juce::File& target, const juce::String& text);

juce::File backupOf (const juce::File& target);
