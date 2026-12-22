#pragma once

#include "app/AppController.h"

/** The icon next to the clock. A click shows the window, the right button opens the menu.

    Written directly for Windows: every JUCE window, even a hidden one, keeps a thread that wakes
    up with each frame of the monitor. In the tray the program should not do anything.
*/
class TrayIcon final : private juce::ChangeListener
{
public:
    explicit TrayIcon (AppController& controller, bool sessionEventsOnly = false);
    ~TrayIcon() override;

    std::function<void()> onClick;
    std::function<juce::PopupMenu()> makeMenu;

    /** Windows is shutting down or the user signs out. */
    std::function<void()> onSessionEnd;

    /** False if Windows does not show the icon, for example without a taskbar. */
    bool isAvailable();

    void showMessage (const juce::String& title, const juce::String& text);

private:
    struct Native;

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void refresh();
    void showMenu();

    AppController& controller;
    std::unique_ptr<Native> native;
    std::optional<AppController::Status> shownStatus;
    juce::String shownTooltip;

    JUCE_DECLARE_NON_COPYABLE (TrayIcon)
};
