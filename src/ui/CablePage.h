#pragma once

#include "app/AppController.h"
#include "audio/AppOutputs.h"
#include "ui/DropDown.h"
#include "ui/NoticeBox.h"
#include "ui/Sheet.h"
#include "ui/Workspace.h"

class CablePage final : public juce::Component
{
public:
    explicit CablePage (AppController&);
    PushButton back;
    std::function<void (size_t)> onTools;
    std::function<void (std::unique_ptr<Sheet>)> onEditor;
    void refresh();
    void visit();
    void downloadDriver (std::function<void (bool)> finished = {});
    bool confirming() const { return pending.has_value(); }
    bool cancelDrag();
    bool escape();
    bool toggleMute();
    void resized() override;
    void updateMeters (double seconds);
    void resetMeters();
    juce::Component& listPanel() { return content; }
    GroupPanel& settingsPanel() { return settings; }
    GroupPanel& enginePanel() { return engine; }
    juce::Component& formatPanel() { return formats; }

private:
    struct Section final : GroupPanel
    {
        explicit Section (CablePage& page) : owner (page) {}
        void resized() override { owner.layoutSection (*this); }
        CablePage& owner;
    };
    void layoutSection (Section&);
    void updateRows (size_t count);
    void selectRow (size_t index, bool unfold);
    struct Row;
    void dragRow (Row&, int pointer);
    void endDrag (bool commit);
    bool slideRows (double seconds, double share);
    void revealRow();
    void resetEditor();
    void refreshFormat();
    void saveMix (juce::Component& control);
    void showMixValues();
    void applyFormat();
    sar::Format chosenFormat (size_t first) const;
    std::optional<sar::Format> chosenProcessing() const;
    void editName (bool renaming);
    void confirm();
    void reloadApps();
    void updateApps();
    void route (Row&, bool reset);
    void showRoutingNotice (bool success);

    AppController& app;
    bool available = false;
    Section cablesPanel { *this }, settings { *this }, engine { *this };
    Workspace workspace;
    juce::Component content;
    SmoothViewport viewport;
    GroupAnimation unrolling { theme::panel };
    juce::Component formats;
    static constexpr int formatHeight = 164;
    struct Row final : juce::Button
    {
        explicit Row (CablePage&);
        void paintButton (juce::Graphics&, bool, bool) override;
        juce::MouseCursor getMouseCursor() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        CablePage& page;
        bool onHandle (juce::Point<int>) const;
        int grabbedAt = -1;
        size_t index = 0;
        double position = 0;
        juce::String id;
        TextLabel label { theme::text, juce::Justification::centred };
        TextLabel status { theme::secondaryText, juce::Justification::centred };
        IconButton fold { theme::Icon::chevronRight }, power { theme::Icon::power };
        DropDown apps;
        IconButton mixer { theme::Icon::sliders }, reload { theme::Icon::refresh }, reset { theme::Icon::close };
        juce::String appPath;
        bool assigned = false;
        LevelMeter meter { LevelMeter::Layout::deviceHeader };
    };
    std::vector<std::unique_ptr<Row>> rows;
    RowMotion motion { *this, [this] (double seconds, double share) { return slideRows (seconds, share); } };
    std::unique_ptr<LiftedRow> lifted;
    Row* dragged = nullptr;
    int dragPointer = 0;
    size_t dropIndex = 0;
    size_t selected = 0;
    bool expanded = false;
    TextLabel title { theme::accent };
    NoticeBox notice { app, AppController::Page::virtualCable };
    LevelMeter leftMeter { LevelMeter::Layout::barOnly }, rightMeter { LevelMeter::Layout::barOnly };
    TextLabel leftLabel, rightLabel;
    std::array<TextLabel, 5> engineLabels;
    std::array<DropDown, 5> engineOptions;
    PushButton journal, install, applyEngine, cancelEngine;
    bool downloading = false;
    std::optional<CableOptions> draftEngine;
    static constexpr std::array presets { CableOptions {}, CableOptions { 1, 1, 500, 1 }, CableOptions { 0, 4, 0, 1 } };
    TrackSlider* draggingSlider = nullptr;
    double nextMixSave = 0;
    juce::StringArray targets;
    DropDown destination, buffer;
    TextLabel destinationLabel, bufferLabel;
    juce::ToggleButton autoClock;
    void refreshEngine();
    juce::ToggleButton listen;
    PushButton mute { theme::Icon::cableOff };
    TrackSlider volume, balance;
    TextLabel volumeLabel, balanceLabel;
    TextLabel volumeValue { theme::secondaryText, juce::Justification::centredRight },
              balanceValue { theme::secondaryText, juce::Justification::centredRight };
    std::array<DropDown, 6> bounds;
    std::array<TextLabel, 3> formatLabels;
    TextLabel deviceLabel, resultFormat;
    juce::ToggleButton processAudio;
    TextLabel formatNote { theme::secondaryText };
    PushButton apply;
    juce::String formatId;
    bool changingFormat = false;
    appOutputs::Sessions sessions;
    static constexpr int defaultOutput = -1;
    bool loaded = false;
    unsigned outputRevision = 0;
    PushButton rename, remove;
    TextLabel message, empty { theme::secondaryText, juce::Justification::centred };
    PushButton add { theme::Icon::plus };
    PushButton action, cancel, sound;
    std::optional<CableStore::List> pending;
    juce::String question, error;
};
