#include "ui/CablePage.h"
#include "audio/CableService.h"
#include "ui/DevicePanels.h"
#include "app/Strings.h"
#include "app/Sha256.h"
#include <cmath>
#include <windows.h>
#include <wintrust.h>
#include <softpub.h>

namespace
{
juce::String formatDescription (sar::Format format)
{
    return tr (Text::cableSelected, { formatRate (format.hz), juce::String (format.bits), juce::String (format.count) });
}

bool verifiedInstaller (const juce::File& file)
{
    juce::MemoryBlock bytes;
    if (file.getSize() != 2617344 || ! file.loadFileAsData (bytes)
        || sha256 (bytes) != "cc3a22c972927ce7c0773118d79ef2e0369b700d12607aebc77959c552255de6")
        return false;
    const auto path = file.getFullPathName();
    WINTRUST_FILE_INFO info {};
    info.cbStruct = sizeof (info);
    info.pcwszFilePath = path.toWideCharPointer();
    WINTRUST_DATA data {};
    data.cbStruct = sizeof (data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &info;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    return WinVerifyTrust (nullptr, &action, &data) == ERROR_SUCCESS;
}

void fillTargets (AppController& app, DropDown& box, juce::StringArray& ids, const juce::String& choice, bool creating)
{
    ids.clear();
    box.clear (juce::dontSendNotification);
    const auto append = [&] (const juce::String& id, const juce::String& name)
    {
        ids.add (id);
        box.addItem (name, ids.size());
    };
    if (! creating)
        append ({}, tr (Text::cableKeep));
    append ("*", tr (Text::cableFollow));
    for (const auto& device : app.endpoints().endpoints())
        if (device.direction == EndpointDirection::render && device.sarId.isEmpty() && device.id.isNotEmpty())
            append (device.id, device.name);
    if (! ids.contains (choice))
    {
        append (choice, choice);
        box.setItemEnabled (ids.size(), false);
    }
    box.setSelectedId (ids.indexOf (choice) + 1, juce::dontSendNotification);
}

class CableEditor final : public Sheet
{
public:
    CableEditor (AppController& controller, const VirtualCable* original)
        : Sheet (510, original ? 236 : 454), app (controller), oldId (original ? original->id : juce::String())
    {
        for (auto* child : std::initializer_list<juce::Component*> { &nameLabel, &name, &warning, &accept, &cancel })
            addAndMakeVisible (child);
        name.setFont (theme::font());
        name.setIndents (10, 0);
        name.setJustification (juce::Justification::centredLeft);
        name.setInputRestrictions (63);
        name.setSelectAllWhenFocused (true);
        if (original)
            name.setText (original->name, false);
        else
        {
            for (auto* child : std::initializer_list<juce::Component*> { &format, &listen, &targetLabel, &target, &power })
                addAndMakeVisible (child);
            format.setFont (theme::font (14, true));
            for (size_t i = 0; i < fields.size(); ++i)
            {
                addAndMakeVisible (labels[i]);
                labels[i].setInterceptsMouseClicks (true, false);
                addAndMakeVisible (fields[i]);
            }
            for (auto hz : sar::FormatRange::rates) fields[0].addItem (juce::String (hz), static_cast<int> (hz));
            for (auto bits : sar::FormatRange::depths) fields[1].addItem (juce::String (bits), static_cast<int> (bits));
            fields[0].setSelectedId (48000, quiet);
            fields[1].setSelectedId (16, quiet);
            listen.setToggleState (true, quiet);
            power.setToggleState (true, quiet);
            listen.onClick = [this] { target.setEnabled (listen.getToggleState()); };
        }
        name.onTextChange = [this] { validate(); };
        name.onEscapeKey = [this] { if (canBeDismissed()) close(); };
        name.onReturnKey = accept.onClick = [this] { submit(); };
        cancel.onClick = [this] { close(); };
        refresh();
    }

    std::function<void (size_t)> saved;
    void focusGained (FocusChangeType) override { if (! installing) name.grabKeyboardFocus(); }
    bool canBeDismissed() const override { return ! installing; }

    void refresh() override
    {
        setHeading (tr (oldId.isEmpty() ? Text::cableCreate : Text::rename));
        nameLabel.setText (tr (Text::cableName), quiet);
        name.setTitle (tr (Text::cableName));
        name.setTextToShowWhenEmpty (tr (Text::cableExample), theme::secondaryText);
        name.setTooltip (tr (Text::cableNameHint));
        accept.setButtonText (tr (oldId.isEmpty() ? Text::cableCreate : Text::cableRecreate));
        cancel.setButtonText (tr (Text::cancel));
        if (oldId.isEmpty())
        {
            format.setText (tr (Text::cableDeviceInfo), quiet);
            constexpr Text titles[] { Text::cableRate, Text::cableDepth, Text::cableChannels };
            constexpr Text tips[] { Text::cableRateHint, Text::cableDepthHint, Text::cableChannelsHint };
            for (size_t i = 0; i < fields.size(); ++i)
            {
                labels[i].setText (tr (titles[i]), quiet);
                labels[i].setTooltip (tr (tips[i]));
                fields[i].setTitle (tr (titles[i]));
                fields[i].setTooltip (tr (tips[i]));
            }
            const auto width = fields[2].getSelectedId();
            fields[2].clear (quiet);
            const bool ru = currentLanguage() == Language::russian;
            fields[2].addItem (juce::String::fromUTF8 (ru ? "Моно" : "Mono"), 1);
            fields[2].addItem (juce::String::fromUTF8 (ru ? "Стерео" : "Stereo"), 2);
            fields[2].addItem ("5.1 (6)", 6);
            fields[2].addItem ("7.1 (8)", 8);
            fields[2].setSelectedId (width ? width : 2, quiet);
            listen.setButtonText (tr (Text::cableListen));
            listen.setTooltip (tr (Text::cableListenHint));
            targetLabel.setText (tr (Text::cableTarget), quiet);
            target.setTitle (tr (Text::cableTarget));
            target.setTooltip (tr (Text::newCableTargetHint));
            const auto choice = targets.isEmpty() ? juce::String ("*") : targets[target.getSelectedItemIndex()];
            fillTargets (app, target, targets, choice, true);
            power.setButtonText (tr (Text::cableEnableNew));
            power.setTooltip (tr (Text::cableEnableNewHint));
        }
        validate();
    }

    void resized() override
    {
        auto area = contentArea();
        auto buttons = area.removeFromBottom (theme::controlHeight);
        accept.setBounds (buttons.removeFromRight (154));
        cancel.setBounds (buttons.removeFromRight (120).withTrimmedRight (10));
        const auto row = [&] (TextLabel& text, juce::Component& field)
        {
            auto r = area.removeFromTop (38).withHeight (theme::controlHeight);
            text.setBounds (r.removeFromLeft (144));
            field.setBounds (r);
        };
        row (nameLabel, name);
        warning.setBounds (area.removeFromTop (oldId.isEmpty() ? 24 : 76));
        if (oldId.isNotEmpty()) return;
        format.setBounds (area.removeFromTop (30));
        for (size_t i = 0; i < fields.size(); ++i) row (labels[i], fields[i]);
        listen.setBounds (area.removeFromTop (36));
        row (targetLabel, target);
        power.setBounds (area.removeFromTop (34));
    }

private:
    bool needsService() const
    {
        return oldId.isEmpty() && app.virtualCables().empty() && ! app.simulatesCables() && ! cableService::installed();
    }

    void validate()
    {
        const auto text = name.getText().trim();
        const auto& list = app.virtualCables();
        const auto original = std::ranges::find (list, oldId, &VirtualCable::id);
        juce::String problem;
        if (text.isNotEmpty())
        {
            if (std::ranges::any_of (list, [&] (const auto& c) { return c.id != oldId && c.name.equalsIgnoreCase (text); }))
                problem = tr (Text::cableDuplicateName);
            else if (! VirtualCable { text }.endpoints())
                problem = tr (Text::cableInvalid);
        }
        accept.setEnabled (! installing && problem.isEmpty() && text.isNotEmpty()
                           && (oldId.isEmpty() ? list.size() < CableStore::limit : original != list.end() && original->name != text));
        if (problem.isEmpty())
        {
            if (oldId.isNotEmpty()) problem = tr (Text::cableRenameWarning);
            else if (installing || needsService()) problem = tr (installing ? Text::serviceProgress : Text::setupFirst);
        }
        warning.setText (problem, quiet);
    }

    void submit()
    {
        validate();
        if (! accept.isEnabled()) return;
        if (needsService())
        {
            installing = true;
            setEnabled (false);
            validate();
            juce::Thread::launch ([self = SafePointer<CableEditor> (this)]
            {
                const bool ok = cableService::maintain (false);
                juce::MessageManager::callAsync ([self, ok]
                {
                    if (! self) return;
                    self->installing = false;
                    self->setEnabled (true);
                    if (ok && ! self->needsService()) self->submit();
                    else self->warning.setText (tr (Text::serviceFailure), quiet);
                });
            });
            return;
        }
        auto list = app.virtualCables();
        const auto at = std::ranges::find (list, oldId, &VirtualCable::id);
        const auto index = static_cast<size_t> (at - list.begin());
        if (oldId.isEmpty())
        {
            auto& c = list.emplace_back();
            c.enabled = power.getToggleState();
            c.listen = listen.getToggleState();
            c.destination = targets[target.getSelectedItemIndex()];
            const sar::Format selected { static_cast<unsigned> (fields[0].getSelectedId()),
                                         static_cast<unsigned> (fields[1].getSelectedId()),
                                         static_cast<unsigned> (fields[2].getSelectedId()) };
            c.range = { selected, selected };
        }
        else
        {
            // Windows caches the label under the previous ID.
            if (const auto* r = app.cableReading (*at); r && r->listening >= 0)
                at->listen = r->listening == 1;
            at->id = juce::Uuid().toString();
        }
        list[index].name = name.getText().trim();
        if (auto result = app.saveCables (std::move (list), {}, oldId); result.failed())
            return warning.setText (result.getErrorMessage(), quiet);
        if (saved) saved (index);
        if (isShowing() && theme::animationsAreEnabled())
            juce::Desktop::getInstance().getAnimator().fadeOut (this, 120);
        close();
    }

    static constexpr auto quiet = juce::dontSendNotification;
    AppController& app;
    const juce::String oldId;
    TextLabel nameLabel, format, targetLabel, warning { theme::warning };
    juce::TextEditor name;
    std::array<TextLabel, 3> labels;
    std::array<DropDown, 3> fields;
    DropDown target;
    juce::StringArray targets;
    juce::ToggleButton listen, power;
    PushButton accept, cancel;
    bool installing = false;
};

}

CablePage::CablePage (AppController& controller)
    : app (controller),
      workspace ({ { &cablesPanel, "cables", 0, 134, true },
                   { &settings, "settings", 424, 298, false },
                   { &engine, "engine", 424, 298, false } }, "cables|settings,engine", 2)
{
    for (auto* child : std::initializer_list<juce::Component*> { &workspace, &message, &back, &add, &action, &cancel, &mute, &sound })
        addAndMakeVisible (child);
    for (auto* child : std::initializer_list<juce::Component*> { &title, &listen, &rename, &remove,
             &destinationLabel, &destination, &bufferLabel, &buffer, &autoClock,
             &volume, &volumeLabel, &volumeValue, &balance, &balanceLabel, &balanceValue,
             &leftMeter, &rightMeter, &leftLabel, &rightLabel })
        settings.addAndMakeVisible (child);
    volume.setRange (-60, 12, 1);
    balance.setRange (-100, 100, 1);
    leftLabel.setText ("L", juce::dontSendNotification);
    rightLabel.setText ("R", juce::dontSendNotification);
    for (auto* slider : { &volume, &balance })
    {
        slider->setDoubleClickReturnValue (true, 0);
        slider->onDragStart = [this, slider] { draggingSlider = slider; };
        slider->onValueChange = [this, slider]
        {
            showMixValues();
            // Avoid a settings file rewrite for every mouse movement.
            const auto now = juce::Time::getMillisecondCounterHiRes();
            if (draggingSlider && now < nextMixSave)
                return;
            nextMixSave = now + 100;
            saveMix (*slider);
        };
        slider->onDragEnd = [this, slider]
        {
            draggingSlider = nullptr;
            saveMix (*slider);
        };
    }
    mute.onClick = [this] { toggleMute(); };
    for (auto* toggle : { &autoClock, &listen })
        toggle->onClick = [this, toggle] { saveMix (*toggle); };
    buffer.onChange = [this] { saveMix (buffer); };
    destination.onChange = [this] { saveMix (destination); };
    for (size_t i = 0; i < engineOptions.size(); ++i)
    {
        engine.addAndMakeVisible (engineLabels[i]);
        engineLabels[i].setInterceptsMouseClicks (true, false);
        engine.addAndMakeVisible (engineOptions[i]);
        engineOptions[i].onChange = [this, i]
        {
            draftEngine = CableOptions { engineOptions[0].getSelectedId() - 1, engineOptions[1].getSelectedId(),
                                          engineOptions[2].getSelectedId() - 1, engineOptions[3].getSelectedId() };
            if (i == 4 && juce::isPositiveAndBelow (engineOptions[i].getSelectedId() - 1, 3))
                draftEngine = presets[static_cast<size_t> (engineOptions[i].getSelectedId() - 1)];
            draftEngine->logLevel = app.cableOptions().logLevel;
            refreshEngine();
        };
    }
    for (auto* button : { &applyEngine, &cancelEngine, &journal, &install })
        engine.addAndMakeVisible (button);
    applyEngine.onClick = [this]
    {
        if (draftEngine)
        {
            draftEngine->logLevel = app.cableOptions().logLevel;
            error = app.setCableOptions (*draftEngine).getErrorMessage();
            if (error.isEmpty())
                draftEngine.reset();
            refresh();
        }
    };
    cancelEngine.onClick = [this] { draftEngine.reset(); refreshEngine(); };
    install.onClick = [this] { downloadDriver(); };
    journal.onClick = [this]
    {
        if (onTools)
            onTools (selected);
    };
    cablesPanel.addAndMakeVisible (empty);
    cablesPanel.addAndMakeVisible (viewport);
    cablesPanel.addChildComponent (unrolling);
    cablesPanel.addChildComponent (notice);
    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (9);
    formats.setVisible (false);
    formats.setFocusContainerType (FocusContainerType::focusContainer);
    auto layout = app.appSettings().virtualCableArrangement;
    layout = layout.replace (",format", "").replace ("format,", "").replace ("format|", "").replace ("|format", "");
    if (layout.isNotEmpty() && ! layout.contains ("engine"))
        layout = layout.replace ("apps", "apps,engine");
    workspace.setArrangement (layout.replace (",apps", "").replace ("apps,", "").replace ("apps|", "").replace ("|apps", ""));
    for (auto* child : std::initializer_list<juce::Component*> { &deviceLabel, &processAudio, &resultFormat, &formatNote, &apply })
        formats.addAndMakeVisible (child);
    deviceLabel.setInterceptsMouseClicks (true, false);
    processAudio.onClick = [this] { refreshFormat(); };
    for (auto& label : formatLabels)
    {
        formats.addAndMakeVisible (label);
        label.setInterceptsMouseClicks (true, false);
    }
    resultFormat.setInterceptsMouseClicks (true, false);
    for (size_t i = 0; i < bounds.size(); ++i)
    {
        auto& box = bounds[i];
        formats.addAndMakeVisible (box);
        const auto addValues = [&] (auto values)
        {
            for (auto value : values)
                box.addItem (juce::String (value), static_cast<int> (value));
        };
        if (i % 3 == 1) addValues (sar::FormatRange::depths);
        if (i % 3 == 2) addValues (sar::FormatRange::widths);
        box.onChange = [this] { refreshFormat(); };
    }
    apply.onClick = [this] { applyFormat(); };
    workspace.onArranged = [this] { app.setVirtualCableArrangement (workspace.arrangement()); };
    title.setFont (theme::font (24, true));
    title.setInterceptsMouseClicks (true, false);
    message.setInterceptsMouseClicks (true, false);
    sound.onClick = openRecordingDevices;
    add.onClick = [this] { editName (false); };
    rename.onClick = [this] { editName (true); };
    remove.onClick = [this]
    {
        pending = app.virtualCables();
        pending->erase (pending->begin() + selected);
        error.clear();
        refresh();
    };
    action.onClick = [this] { confirm(); };
    cancel.onClick = [this] { resetEditor(); };
}

void CablePage::visit()
{
    available = app.simulatesCables() || CableEngine::driverAvailable();
    loaded = false;
}

void CablePage::downloadDriver (std::function<void (bool)> finished)
{
    if (available || downloading || app.simulatesCables())
    {
        if (finished) finished (available);
        return;
    }
    downloading = true;
    refreshEngine();
    juce::Thread::launch ([page = SafePointer<CablePage> (this), finished]
    {
        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("SAR-" + juce::Uuid().toString() + ".msi");
        const juce::URL source ("https://github.com/eiz/SynchronousAudioRouter/releases/download/v0.14.0/SynchronousAudioRouter-0.14.0.433-x64.msi");
        const auto stream = source.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                     .withConnectionTimeoutMs (15000).withNumRedirectsToFollow (5));
        juce::MemoryBlock bytes;
        const bool ok = stream && stream->readIntoMemoryBlock (bytes, 2617345) == 2617344
                     && file.replaceWithData (bytes.getData(), bytes.getSize()) && verifiedInstaller (file);
        juce::MessageManager::callAsync ([page, file, ok, finished]
        {
            const bool started = page && ok && ! CableEngine::driverAvailable() && file.startAsProcess();
            if (! started)
                file.deleteFile();
            if (page)
            {
                page->downloading = false;
                page->visit();
                page->error = started || page->available ? juce::String() : tr (Text::driverError);
                page->refresh();
                if (finished) finished (started || page->available);
            }
        });
    });
}

void CablePage::refreshEngine()
{
    engine.setTitle (tr (Text::engineTitle));
    const auto saved = app.cableOptions();
    const auto chosen = draftEngine.value_or (saved);
    const auto file = app.cableFileStatus();
    const bool editable = available && ! pending
                       && (file == CableStore::Status::loaded || file == CableStore::Status::missing);
    constexpr Text titles[] { Text::enginePriority, Text::cableStep, Text::engineTimer, Text::engineWorkers, Text::enginePreset };
    constexpr Text hints[] { Text::priorityHint, Text::cableTimingHint, Text::timerHint, Text::workersHint, Text::presetHint };
    auto key = chosen;
    key.logLevel = 0;
    const int preset = static_cast<int> (std::ranges::find (presets, key) - presets.begin()) + 1;
    const int ids[] { chosen.priority + 1, chosen.interval, chosen.timerUs + 1, chosen.workers, preset };
    if (engineOptions[0].getItemText (0) != tr (Text::engineNormal))
    {
        for (auto& box : engineOptions)
            box.clear (juce::dontSendNotification);
        engineOptions[0].addItem (tr (Text::engineNormal), 1);
        engineOptions[0].addItem ("Audio", 2);
        engineOptions[0].addItem ("Pro Audio", 3);
        for (int i = 1; i <= 4; ++i)
            engineOptions[1].addItem (tr (Text::milliseconds, { juce::String (i) }), i);
        engineOptions[2].addItem (tr (Text::engineDefault), 1);
        for (int us : { 1000, 500, 250 })
            engineOptions[2].addItem (juce::String (us), us + 1);
        for (int workers : { 1, 2, 4 })
            engineOptions[3].addItem (juce::String (workers), workers);
        engineOptions[4].addItemList ({ tr (Text::cableReset), tr (Text::presetAudio), tr (Text::presetEco), tr (Text::presetCustom) }, 1);
        engineOptions[4].setItemEnabled (4, false);
    }
    for (size_t i = 0; i < engineOptions.size(); ++i)
    {
        engineLabels[i].setText (tr (titles[i]), juce::dontSendNotification);
        engineLabels[i].setTooltip (tr (hints[i]));
        auto& box = engineOptions[i];
        box.setEnabled (editable);
        box.setTitle (tr (titles[i]));
        box.setTooltip (tr (hints[i]));
        box.setSelectedId (ids[i], juce::dontSendNotification);
    }
    journal.setButtonText (tr (Text::engineLog));
    journal.setTooltip (tr (Text::engineLogHint));
    journal.setVisible (true);
    cancelEngine.setVisible (available);
    applyEngine.setVisible (available);
    install.setVisible (! available);
    install.setEnabled (! downloading);
    install.setButtonText (tr (downloading ? Text::verifyingDriver : Text::installDriver));
    install.setTooltip (tr (Text::driverHint));
    applyEngine.setButtonText (tr (Text::cableApply));
    cancelEngine.setButtonText (tr (Text::cancel));
    applyEngine.setTooltip (tr (Text::engineApplyHint));
    cancelEngine.setTooltip (tr (Text::engineCancelHint));
    applyEngine.setEnabled (editable && chosen != saved);
    cancelEngine.setEnabled (applyEngine.isEnabled());
}

bool CablePage::toggleMute()
{
    if (selected >= app.virtualCables().size() || pending)
        return false;
    const auto& c = app.virtualCables()[selected];
    return c.enabled && app.muteCables (c.id, ! c.mix.muted);
}

bool CablePage::escape()
{
    if (cancelDrag())
        return true;
    if (! pending)
        return false;
    resetEditor();
    return true;
}

void CablePage::updateRows (size_t count)
{
    if (dragged && count != rows.size())
        endDrag (false);
    while (rows.size() > count)
        rows.pop_back();
    while (rows.size() < count)
        content.addAndMakeVisible (*rows.emplace_back (std::make_unique<Row> (*this)));
}

CablePage::Row::Row (CablePage& owner) : Button (""), page (owner)
{
    setMouseClickGrabsKeyboardFocus (false);
    addAndMakeVisible (fold);
    addAndMakeVisible (power);
    addAndMakeVisible (apps);
    addAndMakeVisible (mixer);
    addAndMakeVisible (reload);
    addAndMakeVisible (reset);
    mixer.onClick = [] { juce::URL ("ms-settings:apps-volume").launchInDefaultBrowser(); };
    reload.onClick = [this] { page.error.clear(); page.reloadApps(); };
    apps.onChange = [this]
    {
        const auto choice = apps.getSelectedId();
        if (choice == defaultOutput)
            return page.route (*this, true);
        if (choice > 0 && static_cast<size_t> (choice) <= page.sessions.size())
            page.route (*this, false);
    };
    apps.onReselect = apps.onChange;
    reset.onClick = [this] { page.route (*this, true); };
    for (auto* child : std::initializer_list<juce::Component*> { &label, &status, &meter })
    {
        child->setInterceptsMouseClicks (false, false);
        addChildComponent (child);
    }
    onClick = [this] { page.selectRow (index, false); };
    fold.onClick = [this] { page.selectRow (index, true); };
    power.onClick = [this]
    {
        auto list = page.app.virtualCables();
        if (index >= list.size() || page.pending)
            return;
        auto& cable = list[index];
        if (cable.enabled)
            if (const auto* reading = page.app.cableReading (cable); reading && reading->listening >= 0)
                cable.listen = reading->listening == 1;
        cable.enabled = ! cable.enabled;
        page.error = page.app.saveCables (std::move (list)).getErrorMessage();
        page.refresh();
    };
}

void CablePage::selectRow (size_t index, bool unfold)
{
    if (pending || index >= rows.size())
        return;
    const bool switching = index != selected;
    const bool opening = unfold && (switching || ! expanded);
    const auto change = [this, index, switching, opening]
    {
        if (switching)
        {
            leftMeter.reset();
            rightMeter.reset();
        }
        expanded = opening;
        selected = index;
        error.clear();
        refresh();
        revealRow();
    };
    if (! switching && ! unfold)
        return;
    if (expanded && opening)
    {
        // The shared editor must be out of the collapsed snapshot for the new row.
        const auto top = viewport.getViewPositionY() - (selected < index ? formatHeight : 0);
        expanded = false;
        layoutSection (cablesPanel);
        viewport.setViewPosition (0, juce::jmax (0, top));
    }
    if (opening || expanded)
        unrolling.toggle (viewport, rows[opening ? index : selected]->getY(), RowMotion::height,
                          formatHeight, opening, change);
    else
        change();
}

void CablePage::revealRow()
{
    if (selected >= rows.size())
        return;
    const auto& row = *rows[selected];
    viewport.setViewPosition (0, std::min (row.getY(), std::max (viewport.getViewPositionY(), row.getBottom() - viewport.getHeight())));
}

bool CablePage::cancelDrag()
{
    if (! dragged)
        return workspace.cancelDrag();
    endDrag (false);
    return true;
}

void CablePage::dragRow (Row& row, int pointer)
{
    if (! dragged)
    {
        viewport.scroll->cancel();
        unrolling.finish();
        dragged = &row;
        lifted = std::make_unique<LiftedRow> (row);
        cablesPanel.addAndMakeVisible (*lifted);
        row.setAlpha (0.0f);
    }
    dragPointer = pointer;
    const auto visible = RowMotion::visibleTop (pointer - row.grabbedAt, row.getHeight(), content.getHeight(), viewport.getHeight());
    const auto top = visible + viewport.getViewPositionY();
    row.position = top;
    row.setTopLeftPosition (0, top);
    lifted->moveTo (viewport.getX(), viewport.getY() + visible);
    dropIndex = 0;
    int y = 0;
    for (const auto& other : rows)
        if (other.get() != dragged)
        {
            if (top < y + other->getHeight() * 0.5)
                break;
            y += other->getHeight();
            ++dropIndex;
        }
    motion.start (true);
}

void CablePage::endDrag (bool commit)
{
    auto* row = std::exchange (dragged, nullptr);
    row->grabbedAt = -1;
    lifted.reset();
    row->setAlpha (1.0f);
    const auto index = row->index;
    if (commit && index != dropIndex && rows.size() == app.virtualCables().size())
    {
        auto list = app.virtualCables();
        const auto reorder = [index, this] (auto& items)
        {
            auto item = std::move (items[index]);
            items.erase (items.begin() + index);
            items.insert (items.begin() + dropIndex, std::move (item));
        };
        reorder (list);
        const auto saved = app.saveCables (std::move (list));
        if (saved.wasOk())
        {
            auto* active = rows[selected].get();
            reorder (rows);
            selected = static_cast<size_t> (std::ranges::find (rows, active, [] (const auto& r) { return r.get(); }) - rows.begin());
        }
        error = saved.getErrorMessage();
        motion.start (false);
        refresh();
    }
    else
        motion.start (false);
}

bool CablePage::slideRows (double seconds, double share)
{
    if (dragged && motion.active())
    {
        if (! isMouseButtonDownAnywhere())
            endDrag (false);
        else if (RowMotion::scroll (viewport, dragPointer, seconds))
            dragRow (*dragged, dragPointer);
    }
    bool moving = dragged != nullptr;
    int y = 0;
    size_t index = 0;
    for (auto& row : rows)
    {
        if (row.get() == dragged)
            continue;
        if (dragged && index++ == dropIndex)
            y += dragged->getHeight();
        moving |= RowMotion::approach (row->position, y, share);
        row->setTopLeftPosition (0, juce::roundToInt (row->position));
        y += row->getHeight();
    }
    return moving;
}

void CablePage::Row::paintButton (juce::Graphics& g, bool hover, bool)
{
    const bool active = getToggleState() || page.dragged == this;
    RowMotion::paint (g, getLocalBounds(), active);
    if (hover && ! active)
        g.fillAll (theme::text.withAlpha (0.035f));
    if (status.isVisible())
        theme::drawControl (g, status.getBounds(), theme::fieldTop, theme::fieldBottom, theme::border);
    if (hasKeyboardFocus (false) && ! page.dragged)
    {
        g.setColour (theme::accent);
        g.fillRect (label.getBounds().removeFromBottom (1));
    }
}

bool CablePage::Row::onHandle (juce::Point<int> point) const
{
    return isEnabled() && page.rows.size() > 1
        && juce::Rectangle<int> (0, 0, fold.getX(), RowMotion::height).contains (point);
}

juce::MouseCursor CablePage::Row::getMouseCursor()
{
    return page.dragged == this || onHandle (getMouseXYRelative())
               ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor;
}

void CablePage::Row::mouseDown (const juce::MouseEvent& event)
{
    if (event.mods.isLeftButtonDown() && onHandle (event.getPosition()))
        grabbedAt = event.y;
    else
        Button::mouseDown (event);
}

void CablePage::Row::mouseDrag (const juce::MouseEvent& event)
{
    if (grabbedAt < 0)
        return Button::mouseDrag (event);
    if (page.dragged == this || event.getDistanceFromDragStart() > RowMotion::dragThreshold)
        page.dragRow (*this, event.getEventRelativeTo (&page.viewport).y);
}

void CablePage::Row::mouseUp (const juce::MouseEvent& event)
{
    if (page.dragged == this)
        page.endDrag (true);
    else if (std::exchange (grabbedAt, -1) >= 0)
        page.selectRow (index, false);
    else
        Button::mouseUp (event);
}

void CablePage::reloadApps()
{
    loaded = true;
    outputRevision = app.appOutputRevision();
    if (app.simulatesCables())
    {
        if (sessions.empty())
            sessions = { { 1, "C:\\Test\\Browser.exe" }, { 2, "C:\\Test\\Music.exe" } };
        for (auto& session : sessions)
            for (const auto& binding : app.cableBindings())
                if (session.needsRestore (binding))
                    session.output = session.console = session.cableId = binding.id;
    }
    else if (auto result = appOutputs::list())
        sessions = std::move (*result);
    else
    {
        sessions.clear();
        showRoutingNotice (false);
    }
    updateApps();
}

void CablePage::updateApps()
{
    for (auto& row : rows)
    {
        auto& box = row->apps;
        box.clear (juce::dontSendNotification);
        box.addItem (tr (Text::cableReset), defaultOutput);
        juce::StringArray active;
        int choice = 0, firstAssigned = 0, number = 0;
        for (const auto& session : sessions)
        {
            auto name = session.path.fromLastOccurrenceOf ("\\", false, false);
            if (session.activeCables.contains (row->id, true))
                active.add (name);
            if (session.cableId == row->id)
            {
                if (! firstAssigned)
                    firstAssigned = number + 1;
            }
            else
                for (const auto& cable : app.virtualCables())
                    if (cable.id == session.cableId)
                        name += juce::String::fromUTF8 ("  →  ") + cable.name;
                    else if (cable.id == session.previousCable)
                        name += juce::String::fromUTF8 ("  →  ") + tr (Text::oldAssignment, { cable.name });
            box.addItem (name, ++number);
            if (session.path.equalsIgnoreCase (row->appPath))
                choice = number;
        }
        if (! choice)
            choice = firstAssigned;
        const auto* session = choice ? &sessions[static_cast<size_t> (choice - 1)] : nullptr;
        row->appPath = session ? session->path : juce::String();
        row->assigned = session && session->cableId == row->id;
        box.setItemEnabled (defaultOutput, row->assigned);
        box.setSelectedId (choice, juce::dontSendNotification);
        box.setTextWhenNothingSelected (tr (sessions.empty() ? Text::cableNoApps : Text::cableChooseApp));
        box.setTitle (tr (Text::cableApp) + ": " + row->getButtonText());
        box.setTooltip ((session ? session->path + "\n" : juce::String())
                        + tr (Text::activeSessions, { active.isEmpty() ? juce::String::charToString (0x2014) : active.joinIntoString (", ") })
                        + "\n" + tr (Text::cableAppHint));
        row->mixer.setTitle (tr (Text::cableMixer));
        row->mixer.setTooltip (tr (Text::cableMixerHint));
        row->reset.setTitle (tr (Text::cableReset));
        row->reset.setTooltip (tr (Text::cableResetHint));
        row->reload.setTitle (tr (Text::asioReset));
        row->reload.setTooltip (tr (Text::cableReloadHint));
    }
    updateMeters (0.0);
}

void CablePage::showRoutingNotice (bool success)
{
    app.reportTemporary (AppController::Page::virtualCable, tr (success ? Text::cableAppDone : Text::cableAppError),
                         success ? 5000 : 8000, success);
    notice.refresh();
    notice.placeAtBottom (viewport.getBounds().withWidth (content.getWidth()));
}

void CablePage::route (Row& row, bool reset)
{
    const auto choice = row.apps.getSelectedId();
    const auto found = reset ? std::ranges::find (sessions, row.appPath, &appOutputs::Session::path)
                             : choice > 0 && static_cast<size_t> (choice) <= sessions.size() ? sessions.begin() + (choice - 1) : sessions.end();
    if (found == sessions.end() || row.index >= app.virtualCables().size() || ! row.apps.isEnabled()
        || row.id != app.virtualCables()[row.index].id || (reset && found->cableId != row.id))
        return updateApps();
    const auto& cable = app.virtualCables()[row.index];
    auto& session = *found;
    if (! app.routeApplication (session, cable, reset))
    {
        showRoutingNotice (false);
        return reloadApps();
    }
    row.appPath = session.path;
    showRoutingNotice (true);
    for (auto& other : rows)
        if (other->appPath == session.path && (reset || other.get() != &row))
            other->appPath.clear();
    reloadApps();
}

void CablePage::resetEditor()
{
    if (changingFormat)
        formatId.clear();
    changingFormat = false;
    pending.reset();
    error.clear();
    refresh();
}

sar::Format CablePage::chosenFormat (size_t first) const
{
    return { static_cast<unsigned> (bounds[first].getSelectedId()),
             static_cast<unsigned> (bounds[first + 1].getSelectedId()),
             static_cast<unsigned> (bounds[first + 2].getSelectedId()) };
}

std::optional<sar::Format> CablePage::chosenProcessing() const
{
    if (processAudio.getToggleState())
        return chosenFormat (3);
    return {};
}

void CablePage::refreshFormat()
{
    const auto& cables = app.virtualCables();
    const bool present = selected < cables.size() && app.cableFileStatus() == CableStore::Status::loaded;
    formats.setTitle (tr (Text::cableFormats));
    for (auto* child : formats.getChildren())
        child->setVisible (present);
    if (! present)
    {
        formatId.clear();
        return;
    }
    const auto& cable = cables[selected];
    const auto current = cable.range.selected();
    if (formatId != cable.id)
    {
        formatId = cable.id;
        processAudio.setToggleState (cable.processing.has_value(), juce::dontSendNotification);
        const auto processing = cable.processing.value_or (current);
        // Keep custom rates saved by earlier versions selectable on this cable.
        const auto& standardRates = sar::FormatRange::rates;
        std::vector<unsigned> rates (standardRates.begin(), standardRates.end());
        for (auto hz : { cable.range.low.hz, cable.range.high.hz, current.hz, processing.hz })
        {
            const auto pos = std::lower_bound (rates.begin(), rates.end(), hz);
            if (pos == rates.end() || *pos != hz)
                rates.insert (pos, hz);
        }
        for (auto* box : { &bounds[0], &bounds[3] })
        {
            box->clear (juce::dontSendNotification);
            for (auto hz : rates)
                box->addItem (juce::String (hz), static_cast<int> (hz));
        }
        size_t index = 0;
        for (auto bound : { current, processing })
            for (auto value : { bound.hz, bound.bits, bound.count })
                bounds[index++].setSelectedId (static_cast<int> (value), juce::dontSendNotification);
    }
    const bool editable = available && ! pending;
    deviceLabel.setText (tr (Text::cableDevice), juce::dontSendNotification);
    deviceLabel.setTooltip (tr (Text::cableFormatHint));
    processAudio.setButtonText (tr (Text::cableProcessing));
    processAudio.setTooltip (tr (Text::cableProcessingHint));
    const auto surround = bounds[2].getSelectedId() > 2;
    if (surround)
        processAudio.setToggleState (false, juce::dontSendNotification);
    processAudio.setEnabled (editable && ! surround);
    constexpr Text titles[] { Text::cableRate, Text::cableDepth, Text::cableChannels };
    constexpr Text tips[] { Text::cableRateHint, Text::cableDepthHint, Text::cableChannelsHint };
    constexpr Text processingTips[] { Text::cableProcessRate, Text::cableProcessDepth, Text::cableProcessChannels };
    for (size_t i = 0; i < 3; ++i)
    {
        formatLabels[i].setText (tr (titles[i]), juce::dontSendNotification);
        formatLabels[i].setTooltip (tr (tips[i]));
        auto& device = bounds[i];
        auto& audio = bounds[i + 3];
        const int limit = device.getSelectedId();
        for (int j = 0; j < audio.getNumItems(); ++j)
        {
            const auto id = audio.getItemId (j);
            audio.setItemEnabled (id, id <= limit);
        }
        if (! processAudio.getToggleState() || audio.getSelectedId() > limit)
            audio.setSelectedId (limit, juce::dontSendNotification);
        device.setEnabled (editable);
        audio.setEnabled (editable && processAudio.getToggleState());
        device.setTitle (tr (Text::cableDevice) + ": " + tr (titles[i]));
        audio.setTitle (tr (Text::cableProcessing) + ": " + tr (titles[i]));
        device.setTooltip (tr (tips[i]));
        audio.setTooltip (tr (processingTips[i]));
    }
    const auto device = chosenFormat (0);
    const auto processing = chosenProcessing();
    const auto different = device != current;
    const auto restart = different && cable.enabled;
    resultFormat.setText (tr (Text::cableWindowsFormat, { formatDescription (current) }), juce::dontSendNotification);
    const auto note = surround ? Text::wideCable : restart ? Text::cableRestartNote : different ? Text::cableOfflineNote
                    : ! processing ? Text::cableFormatNote : *processing == device ? Text::cableSameNote : Text::cableProcessingNote;
    formatNote.setText (tr (note), juce::dontSendNotification);
    formatNote.setColour (juce::Label::textColourId, restart ? theme::warning : theme::secondaryText);
    resultFormat.setTooltip (tr (Text::cableFormatHint));
    apply.setButtonText (tr (Text::cableApply));
    apply.setTooltip (tr (different ? Text::cableFormatHint : Text::cableProcessingHint));
    apply.setEnabled (editable && (different || processing != cable.processing));
}

void CablePage::applyFormat()
{
    auto list = app.virtualCables();
    if (selected >= list.size() || pending)
        return;
    auto& cable = list[selected];
    const auto device = chosenFormat (0);
    const bool reopen = cable.range.selected() != device;
    if (reopen)
    {
        if (const auto* reading = app.cableReading (cable); reading && reading->listening >= 0)
            cable.listen = reading->listening == 1;
        if (device.count != cable.range.selected().count)
            cable.matrix.reset();
        cable.range = { device, device };
        if (device.count <= 2)
            cable.downmix = false;
        if (device.framesPerBlock (static_cast<unsigned> (cable.bufferMs)) > 1024)
            cable.bufferMs = 0;
    }
    cable.processing = chosenProcessing();
    error.clear();
    if (reopen && cable.enabled)
    {
        changingFormat = true;
        pending = std::move (list);
    }
    else
        error = app.saveCables (std::move (list)).getErrorMessage();
    refresh();
}

void CablePage::editName (bool renaming)
{
    if (! onEditor || pending || (renaming && selected >= app.virtualCables().size())) return;
    error.clear();
    auto dialog = std::make_unique<CableEditor> (app, renaming ? &app.virtualCables()[selected] : nullptr);
    dialog->saved = [this, renaming] (size_t index)
    {
        selected = index;
        leftMeter.reset();
        rightMeter.reset();
        loaded = false;
        if (! renaming)
        {
            expanded = false;
            app.reportTemporary (AppController::Page::virtualCable,
                                 tr (Text::cableCreated, { app.virtualCables()[selected].name }), 3000);
        }
        refresh();
        revealRow();
    };
    onEditor (std::move (dialog));
}

void CablePage::confirm()
{
    const auto result = app.saveCables (pending ? *pending : app.virtualCables());
    if (result.wasOk())
    {
        if (! pending || pending->size() != rows.size())
            expanded = false;
        loaded = false;
    }
    resetEditor();
    revealRow();
    if (result.failed())
    {
        error = result.getErrorMessage();
        refresh();
    }
}

void CablePage::showMixValues()
{
    const int db = juce::roundToInt (volume.getValue()), pan = juce::roundToInt (balance.getValue());
    volumeValue.setText ((db > 0 ? "+" : "") + juce::String (db) + " dB", juce::dontSendNotification);
    balanceValue.setText (pan ? (pan < 0 ? "L " : "R ") + juce::String (std::abs (pan)) + "%" : juce::String ("0"),
                          juce::dontSendNotification);
}

void CablePage::saveMix (juce::Component& control)
{
    auto list = app.virtualCables();
    if (selected >= list.size() || pending || app.cableFileStatus() != CableStore::Status::loaded)
        return;
    auto& cable = list[selected];
    if (&control == &volume) cable.mix.db = juce::roundToInt (volume.getValue());
    if (&control == &balance) cable.mix.balance = juce::roundToInt (balance.getValue());
    if (&control == &buffer) cable.bufferMs = std::max (0, buffer.getSelectedId() - 1);
    if (&control == &autoClock) cable.autoClock = autoClock.getToggleState();
    if (&control == &destination)
    {
        const auto i = destination.getSelectedItemIndex();
        if (i < 0 || i >= targets.size())
            return;
        cable.destination = targets[i];
    }
    const bool monitoring = &control == &listen || &control == &destination;
    if (monitoring)
        cable.listen = listen.getToggleState();
    if (! monitoring && cable == app.virtualCables()[selected])
        return;
    const auto retry = monitoring ? cable.id : juce::String();
    error = app.saveCables (std::move (list), retry).getErrorMessage();
    if (error.isNotEmpty())
        refresh();
    updateMeters (0.0);
}

void CablePage::refresh()
{
    using Status = CableStore::Status;
    const auto& cables = app.virtualCables();
    const auto file = app.cableFileStatus();
    const bool backup = file == Status::recovered;
    const bool broken = file == Status::unsupported || file == Status::unreadable;
    const bool enabled = ! broken && ! backup && ! pending;
    message.setTooltip ({});
    if (pending && changingFormat)
    {
        const auto& target = pending->at (selected);
        question = tr (Text::cableFormatConfirm, { theme::shortenedInMiddle (target.name, message.getFont(), 172),
                                                   formatDescription (target.range.selected()) });
        if (question.containsChar (0x2026))
            message.setTooltip (tr (Text::cableFormatConfirm, { target.name, formatDescription (target.range.selected()) }));
    }
    else if (pending)
        question = tr (Text::cableConfirmDelete, { cables.at (selected).name });
    setTitle (tr (Text::virtualDevices));
    cablesPanel.setTitle (tr (Text::cableList));
    settings.setTitle (tr (Text::cableSettings));
    refreshEngine();
    const bool present = ! cables.empty();
    selected = present ? std::min (selected, cables.size() - 1) : 0;
    refreshFormat();
    empty.setText (tr (Text::cableEmpty), juce::dontSendNotification);
    empty.setVisible (cables.empty() && available && enabled);
    for (auto* child : std::initializer_list<juce::Component*> { &title, &listen,
             &destinationLabel, &destination, &bufferLabel, &buffer, &autoClock,
             &volume, &volumeLabel, &volumeValue, &balance, &balanceLabel, &balanceValue,
             &rename, &remove, &leftMeter, &rightMeter,
             &leftLabel, &rightLabel })
    {
        child->setVisible (present && ! backup);
        child->setEnabled (enabled && (available || child == &remove));
    }
    if (present)
    {
        const auto& cable = cables[selected];
        const auto stereo = cable.range.selected().count == 2;
        for (auto* child : std::initializer_list<juce::Component*> { &balance, &balanceLabel, &balanceValue })
            child->setEnabled (stereo && enabled && available);
        volumeLabel.setText (tr (Text::mixVolume), juce::dontSendNotification);
        balanceLabel.setText (tr (Text::mixBalance), juce::dontSendNotification);
        volume.setTitle (tr (Text::mixVolume));
        balance.setTitle (tr (Text::mixBalance));
        mute.setEnabled (enabled && available && cable.enabled);
        mute.setButtonText (tr (cable.mix.muted ? Text::unmute : Text::mute));
        mute.setTooltip (tr (Text::mixMuteHint, { cable.name }));
        destinationLabel.setText (tr (Text::cableTarget), juce::dontSendNotification);
        destination.setTitle (tr (Text::cableTarget));
        destination.setTooltip (tr (Text::cableTargetHint));
        autoClock.setButtonText (tr (Text::autoClock));
        autoClock.setTooltip (tr (Text::autoClockHint));
        bufferLabel.setText (tr (Text::cableBuffer), juce::dontSendNotification);
        buffer.setTitle (tr (Text::cableBuffer));
        buffer.setTooltip (tr (Text::cableBufferHint));
        fillTargets (app, destination, targets, cable.destination, false);
        const auto format = cable.range.selected();
        buffer.clear (juce::dontSendNotification);
        buffer.addItem (tr (Text::cableBufferAuto, { juce::String (format.autoBufferMs()) }), 1);
        for (int ms : { 5, 10, 20, 40 })
        {
            buffer.addItem (tr (Text::milliseconds, { juce::String (ms) }), ms + 1);
            buffer.setItemEnabled (ms + 1, format.framesPerBlock (static_cast<unsigned> (ms)) <= 1024);
        }
        buffer.setSelectedId (cable.bufferMs + 1, juce::dontSendNotification);
        mute.setToggleState (cable.mix.muted, juce::dontSendNotification);
        autoClock.setToggleState (cable.autoClock, juce::dontSendNotification);
        if (draggingSlider != &volume)
            volume.setValue (cable.mix.db, juce::dontSendNotification);
        if (draggingSlider != &balance)
            balance.setValue (cable.mix.balance, juce::dontSendNotification);
        showMixValues();
    }
    rename.setButtonText (tr (Text::rename));
    remove.setButtonText (tr (Text::remove));
    listen.setButtonText (tr (Text::cableListen));
    notice.refresh();
    listen.setTooltip (tr (Text::cableListenHint));
    rename.setTooltip (tr (Text::cableRenameHint));
    remove.setTooltip (tr (Text::cableRemoveHint));
    sound.setTooltip (tr (Text::cableSoundHint));
    add.setButtonText (tr (Text::cableAdd));
    back.setButtonText (tr (Text::cableBack));
    back.setVisible (! pending && ! backup);
    add.setTooltip (tr (Text::cableHint));
    add.setVisible (enabled && available);
    add.setEnabled (cables.size() < CableStore::limit);
    action.setVisible (pending || (backup && available));
    action.setButtonText (tr (backup ? Text::cableRecover : Text::cableConfirm));
    cancel.setVisible (pending.has_value());
    cancel.setButtonText (tr (Text::cancel));
    sound.setButtonText (tr (Text::openSoundSettings));
    sound.setVisible (! cables.empty() && enabled && available);
    mute.setVisible (sound.isVisible());
    resized();
    if (present && enabled && ! loaded)
        reloadApps();
    else
        updateApps();
}

void CablePage::resetMeters()
{
    leftMeter.reset();
    rightMeter.reset();
    for (auto& row : rows)
        row->meter.reset();
}

void CablePage::updateMeters (double seconds)
{
    // Keep an open menu's item IDs tied to the sessions it showed.
    if (seconds > 0 && loaded && isShowing() && outputRevision != app.appOutputRevision()
        && juce::Component::getCurrentlyModalComponent() == nullptr)
        reloadApps();
    using State = CableEngine::State;
    const auto file = app.cableFileStatus();
    const bool offline = app.needsCables() && app.cableEngineOffline();
    juce::String hint = error;
    if (hint.isEmpty())
    {
        if (pending)
            hint = question;
        else if (file == CableStore::Status::unreadable || file == CableStore::Status::unsupported)
            hint = tr (Text::cableBroken);
        else if (! available)
            hint = tr (Text::cableUnavailable);
        else if (file == CableStore::Status::recovered)
            hint = tr (Text::cableBackup);
        else if (offline)
            hint = tr (Text::engineFailed);
        else if (const auto t = app.virtualTiming(); ! app.simulatesCables() && t.workers
                 && (t.priorityFailed || (app.cableOptions().timerUs && ! t.timerRequested)))
            hint = tr (Text::engineWarning);
    }
    const auto& cables = app.virtualCables();
    if (selected < cables.size())
    {
        const auto& cable = cables[selected];
        const auto* reading = app.cableReading (cable);
        const bool known = reading && reading->listening >= 0;
        const bool ready = cable.enabled && ! offline && available && (app.simulatesCables() || (reading && reading->state == State::ready));
        if (seconds > 0)
        {
            const auto clipped = ready && reading ? reading->clippedChannels : 0;
            leftMeter.setPeak (ready && reading ? reading->leftPeak : 0, seconds, (clipped & 1) != 0);
            rightMeter.setPeak (ready && reading ? reading->rightPeak : 0, seconds, (clipped & 2) != 0);
        }
        listen.setEnabled (ready && ! pending && (known || app.simulatesCables()));
        listen.setToggleState (known ? reading->listening == 1 : cable.listen.value_or (false), juce::dontSendNotification);
        if (hint.isEmpty() && reading && (reading->listenFailed || (ready && ! known)))
            hint = tr (Text::cableListenError);
        if (hint.isEmpty() && reading && reading->nameMismatch)
            hint = tr (Text::cableDifferentName);
    }
    if (hint.isEmpty() && cables.size() >= CableStore::limit)
        hint = tr (Text::cableLimit);
    for (size_t i = 0; i < rows.size() && i < cables.size(); ++i)
    {
        auto& row = *rows[i];
        const auto* reading = app.cableReading (cables[i]);
        const auto state = offline || ! available ? State::failed : reading ? reading->state
                           : app.simulatesCables() ? State::simulated : State::starting;
        const bool isDefault = CableEngine::isDefault (state);
        if (isDefault && hint.isEmpty())
            hint = tr (Text::cableDefaultsHint);
        const bool blocked = isDefault || state == State::blocked;
        const auto canRoute = cables[i].enabled && (state == State::ready || state == State::simulated);
        row.apps.setEnabled (canRoute);
        row.reset.setEnabled (canRoute && row.assigned);
        auto text = Text::cableOpening;
        switch (state)
        {
            case State::starting: break;
            case State::ready:
            case State::simulated:
                if (! reading)
                    text = Text::cableSimulation;
                else if (reading->playback)
                    text = reading->recording ? Text::cableConnected : Text::cableNoReceiver;
                else
                    text = reading->recording ? Text::cableNoSource : Text::cableIdle;
                break;
            case State::blocked: text = Text::cableBlocked; break;
            case State::failed: text = Text::cableProblem; break;
            case State::defaultOutput: text = Text::cableDefaultOutput; break;
            case State::defaultInput: text = Text::cableDefaultInput; break;
            case State::defaultBoth: text = Text::cableDefaultBoth; break;
        }
        if (! cables[i].enabled)
            text = Text::cableOff;
        else if (cables[i].mix.muted && (state == State::ready || state == State::simulated))
            text = Text::muted;
        const auto waiting = text == Text::cableNoSource || text == Text::cableNoReceiver || text == Text::cableIdle
                          || text == Text::cableOpening || text == Text::cableSimulation;
        const auto caption = waiting ? Text::cableWaiting : blocked && cables[i].enabled ? Text::cablePaused : text;
        auto tip = row.label.getText() != cables[i].name ? cables[i].name : juce::String();
        if (caption != text)
            tip += (tip.isEmpty() ? "" : "\n") + tr (text);
        row.setTooltip (tip);
        row.status.setColour (juce::Label::textColourId, ! cables[i].enabled ? theme::secondaryText
                                                        : blocked || state == State::failed || text == Text::muted ? theme::warning
                                                        : text == Text::cableConnected ? theme::accent : theme::secondaryText);
        row.status.setText (tr (caption), juce::dontSendNotification);
        row.meter.setVisible (row.status.isVisible() && (! blocked || ! cables[i].enabled));
        if (seconds > 0.0 && row.meter.isVisible() && cables[i].enabled)
        {
            const auto* signal = canRoute ? reading : nullptr;
            const bool inputOnly = signal && signal->playback && ! signal->recording;
            row.meter.setPeak (inputOnly ? signal->inputPeak : signal ? signal->peak : 0.0f, seconds,
                               signal && ! inputOnly && signal->clippedChannels != 0);
        }
    }
    message.setColour (juce::Label::textColourId, theme::warning);
    message.setText (hint, juce::dontSendNotification);
    if (message.isVisible() != hint.isNotEmpty())
    {
        message.setVisible (hint.isNotEmpty());
        resized();
    }
}

void CablePage::resized()
{
    auto area = getLocalBounds();
    const bool confirmingChange = pending || app.cableFileStatus() == CableStore::Status::recovered;
    auto controls = area.removeFromTop (confirmingChange ? 66 : 40).withTrimmedRight (Workspace::scrollBarSpace);
    if (cancel.isVisible())
    {
        cancel.setBounds (controls.removeFromRight (110).withSizeKeepingCentre (110, theme::controlHeight));
        controls.removeFromRight (8);
    }
    if (sound.isVisible())
    {
        sound.setBounds (controls.removeFromRight (226).withSizeKeepingCentre (226, theme::controlHeight));
        controls.removeFromRight (10);
        mute.setBounds (controls.removeFromRight (136).withSizeKeepingCentre (136, theme::controlHeight));
        controls.removeFromRight (16);
    }
    if (confirmingChange)
    {
        action.setBounds (controls.removeFromRight (164).withSizeKeepingCentre (164, theme::controlHeight));
        message.setBounds (controls.withTrimmedRight (8));
    }
    else
    {
        controls = controls.withSizeKeepingCentre (controls.getWidth(), theme::controlHeight);
        back.setBounds (controls.removeFromLeft (200));
        controls.removeFromLeft (10);
        add.setBounds (controls.removeFromLeft (182));
        if (message.isVisible())
            message.setBounds (area.removeFromBottom (44).withTrimmedRight (Workspace::scrollBarSpace));
    }
    workspace.setBounds (area.withTrimmedTop (4));
    layoutSection (settings);
    layoutSection (cablesPanel);
}

void CablePage::layoutSection (Section& section)
{
    auto area = section.getLocalBounds().reduced (theme::gap, 0).withTrimmedTop (26).withTrimmedBottom (10);
    if (&section == &settings)
    {
        auto heading = area.removeFromTop (37);
        title.setBounds (heading);
        const auto& list = app.virtualCables();
        const auto name = selected < list.size() ? list[selected].name : juce::String();
        title.setText (theme::shortenedInMiddle (name, title.getFont(), juce::jmax (0, heading.getWidth() - 8)), juce::dontSendNotification);
        title.setTooltip (title.getText() != name ? name : juce::String());
        auto meters = area.removeFromTop (26);
        auto left = meters.removeFromLeft ((meters.getWidth() - 12) / 2);
        leftLabel.setBounds (left.removeFromLeft (18));
        leftMeter.setBounds (left);
        meters.removeFromLeft (12);
        rightLabel.setBounds (meters.removeFromLeft (18));
        rightMeter.setBounds (meters);
        const auto slider = [&] (TextLabel& label, TrackSlider& track, TextLabel& value)
        {
            auto line = area.removeFromTop (30);
            label.setBounds (line.removeFromLeft (96));
            value.setBounds (line.removeFromRight (68));
            track.setBounds (line);
        };
        slider (volumeLabel, volume, volumeValue);
        slider (balanceLabel, balance, balanceValue);
        listen.setBounds (area.removeFromTop (30));
        auto outputRow = area.removeFromTop (37).withHeight (theme::controlHeight);
        destinationLabel.setBounds (outputRow.removeFromLeft (96));
        destination.setBounds (outputRow);
        auto bufferRow = area.removeFromTop (37).withHeight (theme::controlHeight);
        bufferLabel.setBounds (bufferRow.removeFromLeft (96));
        autoClock.setBounds (bufferRow.removeFromRight (153));
        buffer.setBounds (bufferRow.withTrimmedRight (8));
        auto actions = area.removeFromTop (theme::controlHeight);
        rename.setBounds (actions.removeFromLeft ((actions.getWidth() - 8) / 2));
        remove.setBounds (actions.withTrimmedLeft (8));
        return;
    }
    if (&section == &engine)
    {
        constexpr int rowHeight = 46;
        for (size_t i : { 4u, 0u, 1u, 2u, 3u })
        {
            auto line = area.removeFromTop (rowHeight).withHeight (theme::controlHeight);
            engineLabels[i].setBounds (line.removeFromLeft (168));
            engineOptions[i].setBounds (line);
        }
        auto buttons = area.removeFromTop (theme::controlHeight);
        journal.setBounds (buttons.removeFromLeft (123));
        install.setBounds (buttons.withTrimmedLeft (6));
        cancelEngine.setBounds (buttons.removeFromLeft (124).withTrimmedLeft (6));
        applyEngine.setBounds (buttons.withTrimmedLeft (6));
        return;
    }
    const auto& cables = app.virtualCables();
    const auto backup = app.cableFileStatus() == CableStore::Status::recovered;
    updateRows (cables.size());
    empty.setBounds (area);
    viewport.setVisible (! cables.empty());
    if (area != viewport.getBounds())
    {
        if (dragged)
            endDrag (false);
        unrolling.finish();
    }
    viewport.setBounds (area);
    constexpr int rowHeight = RowMotion::height;
    const bool open = expanded && ! backup && selected < rows.size();
    if (open && formats.getParentComponent() != rows[selected].get())
        rows[selected]->addChildComponent (formats);
    formats.setVisible (open);
    const auto height = static_cast<int> (rows.size()) * rowHeight + (open ? formatHeight : 0);
    // Keep columns aligned when unfolding introduces a scrollbar.
    const auto width = juce::jmax (0, area.getWidth() - viewport.getScrollBarThickness() - 3);
    const bool sizeChanged = content.getWidth() != width || content.getHeight() != height;
    content.setSize (width, height);
    notice.placeAtBottom (area.withWidth (width));
    for (size_t i = 0; i < rows.size(); ++i)
    {
        auto& row = *rows[i];
        row.index = i;
        const auto& cable = cables[i];
        row.label.setVisible (true);
        row.status.setVisible (! backup);
        row.apps.setVisible (! backup);
        row.mixer.setVisible (! backup);
        row.reload.setVisible (! backup);
        row.reset.setVisible (! backup);
        row.meter.setVisible (! backup);
        row.setEnabled (! backup && ! pending);
        row.setToggleState (selected == i, juce::dontSendNotification);
        const auto unfolded = open && selected == i;
        row.fold.setIcon (unfolded ? theme::Icon::chevronDown : theme::Icon::chevronRight);
        row.fold.setTitle (tr (unfolded ? Text::cableFold : Text::cableUnfold, { cable.name }));
        row.fold.setTooltip (row.fold.getTitle());
        row.power.setEnabled (available || cable.enabled);
        row.power.setToggleState (cable.enabled, juce::dontSendNotification);
        row.power.setTitle (tr (cable.enabled ? Text::cableDisable : Text::cableEnable, { cable.name }));
        row.power.setTooltip (row.power.getTitle());
        if (row.id != cable.id)
            row.appPath.clear();
        if (row.id != cable.id || ! cable.enabled)
        {
            row.id = cable.id;
            row.meter.reset();
        }
        row.setButtonText (cable.name);
        row.setSize (width, rowHeight + (unfolded ? formatHeight : 0));
        auto line = row.getLocalBounds().withHeight (rowHeight);
        line.reduce (6, 0);
        line.removeFromLeft (18);
        const bool compact = line.getWidth() < 440;
        const auto buttonWidth = compact ? 24 : 30;
        row.fold.setBounds (line.removeFromLeft (buttonWidth).withSizeKeepingCentre (buttonWidth, 30));
        line.removeFromLeft (compact ? 3 : 8);
        row.power.setBounds (line.removeFromLeft (30).withSizeKeepingCentre (30, 30));
        const int nameWidth = juce::jlimit (68, 162, (line.getWidth() - 70) / 4);
        for (auto* button : { &row.reset, &row.reload, &row.mixer })
            button->setBounds (line.removeFromRight (buttonWidth).withSizeKeepingCentre (buttonWidth, 30));
        line.removeFromRight (4);
        const int appWidth = juce::jlimit (109, 310, (line.getWidth() - nameWidth - 8) / 2);
        row.apps.setBounds (line.removeFromRight (appWidth).withSizeKeepingCentre (appWidth, 30));
        line.removeFromRight (8);
        row.meter.setHeaderLabelWidth (nameWidth);
        row.meter.setBounds (line.withTrimmedTop (rowHeight / 2).withBottom (row.power.getBottom() + LevelMeter::deviceBarSpace));
        auto nameArea = line.removeFromLeft (nameWidth);
        row.label.setBounds (nameArea.withTop (row.power.getY()).withBottom (rowHeight / 2));
        row.status.setBounds (line.withSizeKeepingCentre (line.getWidth(), 30));
        row.label.setText (theme::shortenedInMiddle (cable.name, row.label.getFont(), juce::jmax (0, row.label.getWidth() - 8)), juce::dontSendNotification);
        if (unfolded)
            formats.setBounds (row.getLocalBounds().withTrimmedTop (rowHeight));
    }
    if (! dragged && (sizeChanged || ! motion.active() || ! isShowing()))
        slideRows (0.0, 1.0);
    if (! open)
        return;
    area = formats.getLocalBounds().reduced (theme::gap, 9);
    constexpr int rowTitle = 114;
    auto labels = area.removeFromTop (20).withTrimmedLeft (rowTitle);
    auto device = area.removeFromTop (35);
    auto processing = area.removeFromTop (35);
    deviceLabel.setBounds (device.removeFromLeft (rowTitle));
    processAudio.setBounds (processing.removeFromLeft (rowTitle));
    for (size_t i = 0; i < 3; ++i)
    {
        const auto column = labels.getWidth() / (3 - static_cast<int> (i));
        formatLabels[i].setBounds (labels.removeFromLeft (column).reduced (3, 0));
        bounds[i].setBounds (device.removeFromLeft (column).reduced (3, 2));
        bounds[i + 3].setBounds (processing.removeFromLeft (column).reduced (3, 2));
    }
    formatNote.setBounds (area.removeFromBottom (22));
    apply.setBounds (area.removeFromRight (118).reduced (3, 2));
    resultFormat.setBounds (area);
}
