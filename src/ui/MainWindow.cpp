#include "ui/MainWindow.h"

MainWindow::MainWindow (AppController& appController)
    : DocumentWindow ("VST Connector", theme::background, DocumentWindow::allButtons, false), controller (appController),
      mainView (std::make_unique<MainView> (appController))
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (true, false);
    setResizeLimits (MainView::minimumWidth, MainView::minimumHeight, 8000, 8000);
    setContentNonOwned (mainView.get(), false);

    auto& header = mainView->header();
    header.onMinimise = [this] { setMinimised (true); };
    header.onMaximise = [this] { setFullScreen (! isFullScreen()); };
    header.onClose = [this] { onCloseRequest(); };

    const auto* screen = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    const auto space = screen != nullptr ? screen->userBounds.toNearestInt() : juce::Rectangle<int> (MainView::preferredWidth, MainView::preferredHeight);
    centreWithSize (juce::jmin (MainView::preferredWidth, space.getWidth()), juce::jmin (MainView::preferredHeight, space.getHeight()));
    stateWhenHidden = controller.appSettings().windowState;
}

MainWindow::~MainWindow()
{
    clearContentComponent();
}

void MainWindow::showOnTop()
{
    if (! isOnDesktop())
    {
        addToDesktop();
        restoreWindowStateFromString (stateWhenHidden);
    }

    setVisible (true);
    setMinimised (false);
    toFront (true);
}

void MainWindow::hide()
{
    stateWhenHidden = getWindowStateAsString();
    controller.setWindowState (stateWhenHidden);
    setVisible (false);
    removeFromDesktop();
}

juce::Component::WindowControlKind MainWindow::findControlAtPoint (juce::Point<float> point) const
{
    const auto& header = mainView->header();
    const auto position = header.getLocalPoint (this, point.roundToInt());
    return header.getLocalBounds().contains (position) ? header.controlAt (position) : WindowControlKind::client;
}

void MainWindow::visibilityChanged()
{
    DocumentWindow::visibilityChanged();
    updateMeters();
}

void MainWindow::minimisationStateChanged (bool isMinimised)
{
    DocumentWindow::minimisationStateChanged (isMinimised);
    updateMeters();
}

void MainWindow::updateMeters()
{
    if (mainView != nullptr)
        mainView->setShowing (isShown());
}

void MainWindow::resized()
{
    DocumentWindow::resized();

    if (mainView != nullptr)
        mainView->header().setMaximised (isFullScreen());
}
