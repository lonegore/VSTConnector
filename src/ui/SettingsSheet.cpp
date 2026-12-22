#include "ui/SettingsSheet.h"

#include "app/DirectRoutes.h"
#include "app/Strings.h"

#include <windows.h>

namespace
{

// The app icon already contains PNGs at several resolutions.
juce::Image appIcon()
{
    const auto module = static_cast<HMODULE> (juce::Process::getCurrentModuleInstanceHandle());
    const auto group = FindResource (module, TEXT ("IDI_ICON1"), RT_GROUP_ICON);
    if (group == nullptr)
        return {};

    auto* directory = static_cast<BYTE*> (LockResource (LoadResource (module, group)));
    if (directory == nullptr)
        return {};

    const auto id = LookupIconIdFromDirectoryEx (directory, TRUE, 96, 96, LR_DEFAULTCOLOR);
    const auto image = FindResource (module, MAKEINTRESOURCE (id), RT_ICON);
    if (image != nullptr)
        if (auto* data = LockResource (LoadResource (module, image)))
            return juce::ImageFileFormat::loadFrom (data, SizeofResource (module, image));

    return {};
}

} // namespace

void SettingsSheet::ProjectLink::paintButton (juce::Graphics& g, bool isOver, bool isDown)
{
    getLookAndFeel().drawButtonBackground (g, *this, {}, isOver, isDown);
    g.setColour (theme::text);
    g.setFont (theme::font());
    g.drawText (getButtonText(), getLocalBounds().withTrimmedRight (18), juce::Justification::centred);
    g.setColour (isOver ? theme::accent : theme::secondaryText);
    const auto x = static_cast<float> (getWidth() - 26);
    const auto y = static_cast<float> (getHeight() / 2 - 4);
    g.drawLine (x, y + 8, x + 8, y, 1.4f);
    g.drawLine (x, y, x + 8, y, 1.4f);
    g.drawLine (x + 8, y, x + 8, y + 8, 1.4f);
}

SettingsSheet::SettingsSheet (AppController& appController) : Sheet (752, 480), controller (appController)
{
    for (auto* panel : { &startupPanel, &audioPanel, &interfacePanel, &aboutPanel })
    {
        panel->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (panel);
    }

    for (auto* child : std::initializer_list<juce::Component*> {
             &withWindowsButton, &withWindowsHint, &minimisedButton, &minimisedHint, &processingButton, &processingHint,
             &modeLabel, &modeValue, &inputLabel, &inputBox, &outputLabel, &outputBox, &languageLabel, &languageBox,
             &logo, &versionLabel, &authorLabel, &authorLink, &projectLink, &aboutLabel, &updateButton, &downloadButton, &folderButton, &microphonesButton, &closeButton })
        addAndMakeVisible (child);

    for (auto* hint : { &withWindowsHint, &minimisedHint, &processingHint, &aboutLabel })
    {
        hint->setFont (theme::font (12.0f));
        hint->setJustificationType (juce::Justification::topLeft);
    }

    logo.setImage (appIcon());
    versionLabel.setFont (theme::font (15.0f, true));
    versionLabel.setText ("VST Connector " VSTC_VERSION, juce::dontSendNotification);
    authorLabel.setFont (theme::font (13.0f));
    authorLink.setColour (juce::HyperlinkButton::textColourId, theme::accent);
    authorLink.setFont (theme::font (13.0f), false, juce::Justification::centredLeft);

    withWindowsButton.onClick = [this] { controller.setStartWithWindows (withWindowsButton.getToggleState()); };
    minimisedButton.onClick = [this] { controller.setStartMinimised (minimisedButton.getToggleState()); };
    processingButton.onClick = [this] { controller.setStartProcessing (processingButton.getToggleState()); };

    for (auto* button : { &withWindowsButton, &minimisedButton, &processingButton })
        button->setMouseClickGrabsKeyboardFocus (false);

    const auto applyChannels = [this]
    {
        controller.setChannels (static_cast<ChannelChoice> (inputBox.getSelectedId() - 1), static_cast<ChannelChoice> (outputBox.getSelectedId() - 1));
    };
    inputBox.onChange = applyChannels;
    outputBox.onChange = applyChannels;

    languageBox.addItem (juce::String::fromUTF8 ("Русский"), 1);
    languageBox.addItem ("English", 2);
    languageBox.onChange = [this] { controller.setLanguage (languageBox.getSelectedId() == 1 ? Language::russian : Language::english); };
    folderButton.onClick = [this] { controller.paths().root.revealToUser(); };
    downloadButton.onClick = [this] { juce::URL (release.downloadUrl()).launchInDefaultBrowser(); };
    updateButton.onClick = [this]
    {
        const auto install = release.bytes > 0;
        if (controller.updateWorker().start (install ? release : updates::Release {}))
        {
            updateStatus = install ? updates::Status::downloading : updates::Status::checking;
            startTimer (100);
        }
        else
            updateStatus = updates::Status::checkFailed;
        refreshUpdate();
    };
    closeButton.onClick = [this] { close(); };
    microphonesButton.onClick = [this]
    {
        close();
        juce::MessageManager::callAsync (onDisableMicrophones);
    };
    refresh();
}

void SettingsSheet::timerCallback()
{
    auto& worker = controller.updateWorker();
    if (! worker.finished())
        return;
    stopTimer();
    const auto result = worker.take();
    updateStatus = result.status;
    release = result.release;
    if (updateStatus == updates::Status::ready)
    {
        if (controller.installUpdate (result))
        {
            juce::JUCEApplicationBase::quit();
            return;
        }
        updateStatus = updates::Status::installFailed;
    }
    refreshUpdate();
}

void SettingsSheet::refreshUpdate()
{
    using enum updates::Status;
    auto message = Text::aboutText;
    switch (updateStatus)
    {
        case idle: break;
        case checking: message = Text::checkingUpdates; break;
        case current: message = Text::upToDate; break;
        case available: message = release.bytes > 0 ? Text::updateAvailable : Text::updateManualOnly; break;
        case downloading:
        case ready: message = Text::downloadingUpdate; break;
        case checkFailed: message = Text::updateCheckFailed; break;
        case downloadFailed: message = Text::updateDownloadFailed; break;
        case installFailed: message = Text::updateInstallFailed; break;
    }
    const auto busy = updateStatus == checking || updateStatus == downloading || updateStatus == ready;
    const auto manual = ! busy && release.version.isNotEmpty();
    const auto failed = updateStatus == checkFailed || updateStatus == downloadFailed || updateStatus == installFailed;
    aboutLabel.setText (tr (message, { release.version }), juce::dontSendNotification);
    aboutLabel.setColour (juce::Label::textColourId, failed ? theme::warning : theme::secondaryText);
    updateButton.setButtonText (tr (release.bytes > 0 ? Text::updateRestart : Text::checkUpdates));
    updateButton.setEnabled (! busy);
    downloadButton.setButtonText (tr (Text::manualDownload));
    downloadButton.setVisible (manual);
    projectLink.setVisible (! manual);
}

void SettingsSheet::fillChannels (juce::ComboBox& box, int channels, ChannelChoice chosen)
{
    // The ids follow ChannelChoice, starting at 1.
    const auto count = channels > 1 ? 3 : 0;

    if (box.getNumItems() != count)
    {
        box.clear (juce::dontSendNotification);

        if (count > 0)
        {
            box.addItem (tr (Text::channelBoth), static_cast<int> (ChannelChoice::both) + 1);
            box.addItem ("1", static_cast<int> (ChannelChoice::first) + 1);
            box.addItem ("2", static_cast<int> (ChannelChoice::second) + 1);
        }
    }

    box.setEnabled (count > 0);
    box.setTextWhenNothingSelected (channels == 1 ? juce::String ("1") : juce::String::charToString (0x2014));
    box.setSelectedId (count > 0 ? static_cast<int> (chosen) + 1 : 0, juce::dontSendNotification);
}

void SettingsSheet::refresh()
{
    const auto& settings = controller.appSettings();
    const auto& route = controller.audioState().route();
    const auto& startup = controller.startupEntry();
    const auto isEnabled = startup.isEnabled();

    setHeading (tr (Text::settingsTitle));
    startupPanel.setTitle (tr (Text::settingsStartup));
    withWindowsButton.setButtonText (tr (Text::startWithWindows));
    withWindowsButton.setToggleState (isEnabled, juce::dontSendNotification);
    const auto isSwitchedOff = isEnabled && startup.isDisabledByWindows();
    withWindowsHint.setText (tr (isSwitchedOff ? Text::startDisabledInWindows : Text::startWithWindowsHint), juce::dontSendNotification);
    withWindowsHint.setColour (juce::Label::textColourId, isSwitchedOff ? theme::warning : theme::secondaryText);
    minimisedButton.setButtonText (tr (Text::startMinimised));
    minimisedButton.setToggleState (settings.startMinimised, juce::dontSendNotification);
    minimisedHint.setText (tr (Text::startMinimisedHint), juce::dontSendNotification);
    processingButton.setButtonText (tr (Text::startProcessing));
    processingButton.setToggleState (settings.startProcessing, juce::dontSendNotification);
    processingHint.setText (tr (Text::startProcessingHint), juce::dontSendNotification);

    audioPanel.setTitle (tr (Text::settingsAudio));
    modeLabel.setText (tr (Text::deviceType), juce::dontSendNotification);
    modeValue.setText ("WASAPI Shared", juce::dontSendNotification);
    inputLabel.setText (tr (Text::inputChannels), juce::dontSendNotification);
    outputLabel.setText (tr (Text::outputChannels), juce::dontSendNotification);
    inputBox.setTitle (tr (Text::inputChannels));
    outputBox.setTitle (tr (Text::outputChannels));
    fillChannels (inputBox, route.input.channels, settings.inputChannels);
    fillChannels (outputBox, route.output.channels, settings.outputChannels);

    interfacePanel.setTitle (tr (Text::settingsInterface));
    languageLabel.setText (tr (Text::language), juce::dontSendNotification);
    languageBox.setTitle (tr (Text::language));
    languageBox.setSelectedId (settings.language == Language::russian ? 1 : 2, juce::dontSendNotification);
    aboutPanel.setTitle (tr (Text::settingsAbout));
    if (authorLabel.getText() != tr (Text::author))
    {
        authorLabel.setText (tr (Text::author), juce::dontSendNotification);
        resized();
    }
    projectLink.setTitle (tr (Text::projectOnGitHub));
    refreshUpdate();
    folderButton.setButtonText (tr (Text::openLogFolder));
    microphonesButton.setButtonText (tr (Text::uninstallApoAll));
    microphonesButton.setTooltip (tr (Text::uninstallApoAllHint));
    microphonesButton.setVisible (onDisableMicrophones != nullptr && ! controller.directRoutes().namesEnabled().isEmpty());
    microphonesButton.setEnabled (! controller.directRoutes().isChangingSetup());
    closeButton.setButtonText (tr (Text::close));
}

void SettingsSheet::resized()
{
    auto area = contentArea();
    auto footer = area.removeFromBottom (theme::controlHeight + 1);
    closeButton.setBounds (footer.removeFromRight (104));
    folderButton.setBounds (footer.removeFromLeft (250));
    footer.removeFromLeft (12);
    microphonesButton.setBounds (footer.removeFromLeft (230));
    area.removeFromBottom (theme::gap);
    aboutPanel.setBounds (area.removeFromBottom (122));
    area.removeFromBottom (10);
    startupPanel.setBounds (area.removeFromLeft (376));
    area.removeFromLeft (theme::gap);
    interfacePanel.setBounds (area.removeFromBottom (72));
    area.removeFromBottom (10);
    audioPanel.setBounds (area);

    const auto inside = [] (const GroupPanel& panel)
    {
        return panel.getBounds().reduced (theme::gap, 0).withTrimmedTop (26).withTrimmedBottom (12);
    };

    auto startup = inside (startupPanel);
    const auto switchHeight = startup.getHeight() / 3;
    const auto addSwitch = [&] (juce::ToggleButton& button, TextLabel& hint)
    {
        auto row = startup.removeFromTop (switchHeight);
        button.setBounds (row.removeFromTop (24));
        hint.setBounds (row.withTrimmedLeft (22));
    };
    addSwitch (withWindowsButton, withWindowsHint);
    addSwitch (minimisedButton, minimisedHint);
    addSwitch (processingButton, processingHint);

    const auto addRow = [] (juce::Rectangle<int> row, TextLabel& label, juce::Component& control)
    {
        control.setBounds (row.removeFromRight (150));
        label.setBounds (row);
    };
    auto audio = inside (audioPanel);
    addRow (audio.removeFromTop (24), modeLabel, modeValue);
    addRow (audio.removeFromBottom (theme::controlHeight), outputLabel, outputBox);
    addRow (audio.withSizeKeepingCentre (audio.getWidth(), theme::controlHeight), inputLabel, inputBox);
    addRow (inside (interfacePanel).removeFromTop (theme::controlHeight), languageLabel, languageBox);

    auto about = inside (aboutPanel);
    auto identity = about.removeFromTop (42);
    logo.setBounds (identity.removeFromLeft (42));
    identity.removeFromLeft (12);
    projectLink.setBounds (identity.removeFromRight (126).withSizeKeepingCentre (126, theme::controlHeight));
    constexpr int updateWidth = 196;
    downloadButton.setBounds (projectLink.getBounds().withLeft (projectLink.getRight() - updateWidth));
    versionLabel.setBounds (identity.removeFromTop (22));
    const auto labelWidth = juce::GlyphArrangement::getStringWidthInt (authorLabel.getFont(), authorLabel.getText());
    authorLabel.setBounds (identity.removeFromLeft (labelWidth + 4));
    authorLink.setBounds (identity.removeFromLeft (48));
    updateButton.setBounds (about.removeFromRight (updateWidth).removeFromBottom (theme::controlHeight));
    aboutLabel.setBounds (about.withTrimmedTop (8).withTrimmedLeft (54).withTrimmedRight (theme::gap));
}
