#include "ui/MainView.h"

#include "app/Strings.h"
#include "ui/FoldersSheet.h"
#include "ui/ImportSheet.h"
#include "ui/Menus.h"
#include "ui/SettingsSheet.h"
#include "ui/SmallSheets.h"

namespace
{

constexpr int meterRateHz = 25;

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

MainView::MainView (AppController& appController)
    : controller (appController), headerBar (appController), audioPanel (appController), monitorPanel (appController),
      chainPanel (appController), catalogPanel (appController),
      workspace ({ { { &audioPanel, "audio", 296, AudioPanel::height, false },
                     { &monitorPanel, "monitoring", 296, MonitorPanel::height, false },
                     { &chainPanel, "chain", 0, 240, true },
                     { &catalogPanel, "plugins", 306, 240, true } } },
                 "audio,monitoring|chain|plugins"),
      statusBar (appController), texture (makeTexture())
{
    setOpaque (true);
    setWantsKeyboardFocus (true);

    for (auto* child : std::initializer_list<juce::Component*> { &headerBar, &workspace, &statusBar })
        addAndMakeVisible (child);

    workspace.setArrangement (controller.appSettings().panelArrangement);
    workspace.onArranged = [this] { controller.setPanelArrangement (workspace.arrangement()); };
    addChildComponent (backdrop);
    headerBar.onSettings = [this] { openSettings(); };
    headerBar.onProfilesMenu = [this] (juce::Component& button)
    { menus::profileCommands (controller, *this).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (button)); };
    catalogPanel.onFolders = [this] { openFolders(); };
    statusBar.onDetails = [this] { openSheet (std::make_unique<DetailsSheet> (controller)); };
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

void MainView::refresh()
{
    headerBar.refresh();
    audioPanel.refresh();
    monitorPanel.refresh();
    chainPanel.refresh();
    catalogPanel.refresh();
    statusBar.refresh();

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
        return;
    }

    controller.takePeaks(); // drops what has gathered while the window was hidden
    lastMeterTime = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (meterRateHz);
}

void MainView::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounterHiRes();
    audioPanel.updateMeters (controller.takePeaks(), (now - lastMeterTime) * 0.001);
    lastMeterTime = now;

    if (++ticks % (meterRateHz / 2) == 0)
        statusBar.refresh();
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
    openSheet (std::make_unique<SettingsSheet> (controller));
}

void MainView::openFolders()
{
    openSheet (std::make_unique<FoldersSheet> (controller));
}

void MainView::openImport()
{
    openSheet (std::make_unique<ImportSheet> (controller));
}

void MainView::askForNewProfile()
{
    openSheet (std::make_unique<NameSheet> (Text::newProfile, Text::create, controller.uniqueProfileName (tr (Text::defaultProfileName)),
                                            [this] (const juce::String& name) { controller.createProfile (name); }));
}

void MainView::askForProfileCopy()
{
    openSheet (std::make_unique<NameSheet> (Text::saveProfileAs, Text::save, controller.uniqueProfileName (controller.activeProfileName()),
                                            [this] (const juce::String& name) { controller.saveProfileAs (name); }));
}

void MainView::askForProfileName()
{
    openSheet (std::make_unique<NameSheet> (Text::renameProfile, Text::rename, controller.activeProfileName(),
                                            [this] (const juce::String& name) { controller.renameProfile (name); }));
}

void MainView::askToDeleteProfile()
{
    openSheet (std::make_unique<QuestionSheet> (Text::deleteProfile, tr (Text::deleteProfileQuestion, { controller.activeProfileName() }),
                                                Text::remove, [this] { controller.deleteActiveProfile(); }));
}

bool MainView::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && workspace.cancelDrag())
        return true;

    if (sheet == nullptr && key == juce::KeyPress ('f', juce::ModifierKeys::ctrlModifier, 0))
    {
        catalogPanel.focusSearch();
        return true;
    }

    if (sheet == nullptr && key == juce::KeyPress ('s', juce::ModifierKeys::ctrlModifier, 0))
    {
        controller.saveProfile();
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
    statusBar.setBounds (area.removeFromBottom (StatusBar::height - frame));
    area = area.reduced (theme::gap, theme::gap);
    area.setTop (area.getY() - GroupPanel::titleOverhang + 6);

    workspace.setBounds (area.withTrimmedRight (-Workspace::scrollBarSpace)); // the bars use the gaps beside the panels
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
    g.fillRect (work.getX(), statusBar.getY(), work.getWidth(), 1);
}
