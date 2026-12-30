#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>

/** Holds the plugin's own editor, or a plain list of its parameters if it has none. */
class EditorWindow final : public juce::DocumentWindow
{
public:
    EditorWindow (juce::AudioPluginInstance& plugin, const juce::String& title, std::function<void()> closed);
    ~EditorWindow() override;
    void showEditor (const juce::String& title);

private:
    void closeButtonPressed() override;
    void activeWindowStatusChanged() override;

    std::function<void()> onClosed;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EditorWindow)
};
