#pragma once

#include "ui/MainView.h"

/** The frame around MainView. The header replaces the title bar, but Snap, the system menu,
    moving and resizing remain those of Windows. */
class MainWindow final : public juce::DocumentWindow
{
public:
    explicit MainWindow (AppController& controller);
    ~MainWindow() override;

    /** The user wants the window gone. The program may continue in the tray. */
    std::function<void()> onCloseRequest;

    MainView& view() noexcept { return *mainView; }
    void showOnTop();

    /** Also frees the native window, so that nothing is left that could wake up the program. */
    void hide();
    bool isShown() const { return isVisible() && ! isMinimised(); }

    WindowControlKind findControlAtPoint (juce::Point<float> point) const override;

private:
    void closeButtonPressed() override { onCloseRequest(); }
    void visibilityChanged() override;
    void minimisationStateChanged (bool isMinimised) override;
    void resized() override;
    juce::BorderSize<int> getBorderThickness() const override { return {}; }
    juce::BorderSize<int> getContentComponentBorder() const override { return {}; }
    void updateMeters();

    AppController& controller;
    std::unique_ptr<MainView> mainView;
    juce::String stateWhenHidden;
};
