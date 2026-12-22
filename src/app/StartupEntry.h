#pragma once

#include <juce_core/juce_core.h>

/** "Start with Windows": one shortcut in the user's startup folder.

    The shortcut is the only source of truth. It is created and removed on the user's request
    only, and shortcuts that belong to something else are never touched.
*/
class StartupEntry
{
public:
    static constexpr auto argument = "--autostart";

    StartupEntry (const juce::File& startupFolder, const juce::File& executable);

    /** The startup folder of the current user. */
    static juce::File userStartupFolder();

    bool isEnabled() const;

    /** The shortcut exists, but the user has switched it off in the Task Manager. */
    bool isDisabledByWindows() const;

    /** Changes the shortcut and checks the result. */
    juce::Result setEnabled (bool shouldBeEnabled);

private:
    /** Ours: our file name and argument. The folder may differ after the program was moved. */
    bool ownsShortcut() const;

    juce::File shortcut;
    juce::File executable;
};
