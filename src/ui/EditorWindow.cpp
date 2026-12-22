#include "ui/EditorWindow.h"

#include "plugins/PluginHost.h"

EditorWindow::EditorWindow (juce::AudioPluginInstance& plugin, const juce::PluginDescription& description,
                            std::function<void()> closed)
    : DocumentWindow (description.name + "  (" + PluginHost::displayFormat (description) + ")", juce::Colour (0xff101010),
                      DocumentWindow::minimiseButton | DocumentWindow::closeButton),
      onClosed (std::move (closed))
{
    std::unique_ptr<juce::AudioProcessorEditor> editor (plugin.createEditorAndMakeActive());

    if (editor == nullptr)
        editor = std::make_unique<juce::GenericAudioProcessorEditor> (plugin);

    setUsingNativeTitleBar (true);
    setResizable (editor->isResizable(), false);
    setContentOwned (editor.release(), true);
    centreWithSize (getWidth(), getHeight());
    setVisible (true);
}

EditorWindow::~EditorWindow()
{
    clearContentComponent();
}

void EditorWindow::closeButtonPressed()
{
    setVisible (false);
    onClosed();
}
