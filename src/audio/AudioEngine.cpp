#include "audio/AudioEngine.h"

#include "app/Strings.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace
{

constexpr auto shortestPlaybackPeriodSeconds = 0.005;

void copyInput (const float* data, int frames, int channels, ChannelChoice choice, juce::AudioBuffer<float>& stereo, int offset)
{
    if (! data)
        return stereo.clear (offset, frames);

    const auto leftSource = channels > 1 && choice == ChannelChoice::second ? 1 : 0;
    const auto rightSource = channels > 1 && choice != ChannelChoice::first ? 1 : 0;
    auto* left = stereo.getWritePointer (0, offset);
    auto* right = stereo.getWritePointer (1, offset);
    for (int frame = 0; frame < frames; ++frame)
    {
        left[frame] = data[frame * channels + leftSource];
        right[frame] = data[frame * channels + rightSource];
    }
}

constexpr int commonBufferSizes[] = { 48,  64,  96,  128, 160, 192, 224,  256,  288,  320,  352,  384,  416,  448,  480,  512,
                                      576, 640, 704, 768, 832, 896, 960, 1024, 1152, 1280, 1408, 1536, 1664, 1792, 1920, 2048 };

} // namespace

std::vector<int> bufferSizesFor (const EndpointFormat& input)
{
    if (input.defaultPeriodFrames <= 0)
        return {};

    std::vector<int> sizes (std::begin (commonBufferSizes), std::end (commonBufferSizes));

    // At 44.1 kHz the 10 ms of most devices are 441 frames, which fit no common size.
    for (const auto frames : { input.minPeriodFrames, input.defaultPeriodFrames, input.defaultPeriodFrames * 2 })
        if (frames > 0)
            sizes.push_back (frames);

    std::sort (sizes.begin(), sizes.end());
    sizes.erase (std::unique (sizes.begin(), sizes.end()), sizes.end());
    return sizes;
}

int largestBurst (int packetFrames, int blockFrames)
{
    return packetFrames + blockFrames - std::gcd (packetFrames, blockFrames);
}

int capturePeriodFor (const EndpointFormat& input, int bufferFrames)
{
    auto best = input.defaultPeriodFrames;

    if (best <= 0 || bufferFrames <= 0)
        return 0;

    // From long to short: with an equal delay the longer period wakes the processor less often.
    const auto step = std::max (1, input.fundamentalPeriodFrames);

    for (auto period = input.maxPeriodFrames; period >= std::max (1, input.minPeriodFrames); period -= step)
        if (input.supportsPeriod (period) && largestBurst (period, bufferFrames) < largestBurst (best, bufferFrames))
            best = period;

    return best;
}

int playbackPeriodFor (const EndpointFormat& output, int bufferFrames)
{
    const auto step = std::max (1, output.fundamentalPeriodFrames);
    const auto shortest = static_cast<int> (std::ceil (shortestPlaybackPeriodSeconds * output.sampleRateHz));
    const auto wanted = std::min (bufferFrames, shortest);
    return std::clamp ((wanted + step - 1) / step * step, output.minPeriodFrames, output.maxPeriodFrames);
}

AudioEngine::AudioEngine() = default;

AudioEngine::~AudioEngine()
{
    stop();
}

juce::Result AudioEngine::open (const AudioRoute& newRoute)
{
    if (! stop())
        return juce::Result::fail (tr (Text::pluginStuck));

    route = newRoute;
    EndpointFormat input, output;

    if (route.processId)
        input = { 48000, 2, 480, 480, 480, 480 };
    else if (const auto result = EndpointCatalog::queryFormat (route.inputId, input); result.failed())
        return result;

    if (const auto result = EndpointCatalog::queryFormat (route.outputId, output); result.failed())
        return result;

    if (route.voiceOnly)
        route.bufferFrames = input.defaultPeriodFrames;
    else if (! route.processId && ! route.renderLoopback && input.sampleRateHz != output.sampleRateHz)
        return juce::Result::fail (tr (Text::rateMismatch, { formatRate (input.sampleRateHz), formatRate (output.sampleRateHz) }));

    const auto capturePeriod = capturePeriodFor (input, route.bufferFrames);

    if (capturePeriod == 0)
        return juce::Result::fail (tr (Text::bufferUnsupported, { juce::String (route.bufferFrames) }));

    const auto inputMode = route.renderLoopback ? WasapiStream::Mode::loopback : WasapiStream::Mode::standard;
    if (const auto result = route.processId ? capture.openProcess (route.processId)
                                            : capture.open (route.inputId, capturePeriod, inputMode); result.failed())
        return result;

    if (const auto result = playback.open (route.outputId, playbackPeriodFor (output, route.bufferFrames), route.playbackMode); result.failed())
    {
        capture.close();
        return result;
    }

    const auto rate = capture.format().sampleRateHz;
    const auto& target = playback.format();
    block.setSize (2, route.bufferFrames);
    block.clear();
    blockFill = 0;
    firstPacket = true;
    discontinuities.store (0);
    load.store (0.0);
    inputPeak.store (0.0f);
    resetQuiet();

    signalPath.prepare (rate, route.bufferFrames);
    if (route.voiceOnly)
        voiceSpeed().prepare (rate, VoiceSpeed::Output::cable);
    mainFeed.prepare (rate, burstFrames(),
                      { target.sampleRateHz, target.channels, target.periodFrames, target.bufferFrames, route.outputChannels });
    opened = true;
    return juce::Result::ok();
}

juce::Result AudioEngine::start()
{
    jassert (opened);

    if (const auto result = playback.start(); result.failed())
    {
        stop();
        return result;
    }

    if (const auto result = capture.start(); result.failed())
    {
        stop();
        return result;
    }

    return juce::Result::ok();
}

bool AudioEngine::stop()
{
    const SignalPath::ScopedEdit silence (signalPath, [this] { return capture.isRunning(); });
    pluginHangs = ! silence.isSafe();

    if (pluginHangs)
        return false;

    stopMonitor();
    capture.close();
    playback.close();
    voiceSpeed().prepare (0);
    opened = false;
    return true;
}

juce::Result AudioEngine::failure() const
{
    if (const auto result = capture.failure(); result.failed())
        return result;

    return playback.failure();
}

juce::Result AudioEngine::startMonitor (const juce::String& endpointId, const juce::String& directInput)
{
    stopMonitor();

    const bool direct = directInput.isNotEmpty();
    if (! direct && ! isRunning())
        return juce::Result::fail (tr (Text::startFirst));

    if (isOpen() && endpointId == route.outputId)
        return juce::Result::fail (tr (Text::sameAsOutput));

    EndpointFormat format;

    if (const auto result = EndpointCatalog::queryFormat (endpointId, format); result.failed())
        return result;

    if (direct)
    {
        EndpointFormat input;
        if (const auto result = EndpointCatalog::queryFormat (directInput, input); result.failed())
            return result;
        if (const auto result = monitorCapture.open (directInput, input.defaultPeriodFrames); result.failed())
            return result;
        monitorInput.prepare (monitorCapture.format().bufferFrames);
    }

    const auto period = direct ? monitorCapture.format().periodFrames : blockFrames();
    auto result = monitor.open (endpointId, playbackPeriodFor (format, period));
    if (result.wasOk())
    {
        const auto& target = monitor.format();
        monitorFeed.prepare (direct ? monitorCapture.format().sampleRateHz : sampleRateHz(), direct ? period : burstFrames(),
                             { target.sampleRateHz, target.channels, target.periodFrames, target.bufferFrames, ChannelChoice::both });
        result = monitor.start();
    }
    if (result.wasOk() && direct)
        result = monitorCapture.start();

    if (result.failed())
    {
        stopMonitor();
        return result;
    }

    monitorInputId = directInput;
    monitorOpened = true;
    monitorActive.store (! direct);
    return juce::Result::ok();
}

juce::Result AudioEngine::monitorFailure() const
{
    if (monitorInputId.isNotEmpty())
        if (const auto result = monitorCapture.failure(); result.failed())
            return result;
    return monitor.failure();
}

void MonitorInput::captured (const float* data, int frames, int channels, bool, double now) noexcept
{
    if (frames <= 0 || frames > stereo.getNumSamples())
        return;
    juce::AudioBuffer<float> packet (stereo.getArrayOfWritePointers(), 2, frames);
    copyInput (data, frames, channels, ChannelChoice::both, packet, 0);
    feed.push (packet, now);
}

void AudioEngine::stopMonitor()
{
    // Sequential consistency on both flags: either the audio thread sees that the monitor is
    // inactive, or this loop sees that it is still pushing.
    monitorActive.store (false);

    while (monitorPushing.load())
        juce::Thread::yield();

    monitorCapture.close();
    monitorInputId.clear();
    monitor.close();
    monitorOpened = false;
}

void AudioEngine::setMuted (bool cableMuted, bool monitorMuted) noexcept
{
    voiceSpeed().setMuted (cableMuted);
    mainFeed.setMuted (cableMuted);
    monitorFeed.setMuted (monitorMuted);
}

AudioEngine::Peaks AudioEngine::takePeaks() noexcept
{
    return { inputPeak.exchange (0.0f, std::memory_order_relaxed), mainFeed.takePeak() };
}

void AudioEngine::resetCounters() noexcept
{
    discontinuities.store (0, std::memory_order_relaxed);
    mainFeed.resetDropouts();
    monitorFeed.resetDropouts();
    signalPath.resetInvalidBlocks();
}

AudioEngine::Counters AudioEngine::counters() const noexcept
{
    const auto bridge = mainFeed.bridgeStats();
    const auto monitorBridge = monitorFeed.bridgeStats();
    Counters result;
    result.dropouts = discontinuities.load (std::memory_order_relaxed) + bridge.underruns + bridge.overruns;
    result.monitorDropouts = monitorOpened ? monitorBridge.underruns + monitorBridge.overruns : 0;
    result.invalidBlocks = signalPath.invalidBlocks();
    result.load = load.load (std::memory_order_relaxed);
    result.driftPpm = bridge.correctionPpm;

    if (opened)
        result.pathSeconds = capture.format().deviceLatencySeconds + bridge.latencySeconds
                           + playback.format().queuedFrames / playback.format().sampleRateHz
                           + playback.format().deviceLatencySeconds;

    return result;
}

void AudioEngine::CaptureClient::captured (const float* data, int frames, int channels, bool discontinuity, double) noexcept
{
    // The first packet of a stream is always flagged.
    if (discontinuity && ! engine.firstPacket)
        engine.discontinuities.fetch_add (1, std::memory_order_relaxed);

    engine.firstPacket = false;
    engine.collect (data, frames, channels);
}

void AudioEngine::collect (const float* interleaved, int frames, int channels) noexcept
{
    while (frames > 0)
    {
        const auto count = std::min (frames, block.getNumSamples() - blockFill);
        copyInput (interleaved, count, channels, route.inputChannels, block, blockFill);
        if (interleaved)
            interleaved += count * channels;

        blockFill += count;
        frames -= count;

        if (blockFill == block.getNumSamples())
        {
            processBlock (frames);
            blockFill = 0;
        }
    }
}

void AudioEngine::processBlock (int framesAfter) noexcept
{
    const auto started = WasapiStream::nowSeconds();
    const auto peak = block.getMagnitude (0, block.getNumSamples());
    raisePeak (inputPeak, peak);
    trackQuiet (peak, block.getNumSamples() / capture.format().sampleRateHz);

    signalPath.process (block);

    // Blocks that do not fit the packets of the device arrive irregularly. The time at which the
    // last frame of this one was due keeps the bridge's view of the writer steady.
    const auto finished = WasapiStream::nowSeconds();
    const auto due = finished - framesAfter / capture.format().sampleRateHz;
    mainFeed.push (block, due);

    monitorPushing.store (true);

    if (monitorActive.load())
        monitorFeed.push (block, due);

    monitorPushing.store (false);

    const auto current = (finished - started) * capture.format().sampleRateHz / block.getNumSamples();
    load.store (load.load (std::memory_order_relaxed) * 0.95 + current * 0.05, std::memory_order_relaxed);
}
