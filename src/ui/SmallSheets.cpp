#include "ui/SmallSheets.h"
#include "ui/StatusBar.h"
#include "app/DirectRoutes.h"
#include <windows.h>

namespace
{

constexpr int questionWidth = 440;

/** In the given order at the right edge, each as wide as its text. The action comes before "Cancel". */
void placeButtons (juce::Rectangle<int> area, std::initializer_list<PushButton*> buttons)
{
    auto row = area.removeFromBottom (theme::controlHeight + 1);

    for (auto next = std::rbegin (buttons); next != std::rend (buttons); ++next)
        if (auto* button = *next; button->isVisible())
        {
            const auto width = juce::jmax (104, juce::GlyphArrangement::getStringWidthInt (theme::font(), button->getButtonText()) + 30);
            button->setBounds (row.removeFromRight (width));
            row.removeFromRight (10);
        }
}

/** Tall enough for the text of a question, whatever the language. */
int questionHeight (const juce::String& question)
{
    juce::AttributedString text (question);
    text.setFont (theme::font());
    juce::TextLayout layout;
    layout.createLayout (text, static_cast<float> (questionWidth - 60));
    return juce::jmax (170, juce::roundToInt (layout.getHeight() * 1.15f) + 134);
}

} // namespace

NameSheet::NameSheet (Text heading, Text confirmation, const juce::String& initialName, std::function<void (const juce::String&)> accepted,
                      Text prompt)
    : Sheet (420, 186), headingText (heading), confirmText (confirmation), promptText (prompt), onAccept (std::move (accepted))
{
    for (auto* child : std::initializer_list<juce::Component*> { &label, &editor, &confirmButton, &cancelButton })
        addAndMakeVisible (child);

    editor.setFont (theme::font());
    editor.setIndents (10, 0);
    editor.setJustification (juce::Justification::centredLeft);
    editor.setInputRestrictions (80);
    editor.setText (initialName, false);
    editor.setSelectAllWhenFocused (true);
    editor.onReturnKey = [this] { accept(); };
    editor.onEscapeKey = [this] { close(); };
    editor.onTextChange = [this] { confirmButton.setEnabled (editor.getText().trim().isNotEmpty()); };
    confirmButton.onClick = [this] { accept(); };
    cancelButton.onClick = [this] { close(); };
    editor.setWantsKeyboardFocus (true);
    refresh();
}

void NameSheet::accept()
{
    const auto name = editor.getText().trim();

    if (name.isEmpty())
        return;

    onAccept (name);
    close();
}

void NameSheet::refresh()
{
    setHeading (tr (headingText).trimCharactersAtEnd (juce::String::charToString (0x2026)));
    label.setText (tr (promptText), juce::dontSendNotification);
    editor.setTitle (tr (Text::profileName));
    confirmButton.setButtonText (tr (confirmText));
    cancelButton.setButtonText (tr (Text::cancel));
}

void NameSheet::resized()
{
    auto area = contentArea();
    placeButtons (area, { &confirmButton, &cancelButton });
    label.setBounds (area.removeFromTop (22));
    editor.setBounds (area.removeFromTop (theme::controlHeight));
}

QuestionSheet::QuestionSheet (Text heading, juce::String questionText, Text confirmation, std::function<void()> accept)
    : Sheet (questionWidth, questionHeight (questionText)), headingText (heading), confirmText (confirmation), question (std::move (questionText))
{
    for (auto* child : std::initializer_list<juce::Component*> { &label, &confirmButton, &cancelButton })
        addAndMakeVisible (child);

    label.setJustificationType (juce::Justification::topLeft);
    confirmButton.onClick = [this, accept = std::move (accept)]
    {
        accept();
        close();
    };
    cancelButton.onClick = [this] { close(); };
    refresh();
}

void QuestionSheet::refresh()
{
    setHeading (tr (headingText).trimCharactersAtEnd (juce::String::charToString (0x2026)));
    label.setText (question, juce::dontSendNotification);
    confirmButton.setButtonText (tr (confirmText));
    cancelButton.setButtonText (tr (Text::cancel));
}

void QuestionSheet::resized()
{
    auto area = contentArea();
    placeButtons (area, { &confirmButton, &cancelButton });
    label.setBounds (area.withTrimmedBottom (40));
}

SafeStartSheet::SafeStartSheet (AppController& appController) : Sheet (560, 200), controller (appController)
{
    for (auto* child : std::initializer_list<juce::Component*> { &label, &withoutButton, &disableButton, &normalButton })
        addAndMakeVisible (child);

    label.setJustificationType (juce::Justification::topLeft);
    const auto choose = [this] (AppController::SafeStartChoice choice)
    {
        return [this, choice]
        {
            controller.resolveSafeStart (choice);
            close();
        };
    };
    withoutButton.onClick = choose (AppController::SafeStartChoice::withoutPlugins);
    disableButton.onClick = choose (AppController::SafeStartChoice::withoutSuspect);
    normalButton.onClick = choose (AppController::SafeStartChoice::loadAll);
    refresh();
}

void SafeStartSheet::refresh()
{
    const auto& offer = controller.safeStartOffer();

    if (! offer.has_value())
        return;

    setHeading (tr (Text::safeStartTitle));
    label.setText (tr (Text::safeStartTextEffect, { offer->effectName }), juce::dontSendNotification);
    withoutButton.setButtonText (tr (Text::safeStartWithout));
    disableButton.setButtonText (tr (Text::safeStartDisable));
    normalButton.setButtonText (tr (Text::safeStartNormal));
    resized();
}

void SafeStartSheet::resized()
{
    auto area = contentArea();
    placeButtons (area, { &withoutButton, &disableButton, &normalButton });
    label.setBounds (area.withTrimmedBottom (40));
}

DetailsSheet::DetailsSheet (AppController& appController, AppController::Page page)
    : Sheet (page == AppController::Page::virtualCable ? 524 : 460, 468), controller (appController),
      direct (page == AppController::Page::direct), voice (page == AppController::Page::voice),
      virtualCable (page == AppController::Page::virtualCable)
{
    addAndMakeVisible (hint);
    addAndMakeVisible (resetButton);
    if (virtualCable)
    {
        addAndMakeVisible (scope);
        scope.addItem (tr (Text::cableAll), 1);
        for (const auto& cable : controller.virtualCables())
            scope.addItem (cable.name, scope.getNumItems() + 1);
        scope.setSelectedId (1, juce::dontSendNotification);
        scope.setTitle (tr (Text::cableTiming));
        scope.setTooltip (tr (Text::cableScopeHint));
        scope.onChange = [this] { pointedLine = -1; refresh(); resized(); };
    }
    if (direct)
        addAndMakeVisible (checkButton);
    checkButton.onClick = [this]
    {
        controller.directRoutes().checkAudio (true);
        close();
    };
    addAndMakeVisible (closeButton);
    hint.setInterceptsMouseClicks (false, false);
    resetButton.onClick = [this]
    {
        if (virtualCable)
        {
            const auto index = static_cast<size_t> (scope.getSelectedId() - 2);
            if (scope.getSelectedId() == 1)
                controller.resetCableCounters ({});
            else if (index < controller.virtualCables().size())
                controller.resetCableCounters (controller.virtualCables()[index].id);
        }
        else if (direct)
            controller.directRoutes().resetDropouts();
        else
            controller.resetCounters (voice);
        refresh();
    };
    closeButton.onClick = [this] { close(); };
    refresh();
    startTimerHz (2);
}

void DetailsSheet::refresh()
{
    setHeading (tr (virtualCable ? Text::cableTiming : Text::audioDetails));
    resetButton.setButtonText (tr (Text::resetCounters));
    checkButton.setButtonText (tr (Text::checkAudio));
    checkButton.setTooltip (tr (Text::checkAudioHint));
    checkButton.setEnabled (direct && controller.directRoutes().canCheckAudio());
    closeButton.setButtonText (tr (Text::close));
    lines = virtualCable ? virtualLines() : direct ? directLines() : cableLines();
    const auto tip = pointedLine < 0 ? Text::detailsPointHere : lines[static_cast<size_t> (pointedLine)].hint;
    if (tip == Text::serviceHint)
    {
        const auto t = controller.virtualTiming();
        const auto dash = juce::String::charToString (0x2014);
        hint.setText (tr (tip, { t.startupMs ? juce::String (t.startupMs) : dash, juce::String (t.recoveries) }),
                      juce::dontSendNotification);
    }
    else
        hint.setText (tr (tip), juce::dontSendNotification);
    repaint();
}

std::vector<DetailsSheet::Line> DetailsSheet::virtualLines()
{
    const auto& cables = controller.virtualCables();
    const auto index = static_cast<size_t> (scope.getSelectedId() - 2);
    const auto dash = juce::String::charToString (0x2014);
    const auto ms = [] (double value) { return tr (Text::milliseconds, { formatNumber (value, 3) }); };
    const auto pair = [] (unsigned a, unsigned b) { return juce::String (a) + " / " + juce::String (b); };
    if (index < cables.size())
    {
        const auto& cable = cables[index];
        const auto* reading = controller.cableEngineOffline() ? nullptr : controller.cableReading (cable);
        const auto d = reading ? reading->stats : CableEngine::Diagnostics {};
        const auto device = cable.range.selected();
        const auto format = [] (sar::Format f)
        {
            return tr (Text::cableSelected, { formatRate (f.hz), juce::String (f.bits), juce::String (f.count) });
        };
        const auto peak = [] (float p) { return p > 0 ? formatNumber (20 * std::log10 (p), 1) : juce::String::fromUTF8 ("−∞"); };
        const auto count = [&] (juce::int64 n) { return reading ? juce::String (n) : dash; };
        resetButton.setTooltip (tr (Text::cableResetOneHint));
        resetButton.setEnabled (reading != nullptr);
        return {
            { Text::cableDeviceInfo, Text::cableFormatHint, format (device) },
            { Text::cableProcessInfo, Text::cableProcessingHint, cable.processing ? format (*cable.processing) : tr (Text::cableNoProcessing) },
            { Text::cableWidths, Text::cableWidthsHint, d.sourceFrames ? pair (d.sourceChannels, d.sinkChannels) : dash },
            { Text::cableRings, Text::cableRingsHint, d.sourceFrames ? pair (d.sourceFrames, d.sinkFrames) : dash },
            { Text::cableInsert, Text::cableInsertHint, d.vst ? ms (2000.0 * device.framesPerBlock (static_cast<unsigned> (cable.bufferMs)) / device.hz) : dash },
            { Text::cablePeaks, Text::cablePeaksHint, ! reading ? dash : device.count == 1 ? peak (d.left) : peak (d.left) + " / " + peak (d.right) },
            { Text::cableClip, Text::cableClipHint, count (d.clipped) },
            { Text::cableBreaks, Text::cableBreaksHint, count (d.breaks) },
            { Text::cableBusy, Text::cableBusyHint, count (d.busy) },
            { Text::cableLate, Text::cableLateHint, count (d.late) }
        };
    }
    resetButton.setTooltip (tr (Text::cableResetAllHint));
    const auto t = controller.virtualTiming();
    const bool service = ! controller.cableEngineOffline() && t.servicePid != 0;
    const bool running = ! controller.cableEngineOffline() && t.longestUs > 0;
    resetButton.setEnabled (running);
    unsigned playback = 0, recording = 0;
    for (const auto& cable : cables)
        if (const auto* reading = controller.cableReading (cable))
        {
            playback += reading->playback;
            recording += reading->recording;
        }
    LARGE_INTEGER qpc {};
    return {
        { Text::detailsMode, Text::cableModeHint, controller.simulatesCables() ? tr (Text::cableSimulation) : "SAR" },
        { Text::serviceStatus, service ? Text::serviceHint : Text::serviceNoData, service ? tr (Text::serviceValue,
            { juce::String (t.servicePid), juce::String (t.uptimeMs / 1000) }) : dash },
        { Text::cableStreams, Text::cableStreamsHint, running ? pair (playback, recording) : dash },
        { Text::cableStep, Text::cableTimingHint, tr (Text::milliseconds, { juce::String (controller.cableOptions().interval) }) },
        { Text::cableRequest, Text::cableRequestHint, running && t.timerRequested ? juce::String (controller.cableOptions().timerUs) : dash },
        { Text::systemTimer, Text::systemTimerHint, StatusBar::timerResolution() },
        { Text::cableQpc, Text::cableQpcHint, QueryPerformanceFrequency (&qpc) ? formatNumber (static_cast<double> (qpc.QuadPart) / 1e6, 3) : dash },
        { Text::cableInterval, Text::cableIntervalHint, running ? ms (t.longestUs / 1000.0) : dash },
        { Text::cableWork, Text::cableWorkHint, running ? ms (t.workUs / 1000.0) : dash },
        { Text::cableCatchUp, Text::cableCatchUpHint, running ? juce::String (t.catchUps) : dash },
        { Text::cableSkipped, Text::cableSkippedHint, running ? juce::String (t.skipped) : dash }
    };
}

std::vector<DetailsSheet::Line> DetailsSheet::directLines() const
{
    const auto stats = controller.directRoutes().summary();
    const auto dash = juce::String::charToString (0x2014);
    const auto measured = stats.highestRate > 0;
    const auto ms = [&] (double value) { return measured ? tr (Text::milliseconds, { formatNumber (value, 1) }) : dash; };
    auto rates = measured ? formatRate (stats.lowestRate) : dash;
    if (stats.highestRate > stats.lowestRate)
        rates += " – " + formatRate (stats.highestRate);

    return {
        { Text::detailsMode, Text::apoModeHint, "Windows APO, float32" },
        { Text::directEnabled, Text::apoEnabledHint, juce::String (stats.enabled) },
        { Text::apoInputs, Text::apoInputsHint, juce::String (stats.inputs) },
        { Text::apoOutputs, Text::apoOutputsHint, juce::String (stats.outputs) },
        { Text::apoPlugins, Text::apoPluginsHint, juce::String (stats.activePlugins) },
        { Text::sampleRate, Text::apoRateHint, rates },
        { Text::apoPacket, Text::apoPacketHint, ms (stats.longestPacketMs) },
        { Text::apoPluginLatency, Text::apoPluginLatencyHint, ms (stats.maxPluginMs) },
        { Text::apoTotalLatency, Text::apoTotalLatencyHint, ms (stats.maxTotalMs) },
        { Text::apoLoad, Text::apoLoadHint, measured ? formatNumber (stats.maxLoadPercent, 1) + " %" : dash },
        { Text::dropouts, Text::apoDropoutsHint, juce::String (stats.lost) },
    };
}

std::vector<DetailsSheet::Line> DetailsSheet::cableLines() const
{
    const auto& engine = voice ? controller.voiceCable() : controller.audioEngine();
    const auto isRunning = engine.isRunning();
    const auto dash = juce::String::charToString (0x2014);
    const auto rate = engine.sampleRateHz();
    const auto counters = engine.counters();
    const auto addedDelay = voice ? engine.voiceSpeed().status().delayMs * 0.001
                                  : rate > 0.0 ? controller.chain().latencySamples() / rate : 0.0;
    const auto whenRunning = [isRunning, &dash] (const juce::String& value) { return isRunning ? value : dash; };
    const auto milliseconds = [] (double seconds) { return tr (Text::milliseconds, { formatNumber (seconds * 1000.0, 1) }); };

    return {
        { Text::detailsMode, Text::detailsModeHint, "WASAPI Shared, float32" },
        { Text::detailsRequested, Text::detailsRequestedHint, voice ? whenRunning (juce::String (engine.blockFrames())) : juce::String (controller.appSettings().bufferFrames) },
        { Text::detailsInputPeriod, Text::detailsInputPeriodHint, whenRunning (isRunning ? formatBuffer (engine.inputFormat().periodFrames, rate) : dash) },
        { Text::detailsOutputPeriod, Text::detailsOutputPeriodHint, isRunning ? formatBuffer (engine.outputFormat().periodFrames, engine.outputFormat().sampleRateHz) : dash },
        { Text::detailsBlock, Text::detailsBlockHint, whenRunning (isRunning ? formatBuffer (engine.blockFrames(), rate) : dash) },
        { Text::detailsPath, Text::detailsPathHint, whenRunning (milliseconds (counters.pathSeconds + addedDelay)) },
        { Text::detailsLoad, Text::detailsLoadHint, whenRunning (formatNumber (counters.load * 100.0, 1) + " %") },
        { Text::detailsDrift, Text::detailsDriftHint, whenRunning (formatNumber (counters.driftPpm, 1) + " ppm") },
        { Text::dropouts, Text::dropoutsHint, whenRunning (juce::String (counters.dropouts)) },
        { Text::detailsMonitorDropouts, Text::detailsMonitorDropoutsHint, whenRunning (juce::String (counters.monitorDropouts)) },
        { Text::detailsInvalid, Text::detailsInvalidHint, juce::String (counters.invalidBlocks) },
    };
}

void DetailsSheet::resized()
{
    auto area = contentArea();
    if (virtualCable)
        scope.setBounds (area.getRight() - 245, 11, 245, theme::controlHeight);
    placeButtons (area, { &checkButton, &closeButton });
    resetButton.setBounds (closeButton.getBounds().withX (area.getX()));
    area.setTop (lineArea (static_cast<int> (lines.size())).getY() + 12);
    hint.setBounds (area.withHeight (58));
}

void DetailsSheet::paint (juce::Graphics& g)
{
    Sheet::paint (g);
    g.setFont (theme::font());

    for (int index = 0; index < static_cast<int> (lines.size()); ++index)
    {
        const auto& line = lines[static_cast<size_t> (index)];
        const auto row = lineArea (index);

        if (index == pointedLine)
        {
            g.setColour (theme::selectedRow);
            g.fillRect (row.expanded (8, 0));
        }

        g.setColour (index == pointedLine ? theme::text : theme::secondaryText);
        g.drawText (tr (line.name).trimCharactersAtEnd (":"), row, juce::Justification::centredLeft, true);
        g.setColour (theme::text);
        g.drawText (line.value, row, juce::Justification::centredRight, true);
    }

    g.setColour (theme::border);
    g.fillRect (lineArea (static_cast<int> (lines.size())).translated (0, 5).withHeight (1));
}

juce::Rectangle<int> DetailsSheet::lineArea (int index) const
{
    return contentArea().withTrimmedTop (4 + index * 25).withHeight (25);
}

void DetailsSheet::pointAt (juce::Point<int> position)
{
    auto line = -1;

    for (int index = 0; index < static_cast<int> (lines.size()); ++index)
        if (lineArea (index).contains (position))
            line = index;

    if (std::exchange (pointedLine, line) != line)
    {
        refresh();
        hintFade.start();
    }
}
