#include "ui/EditorWindow.h"

#include <windows.h>

EditorWindow::EditorWindow (juce::AudioPluginInstance& plugin, const juce::String& title,
                            std::function<void()> closed)
    : DocumentWindow (title, juce::Colour (0xff101010),
                      DocumentWindow::minimiseButton | DocumentWindow::closeButton),
      onClosed (std::move (closed))
{
    // The device editor may run in the background audio process.
    const auto host = GetForegroundWindow();
    RECT bounds {};
    wchar_t caption[64] {};
    const bool overHost = host && GetWindowTextW (host, caption, 64) && juce::String (caption) == "VST Connector"
                          && ! IsIconic (host) && GetWindowRect (host, &bounds);
    std::unique_ptr<juce::AudioProcessorEditor> editor (plugin.createEditorAndMakeActive());

    if (editor == nullptr)
        editor = std::make_unique<juce::GenericAudioProcessorEditor> (plugin);

    setUsingNativeTitleBar (false);
    setTitleBarHeight (34);
    setResizable (editor->isResizable(), false);
    setContentOwned (editor.release(), true);
    activeWindowStatusChanged();
    if (overHost)
    {
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        const auto centre = displays.physicalToLogical (juce::Point<float> (static_cast<float> (bounds.left + bounds.right) * 0.5f,
                                                                            static_cast<float> (bounds.top + bounds.bottom) * 0.5f));
        auto area = getBounds().withCentre (centre.roundToInt());
        if (const auto* screen = displays.getDisplayForPoint (centre))
            area = area.constrainedWithin (screen->userBounds.toNearestInt());
        setTopLeftPosition (area.getPosition());
    }
    else centreWithSize (getWidth(), getHeight());
}

EditorWindow::~EditorWindow()
{
    clearContentComponent();
}

void EditorWindow::showEditor (const juce::String& title)
{
    setName (title);
    setVisible (true);
    setMinimised (false);
    toFront (true);
    const auto handle = static_cast<HWND> (getWindowHandle());
    if (handle && GetForegroundWindow() != handle)
        SetForegroundWindow (handle);
    if (handle && GetForegroundWindow() == handle && ! hasKeyboardFocus (true))
        getContentComponent()->grabKeyboardFocus();
}

void EditorWindow::activeWindowStatusChanged()
{
    DocumentWindow::activeWindowStatusChanged();
    // Windows accepts caption clicks even while JUCE considers the plugin window inactive.
    for (auto* button : { getMinimiseButton(), getCloseButton() })
        if (button) button->setEnabled (true);
}

void EditorWindow::closeButtonPressed()
{
    setVisible (false);
    onClosed();
}
