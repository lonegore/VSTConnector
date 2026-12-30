#pragma once

#include "app/DirectRoutes.h"
#include "audio/ApplicationAudio.h"
#include "app/Strings.h"
#include "ui/CatalogPanel.h"
#include "ui/DevicePanels.h"
#include "ui/NoticeBox.h"
#include "ui/Workspace.h"

/** The device chains and the shared plugin catalogue on the cable-free page. */
class DirectPage final : public juce::Component
{
public:
    DirectPage (AppController& controller, DirectRoutes& routes);
    ~DirectPage() override;

    /** "recheck" also asks Windows for the formats of the devices. */
    void refresh (bool recheck = false);
    void updateMetrics();
    void updateMeters (double seconds);
    void importEqualizer();
    DirectRoute* selectedRoute() const;
    juce::String selectedApplication() const;
    juce::String selectedProfile() const;
    bool canEditApplication (const juce::String& path) const;
    bool flushApplication (ApplicationAudio::Rule&);
    void saveApplicationProfile (const juce::String& name = {});
    void applicationsChanged (const juce::String& path);
    void chooseProfile (const juce::String& id);
    std::function<void()> onProfileChanged;
    std::function<void (ApplicationAudio&, const juce::String&)> onApplications;
    std::function<void(std::vector<EffectRecord>)> onNewProfile;
    void resized() override;
    bool cancelDrag();
    CatalogPanel& catalog() noexcept { return plugins; }

    /** Asks the user before something that concerns other programs too. */
    std::function<void (Text heading, const juce::String& question, Text confirmation, std::function<void()> accept)> onQuestion;

private:
    class Row;
    class Group;
    class ApplicationRow;
    void selectApplication (ApplicationRow*);
    void editApplication (const juce::String& path);
    void addApplication (const juce::String& path);
    std::vector<DropDown::Action> applicationChoices (ApplicationRow* current = nullptr);
    void syncApplications();
    void restoreRowOrder();
    void saveRowOrder();
    struct Devices final : GroupPanel
    {
        explicit Devices (DirectPage& page) : owner (page) {}
        void resized() override;
        void mouseDown (const juce::MouseEvent& event) override
        {
            if (event.mods.isLeftButtonDown() && ! isOnTitle (event.getPosition()))
                owner.select (nullptr);
        }
        DirectPage& owner;
    };
    void addRoute (EndpointDirection direction, DeviceChoice device = {});
    void removeRoute (const DirectRoute& route);
    Group& addGroup (DirectRoute& route);
    void layoutGroups (bool animate = false);
    void dragGroup (Row& group, int pointer);
    bool slideGroups (double seconds, double share);
    void endGroupDrag (bool commit);
    void select (Group* group);
    void updateHint();

    AppController& controller;
    DirectRoutes& routes;
    ApplicationAudio applications;
    DropDown::ActionButton applicationButton { theme::Icon::plus };
    CatalogPanel plugins;
    Devices devicesPanel { *this };
    MonitorPanel monitor;
    Workspace workspace;
    NoticeBox notice;
    TextLabel hint { theme::secondaryText };
    PushButton input { theme::Icon::plus }, output { theme::Icon::plus }, startStop, sound;
    std::unique_ptr<juce::FileChooser> chooser;
    PushButton mute { theme::Icon::microphoneOff };
    juce::Component content;
    juce::Viewport viewport;
    WheelScroll deviceScroll { viewport };
    GroupAnimation unrolling { theme::panel };
    juce::OwnedArray<Group> groups;
    juce::OwnedArray<ApplicationRow> appRows;
    juce::Array<Row*> rows;
    ApplicationRow* selectedApp = nullptr;
    RowMotion motion { *this, [this] (double seconds, double share) { return slideGroups (seconds, share); } };
    std::unique_ptr<LiftedRow> liftedRow;
    Row* dragged = nullptr;
    int dragPointer = 0, dropIndex = 0;
    Group* selected = nullptr;
    bool initialised = false;
};
