#pragma once

#include "app/AppController.h"

class MainView;

/** The menus that the window and the tray icon share. */
namespace menus
{

/** New, save as, rename, delete and import. Shows its dialogs in the view. */
juce::PopupMenu profileCommands (AppController& controller, MainView& view);

/** Everything that is useful without the window. showWindow must make the view visible. */
juce::PopupMenu tray (AppController& controller, MainView& view, const std::function<void()>& showWindow, const std::function<void()>& quit);

} // namespace menus
