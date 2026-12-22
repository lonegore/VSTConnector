#pragma once

#include <juce_core/juce_core.h>

/** Separate shortcuts for the interface and enabled APO devices in the user's startup folder. */
class StartupEntry
{
public:
    static constexpr auto argument = "--autostart";
    static constexpr auto engineArgument = "--apo-engine";

    StartupEntry (const juce::File& startupFolder, const juce::File& executable, bool engine = false, const juce::File& testFolder = {});

    /** The startup folder of the current user. */
    static juce::File userStartupFolder();

    bool isEnabled() const;
    bool start() const { return executable.startAsProcess (arguments); }

    /** The shortcut exists, but the user has switched it off in the Task Manager. */
    bool isDisabledByWindows() const;

    /** Changes the shortcut and checks the result. */
    juce::Result setEnabled (bool shouldBeEnabled);

private:
    /** Ours: our file name and argument. The folder may differ after the program was moved. */
    bool ownsShortcut() const;

    juce::File shortcut;
    juce::File executable;
    juce::String arguments;
};
