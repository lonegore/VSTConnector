#include "ui/DevicePanels.h"

#include "app/Strings.h"

#include <algorithm>

namespace
{

constexpr int openSoundSettingsId = 1000;

} // namespace

void openRecordingDevices()
{
    const auto system = juce::File::getSpecialLocation (juce::File::windowsSystemDirectory);
    system.getChildFile ("control.exe").startAsProcess ("mmsys.cpl,,1");
}

void DeviceBox::show (const EndpointCatalog& catalog, EndpointDirection direction, const DeviceChoice& chosen, const juce::String& exceptId)
{
    std::vector<Endpoint> devices;
    std::copy_if (catalog.endpoints().begin(), catalog.endpoints().end(), std::back_inserter (devices), [&] (const Endpoint& endpoint)
                  { return endpoint.direction == direction && endpoint.id != exceptId && ! endpoint.sarId.startsWithIgnoreCase ("VstcApp"); });
    const auto selected = std::find_if (devices.begin(), devices.end(), [&chosen] (const Endpoint& device) { return device.id == chosen.id; });
    const auto isMissing = chosen.isSet() && selected == devices.end();
    juce::StringArray labels;

    const auto display = [] (const juce::String& name)
    {
        const juce::String suffix (" (Synchronous Audio Router)");
        return name.endsWithIgnoreCase (suffix) ? name.dropLastCharacters (suffix.length()) + " (SAR)" : name;
    };
    for (const auto& device : devices)
        labels.add (display (device.name));

    if (isMissing)
        labels.add (tr (Text::deviceMissing, { display (chosen.label) }));

    setTextWhenNothingSelected (tr (Text::chooseDevice));
    setTextWhenNoChoicesAvailable (tr (Text::chooseDevice));

    if (devices != shownDevices || labels.joinIntoString ("\n") != shownLabels)
    {
        shownDevices = devices;
        shownLabels = labels.joinIntoString ("\n");
        clear (juce::dontSendNotification);
        addItemList (labels, 1);

        if (isMissing)
            setItemEnabled (labels.size(), false);

        onChange = [this]
        {
            if (const auto index = getSelectedItemIndex(); juce::isPositiveAndBelow (index, shownDevices.size()))
                onChoose (Endpoint (shownDevices[static_cast<size_t> (index)]));
        };
    }

    const auto index = isMissing ? labels.size() - 1 : chosen.isSet() ? static_cast<int> (selected - devices.begin()) : -1;
    setSelectedItemIndex (index, juce::dontSendNotification);
    setTooltip (index >= 0 ? labels[index] : juce::String());
}

AudioPanel::AudioPanel (AppController& appController) : controller (appController)
{
    for (auto* child : std::initializer_list<juce::Component*> { &inputLabel, &inputBox, &inputMeter, &outputLabel, &outputBox, &outputMeter,
                                                                 &rateLabel, &rateBox, &bufferLabel, &bufferBox, &startButton, &muteButton })
        addAndMakeVisible (child);

    inputBox.onChoose = [this] (const Endpoint& device) { controller.chooseDevice (EndpointDirection::capture, device); };
    outputBox.onChoose = [this] (const Endpoint& device) { controller.chooseDevice (EndpointDirection::render, device); };
    bufferBox.onChange = [this]
    {
        if (const auto index = bufferBox.getSelectedItemIndex(); juce::isPositiveAndBelow (index, bufferSizes.size()))
            controller.setBufferFrames (bufferSizes[static_cast<size_t> (index)]);
    };
    rateBox.onChange = [this]
    {
        // Windows owns the rate of a shared device, so the list leads to its settings.
        if (rateBox.getSelectedId() == openSoundSettingsId)
            openRecordingDevices();

        rateBox.setSelectedId (1, juce::dontSendNotification);
    };
    startButton.onClick = [this] { controller.toggleRunning(); };
    muteButton.onClick = [this] { controller.setMuted (! controller.appSettings().muted); };
}

void AudioPanel::refresh()
{
    const auto& settings = controller.appSettings();
    const auto& route = controller.audioState().route();
    const auto status = controller.status();
    const auto isActive = status == AppController::Status::running || status == AppController::Status::muted
                       || status == AppController::Status::waiting;

    setTitle (tr (Text::audioDevices));
    inputLabel.setText (tr (Text::input), juce::dontSendNotification);
    outputLabel.setText (tr (Text::output), juce::dontSendNotification);
    rateLabel.setText (tr (Text::sampleRate), juce::dontSendNotification);
    bufferLabel.setText (tr (Text::bufferSize), juce::dontSendNotification);
    inputBox.setTitle (tr (Text::input));
    outputBox.setTitle (tr (Text::output));
    rateBox.setTitle (tr (Text::sampleRate));
    bufferBox.setTitle (tr (Text::bufferSize));
    startButton.setButtonText (tr (isActive ? Text::stop : Text::start));
    muteButton.setButtonText (tr (settings.muted ? Text::unmute : Text::mute));
    muteButton.setToggleState (settings.muted, juce::dontSendNotification);

    inputBox.show (controller.endpoints(), EndpointDirection::capture, settings.input);
    outputBox.show (controller.endpoints(), EndpointDirection::render, settings.output);

    rateBox.clear (juce::dontSendNotification);
    const auto rate = route.input.sampleRateHz > 0.0 ? route.input.sampleRateHz : route.output.sampleRateHz;
    rateBox.setTextWhenNothingSelected (juce::String::charToString (0x2014));

    if (rate > 0.0)
    {
        rateBox.addItem (formatRate (rate), 1);
        rateBox.addItem (tr (Text::openSoundSettings), openSoundSettingsId);
        rateBox.setSelectedId (1, juce::dontSendNotification);
    }

    rateBox.setTooltip (tr (Text::rateUnknown));
    refreshBufferSizes();
}

void AudioPanel::refreshBufferSizes()
{
    const auto& settings = controller.appSettings();
    const auto& route = controller.audioState().route();
    bufferSizes = route.bufferSizes;
    bufferBox.clear (juce::dontSendNotification);
    bufferBox.setTextWhenNothingSelected (juce::String::charToString (0x2014));

    for (size_t index = 0; index < bufferSizes.size(); ++index)
        bufferBox.addItem (formatBuffer (bufferSizes[index], route.input.sampleRateHz), static_cast<int> (index) + 1);

    bufferBox.setTooltip (bufferSizes.empty() ? juce::String()
                                              : tr (Text::bufferHint, { formatBuffer (route.input.minPeriodFrames, route.input.sampleRateHz) }));
    const auto selected = std::find (bufferSizes.begin(), bufferSizes.end(), settings.bufferFrames);
    bufferBox.setSelectedItemIndex (selected == bufferSizes.end() ? -1 : static_cast<int> (selected - bufferSizes.begin()),
                                    juce::dontSendNotification);
}

void AudioPanel::updateMeters (AudioEngine::Peaks peaks, double seconds)
{
    inputMeter.setPeak (peaks.input, seconds);
    outputMeter.setPeak (peaks.output, seconds);
}

void AudioPanel::resized()
{
    auto area = contentArea().withTrimmedTop (18);
    const auto addRow = [&area] (juce::Component& label, juce::Component& control, int spaceBelow)
    {
        label.setBounds (area.removeFromTop (18));
        area.removeFromTop (3);
        control.setBounds (area.removeFromTop (theme::controlHeight));
        area.removeFromTop (spaceBelow);
    };

    addRow (inputLabel, inputBox, 4);
    inputMeter.setBounds (area.removeFromTop (18));
    area.removeFromTop (5);
    addRow (outputLabel, outputBox, 4);
    outputMeter.setBounds (area.removeFromTop (18));
    area.removeFromTop (5);
    addRow (rateLabel, rateBox, 8);
    addRow (bufferLabel, bufferBox, 11);

    auto buttons = area.removeFromTop (theme::controlHeight + 1);
    startButton.setBounds (buttons.removeFromLeft ((buttons.getWidth() - 10) / 2));
    muteButton.setBounds (buttons.withTrimmedLeft (10));
}

MonitorPanel::MonitorPanel (AppController& appController, std::function<const Endpoint*()> source)
    : controller (appController), directInput (std::move (source))
{
    for (auto* child : std::initializer_list<juce::Component*> { &deviceBox, &levelSlider, &levelLabel, &listenButton, &applyLevel })
        addAndMakeVisible (child);

    deviceBox.onChoose = [this] (const Endpoint& device) { controller.chooseMonitor (device); };
    levelSlider.setRange (-60.0, 0.0, 1.0);
    levelSlider.setDoubleClickReturnValue (true, -18.0);
    levelSlider.setMouseClickGrabsKeyboardFocus (false);
    levelSlider.onValueChange = [this]
    {
        applyLevel.setEnabled (levelSlider.getValue() != controller.appSettings().monitorLevelDb);
        levelLabel.setText (juce::String (juce::roundToInt (levelSlider.getValue())).replace ("-", juce::String::charToString (0x2212)) + " dB",
                            juce::dontSendNotification);
    };
    applyLevel.setEnabled (false);
    applyLevel.onClick = [this]
    {
        controller.setMonitorLevel (static_cast<float> (levelSlider.getValue()));
        applyLevel.setEnabled (false);
        refresh();
    };
    listenButton.onClick = [this]
    {
        if (controller.isListening())
            controller.setListening (false);
        else if (! directInput || cable)
            controller.setListening (true, {}, page);
        else if (const auto* input = directInput())
            controller.setListening (true, input->id, page);
    };
}

void MonitorPanel::refresh()
{
    const auto& settings = controller.appSettings();
    const auto isListening = controller.isListening();
    setTitle (tr (Text::monitoring));
    deviceBox.setTitle (tr (Text::monitoring));
    const auto direct = directInput && ! cable;
    const auto exclude = cable ? settings.voiceOutput.id : ! direct || controller.audioState().isRunning() ? settings.output.id : juce::String();
    deviceBox.show (controller.endpoints(), EndpointDirection::render, settings.monitor, exclude);
    levelSlider.setTitle (tr (Text::monitorLevel));
    levelSlider.setTooltip (tr (Text::monitorLevel));
    applyLevel.setButtonText (tr (Text::cableApply));
    if (! applyLevel.isEnabled() || levelDevice != settings.monitor.id)
        levelSlider.setValue (settings.monitorLevelDb, juce::dontSendNotification);
    levelDevice = settings.monitor.id;
    levelSlider.onValueChange();
    listenButton.setButtonText (tr (isListening ? Text::stopListening : Text::listen));
    listenButton.setToggleState (isListening, juce::dontSendNotification);
    const auto* input = direct ? directInput() : nullptr;
    listenButton.setEnabled (isListening || (direct ? input != nullptr : cable ? controller.voiceCable().isRunning()
                                                                              : controller.audioState().isRunning()));
    auto hint = tr (Text::monitorHint);
    if (direct && ! isListening)
        hint = input ? input->name + "\n" + hint : tr (Text::monitorInputHint);
    listenButton.setTooltip (hint);
}

void MonitorPanel::resized()
{
    auto area = contentArea().withTrimmedTop (23);
    deviceBox.setBounds (area.removeFromTop (theme::controlHeight));
    area.removeFromTop (10);
    auto level = area.removeFromTop (24);
    applyLevel.setBounds (level.removeFromRight (97).expanded (0, 2));
    level.removeFromRight (6);
    levelLabel.setBounds (level.removeFromRight (52));
    levelSlider.setBounds (level);
    area.removeFromTop (10);
    listenButton.setBounds (area.removeFromTop (theme::controlHeight + 1));
}
