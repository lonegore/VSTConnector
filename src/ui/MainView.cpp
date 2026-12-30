#include "ui/MainView.h"
#include "ui/ApplicationSheet.h"

#include "app/Strings.h"
#include "ui/FoldersSheet.h"
#include "ui/ImportSheet.h"
#include "ui/SettingsSheet.h"
#include "ui/SmallSheets.h"
#include "ui/CableTools.h"

namespace
{

constexpr int meterRateHz = 25;
constexpr int deviceMeterRateHz = 50;
constexpr int statusRateHz = 2;
constexpr double pageTurnSeconds = 0.50;
constexpr int tabLineHeight = 2;

double tabPosition (AppController::Page page)
{
    return std::max (0, static_cast<int> (page) - 1); // Both cable views share the first tab.
}

/** A barely visible dot grid for the work area. */
juce::Image makeTexture()
{
    juce::Image image (juce::Image::RGB, 4, 4, false, juce::SoftwareImageType());
    juce::Graphics g (image);
    g.fillAll (theme::workArea);
    g.setColour (juce::Colour (0xff0b0b0b));
    g.fillRect (0, 0, 1, 2);
    g.fillRect (2, 2, 1, 2);
    return image;
}

/** Clears the selection of every list that was not clicked on one of its rows. */
void deselectListsBeside (const juce::MouseEvent& event, juce::Component& parent)
{
    for (auto* child : parent.getChildren())
    {
        if (auto* list = dynamic_cast<juce::ListBox*> (child))
        {
            const auto position = event.getEventRelativeTo (list).getPosition();
            const auto isInside = list == event.originalComponent || list->isParentOf (event.originalComponent);

            if (! isInside || list->getRowContainingPosition (position.x, position.y) < 0)
                list->deselectAllRows();
        }
        else
        {
            deselectListsBeside (event, *child);
        }
    }
}

/** Buttons may act on the selected row, and a scroll bar only moves the view. */
bool leavesSelectionAlone (const juce::Component* clicked)
{
    for (; clicked != nullptr; clicked = clicked->getParentComponent())
        if (dynamic_cast<const juce::Button*> (clicked) != nullptr || dynamic_cast<const juce::ScrollBar*> (clicked) != nullptr)
            return true;

    return false;
}

} // namespace

void MainView::Tab::paintButton (juce::Graphics& g, bool over, bool down)
{
    if (over || down || hasKeyboardFocus (true))
    {
        g.setColour (theme::hoverBottom);
        g.fillRect (getLocalBounds().withTrimmedBottom (tabLineHeight));
    }
    g.setColour (getToggleState() ? theme::accent : theme::secondaryText);
    g.setFont (theme::font (14.0f, getToggleState()));
    g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred);
}

MainView::MainView (AppController& appController)
    : controller (appController), headerBar (appController), cablePage (appController),
      directPage (appController, appController.directRoutes()), audioPanel (appController), monitorPanel (appController),
      chainPanel (appController), catalogPanel (appController),
      workspace ({ { &audioPanel, "audio", 296, AudioPanel::height, false },
                     { &monitorPanel, "monitoring", 296, MonitorPanel::height, false },
                     { &chainPanel, "chain", 0, 240, true },
                     { &catalogPanel, "plugins", 306, 240, true } },
                 "audio,monitoring|chain|plugins"),
      asioPanel (appController), asioChain (appController, appController.asioRoute(), AppController::Page::asio),
      asioCatalog (appController),
      asioWorkspace ({ { &asioPanel, "asio", 316, AsioPanel::height, false },
                       { &asioChain, "chain", 0, 240, true },
                       { &asioCatalog, "plugins", 306, 240, true } }, "asio|chain|plugins"),
      voicePanel (appController), statusBar (appController), texture (makeTexture())
{
    setOpaque (true);
    setWantsKeyboardFocus (true);

    for (auto* child : std::initializer_list<juce::Component*> { &headerBar, &cableTab, &directTab, &asioTab, &voiceTab, &pages, &statusBar })
        addAndMakeVisible (child);

    pages.addAndMakeVisible (cableViews);
    cableViews.addAndMakeVisible (workspace);
    cableViews.addAndMakeVisible (cableControls);
    for (auto* button : { &virtualDevices, &startButton, &muteButton, &sound })
        cableControls.addAndMakeVisible (button);
    startButton.onClick = [this] { controller.toggleRunning(); };
    muteButton.onClick = [this] { controller.setMuted (! controller.appSettings().muted); };
    sound.onClick = openRecordingDevices;
    cableViews.addChildComponent (cablePage);
    cablePage.onEditor = [this] (std::unique_ptr<Sheet> editor) { openSheet (std::move (editor)); };
    cablePage.onTools = [this] (size_t selected)
    {
        auto tools = std::make_unique<CableTools> (controller, selected);
        tools->onApoChange = [this] (bool repair) { confirmApoChange (repair); };
        tools->onInstallDriver = [page = juce::Component::SafePointer<CablePage> (&cablePage)]
        {
            if (page) { page->visit(); page->downloadDriver(); }
        };
        openSheet (std::move (tools));
    };
    pages.addChildComponent (directPage);
    pages.addChildComponent (asioWorkspace);
    pages.addChildComponent (voicePanel);
    virtualDevices.onClick = [this] { openVirtualDevices(); };
    cablePage.back.onClick = [this] { showDirectPage (false); };
    voiceTab.onClick = [this] { showPage (AppController::Page::voice); };
    voicePanel.onSpeedChanged = [this]
    {
        if (voiceTab.getToggleState())
            statusBar.refresh (false, false, &voicePanel);
    };
    cableTab.setToggleState (true, juce::dontSendNotification);
    cableTab.onClick = [this] { showDirectPage (false); };
    directTab.onClick = [this] { showDirectPage (true); };
    asioTab.setButtonText ("ASIO");
    asioTab.onClick = [this] { showPage (AppController::Page::asio); };
    workspace.setArrangement (controller.appSettings().panelArrangement);
    workspace.onArranged = [this] { controller.setPanelArrangement (workspace.arrangement()); };
    addChildComponent (backdrop);
    headerBar.onSettings = [this] { openSettings(); };
    headerBar.onProfileChosen = [this] (const juce::String& id)
    {
        if (asioTab.getToggleState())
            controller.asioRoute().chooseProfile (id);
        else if (directTab.getToggleState())
            directPage.chooseProfile (id);
        else
            controller.switchProfile (id);
    };
    directPage.onProfileChanged = [this]
    {
        if (directTab.getToggleState())
            headerBar.refresh (&directPage);
    };
    headerBar.onProfilesMenu = [this] (juce::Component& button)
    {
        auto menu = profileCommands();
        menu.showMenuAsync (juce::PopupMenu::Options().withDeletionCheck (*this).withTargetComponent (button));
    };
    catalogPanel.onFolders = [this] { openFolders(); };
    catalogPanel.onAdd = [this] (const auto& plugin) { controller.addEffect (plugin, controller.chain().size()); };
    directPage.catalog().onFolders = catalogPanel.onFolders;
    asioCatalog.onFolders = catalogPanel.onFolders;
    asioCatalog.onAdd = [this] (const auto& plugin)
    {
        auto& route = controller.asioRoute();
        route.addEffect (plugin, route.chain().size());
    };
    asioPanel.onReport = [this] { openSheet (std::make_unique<AsioDetails> (controller.asioRoute())); };
    directPage.onNewProfile = [this] (auto effects) { askForNewProfile (std::move (effects)); };
    directPage.onApplications = [this] (ApplicationAudio& audio, const juce::String& path)
    {
        auto dialog = std::make_unique<ApplicationSheet> (controller, audio, path);
        dialog->onInstallDriver = [this] (auto finished)
        {
            cablePage.visit();
            cablePage.downloadDriver (std::move (finished));
        };
        dialog->canEdit = [this] (const auto& exe) { return directPage.canEditApplication (exe); };
        dialog->beforeSave = [this] (auto& draft) { return directPage.flushApplication (draft); };
        dialog->onSaved = [this] (const auto& exe) { directPage.applicationsChanged (exe); };
        dialog->refresh();
        openSheet (std::move (dialog));
    };
    directPage.onQuestion = [this] (Text heading, const juce::String& question, Text confirmation, std::function<void()> accept)
    { openSheet (std::make_unique<QuestionSheet> (heading, question, confirmation, std::move (accept))); };
    statusBar.onDetails = [this]
    {
        if (voiceTab.getToggleState())
            return;
        if (asioTab.getToggleState())
            asioPanel.onReport();
        else
            openSheet (std::make_unique<DetailsSheet> (controller, activePage));
    };
    backdrop.onClick = [this]
    {
        if (sheet != nullptr && sheet->canBeDismissed())
            closeSheet();
    };

    addMouseListener (this, true);
    controller.addChangeListener (this);
    refresh();
}

MainView::~MainView()
{
    controller.directRoutes().showMeters (false);
    controller.removeChangeListener (this);
    removeMouseListener (this);
}

void MainView::showPage (AppController::Page page)
{
    if (page == activePage)
        return;

    workspace.cancelDrag();
    cablePage.cancelDrag();
    cablePage.resetMeters();
    if (cablePage.confirming())
        cablePage.escape();
    directPage.cancelDrag();
    asioWorkspace.cancelDrag();
    voicePanel.cancelDrag();
    activePage = page;
    const auto direct = page == AppController::Page::direct;
    const auto asio = page == AppController::Page::asio;
    const auto voice = page == AppController::Page::voice;
    const auto cable = page == AppController::Page::cable;
    const auto devices = page == AppController::Page::virtualCable;
    if (devices)
        cablePage.visit();
    cableTab.setToggleState (cable || devices, juce::dontSendNotification);
    voiceTab.setToggleState (voice, juce::dontSendNotification);
    directTab.setToggleState (direct, juce::dontSendNotification);
    asioTab.setToggleState (asio, juce::dontSendNotification);
    if (asio)
        controller.asioRoute().visit();
    if (direct)
        directPage.refresh (true);
    refresh();
    if (isTimerRunning())
        setShowing (true);
    const auto target = tabPosition (page);
    // Slide within Via cable without moving the tab underline or spilling into the next tab.
    const auto cableTarget = devices ? 1.0 : cable ? 0.0 : cablePosition;
    if (pagePosition >= 1.0)
        cablePosition = cableTarget;
    const auto distance = std::max (std::abs (target - pagePosition), std::abs (cableTarget - cablePosition));
    if (! isShowing() || ! getPeer() || ! theme::animationsAreEnabled() || distance == 0.0)
        return finishPageTurn();

    // Reversing mid-turn picks up at the current position.
    workspace.setVisible (cable || cablePosition < 1.0);
    cableControls.setVisible (workspace.isVisible());
    cablePage.setVisible (devices || cablePosition > 0.0);
    positionPages();
    directPage.setVisible (true);
    asioWorkspace.setVisible (true);
    voicePanel.setVisible (true);
    workspace.setInterceptsMouseClicks (cable, cable);
    cableControls.setInterceptsMouseClicks (cable, cable);
    cablePage.setInterceptsMouseClicks (devices, devices);
    voicePanel.setInterceptsMouseClicks (voice, voice);
    directPage.setInterceptsMouseClicks (direct, direct);
    asioWorkspace.setInterceptsMouseClicks (asio, asio);
    const auto duration = pageTurnSeconds * std::sqrt (distance);
    pageFrames = juce::VBlankAttachment (&pages, [this, from = pagePosition, cableFrom = cablePosition,
                                                 target, cableTarget, duration, page, start = 0.0] (double now) mutable
    {
        if (start == 0.0)
            start = now;
        const auto t = juce::jlimit (0.0, 1.0, (now - start) / duration);
        // Peak speed at one quarter of the turn, then coast to rest without overshooting.
        const auto remaining = juce::square (juce::square (1.0 - t)) * (1.0 + 4.0 * t);
        pagePosition = std::lerp (target, from, remaining);
        cablePosition = std::lerp (cableTarget, cableFrom, remaining);
        positionPages();
        if (t == 1.0)
            juce::MessageManager::callAsync ([self = SafePointer<MainView> (this), page, target, cableTarget]
            {
                if (self && self->activePage == page && self->pagePosition == target && self->cablePosition == cableTarget)
                    self->finishPageTurn();
            });
    });
}

void MainView::positionPages()
{
    const auto width = pages.getWidth();
    const auto x = -juce::roundToInt (pagePosition * width);
    cableViews.setTopLeftPosition (x, 0);
    const auto cableX = -juce::roundToInt (cablePosition * width);
    cableControls.setTopLeftPosition (cableX, 0);
    workspace.setTopLeftPosition (cableX, cableControls.getHeight());
    cablePage.setTopLeftPosition (cableX + width, 0);
    directPage.setTopLeftPosition (x + width, GroupPanel::titleOverhang - 6);
    asioWorkspace.setTopLeftPosition (x + 2 * width, 0);
    voicePanel.setTopLeftPosition (x + 3 * width, 0);
    repaint (cableTab.getBounds().getUnion (voiceTab.getBounds()).removeFromBottom (tabLineHeight));
}

void MainView::finishPageTurn()
{
    pageFrames = {};
    pagePosition = tabPosition (activePage);
    cablePosition = activePage == AppController::Page::virtualCable ? 1.0 : 0.0;
    positionPages();
    workspace.setVisible (activePage == AppController::Page::cable);
    cableControls.setVisible (workspace.isVisible());
    cablePage.setVisible (activePage == AppController::Page::virtualCable);
    directPage.setVisible (directTab.getToggleState());
    asioWorkspace.setVisible (asioTab.getToggleState());
    voicePanel.setVisible (voiceTab.getToggleState());
    for (auto* child : pages.getChildren())
        child->setInterceptsMouseClicks (true, true);
    for (auto* child : cableViews.getChildren())
        child->setInterceptsMouseClicks (true, true);
}

void MainView::refresh()
{
    if (activePage == AppController::Page::virtualCable)
        cablePage.refresh();
    voiceTab.setButtonText (tr (Text::voiceSpeed));
    const bool warn = controller.hasDefaultCable();
    const auto warning = warn ? tr (Text::cableDefaultsWarning) : juce::String();
    virtualDevices.setButtonText ((warn ? "! " : "") + tr (Text::virtualDevices));
    virtualDevices.setTooltip (warning);
    const auto status = controller.status();
    const auto isActive = status == AppController::Status::running || status == AppController::Status::muted
                       || status == AppController::Status::waiting;
    startButton.setButtonText (tr (isActive ? Text::stop : Text::start));
    muteButton.setButtonText (tr (controller.appSettings().muted ? Text::unmute : Text::mute));
    muteButton.setToggleState (controller.appSettings().muted, juce::dontSendNotification);
    sound.setButtonText (tr (Text::openSoundSettings));
    sound.setTooltip (tr (Text::cableSoundHint));
    cableTab.setButtonText ((warn ? "! " : "") + tr (Text::cableTab));
    cableTab.setTooltip (warning);
    directTab.setButtonText (tr (Text::directTab));
    if (directTab.getToggleState())
        directPage.refresh();
    audioPanel.refresh();
    monitorPanel.refresh();
    chainPanel.refresh();
    catalogPanel.refresh();
    if (asioTab.getToggleState())
    {
        asioPanel.refresh();
        asioChain.refresh();
        asioCatalog.refresh();
    }
    if (voiceTab.getToggleState())
        voicePanel.refresh();
    const auto* voice = voiceTab.getToggleState() ? &voicePanel : nullptr;
    const auto devices = activePage == AppController::Page::virtualCable;
    headerBar.refresh (directTab.getToggleState() ? &directPage : nullptr, asioTab.getToggleState(), voice, devices);
    updateMeterInput();
    statusBar.refresh (showingApo(), asioTab.getToggleState(), voice, devices);

    if (sheet != nullptr)
        sheet->refresh();
    else if (controller.safeStartOffer().has_value())
        openSheet (std::make_unique<SafeStartSheet> (controller));
}

bool MainView::showingApo() const
{
    return directTab.getToggleState() || (voiceTab.getToggleState() && voicePanel.usesApo());
}

void MainView::updateMeterInput()
{
    auto& routes = controller.directRoutes();
    const auto visible = isTimerRunning() && showingApo();
    routes.showMeters (visible || (isTimerRunning() && activePage == AppController::Page::virtualCable));
    if (visible)
        routes.updateMeterInput (directTab.getToggleState() ? directPage.selectedRoute() : voicePanel.selected());
}

void MainView::setShowing (bool isShowing)
{
    if (! isShowing)
    {
        stopTimer();
        updateMeterInput();
        cablePage.resetMeters();
        cablePage.cancelDrag();
        workspace.cancelDrag();
        directPage.cancelDrag();
        asioWorkspace.cancelDrag();
        voicePanel.cancelDrag();
        finishPageTurn();
        return;
    }

    controller.takePeaks(); // drops what has gathered while the window was hidden
    controller.takeVoicePeak();
    controller.asioRoute().inputPeak();
    controller.asioRoute().outputPeak();
    lastMeterTime = juce::Time::getMillisecondCounterHiRes();
    ticks = 0;
    startTimerHz (directTab.getToggleState() ? deviceMeterRateHz : meterRateHz);
    updateMeterInput();
}

void MainView::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounterHiRes();
    const auto seconds = (now - lastMeterTime) * 0.001;
    const auto direct = directTab.getToggleState();
    if (direct)
        directPage.updateMeters (seconds);
    else if (asioTab.getToggleState())
        asioPanel.updateMeters (seconds);
    else if (voiceTab.getToggleState())
        voicePanel.updateMeter (seconds);
    else if (activePage == AppController::Page::virtualCable)
        cablePage.updateMeters (seconds);
    else
        audioPanel.updateMeters (controller.takePeaks(), seconds);
    lastMeterTime = now;

    if (++ticks % ((direct ? deviceMeterRateHz : meterRateHz) / statusRateHz) == 0)
    {
        if (direct)
            directPage.updateMetrics();
        updateMeterInput();
        const auto* voice = voiceTab.getToggleState() ? &voicePanel : nullptr;
        if (voice)
            headerBar.showVoiceStatus (*voice);
        statusBar.refresh (showingApo(), asioTab.getToggleState(), voice, activePage == AppController::Page::virtualCable);
    }
}

void MainView::openSheet (std::unique_ptr<Sheet> newSheet)
{
    if (sheet == nullptr)
        focusBeforeSheet = juce::Component::getCurrentlyFocusedComponent();

    sheet = std::move (newSheet);
    sheet->onClose = [this] { closeSheet(); };
    backdrop.setVisible (true);
    addAndMakeVisible (*sheet);
    updateMeterInput();
    resized();
    sheet->fadeIn();

    if (isShowing())
        sheet->grabKeyboardFocus();
}

void MainView::closeSheet()
{
    sheet.reset();
    updateMeterInput();
    backdrop.setVisible (false);

    if (focusBeforeSheet != nullptr && focusBeforeSheet->isShowing())
        focusBeforeSheet->grabKeyboardFocus();
}

void MainView::openVirtualDevices()
{
    if (canOpenSheet())
        showPage (AppController::Page::virtualCable);
}

void MainView::confirmApoChange (bool repair)
{
    auto& routes = controller.directRoutes();
    const auto names = repair ? routes.namesToRepair() : routes.namesEnabled();
    if (names.isEmpty() || routes.isChangingSetup()) return;
    openSheet (std::make_unique<QuestionSheet> (repair ? Text::manageApo : Text::uninstallApoAll,
        tr (repair ? Text::captureEnableQuestion : Text::uninstallApoAllQuestion, { names.joinIntoString (", ") }),
        repair ? Text::captureUpdate : Text::uninstallApo, [&routes, repair, names]
        {
            if (routes.isChangingSetup() || names != (repair ? routes.namesToRepair() : routes.namesEnabled())) return;
            if (repair) routes.repair();
            else routes.disableAll();
        }));
}

void MainView::openSettings()
{
    if (! canOpenSheet())
        return;
    auto settings = std::make_unique<SettingsSheet> (controller);
    settings->onDisableMicrophones = [self = juce::Component::SafePointer<MainView> (this)]
    {
        if (self) self->confirmApoChange (false);
    };
    settings->refresh();
    openSheet (std::move (settings));
}

void MainView::openFolders()
{
    openSheet (std::make_unique<FoldersSheet> (controller));
}

ProfileStore::Entry MainView::selectedProfile() const
{
    if (activePage == AppController::Page::cable)
        return { controller.activeProfileId(), controller.activeProfileName() };
    const auto id = asioTab.getToggleState() ? controller.asioRoute().sourceProfile() : directPage.selectedProfile();
    for (const auto& entry : controller.profiles())
        if (entry.id == id)
            return entry;
    return {};
}

juce::PopupMenu MainView::profileCommands()
{
    if (voiceTab.getToggleState() || activePage == AppController::Page::virtualCable)
        return {};
    const auto direct = directTab.getToggleState();
    const auto profile = selectedProfile();
    const auto hasProfile = profile.id.isNotEmpty();
    const auto writable = ! direct || controller.directRoutes().fileState() != DirectRoutes::FileState::unreadable;
    const auto application = direct && directPage.selectedApplication().isNotEmpty();
    const auto canSave = direct ? application || (writable && directPage.selectedRoute() != nullptr) : asioTab.getToggleState() || hasProfile;
    const auto canChange = ! application || directPage.canEditApplication (directPage.selectedApplication());
    juce::PopupMenu menu;
    menu.addItem (tr (Text::newProfile), canChange, false, [this] { askForNewProfile(); });
    juce::PopupMenu::Item save (tr (Text::save));
    save.shortcutKeyDescription = "Ctrl+S";
    menu.addItem (save.setEnabled (canSave).setAction ([this] { saveProfile (false); }));
    menu.addItem (tr (Text::saveProfileAs), canSave, false, [this] { saveProfile (true); });
    menu.addItem (tr (Text::renameProfile), hasProfile, false, [this, profile]
    {
        openSheet (std::make_unique<NameSheet> (Text::renameProfile, Text::rename, profile.name,
            [this, profile] (const juce::String& name) { controller.renameProfile (profile.id, name); }));
    });
    menu.addItem (tr (Text::deleteProfile), hasProfile && canChange, false, [this, profile]
    {
        auto question = tr (Text::deleteProfileQuestion, { profile.name });
        if (activePage != AppController::Page::cable && profile.id == controller.activeProfileId())
            question += "\n" + tr (Text::cableProfileDelete);
        openSheet (std::make_unique<QuestionSheet> (Text::deleteProfile, question, Text::remove,
            [this, profile] { controller.deleteProfile (profile.id); }));
    });
    if (asioTab.getToggleState())
        return menu;

    menu.addSeparator();
    menu.addItem (tr (Text::importLightHost), [this, direct]
    {
        openSheet (std::make_unique<ImportSheet> (controller, direct ? AppController::ProfileUse::library
                                                                   : AppController::ProfileUse::cable));
    });
    if (direct)
        menu.addItem (tr (Text::importApo), writable && ! controller.directRoutes().isChangingSetup(), false,
                      [this] { directPage.importEqualizer(); });
    return menu;
}

void MainView::askForNewProfile (std::vector<EffectRecord> effects)
{
    const auto direct = directTab.getToggleState();
    const auto path = direct ? directPage.selectedApplication() : juce::String();
    if (path.isNotEmpty() && ! directPage.canEditApplication (path)) return;
    const auto initial = path.isEmpty() ? tr (Text::defaultProfileName) : juce::File (path).getFileNameWithoutExtension();
    openSheet (std::make_unique<NameSheet> (Text::newProfile, Text::create, controller.uniqueProfileName (initial),
        [this, direct, effects = std::move (effects)] (const juce::String& name)
        {
            const auto id = controller.createProfile (name, effects, direct ? AppController::ProfileUse::library
                : asioTab.getToggleState() ? AppController::ProfileUse::asio : AppController::ProfileUse::cable);
            if (asioTab.getToggleState() && id.isNotEmpty())
                controller.asioRoute().chooseProfile (id);
            if (direct && id.isNotEmpty() && (directPage.selectedApplication().isNotEmpty()
                || controller.directRoutes().fileState() != DirectRoutes::FileState::unreadable))
                directPage.chooseProfile (id);
        }));
}

void MainView::saveProfile (bool asCopy)
{
    const auto direct = directTab.getToggleState();
    if (const auto path = directPage.selectedApplication(); direct && path.isNotEmpty())
    {
        const auto profile = selectedProfile();
        if (! asCopy && profile.id.isNotEmpty())
            return directPage.saveApplicationProfile();
        const auto initial = controller.uniqueProfileName (profile.name.isEmpty() ? juce::File (path).getFileNameWithoutExtension() : profile.name);
        openSheet (std::make_unique<NameSheet> (Text::saveProfileAs, Text::save, initial,
            [this, path] (const auto& name)
            {
                if (path == directPage.selectedApplication()) directPage.saveApplicationProfile (name);
            }, Text::profileName));
        return;
    }
    auto* route = direct ? directPage.selectedRoute() : nullptr;
    if (direct && (! route || controller.directRoutes().fileState() == DirectRoutes::FileState::unreadable))
        return;

    const auto profile = selectedProfile();
    const auto asio = asioTab.getToggleState();
    const auto shared = (direct || asio) && profile.id.isNotEmpty() && profile.id == controller.activeProfileId();
    if (! asCopy && ! shared && ((! direct && ! asio) || profile.id.isNotEmpty()))
    {
        if (asio)
            controller.asioRoute().saveProfile();
        else if (route)
            controller.directRoutes().saveProfile (*route);
        else
            controller.saveProfile();
        return;
    }

    const auto name = profile.name.isEmpty() ? tr (Text::defaultProfileName) : profile.name;
    openSheet (std::make_unique<NameSheet> (Text::saveProfileAs, Text::save, controller.uniqueProfileName (name),
        [this, route, asio] (const juce::String& copy)
        {
            if (asio)
                controller.asioRoute().saveProfile (copy);
            else if (! route)
                controller.saveProfileAs (copy);
            else if (route == directPage.selectedRoute())
                controller.directRoutes().saveProfile (*route, copy);
        }, shared && ! asCopy ? Text::cableProfileCopy : Text::profileName));
}

bool MainView::keyPressed (const juce::KeyPress& key)
{
    if (activePage == AppController::Page::virtualCable)
    {
        if (sheet != nullptr) return false;
        if (key == juce::KeyPress::escapeKey)
        {
            if (! cablePage.escape()) showDirectPage (false);
            return true;
        }
        return key == juce::KeyPress ('m', juce::ModifierKeys::ctrlModifier, 0) && cablePage.toggleMute();
    }
    if (voiceTab.getToggleState())
        return key == juce::KeyPress::escapeKey && voicePanel.cancelDrag();
    if (key == juce::KeyPress::escapeKey && (workspace.cancelDrag() || directPage.cancelDrag() || asioWorkspace.cancelDrag()))
        return true;

    if (sheet == nullptr && key == juce::KeyPress ('f', juce::ModifierKeys::ctrlModifier, 0))
    {
        (directTab.getToggleState() ? directPage.catalog() : asioTab.getToggleState() ? asioCatalog : catalogPanel).focusSearch();
        return true;
    }

    if (sheet == nullptr && key == juce::KeyPress ('s', juce::ModifierKeys::ctrlModifier, 0))
    {
        saveProfile (false);
        return true;
    }

    return false;
}

void MainView::mouseDown (const juce::MouseEvent& event)
{
    if (! leavesSelectionAlone (event.originalComponent))
        deselectListsBeside (event, *this);

    const auto* focused = juce::Component::getCurrentlyFocusedComponent();

    if (focused == nullptr || ! isParentOf (focused) || focused == event.originalComponent || focused->isParentOf (event.originalComponent))
        return;

    // The view and the sheets draw no focus frame, but keep the keyboard shortcuts working.
    if (sheet != nullptr)
        sheet->grabKeyboardFocus();
    else
        grabKeyboardFocus();
}

void MainView::resized()
{
    auto area = getLocalBounds().reduced (frame);
    headerBar.setBounds (area.removeFromTop (HeaderBar::height + 2).withTrimmedTop (2));
    auto tabs = area.removeFromTop (32).withTrimmedLeft (theme::gap);
    cableTab.setBounds (tabs.removeFromLeft (122));
    directTab.setBounds (tabs.removeFromLeft (122));
    asioTab.setBounds (tabs.removeFromLeft (80));
    voiceTab.setBounds (tabs.removeFromLeft (156));
    statusBar.setBounds (area.removeFromBottom (StatusBar::height - frame));
    area = area.reduced (theme::gap, theme::gap);
    area = area.withTrimmedRight (-Workspace::scrollBarSpace);
    directPage.setSize (area.getWidth(), area.getHeight());
    area.setTop (area.getY() - GroupPanel::titleOverhang + 6);

    pages.setBounds (area);
    cableViews.setSize (pages.getWidth(), pages.getHeight());
    cableControls.setSize (pages.getWidth() - Workspace::scrollBarSpace, 44);
    auto controls = cableControls.getLocalBounds().withTrimmedBottom (4);
    controls = controls.withSizeKeepingCentre (controls.getWidth(), theme::controlHeight);
    virtualDevices.setBounds (controls.removeFromLeft (200));
    sound.setBounds (controls.removeFromRight (226));
    controls.removeFromRight (10);
    muteButton.setBounds (controls.removeFromRight (136));
    controls.removeFromRight (10);
    startButton.setBounds (controls.removeFromRight (120));
    workspace.setSize (pages.getWidth(), pages.getHeight() - cableControls.getHeight());
    cablePage.setSize (pages.getWidth(), pages.getHeight());
    asioWorkspace.setSize (pages.getWidth(), pages.getHeight());
    voicePanel.setSize (pages.getWidth(), pages.getHeight());
    positionPages();
    backdrop.setBounds (getLocalBounds());

    if (sheet != nullptr)
        sheet->placeIn (getLocalBounds());
}

void MainView::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);
    const auto work = getLocalBounds().reduced (frame);
    g.setTiledImageFill (texture, work.getX(), work.getY(), 1.0f);
    g.fillRect (work);

    // The coloured line along the top.
    juce::ColourGradient line (juce::Colour (0xff3f8f9a), static_cast<float> (work.getX()), 0.0f, juce::Colour (0xffb7b43c),
                               static_cast<float> (work.getRight()), 0.0f, false);
    line.addColour (0.25, juce::Colour (0xff6d5fa8));
    line.addColour (0.55, juce::Colour (0xffa8568f));
    line.addColour (0.8, juce::Colour (0xffb98544));
    g.setGradientFill (line);
    g.fillRect (work.withHeight (2));

    g.setColour (juce::Colour (0xff262626));
    g.drawRect (getLocalBounds());
    g.fillRect (work.getX(), headerBar.getBottom() - 1, work.getWidth(), 1);
    g.fillRect (work.getX(), cableTab.getBottom() - 1, work.getWidth(), 1);
    g.fillRect (work.getX(), statusBar.getY(), work.getWidth(), 1);

    const Tab* tabs[] = { &cableTab, &directTab, &asioTab, &voiceTab };
    const auto index = std::clamp (static_cast<int> (pagePosition), 0, static_cast<int> (std::size (tabs)) - 2);
    const auto& from = *tabs[index];
    const auto& to = *tabs[index + 1];
    const auto tab = static_cast<float> (pagePosition - index);
    const auto left = juce::jmap (tab, static_cast<float> (from.getX()), static_cast<float> (to.getX()));
    const auto width = juce::jmap (tab, static_cast<float> (from.getWidth()), static_cast<float> (to.getWidth()));
    g.setColour (theme::accent);
    g.fillRect (left, static_cast<float> (cableTab.getBottom() - tabLineHeight), width, static_cast<float> (tabLineHeight));
}
