#include "app/AudioController.h"

#include "app/Strings.h"

#include <algorithm>

namespace
{

constexpr auto preferredBufferSeconds = 0.010;

EndpointFormat formatOf (const DeviceChoice& device, EndpointDirection direction, const EndpointCatalog& endpoints)
{
    EndpointFormat format;

    if (endpoints.find (device.id, direction) == nullptr || endpoints.format (device.id, format).failed())
        return {};

    return format;
}

/** The supported size closest to 10 ms. */
int suggestedBuffer (const AudioController::Route& route)
{
    const auto wanted = juce::roundToInt (route.input.sampleRateHz * preferredBufferSeconds);
    return *std::min_element (route.bufferSizes.begin(), route.bufferSizes.end(), [wanted] (int a, int b)
                              { return std::abs (a - wanted) < std::abs (b - wanted); });
}

} // namespace

AudioController::AudioController (Settings& appSettings, AudioEngine& audioEngine, EndpointCatalog& catalog, EffectRack& effectRack)
    : settings (appSettings), engine (audioEngine), endpoints (catalog), rack (effectRack)
{
    applyMute();
    setMonitorLevel (settings.monitorLevelDb);
    refreshRoute();
}

void AudioController::refreshRoute()
{
    currentRoute.input = formatOf (settings.input, EndpointDirection::capture, endpoints);
    currentRoute.output = formatOf (settings.output, EndpointDirection::render, endpoints);
    currentRoute.bufferSizes = currentRoute.input.sampleRateHz > 0.0 ? bufferSizesFor (currentRoute.input) : std::vector<int>();
}

bool AudioController::devicesAreReady() const
{
    return currentRoute.input.sampleRateHz > 0.0 && currentRoute.output.sampleRateHz > 0.0;
}

juce::String AudioController::missingDevices() const
{
    juce::StringArray names;

    if (currentRoute.input.sampleRateHz <= 0.0)
        names.add (settings.input.label);

    if (currentRoute.output.sampleRateHz <= 0.0)
        names.add (settings.output.label);

    return names.joinIntoString (", ");
}

juce::Result AudioController::start()
{
    if (isRunning())
        return juce::Result::ok();

    if (! settings.input.isSet())
        return juce::Result::fail (tr (Text::chooseInputFirst));

    if (! settings.output.isSet())
        return juce::Result::fail (tr (Text::chooseOutputFirst));

    if (const auto result = engine.open ({ settings.input.id, settings.output.id, settings.inputChannels, settings.outputChannels,
                                           settings.bufferFrames });
        result.failed())
        return result;

    rack.prepare (engine.sampleRateHz(), engine.blockFrames());
    applyMute();

    if (const auto result = engine.start(); result.failed())
    {
        rack.release();
        return result;
    }

    return juce::Result::ok();
}

bool AudioController::stop()
{
    if (! engine.stop())
        return false;

    rack.release();
    return true;
}

juce::Result AudioController::chooseInput (const Endpoint& endpoint)
{
    if (settings.input.id == endpoint.id)
        return juce::Result::ok();

    if (! stop())
        return juce::Result::fail (tr (Text::pluginStuck));

    settings.input = { endpoint.id, endpoint.name };
    settings.inputChannels = ChannelChoice::both;
    refreshRoute();
    const auto& sizes = currentRoute.bufferSizes;

    if (! sizes.empty() && std::find (sizes.begin(), sizes.end(), settings.bufferFrames) == sizes.end())
        settings.bufferFrames = suggestedBuffer (currentRoute);

    return juce::Result::ok();
}

juce::Result AudioController::chooseOutput (const Endpoint& endpoint)
{
    if (settings.output.id == endpoint.id)
        return juce::Result::ok();

    if (! stop())
        return juce::Result::fail (tr (Text::pluginStuck));

    settings.output = { endpoint.id, endpoint.name };
    settings.outputChannels = ChannelChoice::both;
    refreshRoute();
    return juce::Result::ok();
}

juce::Result AudioController::setBufferFrames (int frames)
{
    const auto previous = settings;
    settings.bufferFrames = frames;
    return applyWhileRunning (previous);
}

juce::Result AudioController::setChannels (ChannelChoice input, ChannelChoice output)
{
    const auto previous = settings;
    settings.inputChannels = input;
    settings.outputChannels = output;
    return applyWhileRunning (previous);
}

juce::Result AudioController::applyWhileRunning (const Settings& previous)
{
    if (! isRunning() || previous.startSignature() == settings.startSignature())
        return juce::Result::ok();

    // Listening ends with the main stream and is never switched on without the user.
    const auto hasStopped = stop();
    const auto result = hasStopped ? start() : juce::Result::fail (tr (Text::pluginStuck));

    if (result.wasOk())
        return result;

    settings.bufferFrames = previous.bufferFrames;
    settings.inputChannels = previous.inputChannels;
    settings.outputChannels = previous.outputChannels;

    if (! hasStopped)
        return result;

    if (const auto restored = start(); restored.failed())
        return restored;

    return juce::Result::fail (tr (Text::previousKept, { result.getErrorMessage() }));
}

void AudioController::setMuted (bool muted)
{
    settings.muted = muted;
    applyMute();
}

void AudioController::setHeld (bool shouldHold)
{
    held = shouldHold;
    applyMute();
}

juce::Result AudioController::startListening (const juce::String& directInput)
{
    if (! settings.monitor.isSet())
        return juce::Result::fail (tr (Text::chooseMonitorFirst));

    applyMute (directInput);
    return engine.startMonitor (settings.monitor.id, directInput);
}

void AudioController::chooseMonitor (const Endpoint& endpoint)
{
    if (settings.monitor.id == endpoint.id)
        return;

    stopListening();
    settings.monitor = { endpoint.id, endpoint.name };
}

void AudioController::setMonitorLevel (float decibels)
{
    settings.monitorLevelDb = decibels;
    engine.setMonitorLevel (juce::Decibels::decibelsToGain (decibels, -60.0f));
}

AudioController::Problems AudioController::collectProblems()
{
    Problems problems;

    if (engine.isOpen() && ! engine.isRunning() && ! engine.hasHangingPlugin())
    {
        problems.main = engine.failure();

        if (! stop())
            problems.main = juce::Result::fail (tr (Text::pluginStuck));

        refreshRoute();
    }
    else if (engine.isMonitorOpen())
    {
        problems.monitor = engine.monitorFailure();

        if (problems.monitor.failed())
            engine.stopMonitor();
    }

    return problems;
}
