#include "ui/HeaderBar.h"
#include "ui/DirectPage.h"
#include "ui/VoicePanel.h"

#include "app/DirectRoutes.h"
#include "app/AsioRoute.h"
#include "app/Strings.h"

namespace
{

constexpr auto windowTitle = "VST Connector";
constexpr int statusX = 165;

} // namespace

juce::String statusName (AppController::Status status)
{
    switch (status)
    {
        case AppController::Status::stopped: return tr (Text::stopped);
        case AppController::Status::ready:   return tr (Text::ready);
        case AppController::Status::running: return tr (Text::running);
        case AppController::Status::muted:   return tr (Text::muted);
        case AppController::Status::waiting: return tr (Text::waitingForDevice);
        case AppController::Status::error:   return tr (Text::error);
    }

    return {};
}

juce::Colour statusColour (AppController::Status status)
{
    switch (status)
    {
        case AppController::Status::ready:
        case AppController::Status::running: return theme::accent;
        case AppController::Status::muted:
        case AppController::Status::waiting: return theme::warning;
        case AppController::Status::error:   return theme::danger;
        case AppController::Status::stopped: break;
    }

    return theme::secondaryText;
}

StatusLine currentStatus (AppController& controller, const juce::String& separator)
{
    const auto cable = controller.status(), direct = controller.directRoutes().status();
    juce::StringArray parts;

    const auto asio = controller.asioRoute().status();
    const auto voice = controller.voiceCable().isRunning() ? (controller.appSettings().muted ? AppController::Status::muted : AppController::Status::running)
                                                          : AppController::Status::stopped;
    const auto devices = controller.virtualCableStatus();
    if (devices == AppController::Status::stopped && direct == AppController::Status::stopped && ! controller.directRoutes().hasDevices()
        && asio == AppController::Status::stopped && voice == AppController::Status::stopped)
        return { statusName (cable), cable };
    if (cable != AppController::Status::stopped)
        parts.add (tr (Text::cableTab) + ": " + statusName (cable));
    if (devices != AppController::Status::stopped)
        parts.add (tr (Text::virtualDevices) + ": " + statusName (devices));
    if (direct != AppController::Status::stopped || controller.directRoutes().hasDevices())
        parts.add (tr (Text::directMode) + ": " + statusName (direct));
    if (asio != AppController::Status::stopped)
        parts.add ("ASIO: " + statusName (asio));
    if (voice != AppController::Status::stopped)
        parts.add (tr (Text::voiceSpeed) + ": " + statusName (voice));
    return { parts.joinIntoString (separator), std::max ({ cable, devices, direct, asio, voice }) };
}

HeaderBar::HeaderBar (AppController& appController) : controller (appController)
{
    for (auto* child : std::initializer_list<juce::Component*> { &profileLabel, &profileBox, &profilesButton, &settingsButton,
                                                                 &minimiseButton, &maximiseButton, &closeButton })
        addAndMakeVisible (child);

    profileBox.onChoose = [this] (const juce::String& id) { onProfileChosen (id); };
    profilesButton.onClick = [this] { onProfilesMenu (profilesButton); };
    settingsButton.onClick = [this] { onSettings(); };
    minimiseButton.onClick = [this] { onMinimise(); };
    maximiseButton.onClick = [this] { onMaximise(); };
    closeButton.onClick = [this] { onClose(); };
    closeButton.hoverBackground = juce::Colour (0xffa83232);

    for (auto* button : { &minimiseButton, &maximiseButton, &closeButton })
        button->setWantsKeyboardFocus (false);
}

void HeaderBar::showVoiceStatus (const VoicePanel& voice)
{
    const auto state = voice.effectStatus();
    const auto text = state == AppController::Status::stopped ? tr (Text::voiceIdle) : statusName (state);
    if (statusText == text && statusColour == ::statusColour (state))
        return;
    statusText = text;
    statusColour = ::statusColour (state);
    statusIsActive = state != AppController::Status::stopped;
    repaint();
}

void HeaderBar::refresh (const DirectPage* direct, bool asio, const VoicePanel* voice, bool virtualCable)
{
    profileLabel.setVisible (! voice && ! virtualCable);
    profileBox.setVisible (! voice && ! virtualCable);
    profilesButton.setVisible (! voice && ! virtualCable);
    profileLabel.setText (tr (Text::profile), juce::dontSendNotification);
    profilesButton.setButtonText (tr (Text::profilesButton));
    settingsButton.setButtonText (tr (Text::settings));
    const auto* selected = direct ? direct->selectedRoute() : nullptr;
    const auto id = asio ? controller.asioRoute().sourceProfile()
                         : ! direct ? controller.activeProfileId() : direct->selectedProfile();
    profileBox.setEnabled (! direct || selected || (direct->selectedApplication().isNotEmpty()
                                                   && direct->canEditApplication (direct->selectedApplication())));
    profileBox.refresh (controller, id, direct != nullptr || asio);
    const auto unsaved = ! direct && ! asio && controller.hasUnsavedChanges();
    profileBox.setTooltip (profileBox.getText() + (unsaved ? "\n" + tr (Text::unsavedChanges) : juce::String()));

    if (voice)
        return showVoiceStatus (*voice);
    const auto state = virtualCable ? controller.virtualCableStatus() : direct ? controller.directRoutes().status()
                     : asio ? controller.asioRoute().status() : controller.status();
    auto loading = virtualCable ? juce::String() : direct ? controller.directRoutes().loadingEffect()
                 : asio ? controller.asioRoute().loadingEffect() : controller.preparingPlugin();
    if (! direct && ! asio && ! virtualCable && loading.isEmpty())
        loading = controller.loadingEffect();
    statusText = loading.isNotEmpty() ? tr (Text::loadingEffect, { loading }) : statusName (state);
    statusColour = loading.isNotEmpty() ? theme::warning : ::statusColour (state);
    statusIsActive = loading.isNotEmpty() || state != AppController::Status::stopped;
    repaint();
}

void HeaderBar::setMaximised (bool isMaximised)
{
    maximiseButton.setIcon (isMaximised ? theme::Icon::restore : theme::Icon::maximise);
}

juce::Component::WindowControlKind HeaderBar::controlAt (juce::Point<int> point) const
{
    if (maximiseButton.getBounds().contains (point))
        return WindowControlKind::maximise;

    if (minimiseButton.getBounds().contains (point))
        return WindowControlKind::minimise;

    if (closeButton.getBounds().contains (point))
        return WindowControlKind::close;

    for (const auto* control : std::initializer_list<const juce::Component*> { &profileBox, &profilesButton, &settingsButton })
        if (control->isVisible() && control->getBounds().contains (point))
            return WindowControlKind::client;

    return getLocalBounds().contains (point) ? WindowControlKind::caption : WindowControlKind::client;
}

void HeaderBar::resized()
{
    auto row = getLocalBounds().withSizeKeepingCentre (getWidth(), theme::controlHeight);

    for (auto* button : { &closeButton, &maximiseButton, &minimiseButton })
        button->setBounds (row.removeFromRight (41));

    row.removeFromRight (15);
    settingsButton.setBounds (row.removeFromRight (107));
    row.removeFromRight (12);
    profilesButton.setBounds (row.removeFromRight (86));
    row.removeFromRight (12);
    profileBox.setBounds (row.removeFromRight (194));
    row.removeFromRight (11);
    profileLabel.setBounds (row.removeFromRight (60));
}

void HeaderBar::paint (juce::Graphics& g)
{
    g.setColour (juce::Colours::white);
    g.setFont (theme::font (17.0f, true));
    g.drawText (windowTitle, 14, 0, statusX - 14, getHeight(), juce::Justification::centredLeft, false);

    // Match the visible centre of the bold title and snap the indicator to whole pixels.
    const auto square = juce::Rectangle<int> (statusX, getHeight() / 2 + 2 - 5, 10, 10).toFloat();
    theme::drawSquare (g, square, statusIsActive, statusColour);
    g.setColour (statusColour);
    g.setFont (theme::font());
    const auto textX = statusX + 18;
    const auto space = (profileLabel.isVisible() ? profileLabel.getX() : settingsButton.getX()) - textX - 8;
    g.drawText (statusText, textX, 1, space, getHeight(), juce::Justification::centredLeft, true);
}
