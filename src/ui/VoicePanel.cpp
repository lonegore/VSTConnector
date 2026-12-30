#include "ui/VoicePanel.h"
#include "app/DirectRoutes.h"

VoicePanel::VoicePanel (AppController& controller)
    : app (controller), monitor (app, [this] { return app.directRoutes().monitorInput (sourceId); }),
      workspace ({ { &controls, "speed", 0, 353, false },
                   { &signal, "signal", 366, 184, false },
                   { &monitor, "monitoring", 366, MonitorPanel::height, false } }, "speed|signal,monitoring", 2),
      notice (app, AppController::Page::voice)
{
    addAndMakeVisible (workspace);
    for (auto* child : std::initializer_list<juce::Component*> { &sourceLabel, &source, &inputLabel, &input, &outputLabel, &output, &speedLabel, &speedValue, &speed,
             &hint, &limitLabel, &limitValue, &limit, &sensitivityLabel, &sensitivityValue, &sensitivity, &enable, &clear, &mute })
        controls.addAndMakeVisible (child);
    for (auto* child : std::initializer_list<juce::Component*> { &meter, &status, &delayLabel, &delayValue, &delayBar })
        signal.addAndMakeVisible (child);
    controls.addChildComponent (notice);
    workspace.setArrangement (app.appSettings().voicePanelArrangement);
    workspace.onArranged = [this] { app.saveVoiceLayout (sourceId, workspace.arrangement()); };
    delayBar.setPercentageDisplay (false);
    speedValue.setFont (theme::font (24, true));
    speed.setRange (75, 125, 1);
    limit.setRange (1, 30, 1);
    sensitivity.setRange (-18, 18, 1);
    speed.setDoubleClickReturnValue (true, 100);
    limit.setDoubleClickReturnValue (true, 10);
    sensitivity.setDoubleClickReturnValue (true, 0);
    for (auto* slider : { &speed, &limit, &sensitivity })
    {
        slider->onValueChange = [this, slider]
        {
            auto value = app.appSettings().voice (sourceId);
            value.percent = juce::roundToInt (speed.getValue());
            value.limitSeconds = juce::roundToInt (limit.getValue());
            value.sensitivityDb = juce::roundToInt (sensitivity.getValue());
            app.setVoice (sourceId, value);
            updateControls();
            if (slider == &speed && onSpeedChanged)
                onSpeedChanged();
        };
    }
    source.onChange = [this]
    {
        const auto index = source.getSelectedItemIndex();
        if (index < 0 || ids[index] == sourceId)
            return;
        if (app.voiceCable().isMonitorOpen() || (usesApo() && app.audioEngine().monitoredInput() == sourceId))
            app.setListening (false);
        meter.reset();
        sourceId = ids[index];
        app.saveVoiceLayout (sourceId, workspace.arrangement());
        if (! usesApo() && ! app.appSettings().voiceInput.isSet())
            if (const auto* mic = app.directRoutes().monitorInput ({}))
                app.chooseVoiceDevice (*mic);
        refresh();
        app.sendChangeMessage();
    };
    input.onChoose = output.onChoose = [this] (const Endpoint& device) { app.chooseVoiceDevice (device); };
    enable.onClick = [this]
    {
        auto value = app.appSettings().voice (sourceId);
        value.enabled = ! value.enabled;
        app.setVoice (sourceId, value);
        refresh();
    };
    clear.onClick = [this] { app.setVoice (sourceId, app.appSettings().voice (sourceId), true); };
    mute.onClick = [this] { app.setMuted (! app.appSettings().muted); };
}

DirectRoute* VoicePanel::selected() const
{
    for (const auto& route : app.directRoutes().all())
        if (route->direction == EndpointDirection::capture && route->device().id == sourceId && route->isEnabled())
            return route.get();
    return nullptr;
}

void VoicePanel::refresh()
{
    controls.setTitle (tr (Text::voiceSpeed));
    signal.setTitle (tr (Text::voiceSignal));
    sourceLabel.setText (tr (Text::voiceSource), juce::dontSendNotification);
    source.setTitle (tr (Text::voiceSource));
    const auto& settings = app.appSettings();
    juce::StringArray names { tr (Text::voiceCable) };
    const auto firstVisit = ids.isEmpty();
    ids.clear();
    ids.add ({});
    for (const auto& route : app.directRoutes().all())
        if (route->direction == EndpointDirection::capture && route->isEnabled())
        {
            ids.add (route->device().id);
            names.add ("APO: " + route->device().label);
        }
    if (firstVisit)
        sourceId = settings.voiceSource.isEmpty() && ! settings.voiceOutput.isSet() && ids.size() == 2
                 ? ids[1] : settings.voiceSource;
    if (! ids.contains (sourceId))
    {
        meter.reset();
        sourceId.clear();
    }
    source.clear (juce::dontSendNotification);
    source.addItemList (names, 1);
    source.setSelectedItemIndex (ids.indexOf (sourceId), juce::dontSendNotification);
    source.setTooltip (usesApo() ? source.getText() : tr (Text::voiceCableHint));
    inputLabel.setText (tr (Text::voiceMic), juce::dontSendNotification);
    outputLabel.setText (tr (Text::voiceCable), juce::dontSendNotification);
    input.setTitle (inputLabel.getText());
    output.setTitle (outputLabel.getText());
    for (auto* child : std::initializer_list<juce::Component*> { &inputLabel, &input, &outputLabel, &output })
        child->setVisible (! usesApo());
    if (! usesApo())
    {
        input.show (app.endpoints(), EndpointDirection::capture, settings.voiceInput);
        output.show (app.endpoints(), EndpointDirection::render, settings.voiceOutput);
        output.setTooltip (output.getText() + "\n" + tr (Text::voiceCableHint));
        input.setEnabled (! app.voiceCable().isOpen());
        output.setEnabled (! app.voiceCable().isOpen());
    }
    monitor.useVoiceSource (! usesApo());
    meter.setTooltip (usesApo() ? tr (Text::meterInputHint) : juce::String());
    monitor.refresh();

    speedLabel.setText (tr (Text::voiceSpeed), juce::dontSendNotification);
    limitLabel.setText (tr (Text::voiceLimit), juce::dontSendNotification);
    sensitivityLabel.setText (tr (Text::voiceSensitivity), juce::dontSendNotification);
    speed.setTitle (speedLabel.getText());
    limit.setTitle (limitLabel.getText());
    sensitivity.setTitle (sensitivityLabel.getText());
    limit.setTooltip (tr (Text::voiceLimitHint));
    sensitivity.setTooltip (tr (Text::voiceSensitivityHint));
    delayLabel.setText (tr (Text::voiceDelay), juce::dontSendNotification);
    clear.setButtonText (tr (Text::voiceClear));
    clear.setTooltip (tr (Text::voiceClearHint));
    const auto muted = app.appSettings().muted;
    mute.setButtonText (tr (muted ? Text::unmute : Text::mute));
    mute.setToggleState (muted, juce::dontSendNotification);
    updateControls();
    notice.refresh();
    layoutSection (controls);
}

void VoicePanel::updateControls()
{
    const auto value = app.appSettings().voice (sourceId);
    speed.setValue (value.percent, juce::dontSendNotification);
    speedValue.setText (formatNumber (0.01 * value.percent, 2) + "×", juce::dontSendNotification);
    limit.setValue (value.limitSeconds, juce::dontSendNotification);
    limitValue.setText (tr (Text::voiceSeconds, { juce::String (value.limitSeconds) }), juce::dontSendNotification);
    sensitivity.setValue (value.sensitivityDb, juce::dontSendNotification);
    sensitivityValue.setText ((value.sensitivityDb > 0 ? "+" : "") + juce::String (value.sensitivityDb) + " dB", juce::dontSendNotification);
    const auto reserve = tr (Text::voiceSeconds, { formatNumber (10.0 - 1000.0 / value.percent, 2) });
    hint.setText (value.percent > 100 ? tr (Text::voiceFastHint, { reserve })
                                      : tr (value.percent < 100 ? Text::voiceSlowHint : Text::voiceNormalHint), juce::dontSendNotification);
    enable.setButtonText (tr (usesApo() ? (value.enabled ? Text::voiceOff : Text::voiceOn)
                                         : (value.enabled ? Text::stop : Text::start)));
    enable.setToggleState (value.enabled, juce::dontSendNotification);
    enable.setEnabled (value.enabled || (usesApo() ? app.directRoutes().monitorInput (sourceId) != nullptr
                                                  : app.appSettings().voiceInput.isSet() && app.appSettings().voiceOutput.isSet()));
    updateStatus();
}

void VoicePanel::updateMeter (double seconds)
{
    auto* route = selected();
    meter.setPeak (route ? route->outputPeak() : app.takeVoicePeak(), seconds);
    updateStatus();
}

AppController::Status VoicePanel::effectStatus() const
{
    using Status = AppController::Status;
    const auto* route = selected();
    const auto draining = route ? route->voiceStatus().draining : app.voiceCable().voiceSpeed().status().draining;
    if (! app.appSettings().voice (sourceId).enabled && ! draining)
        return Status::stopped;
    if (usesApo() ? ! route || route->effectsStopped() : ! app.voiceCable().isRunning())
        return Status::stopped;
    if (route && route->link() != CaptureHost::Link::connected)
        return Status::waiting;
    return app.appSettings().muted ? Status::muted : Status::running;
}

void VoicePanel::updateStatus()
{
    const auto value = app.appSettings().voice (sourceId);
    const auto* route = selected();
    const auto state = route ? route->voiceStatus() : app.voiceCable().voiceSpeed().status();
    const auto stopped = route ? route->effectsStopped() : ! app.voiceCable().isRunning();
    const auto label = ! usesApo() && ! enable.isEnabled() ? Text::voiceStartCable
                     : app.appSettings().muted ? Text::muted : ! route && stopped ? Text::stopped
                     : state.draining ? Text::voiceDraining
                     : ! value.enabled ? Text::voiceIdle : stopped ? Text::stopped
                     : route && route->link() != CaptureHost::Link::connected ? Text::waitingForDevice
                     : state.buffering ? Text::voiceBuffering : state.limited ? Text::voiceLimited
                     : state.speech ? Text::voiceSpeech : Text::voicePause;
    status.setText (label == Text::voicePause && value.percent == 100 ? tr (Text::voiceNormalHint) : tr (label),
                    juce::dontSendNotification);
    const auto number = tr (Text::voiceSeconds, { formatNumber (state.delayMs * 0.001, 2) });
    delayValue.setText (number, juce::dontSendNotification);
    delayFraction = std::min (1.0, state.delayMs / (1000.0 * (value.percent > 100 ? 2 : value.limitSeconds)));
    clear.setEnabled (state.delayMs > 0);
}

void VoicePanel::layoutSection (Section& section)
{
    auto r = section.getLocalBounds().reduced (theme::gap, 0);
    if (&section == &signal)
    {
        r.removeFromTop (32);
        status.setBounds (r.removeFromTop (30));
        meter.setBounds (r.removeFromTop (24));
        r.removeFromTop (24);
        delayValue.setBounds (r.removeFromTop (24));
        delayLabel.setBounds (delayValue.getBounds().withTrimmedRight (100));
        delayBar.setBounds (r.withTrimmedTop (4).removeFromTop (8));
        return;
    }

    r = r.withTrimmedTop (30).withTrimmedBottom (theme::gap);
    auto buttons = r.removeFromBottom (theme::controlHeight);
    mute.setBounds (buttons.removeFromRight (127));
    buttons.removeFromRight (8);
    enable.setBounds (buttons.removeFromLeft ((buttons.getWidth() - 8) / 2));
    clear.setBounds (buttons.withTrimmedLeft (8));
    sourceLabel.setBounds (r.removeFromTop (20));
    source.setBounds (r.removeFromTop (theme::controlHeight));
    if (! usesApo())
    {
        r.removeFromTop (5);
        auto names = r.removeFromTop (18);
        auto boxes = r.removeFromTop (theme::controlHeight);
        const auto half = (r.getWidth() - 10) / 2;
        inputLabel.setBounds (names.removeFromLeft (half));
        outputLabel.setBounds (names.withTrimmedLeft (10));
        input.setBounds (boxes.removeFromLeft (half));
        output.setBounds (boxes.withTrimmedLeft (10));
    }
    const auto compact = ! usesApo();
    const auto row = [&] (TextLabel& name, TextLabel& value, juce::Slider& slider, int height)
    {
        r.removeFromTop (compact ? 4 : 8);
        auto line = r.removeFromTop (height);
        value.setBounds (line.removeFromRight (100));
        name.setBounds (line);
        slider.setBounds (r.removeFromTop (compact ? 22 : 26));
    };
    row (speedLabel, speedValue, speed, 32);
    hint.setBounds (r.removeFromTop (compact ? 21 : 32));
    row (limitLabel, limitValue, limit, compact ? 18 : 22);
    row (sensitivityLabel, sensitivityValue, sensitivity, compact ? 18 : 22);
    notice.placeAtBottom (controls.getLocalBounds().reduced (theme::gap).withTrimmedBottom (40));
}
