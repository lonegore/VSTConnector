#pragma once

#include "ui/CatalogPanel.h"
#include "ui/CablePage.h"
#include "ui/AsioPanel.h"
#include "ui/ChainPanel.h"
#include "ui/DevicePanels.h"
#include "ui/DirectPage.h"
#include "ui/HeaderBar.h"
#include "ui/Sheet.h"
#include "ui/StatusBar.h"
#include "ui/Workspace.h"
#include "ui/VoicePanel.h"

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
    bool canOpenSheet() const noexcept { return sheet == nullptr && ! cablePage.confirming(); }
    CablePage& virtualCablePage() noexcept { return cablePage; }
    void openVirtualDevices();
    void openSettings();
    void showDirectPage (bool show) { showPage (show ? AppController::Page::direct : AppController::Page::cable); }
    void showPage (AppController::Page);
    void openFolders();
    juce::PopupMenu profileCommands();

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
    void confirmApoChange (bool repair);
    ProfileStore::Entry selectedProfile() const;
    void saveProfile (bool asCopy);
    void askForNewProfile (std::vector<EffectRecord> effects = {});
    void positionPages();
    void finishPageTurn();
    bool showingApo() const;
    void updateMeterInput();

    static constexpr int frame = 6; // between the window edge and the work area

    AppController& controller;
    HeaderBar headerBar;
    struct Tab final : PushButton
    {
        void paintButton (juce::Graphics&, bool, bool) override;
    } cableTab, directTab, asioTab, voiceTab;
    juce::Component pages, cableViews, cableControls;
    PushButton virtualDevices { theme::Icon::chevronRight }, startButton, muteButton { theme::Icon::microphoneOff }, sound;
    CablePage cablePage;
    DirectPage directPage;
    AudioPanel audioPanel;
    MonitorPanel monitorPanel;
    ChainPanel chainPanel;
    CatalogPanel catalogPanel;
    Workspace workspace;
    AsioPanel asioPanel;
    ChainPanel asioChain;
    CatalogPanel asioCatalog;
    Workspace asioWorkspace;
    VoicePanel voicePanel;
    AppController::Page activePage = AppController::Page::cable;
    juce::VBlankAttachment pageFrames;
    double pagePosition = 0.0;
    double cablePosition = 0.0;
    StatusBar statusBar;
    Backdrop backdrop;
    std::unique_ptr<Sheet> sheet;
    juce::Component::SafePointer<juce::Component> focusBeforeSheet;
    Tooltips tooltips { *this };
    juce::Image texture;
    double lastMeterTime = 0.0;
    int ticks = 0;
};
