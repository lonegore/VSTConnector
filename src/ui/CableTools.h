#pragma once

#include "ui/Sheet.h"
#include "ui/DropDown.h"
#include "audio/AppOutputs.h"
#include "audio/CableEngine.h"
#include "state/ConfigArchive.h"

class CableTools final : public Sheet, private juce::Timer
{
public:
    CableTools (class AppController&, size_t selected);
    ~CableTools() override;
    void refresh() override;
    void resized() override;
    void paintOverChildren (juce::Graphics&) override;
    bool canBeDismissed() const override { return ! maintaining; }
    std::function<void()> onInstallDriver;
    std::function<void(bool repair)> onApoChange;
    juce::String diagnosticReport() const;
    static juce::String recommendations (const CableEngine::Reading&);
    static bool canProbe (const VirtualCable&, const CableEngine::Reading*, bool measure);

private:
    enum Page { status, journal, routing, channels, matrix, batch, storage, service, count };
    void show (Page);
    void updateProcessing();
    void showMatrix (const VirtualCable&);
    class Batch;
    void timerCallback() override;
    void updateReport();
    juce::String describeCables (bool detailed) const;
    juce::String processorReport() const;
    void showComponents();
    void componentAction (int);
    void readJournal();
    void readApps();
    void updateRoutingActions();
    void route (appOutputs::Session, bool reset);
    void action (int);
    void chooseFile (int);
    void useFile (int, const juce::File&);
    void finish (bool);
    void save (CableStore::List);
    const VirtualCable* current() const;
    juce::File logFile() const;

    AppController& app;
    Page page = status;
    std::array<PushButton, count> tabs;
    std::array<PushButton, 6> actions;
    PushButton done, resources;
    juce::StringPairArray measurements;
    juce::Label message, guide;
    juce::TextEditor report;
    DropDown cable, filter, process;
    DropDown stereoMode;
    TextLabel stereoLabel, vstLabel, profileLabel;
    juce::StringArray profileIds;
    TextLabel clockLabel;
    TrackSlider correction;
    TextLabel clockValue { theme::secondaryText, juce::Justification::centredRight };
    juce::ToggleButton downmix, requireVst;
    std::array<DropDown, 8> source;
    std::array<juce::Label, 8> levels;
    juce::Component grid;
    juce::ToggleButton useMatrix;
    juce::OwnedArray<juce::TextEditor> cells;
    juce::OwnedArray<juce::Label> headings;
    std::unique_ptr<Batch> batchPanel;
    appOutputs::Sessions sessions;
    juce::StringArray ids;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<ConfigArchive> restore;
    bool maintaining = false;
    bool detailed = false;
    int component = 1;
    int confirm = -1;
    juce::int64 logSize = -1;
    double tabPosition = 0, reveal = 1;
    RowMotion turn { *this, [this] (double seconds, double share)
    {
        reveal = share >= 1 ? 1 : std::min (1.0, reveal + seconds / theme::unrollSeconds);
        const auto moving = RowMotion::approach (tabPosition, page * 100, share);
        repaint();
        return moving || reveal < 1;
    } };
};
