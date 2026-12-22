#pragma once

#include "ui/CatalogPanel.h"
#include "ui/ChainPanel.h"
#include "ui/DevicePanels.h"
#include "ui/HeaderBar.h"
#include "ui/Sheet.h"
#include "ui/StatusBar.h"
#include "ui/Workspace.h"

/** The whole content of the main window. */
class MainView final : public juce::Component, public juce::DragAndDropContainer, private juce::ChangeListener, private juce::Timer
{
public:
    explicit MainView (AppController& controller);
    ~MainView() override;

    HeaderBar& header() noexcept { return headerBar; }
    CatalogPanel& catalog() noexcept { return catalogPanel; }
    Workspace& panels() noexcept { return workspace; }

    void openSheet (std::unique_ptr<Sheet> sheet);
    void openSettings();
    void openFolders();
    void openImport();
    void askForNewProfile();
    void askForProfileCopy();
    void askForProfileName();
    void askToDeleteProfile();

    /** The meters only run while somebody can see them. */
    void setShowing (bool isShowing);

    /** Shows the current model at once instead of with the next message. */
    void refresh();

    void resized() override;
    void paint (juce::Graphics& g) override;
    bool keyPressed (const juce::KeyPress& key) override;

    /** Receives the clicks on all components: one beside a list or a field lets go of it. */
    void mouseDown (const juce::MouseEvent& event) override;

    static constexpr int preferredWidth = 1180, preferredHeight = 698;
    static constexpr int minimumWidth = 960, minimumHeight = 524; // the audio panel fits without scrolling

private:
    /** Dims the window behind a sheet and keeps clicks away from it. */
    class Backdrop final : public juce::Component
    {
    public:
        std::function<void()> onClick;
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black.withAlpha (0.6f)); }
        void mouseUp (const juce::MouseEvent&) override { onClick(); }
    };

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override;
    void closeSheet();

    static constexpr int frame = 6; // between the window edge and the work area

    AppController& controller;
    HeaderBar headerBar;
    AudioPanel audioPanel;
    MonitorPanel monitorPanel;
    ChainPanel chainPanel;
    CatalogPanel catalogPanel;
    Workspace workspace;
    StatusBar statusBar;
    Backdrop backdrop;
    std::unique_ptr<Sheet> sheet;
    juce::Component::SafePointer<juce::Component> focusBeforeSheet;
    Tooltips tooltips { *this };
    juce::Image texture;
    double lastMeterTime = 0.0;
    int ticks = 0;
};
