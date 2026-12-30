#pragma once

#include "app/AppController.h"
#include "ui/DropDown.h"
#include "ui/Widgets.h"

/** Title, status, profiles, settings and the window buttons. The free area moves the window. */
class HeaderBar final : public juce::Component
{
public:
    explicit HeaderBar (AppController& controller);

    std::function<void()> onSettings;
    std::function<void (juce::Component& button)> onProfilesMenu;
    std::function<void (const juce::String&)> onProfileChosen;
    std::function<void()> onMinimise, onMaximise, onClose;

    void refresh (const class DirectPage* direct = nullptr, bool asio = false, const class VoicePanel* voice = nullptr,
                  bool virtualCable = false);
    void showVoiceStatus (const VoicePanel&);
    const juce::String& displayedStatus() const { return statusText; }
    void setMaximised (bool isMaximised);

    /** Which window control lies at a point, for Snap and the system menu. */
    WindowControlKind controlAt (juce::Point<int> point) const;

    void resized() override;
    void paint (juce::Graphics& g) override;

    static constexpr int height = 57;

private:
    AppController& controller;
    ProfileBox profileBox;
    TextLabel profileLabel { theme::secondaryText, juce::Justification::centredRight };
    PushButton profilesButton;
    PushButton settingsButton { theme::Icon::sliders };
    IconButton minimiseButton { theme::Icon::minimise }, maximiseButton { theme::Icon::maximise }, closeButton { theme::Icon::close };

    juce::String statusText;
    juce::Colour statusColour;
    bool statusIsActive = false;
};

/** Wording and colour are shared with the tray icon. */
struct StatusLine
{
    juce::String text;
    AppController::Status status; // of both modes, the one that needs more attention
};

StatusLine currentStatus (AppController& controller, const juce::String& separator);
juce::String statusName (AppController::Status status);
juce::Colour statusColour (AppController::Status status);
