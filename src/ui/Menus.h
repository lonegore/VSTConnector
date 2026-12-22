#pragma once

#include "app/AppController.h"

class MainView;

/** The menus that the window and the tray icon share. */
namespace menus
{

/** Everything that is useful without the window. showWindow must make the view visible. */
juce::PopupMenu tray (AppController& controller, MainView& view, const std::function<void()>& showWindow, const std::function<void()>& quit);

} // namespace menus
