#include "ui/MainView.h"

#include "app/Strings.h"
#include "ui/FoldersSheet.h"
#include "ui/ImportSheet.h"
#include "ui/SettingsSheet.h"
#include "ui/SmallSheets.h"

namespace
{

constexpr int meterRateHz = 25;
constexpr int statusRateHz = 2;
constexpr double pageTurnSeconds = 0.50;
constexpr int tabLineHeight = 2;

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
    : controller (appController), headerBar (appController), directPage (appController, appController.directRoutes()), audioPanel (appController), monitorPanel (appController),
      chainPanel (appController), catalogPanel (appController),
      workspace ({ { &audioPanel, "audio", 296, AudioPanel::height, false },
                     { &monitorPanel, "monitoring", 296, MonitorPanel::height, false },
                     { &chainPanel, "chain", 0, 240, true },
                     { &catalogPanel, "plugins", 306, 240, true } },
                 "audio,monitoring|chain|plugins"),
      statusBar (appController), texture (makeTexture())
{
    setOpaque (true);
    setWantsKeyboardFocus (true);

    for (auto* child : std::initializer_list<juce::Component*> { &headerBar, &cableTab, &directTab, &pages, &statusBar })
        addAndMakeVisible (child);

    pages.addAndMakeVisible (workspace);
    pages.addChildComponent (directPage);
    cableTab.setToggleState (true, juce::dontSendNotification);
    cableTab.onClick = [this] { showDirectPage (false); };
    directTab.onClick = [this] { showDirectPage (true); };
    workspace.setArrangement (controller.appSettings().panelArrangement);
    workspace.onArranged = [this] { controller.setPanelArrangement (workspace.arrangement()); };
    addChildComponent (backdrop);
    headerBar.onSettings = [this] { openSettings(); };
    headerBar.onProfileChosen = [this] (const juce::String& id)
    {
        if (directTab.getToggleState())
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
    directPage.onQuestion = [this] (Text heading, const juce::String& question, Text confirmation, std::function<void()> accept)
    { openSheet (std::make_unique<QuestionSheet> (heading, question, confirmation, std::move (accept))); };
    statusBar.onDetails = [this] { openSheet (std::make_unique<DetailsSheet> (controller, directTab.getToggleState())); };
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
    controller.removeChangeListener (this);
    removeMouseListener (this);
}

void MainView::showDirectPage (bool show)
{
    if (show == directTab.getToggleState())
        return;

    workspace.cancelDrag();
    directPage.cancelDrag();
    cableTab.setToggleState (! show, juce::dontSendNotification);
    directTab.setToggleState (show, juce::dontSendNotification);
    if (isTimerRunning())
        setShowing (true);
    statusBar.refresh (show);
    if (show)
        directPage.refresh (true);
    headerBar.refresh (show ? &directPage : nullptr);
    const auto target = show ? 1.0 : 0.0;
    if (! isShowing() || ! getPeer() || ! theme::animationsAreEnabled() || pagePosition == target)
        return finishPageTurn();

    // Both pages move together. Reversing mid-turn picks up at the current position.
    workspace.setVisible (true);
    directPage.setVisible (true);
    workspace.setInterceptsMouseClicks (! show, ! show);
    directPage.setInterceptsMouseClicks (show, show);
    const auto duration = pageTurnSeconds * std::sqrt (std::abs (target - pagePosition));
    pageFrames = juce::VBlankAttachment (&pages, [this, from = pagePosition, target, duration, start = 0.0] (double now) mutable
    {
        if (start == 0.0)
            start = now;
        const auto t = juce::jlimit (0.0, 1.0, (now - start) / duration);
        // Peak speed at one quarter of the turn, then coast to rest without overshooting.
        const auto remaining = juce::square (juce::square (1.0 - t)) * (1.0 + 4.0 * t);
        pagePosition = std::lerp (target, from, remaining);
        positionPages();
        if (t == 1.0)
            juce::MessageManager::callAsync ([self = SafePointer<MainView> (this), target]
            {
                if (self && self->pagePosition == target && self->directTab.getToggleState() == (target == 1.0))
                    self->finishPageTurn();
            });
    });
}

void MainView::positionPages()
{
    const auto width = pages.getWidth();
    const auto x = -juce::roundToInt (pagePosition * width);
    workspace.setTopLeftPosition (x, 0);
    directPage.setTopLeftPosition (x + width, GroupPanel::titleOverhang - 6);
    repaint (cableTab.getBounds().getUnion (directTab.getBounds()).removeFromBottom (tabLineHeight));
}

void MainView::finishPageTurn()
{
    pageFrames = {};
    const auto show = directTab.getToggleState();
    pagePosition = show ? 1.0 : 0.0;
    positionPages();
    workspace.setVisible (! show);
    directPage.setVisible (show);
    workspace.setInterceptsMouseClicks (true, true);
    directPage.setInterceptsMouseClicks (true, true);
}

void MainView::refresh()
{
    headerBar.refresh (directTab.getToggleState() ? &directPage : nullptr);
    cableTab.setButtonText (tr (Text::cableTab));
    directTab.setButtonText (tr (Text::directTab));
    if (directTab.getToggleState())
        directPage.refresh();
    audioPanel.refresh();
    monitorPanel.refresh();
    chainPanel.refresh();
    catalogPanel.refresh();
    statusBar.refresh (directTab.getToggleState());

    if (sheet != nullptr)
        sheet->refresh();
    else if (controller.safeStartOffer().has_value())
        openSheet (std::make_unique<SafeStartSheet> (controller));
}

void MainView::setShowing (bool isShowing)
{
    if (! isShowing)
    {
        stopTimer();
        workspace.cancelDrag();
        directPage.cancelDrag();
        finishPageTurn();
        return;
    }

    controller.takePeaks(); // drops what has gathered while the window was hidden
    lastMeterTime = juce::Time::getMillisecondCounterHiRes();
    ticks = 0;
    startTimerHz (directTab.getToggleState() ? statusRateHz : meterRateHz);
}

void MainView::timerCallback()
{
    if (directTab.getToggleState())
    {
        directPage.updateMetrics();
        statusBar.refresh (true);
        return;
    }

    const auto now = juce::Time::getMillisecondCounterHiRes();
    audioPanel.updateMeters (controller.takePeaks(), (now - lastMeterTime) * 0.001);
    lastMeterTime = now;

    if (++ticks % (meterRateHz / statusRateHz) == 0)
        statusBar.refresh (false);
}

void MainView::openSheet (std::unique_ptr<Sheet> newSheet)
{
    if (sheet == nullptr)
        focusBeforeSheet = juce::Component::getCurrentlyFocusedComponent();

    sheet = std::move (newSheet);
    sheet->onClose = [this] { closeSheet(); };
    backdrop.setVisible (true);
    addAndMakeVisible (*sheet);
    resized();

    if (isShowing())
        sheet->grabKeyboardFocus();
}

void MainView::closeSheet()
{
    sheet.reset();
    backdrop.setVisible (false);

    if (focusBeforeSheet != nullptr && focusBeforeSheet->isShowing())
        focusBeforeSheet->grabKeyboardFocus();
}

void MainView::openSettings()
{
    auto settings = std::make_unique<SettingsSheet> (controller);
    settings->onDisableMicrophones = [self = juce::Component::SafePointer<MainView> (this)]
    {
        if (self == nullptr)
            return;
        auto& routes = self->controller.directRoutes();
        self->openSheet (std::make_unique<QuestionSheet> (Text::captureDisableAll,
                                                          tr (Text::captureDisableAllQuestion, { routes.namesEnabled().joinIntoString (", ") }),
                                                          Text::captureDisable, [&routes] { routes.disableAll(); }));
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
    if (! directTab.getToggleState())
        return { controller.activeProfileId(), controller.activeProfileName() };
    if (const auto* route = directPage.selectedRoute())
        for (const auto& entry : controller.profiles())
            if (entry.id == route->sourceProfile())
                return entry;
    return {};
}

juce::PopupMenu MainView::profileCommands()
{
    const auto direct = directTab.getToggleState();
    const auto profile = selectedProfile();
    const auto hasProfile = profile.id.isNotEmpty();
    const auto writable = ! direct || controller.directRoutes().fileState() != DirectRoutes::FileState::unreadable;
    const auto canSave = direct ? writable && directPage.selectedRoute() != nullptr : hasProfile;
    juce::PopupMenu menu;
    menu.addItem (tr (Text::newProfile), [this] { askForNewProfile(); });
    juce::PopupMenu::Item save (tr (Text::save));
    save.shortcutKeyDescription = "Ctrl+S";
    menu.addItem (save.setEnabled (canSave).setAction ([this] { saveProfile (false); }));
    menu.addItem (tr (Text::saveProfileAs), canSave, false, [this] { saveProfile (true); });
    menu.addItem (tr (Text::renameProfile), hasProfile, false, [this, profile]
    {
        openSheet (std::make_unique<NameSheet> (Text::renameProfile, Text::rename, profile.name,
            [this, profile] (const juce::String& name) { controller.renameProfile (profile.id, name); }));
    });
    menu.addItem (tr (Text::deleteProfile), hasProfile, false, [this, profile, direct]
    {
        auto question = tr (Text::deleteProfileQuestion, { profile.name });
        if (direct && profile.id == controller.activeProfileId())
            question += "\n" + tr (Text::cableProfileDelete);
        openSheet (std::make_unique<QuestionSheet> (Text::deleteProfile, question, Text::remove,
            [this, profile] { controller.deleteProfile (profile.id); }));
    });
    menu.addSeparator();
    menu.addItem (tr (Text::importLightHost), [this, direct]
    {
        openSheet (std::make_unique<ImportSheet> (controller, direct ? AppController::ProfileUse::library : AppController::ProfileUse::cable));
    });
    if (direct)
        menu.addItem (tr (Text::importApo), writable && ! controller.directRoutes().isChangingSetup(), false,
                      [this] { directPage.importEqualizer(); });
    return menu;
}

void MainView::askForNewProfile()
{
    const auto direct = directTab.getToggleState();
    openSheet (std::make_unique<NameSheet> (Text::newProfile, Text::create, controller.uniqueProfileName (tr (Text::defaultProfileName)),
        [this, direct] (const juce::String& name)
        {
            const auto id = controller.createProfile (name, {}, direct ? AppController::ProfileUse::library : AppController::ProfileUse::cable);
            if (direct && id.isNotEmpty() && controller.directRoutes().fileState() != DirectRoutes::FileState::unreadable)
                directPage.chooseProfile (id);
        }));
}

void MainView::saveProfile (bool asCopy)
{
    const auto direct = directTab.getToggleState();
    auto* route = direct ? directPage.selectedRoute() : nullptr;
    if (direct && (! route || controller.directRoutes().fileState() == DirectRoutes::FileState::unreadable))
        return;

    const auto profile = selectedProfile();
    const auto shared = direct && profile.id.isNotEmpty() && profile.id == controller.activeProfileId();
    if (! asCopy && ! shared && (! direct || profile.id.isNotEmpty()))
    {
        if (route)
            controller.directRoutes().saveProfile (*route);
        else
            controller.saveProfile();
        return;
    }

    const auto name = profile.name.isEmpty() ? tr (Text::defaultProfileName) : profile.name;
    openSheet (std::make_unique<NameSheet> (Text::saveProfileAs, Text::save, controller.uniqueProfileName (name),
        [this, route] (const juce::String& copy)
        {
            if (! route)
                controller.saveProfileAs (copy);
            else if (route == directPage.selectedRoute())
                controller.directRoutes().saveProfile (*route, copy);
        }, shared && ! asCopy ? Text::cableProfileCopy : Text::profileName));
}

bool MainView::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && (workspace.cancelDrag() || directPage.cancelDrag()))
        return true;

    if (sheet == nullptr && key == juce::KeyPress ('f', juce::ModifierKeys::ctrlModifier, 0))
    {
        (directTab.getToggleState() ? directPage.catalog() : catalogPanel).focusSearch();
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
    directTab.setBounds (tabs.removeFromLeft (146));
    statusBar.setBounds (area.removeFromBottom (StatusBar::height - frame));
    area = area.reduced (theme::gap, theme::gap);
    area = area.withTrimmedRight (-Workspace::scrollBarSpace);
    directPage.setSize (area.getWidth(), area.getHeight());
    area.setTop (area.getY() - GroupPanel::titleOverhang + 6);

    pages.setBounds (area);
    workspace.setSize (pages.getWidth(), pages.getHeight());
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

    const auto tab = static_cast<float> (pagePosition);
    const auto left = juce::jmap (tab, static_cast<float> (cableTab.getX()), static_cast<float> (directTab.getX()));
    const auto width = juce::jmap (tab, static_cast<float> (cableTab.getWidth()), static_cast<float> (directTab.getWidth()));
    g.setColour (theme::accent);
    g.fillRect (left, static_cast<float> (cableTab.getBottom() - tabLineHeight), width, static_cast<float> (tabLineHeight));
}
