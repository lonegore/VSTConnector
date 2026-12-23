#include "audio/AsioStream.h"

#include "app/Strings.h"
#include "audio/OutputFeed.h" // raisePeak
#include "audio/WasapiStream.h"

AsioStream::~AsioStream()
{
    stop();
}

juce::Result AsioStream::start (std::unique_ptr<juce::AudioIODevice> selected, Format requested, const juce::String& mixToken)
{
    if (device || ! selected || ! juce::isPositiveAndBelow (requested.input, selected->getInputChannelNames().size())
        || ! juce::isPositiveAndBelow (requested.output, selected->getOutputChannelNames().size())
        || requested.rate <= 0 || requested.frames < 8 || requested.frames > 32768)
        return juce::Result::fail (tr (Text::asioChanged));

    clearStatistics();
    juce::BigInteger inputs, outputs;
    inputs.setBit (requested.input);
    channels = juce::jmin (2, selected->getOutputChannelNames().size() - requested.output);
    outputs.setRange (requested.output, channels, true);
    const auto error = selected->open (inputs, outputs, requested.rate, requested.frames);
    if (error.isNotEmpty() || ! selected->isOpen())
        return juce::Result::fail (tr (Text::audioOpen, { error.isEmpty() ? tr (Text::asioUnavailable) : error }));
    actual = { requested.input, requested.output, selected->getCurrentSampleRate(), selected->getCurrentBufferSizeSamples() };
    if (! (actual.rate >= 8000 && actual.rate <= 768000) || actual.frames < 8 || actual.frames > 32768
        || inputs != selected->getActiveInputChannels() || outputs != selected->getActiveOutputChannels())
        return juce::Result::fail (tr (Text::asioChanged));

    if (mixToken.isNotEmpty())
    {
        if (! send.open (mixToken, actual.rate, actual.frames))
            return juce::Result::fail (tr (Text::asioEngine));
        send.setMuted (isMuted());
    }

    device = std::move (selected);
    inputLatency = device->getInputLatencyInSamples();
    outputLatency = device->getOutputLatencyInSamples();
    block.setSize (2, actual.frames);
    signalPath.prepare (actual.rate, actual.frames);
    rack.prepare (actual.rate, actual.frames);
    resetQuiet();
    fault.store (false);
    lastBlock.store (WasapiStream::nowSeconds());
    device->start (this);
    if (failed())
    {
        stop();
        return juce::Result::fail (tr (Text::asioRateChanged));
    }
    return juce::Result::ok();
}

void AsioStream::audioDeviceAboutToStart (juce::AudioIODevice* source)
{
    // JUCE can restart the driver itself after a hardware reset. Never run old buffers on a new format.
    const auto valid = source->isOpen() && source->getCurrentSampleRate() == actual.rate
                    && source->getCurrentBufferSizeSamples() == actual.frames
                    && source->getActiveInputChannels()[actual.input] && source->getActiveOutputChannels()[actual.output];
    running.store (valid && ! fault.load());
    if (! valid)
        fault.store (true);
}

void AsioStream::audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs, float* const* outputs,
                                                   int numOutputs, int frames, const juce::AudioIODeviceCallbackContext&)
{
    const auto now = WasapiStream::nowSeconds();
    lastBlock.store (now);
    if (! isProcessing() || fault.load() || frames != actual.frames || numInputs != 1 || numOutputs != channels || ! inputs[0])
    {
        for (int i = 0; i < numOutputs; ++i)
            if (outputs[i] && frames > 0)
                juce::FloatVectorOperations::clear (outputs[i], frames);
        fault.store (true);
        signalPath.idle();
        return;
    }
    const juce::ScopedNoDenormals noDenormals;
    // JUCE packs just the enabled channels: even physical input 2 arrives at index 0.
    for (int i = 0; i < 2; ++i)
        block.copyFrom (i, 0, inputs[0], frames);
    const auto peak = block.getMagnitude (0, 0, frames);
    const auto duration = frames / actual.rate;
    trackQuiet (peak, duration);
    raisePeak (inputPeak, peak);
    signalPath.process (block);
    if (isMuted())
        block.clear();
    raisePeak (outputPeak, block.getMagnitude (0, frames));
    send.push (block, now);
    for (int i = 0; i < numOutputs; ++i)
        if (outputs[i])
            juce::FloatVectorOperations::copy (outputs[i], block.getReadPointer (i), frames);
    if (WasapiStream::nowSeconds() - now > duration)
        ++slow;
}

bool AsioStream::failed() const
{
    return device && (fault.load() || ! isProcessing() || ! device->isPlaying()
                      || WasapiStream::nowSeconds() - lastBlock.load() > juce::jmax (3.0, 3.0 * actual.frames / actual.rate));
}

void AsioStream::clearStatistics()
{
    jassert (! device);
    actual = {};
    inputLatency = outputLatency = lastXruns = -1;
    lastDrops = 0;
    slow.store (0);
    signalPath.resetInvalidBlocks();
}

int AsioStream::xruns() const
{
    return device ? device->getXRunCount() : lastXruns;
}

void AsioStream::setMuted (bool mute)
{
    muted.store (mute);
    send.setMuted (mute);
}

bool AsioStream::stop()
{
    if (! device)
        return true;
    lastXruns = xruns();
    lastDrops = send.drops();
    device->stop();
    running.store (false);
    device->close();
    device.reset();
    send.close();
    rack.release();
    return true;
}
