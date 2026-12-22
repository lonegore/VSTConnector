#include "ui/HeaderBar.h"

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
        case AppController::Status::running: return theme::accent;
        case AppController::Status::muted:
        case AppController::Status::waiting: return theme::warning;
        case AppController::Status::error:   return theme::danger;
        case AppController::Status::stopped: break;
    }

    return theme::secondaryText;
}

HeaderBar::HeaderBar (AppController& appController) : controller (appController)
{
    for (auto* child : std::initializer_list<juce::Component*> { &profileLabel, &profileBox, &profilesButton, &settingsButton,
                                                                 &minimiseButton, &maximiseButton, &closeButton })
        addAndMakeVisible (child);

    profileBox.onChange = [this]
    {
        if (const auto index = profileBox.getSelectedItemIndex(); juce::isPositiveAndBelow (index, profileIds.size()))
            controller.switchProfile (profileIds[static_cast<size_t> (index)]);
    };
    profilesButton.onClick = [this] { onProfilesMenu (profilesButton); };
    settingsButton.onClick = [this] { onSettings(); };
    minimiseButton.onClick = [this] { onMinimise(); };
    maximiseButton.onClick = [this] { onMaximise(); };
    closeButton.onClick = [this] { onClose(); };
    closeButton.hoverBackground = juce::Colour (0xffa83232);

    for (auto* button : { &minimiseButton, &maximiseButton, &closeButton })
        button->setWantsKeyboardFocus (false);
}

void HeaderBar::refresh()
{
    profileLabel.setText (tr (Text::profile), juce::dontSendNotification);
    profilesButton.setButtonText (tr (Text::profilesButton));
    settingsButton.setButtonText (tr (Text::settings));
    profileBox.setTitle (tr (Text::profile));
    profileBox.setTextWhenNothingSelected (tr (Text::noProfile));

    std::vector<juce::String> ids;
    juce::StringArray names;

    for (const auto& profile : controller.profiles())
    {
        ids.push_back (profile.id);
        names.add (profile.name);
    }

    juce::StringArray shown;

    for (int index = 0; index < profileBox.getNumItems(); ++index)
        shown.add (profileBox.getItemText (index));

    if (ids != profileIds || names != shown)
    {
        profileIds = ids;
        profileBox.clear (juce::dontSendNotification);
        profileBox.addItemList (names, 1);
    }

    const auto active = std::find (profileIds.begin(), profileIds.end(), controller.activeProfileId());
    profileBox.setSelectedItemIndex (active == profileIds.end() ? -1 : static_cast<int> (active - profileIds.begin()),
                                     juce::dontSendNotification);
    const auto unsaved = controller.hasUnsavedChanges();
    profileBox.setTooltip (controller.activeProfileName() + (unsaved ? "\n" + tr (Text::unsavedChanges) : juce::String()));

    const auto loading = controller.loadingEffect();
    statusText = loading.isNotEmpty() ? tr (Text::loadingEffect, { loading }) : statusName (controller.status());
    statusColour = loading.isNotEmpty() ? theme::warning : ::statusColour (controller.status());
    statusIsActive = loading.isNotEmpty() || controller.status() != AppController::Status::stopped;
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
        if (control->getBounds().contains (point))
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

    const auto square = juce::Rectangle<float> (static_cast<float> (statusX), static_cast<float> (getHeight()) * 0.5f - 5.0f, 10.0f, 10.0f);
    theme::drawSquare (g, square, statusIsActive, statusColour);
    g.setColour (statusColour);
    g.setFont (theme::font());
    const auto textX = statusX + 18;
    g.drawText (statusText, textX, 0, profileLabel.getX() - textX - 8, getHeight(), juce::Justification::centredLeft, true);
}
