#pragma once

#include <juce_core/juce_core.h>

/** Where the program keeps its data. Tests and --data-dir use a different root. */
struct AppPaths
{
    /** %APPDATA%\VST Connector */
    static AppPaths forCurrentUser();

    juce::File root;

    juce::File settings() const { return root.getChildFile ("settings.json"); }
    juce::File profiles() const { return root.getChildFile ("profiles"); }
    juce::File presets() const { return root.getChildFile ("effect-presets.json"); }
    juce::File directDrafts() const { return root.getChildFile ("apo-drafts.json"); }
    juce::File cables() const { return root.getChildFile ("cables.json"); }
    juce::File applications() const { return root.getChildFile ("applications.json"); }
    juce::File session() const { return root.getChildFile ("session.json"); }
    juce::File engineSession() const { return root.getChildFile ("apo-session.json"); }
    juce::File log() const { return root.getChildFile ("log.txt"); }

    /** Can be deleted at any time; a scan recreates it. */
    juce::File catalog() const { return root.getChildFile ("cache").getChildFile ("plugins.xml"); }
};
