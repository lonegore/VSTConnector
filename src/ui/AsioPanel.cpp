#include "ui/AsioPanel.h"
#include "app/Strings.h"

AsioPanel::AsioPanel (AppController& controller) : app (controller), route (app.asioRoute())
{
    for (auto* child : std::initializer_list<juce::Component*> { &driverLabel, &driver, &refreshButton, &inputLabel, &input,
            &outputLabel, &output, &inMeter, &outMeter, &rateLabel, &rate, &bufferLabel, &buffer, &sendLabel, &send,
            &levelLabel, &levelValue, &level, &applyLevel, &panel, &report, &start, &mute })
        addAndMakeVisible (child);
    for (auto* label : { &driverLabel, &inputLabel, &outputLabel, &rateLabel, &bufferLabel, &sendLabel })
        label->setColour (juce::Label::textColourId, theme::secondaryText);
    refreshButton.onClick = [this]
    {
        route.refreshDrivers();
        if (route.driver().isNotEmpty())
            route.selectDriver (route.driver());
    };
    driver.onChange = [this] { route.selectDriver (driver.getText()); };
    panel.onClick = [this] { route.selectDriver (route.driver(), true); };
    for (auto* box : { &input, &output, &rate, &buffer, &send })
        box->onChange = [this] { apply(); };
    level.setRange (AsioRoute::minSendDb, AsioRoute::maxSendDb, 1.0);
    level.setDoubleClickReturnValue (true, 0.0);
    level.setMouseClickGrabsKeyboardFocus (false);
    level.textFromValueFunction = [] (double db)
    {
        return (db > 0 ? "+" : "") + juce::String (juce::roundToInt (db)) + " dB";
    };
    level.onValueChange = [this]
    {
        applyLevel.setEnabled (level.isEnabled() && level.getValue() != route.sendLevelDb());
        levelValue.setText (level.getTextFromValue (level.getValue()), juce::dontSendNotification);
    };
    applyLevel.setEnabled (false);
    applyLevel.onClick = [this]
    {
        route.setSendLevelDb (juce::roundToInt (level.getValue()));
        applyLevel.setEnabled (false);
        refresh();
    };
    mute.onClick = [this] { route.toggleMute(); };
    start.onClick = [this]
    {
        if (route.audio().isOpen())
            route.stop();
        else
            route.start();
    };
    report.onClick = [this] { onReport(); };
}

void AsioPanel::apply()
{
    auto next = route.format();
    if (input.getSelectedId() > 0)
        next.input = input.getSelectedItemIndex();
    if (output.getSelectedId() > 0)
        next.output = 2 * output.getSelectedItemIndex();
    if (rate.getSelectedId() > 0)
        next.rate = route.rates()[rate.getSelectedItemIndex()];
    if (buffer.getSelectedId() > 0)
        next.frames = route.buffers()[buffer.getSelectedItemIndex()];
    route.configure (next, destinations[send.getSelectedItemIndex()]);
}

void AsioPanel::refresh()
{
    const auto& audio = route.audio();
    const auto running = audio.isOpen();
    const auto format = running ? audio.actual : route.format();
    setTitle ("ASIO");
    const auto fill = [running] (TextLabel& label, DropDown& box, Text caption, const juce::StringArray& names, int index)
    {
        label.setText (tr (caption), juce::dontSendNotification);
        box.setTitle (tr (caption));
        box.clear (juce::dontSendNotification);
        box.addItemList (names, 1);
        box.setSelectedItemIndex (index, juce::dontSendNotification);
        box.setTooltip (box.getText());
        box.setEnabled (! running && ! names.isEmpty());
    };
    fill (driverLabel, driver, Text::asioDriver, route.drivers(), route.drivers().indexOf (route.driver()));
    driver.setTextWhenNothingSelected (tr (route.drivers().isEmpty() ? Text::asioNoDrivers : Text::asioSelect));
    juce::StringArray inputs, outputs, rates, buffers, sends;
    for (int i = 0; i < route.inputs().size(); ++i)
        inputs.add (juce::String (i + 1) + "  " + route.inputs()[i]);
    for (int i = 0; i < route.outputs().size(); i += 2)
    {
        const auto pair = i + 1 < route.outputs().size();
        outputs.add (juce::String (i + 1) + (pair ? " / " + juce::String (i + 2) : juce::String()) + "  "
                     + route.outputs()[i] + (pair ? " + " + route.outputs()[i + 1] : juce::String()));
    }
    auto frequencies = route.rates();
    auto sizes = route.buffers();
    if (running)
    {
        frequencies.addIfNotAlreadyThere (format.rate);
        sizes.addIfNotAlreadyThere (format.frames);
    }
    for (const auto hz : frequencies)
        rates.add (formatRate (hz));
    for (const auto size : sizes)
        buffers.add (juce::String (size) + (format.rate > 0 ? " (" + tr (Text::milliseconds, {
            formatNumber (1000.0 * size / format.rate, 1) }) + ")" : juce::String()));
    fill (inputLabel, input, Text::input, inputs, format.input);
    fill (outputLabel, output, Text::output, outputs, format.output < 0 ? -1 : format.output / 2);
    fill (rateLabel, rate, Text::asioRate, rates, frequencies.indexOf (format.rate));
    fill (bufferLabel, buffer, Text::bufferSize, buffers, sizes.indexOf (format.frames));
    if (format.rate > 0 && format.frames > 0)
        buffer.setTooltip (formatBuffer (format.frames, format.rate));
    input.setTextWhenNothingSelected (tr (route.driver().isEmpty() ? Text::asioSelect : Text::asioProbe));
    destinations.clear();
    destinations.add ({});
    sends.add (tr (Text::asioOff));
    for (const auto& device : app.endpoints().endpoints())
        if (device.direction == EndpointDirection::capture)
        {
            destinations.add (device.id);
            sends.add (device.name);
        }
    if (! destinations.contains (route.sendId()))
    {
        destinations.add (route.sendId());
        sends.add (tr (Text::deviceMissing, { tr (Text::input) }));
    }
    fill (sendLabel, send, Text::asioRouting, sends, destinations.indexOf (route.sendId()));
    if (running && route.sendId().isNotEmpty())
    {
        const auto mix = route.mixStatus();
        const auto status = mix == AsioRoute::Mix::paused ? Text::asioMixPaused
                          : mix == AsioRoute::Mix::muted ? Text::muted
                          : mix == AsioRoute::Mix::on ? Text::running : Text::asioMixWaiting;
        sendLabel.setText (tr (Text::asioRouting) + ": " + tr (status), juce::dontSendNotification);
    }
    send.setTooltip (send.getText() + "\n" + tr (Text::asioSend));
    levelLabel.setText (tr (Text::asioGuitarLevel), juce::dontSendNotification);
    level.setTitle (tr (Text::asioGuitarLevel));
    level.setTooltip (tr (Text::asioGuitarLevelHint));
    applyLevel.setButtonText (tr (Text::cableApply));
    if (! applyLevel.isEnabled() || levelDestination != route.sendId())
        level.setValue (route.sendLevelDb(), juce::dontSendNotification);
    levelDestination = route.sendId();
    level.setEnabled (route.sendId().isNotEmpty());
    level.onValueChange();
    level.setAlpha (level.isEnabled() ? 1.0f : 0.4f);
    refreshButton.setEnabled (! running);
    refreshButton.setTitle (tr (Text::asioReset));
    refreshButton.setTooltip (tr (Text::asioRescan));
    panel.setButtonText (tr (Text::asioPanel));
    panel.setEnabled (! running && route.canShowPanel());
    report.setButtonText (tr (Text::asioReport));
    report.setTooltip (tr (Text::asioReportHint));
    start.setEnabled (running || route.ready());
    start.setButtonText (tr (running ? Text::stop : Text::start));
    mute.setButtonText (tr (audio.isMuted() ? Text::unmute : Text::mute));
    mute.setToggleState (audio.isMuted(), juce::dontSendNotification);
    mute.setTooltip (tr (Text::asioMuted));
}

void AsioPanel::updateMeters (double seconds)
{
    inMeter.setPeak (route.inputPeak(), seconds);
    outMeter.setPeak (route.outputPeak(), seconds);
}

void AsioPanel::resized()
{
    auto area = contentArea().withTrimmedTop (18);
    const auto row = [] (juce::Rectangle<int> r, TextLabel& label, DropDown& box)
    {
        label.setBounds (r.removeFromTop (18));
        box.setBounds (r.withTrimmedTop (3).removeFromTop (theme::controlHeight));
    };
    auto first = area.removeFromTop (60);
    refreshButton.setBounds (first.removeFromRight (30).withTrimmedTop (21).withHeight (31));
    row (first.withTrimmedRight (5), driverLabel, driver);
    row (area.removeFromTop (54), inputLabel, input);
    inMeter.setBounds (area.removeFromTop (18));
    area.removeFromTop (5);
    row (area.removeFromTop (54), outputLabel, output);
    outMeter.setBounds (area.removeFromTop (18));
    area.removeFromTop (5);
    auto format = area.removeFromTop (60);
    row (format.removeFromLeft (108), rateLabel, rate);
    row (format.withTrimmedLeft (8), bufferLabel, buffer);
    row (area.removeFromTop (60), sendLabel, send);
    auto volume = area.removeFromTop (18);
    levelValue.setBounds (volume.removeFromRight (62));
    levelLabel.setBounds (volume);
    auto track = area.removeFromTop (24);
    applyLevel.setBounds (track.removeFromRight (97).expanded (0, 2));
    level.setBounds (track.withTrimmedRight (8));
    area.removeFromTop (10);
    auto buttons = area.removeFromTop (theme::controlHeight);
    start.setBounds (buttons.removeFromLeft ((buttons.getWidth() - 8) / 2));
    mute.setBounds (buttons.withTrimmedLeft (8));
    area.removeFromTop (10);
    buttons = area.removeFromTop (theme::controlHeight);
    panel.setBounds (buttons.removeFromLeft (109));
    report.setBounds (buttons.withTrimmedLeft (8));
}

AsioDetails::AsioDetails (const AsioRoute& asio) : Sheet (548, 422), route (asio)
{
    for (auto* child : std::initializer_list<juce::Component*> { &hint, &details, &copy, &done })
        addAndMakeVisible (child);
    details.setMinimumHorizontalScale (1.0f);
    copy.onClick = [this]
    {
        juce::SystemClipboard::copyTextToClipboard (details.getText());
        copy.setButtonText (tr (Text::asioCopied));
    };
    done.onClick = [this] { close(); };
    refresh();
}

void AsioDetails::refresh()
{
    details.setText (route.report(), juce::dontSendNotification);
    setHeading (tr (Text::asioReport));
    hint.setText (tr (Text::asioReportHint), juce::dontSendNotification);
    copy.setButtonText (tr (Text::asioCopy));
    done.setButtonText (tr (Text::close));
}

void AsioDetails::resized()
{
    auto area = contentArea();
    auto buttons = area.removeFromBottom (theme::controlHeight);
    done.setBounds (buttons.removeFromRight (102));
    copy.setBounds (buttons.removeFromLeft (176));
    hint.setBounds (area.removeFromBottom (57));
    details.setBounds (area);
}
